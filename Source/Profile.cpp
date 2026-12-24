#include <charconv>
#include <string_view>

#include <windows.h>
#include <shlobj.h>

#include "Profile.h"

//-----------------------------------------------------------------------------

namespace
{
	constexpr auto	magic = std::string_view ( "ultraUnderVolt" );

	// Version 2 has no offsets, version 1 no clocks; version 1 is not read
	constexpr auto	version = 3;
	constexpr auto	versionWithoutOffsets = 2;

	constexpr auto	maxPoints = size_t ( 1024 );

	std::wstring folder ()
	{
		auto	roaming = PWSTR ( nullptr );
		auto	path = std::wstring {};

		if ( SUCCEEDED ( SHGetKnownFolderPath ( FOLDERID_RoamingAppData, 0, nullptr, &roaming ) ) )
			path = std::wstring ( roaming ) + L"\\ultraUnderVolt";

		CoTaskMemFree ( roaming );
		return path;
	}

	std::wstring noticeFile ()
	{
		return folder () + L"\\crash_notice.txt";
	}

	std::wstring parentOf ( const std::wstring& path )
	{
		const auto	slash = path.find_last_of ( L'\\' );
		return slash == std::wstring::npos ? std::wstring {} : path.substr ( 0, slash );
	}

	bool writeFile ( const std::wstring& path, std::string_view text )
	{
		const auto	handle = CreateFileW ( path.c_str (), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr );
		if ( handle == INVALID_HANDLE_VALUE )
			return false;

		auto		written = DWORD ( 0 );
		const auto	isWritten = WriteFile ( handle, text.data (), DWORD ( text.size () ), &written, nullptr ) != FALSE && written == text.size ();

		CloseHandle ( handle );
		return isWritten;
	}

	bool readFile ( const std::wstring& path, std::string& text )
	{
		const auto	handle = CreateFileW ( path.c_str (), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr );
		if ( handle == INVALID_HANDLE_VALUE )
			return false;

		auto	size = LARGE_INTEGER {};
		auto	isRead = GetFileSizeEx ( handle, &size ) != FALSE && size.QuadPart < 1'000'000;

		if ( isRead )
		{
			text.resize ( size_t ( size.QuadPart ) );
			auto	got = DWORD ( 0 );
			isRead = ReadFile ( handle, text.data (), DWORD ( text.size () ), &got, nullptr ) != FALSE && got == text.size ();
		}

		CloseHandle ( handle );
		return isRead;
	}

	// Whitespace-separated tokens
	struct Reader
	{
		std::string_view	rest;

		std::string_view word ()
		{
			const auto	start = rest.find_first_not_of ( " \t\r\n" );
			if ( start == std::string_view::npos )
				return {};

			const auto	end = rest.find_first_of ( " \t\r\n", start );
			const auto	token = rest.substr ( start, end - start );
			rest = end == std::string_view::npos ? std::string_view {} : rest.substr ( end );
			return token;
		}

		template <typename T>
		bool number ( T& value )
		{
			const auto	token = word ();
			const auto	result = std::from_chars ( token.data (), token.data () + token.size (), value );
			return ! token.empty () && result.ec == std::errc {} && result.ptr == token.data () + token.size ();
		}
	};

	void append ( std::string& text, int value, char after )
	{
		char	digits[ 16 ] = {};
		const auto	result = std::to_chars ( digits, digits + sizeof ( digits ), value );
		text.append ( digits, result.ptr );
		text += after;
	}
}
//-----------------------------------------------------------------------------

namespace profile
{
	std::wstring file ()
	{
		return folder () + L"\\profile.txt";
	}

	bool save ( const std::wstring& path, const Data& data )
	{
		CreateDirectoryW ( parentOf ( path ).c_str (), nullptr );

		auto	text = std::string ( magic ) + ' ';
		append ( text, version, '\n' );
		append ( text, data.capUv, ' ' );
		append ( text, data.targetKhz, '\n' );
		append ( text, int ( data.uv.size () ), '\n' );

		for ( auto i = size_t ( 0 ); i < data.uv.size (); ++i )
		{
			append ( text, data.uv[ i ], ' ' );
			append ( text, data.clockKhz[ i ], ' ' );
			append ( text, data.offsetKhz[ i ], '\n' );
		}

		return writeFile ( path, text );
	}

	bool load ( const std::wstring& path, Data& data )
	{
		auto	text = std::string {};
		if ( ! readFile ( path, text ) )
			return false;

		auto	reader = Reader { text };
		auto	fileVersion = 0;
		auto	count = size_t ( 0 );

		if ( reader.word () != magic || ! reader.number ( fileVersion ) || ( fileVersion != version && fileVersion != versionWithoutOffsets )
			 || ! reader.number ( data.capUv ) || ! reader.number ( data.targetKhz ) || ! reader.number ( count ) || count > maxPoints )
			return false;

		const auto	hasOffsets = fileVersion == version;
		data.uv.assign ( count, 0 );
		data.clockKhz.assign ( count, 0 );
		data.offsetKhz.assign ( hasOffsets ? count : 0, 0 );

		for ( auto i = size_t ( 0 ); i < count; ++i )
			if ( ! reader.number ( data.uv[ i ] ) || ! reader.number ( data.clockKhz[ i ] ) || ( hasOffsets && ! reader.number ( data.offsetKhz[ i ] ) ) )
				return false;

		return true;
	}

	void remove ()
	{
		DeleteFileW ( file ().c_str () );
		clearCrashNotice ();
	}

	bool appliedAt ( FILETIME& time, std::wstring& error )
	{
		auto	attributes = WIN32_FILE_ATTRIBUTE_DATA {};
		if ( GetFileAttributesExW ( file ().c_str (), GetFileExInfoStandard, &attributes ) == FALSE )
		{
			const auto	code = GetLastError ();
			error = L"Could not read when the curve was last applied (error " + std::to_wstring ( code ) + L").\n\n" + file ();
			return false;
		}

		time = attributes.ftLastWriteTime;
		return true;
	}

	bool isCrashNoticeShown ()
	{
		return GetFileAttributesW ( noticeFile ().c_str () ) != INVALID_FILE_ATTRIBUTES;
	}

	void markCrashNoticeShown ()
	{
		writeFile ( noticeFile (), "shown\n" );
	}

	void clearCrashNotice ()
	{
		DeleteFileW ( noticeFile ().c_str () );
	}
}
//-----------------------------------------------------------------------------
