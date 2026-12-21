#include <vector>

#include <windows.h>
#include <winevt.h>

#include "CrashCheck.h"
#include "Profile.h"

//-----------------------------------------------------------------------------

namespace
{
	struct EventHandle
	{
		EVT_HANDLE	handle = nullptr;

		explicit EventHandle ( EVT_HANDLE h ) : handle ( h ) {}
		~EventHandle () { if ( handle != nullptr ) EvtClose ( handle ); }

		EventHandle ( const EventHandle& ) = delete;
		EventHandle& operator= ( const EventHandle& ) = delete;
	};

	std::wstring isoUtc ( const FILETIME& time )
	{
		auto	utc = SYSTEMTIME {};
		FileTimeToSystemTime ( &time, &utc );

		wchar_t	text[ 40 ] = {};
		wsprintfW ( text, L"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ", utc.wYear, utc.wMonth, utc.wDay, utc.wHour, utc.wMinute, utc.wSecond,
					utc.wMilliseconds );
		return text;
	}

	std::wstring localTime ( ULONGLONG fileTime )
	{
		auto	time = FILETIME {};
		time.dwLowDateTime = DWORD ( fileTime );
		time.dwHighDateTime = DWORD ( fileTime >> 32 );

		auto	utc = SYSTEMTIME {};
		auto	local = SYSTEMTIME {};
		FileTimeToSystemTime ( &time, &utc );
		SystemTimeToTzSpecificLocalTime ( nullptr, &utc, &local );

		wchar_t	text[ 32 ] = {};
		wsprintfW ( text, L"%04u-%02u-%02u %02u:%02u", local.wYear, local.wMonth, local.wDay, local.wHour, local.wMinute );
		return text;
	}

	const wchar_t* whatHappened ( const std::wstring& provider )
	{
		if ( provider == L"Microsoft-Windows-WER-SystemErrorReporting" )
			return L"a system crash (blue screen)";
		if ( provider == L"Display" || provider == L"nvlddmkm" )
			return L"a graphics driver crash";

		return L"an unexpected restart";
	}

	std::wstring logError ( const wchar_t* call )
	{
		const auto	code = GetLastError ();
		return std::wstring ( L"Could not read the Windows event log to check for crashes.\n\n" ) + call + L" failed, error " + std::to_wstring ( code );
	}

	bool findSince ( const FILETIME& since, std::wstring& found, std::wstring& error )
	{
		found.clear ();

		const auto	query = L"*[System[TimeCreated[@SystemTime>='" + isoUtc ( since ) + L"'] and ("
							L"(Provider[@Name='Microsoft-Windows-Kernel-Power'] and EventID=41)"
							L" or (Provider[@Name='EventLog'] and EventID=6008)"
							L" or (Provider[@Name='Microsoft-Windows-WER-SystemErrorReporting'] and EventID=1001)"
							L" or (Provider[@Name='Display'] and EventID=4101)"
							L" or (Provider[@Name='nvlddmkm'] and (Level=1 or Level=2))"
							L")]]";

		const auto	results = EventHandle ( EvtQuery ( nullptr, L"System", query.c_str (), EvtQueryChannelPath | EvtQueryForwardDirection ) );
		if ( results.handle == nullptr )
		{
			error = logError ( L"EvtQuery" );
			return false;
		}

		auto	first = EVT_HANDLE ( nullptr );
		auto	returned = DWORD ( 0 );

		if ( EvtNext ( results.handle, 1, &first, INFINITE, 0, &returned ) == FALSE )
		{
			if ( GetLastError () == ERROR_NO_MORE_ITEMS )
				return true;

			error = logError ( L"EvtNext" );
			return false;
		}

		const auto	event = EventHandle ( first );
		const auto	context = EventHandle ( EvtCreateRenderContext ( 0, nullptr, EvtRenderContextSystem ) );

		if ( context.handle == nullptr )
		{
			error = logError ( L"EvtCreateRenderContext" );
			return false;
		}

		auto	used = DWORD ( 0 );
		auto	count = DWORD ( 0 );
		EvtRender ( context.handle, event.handle, EvtRenderEventValues, 0, nullptr, &used, &count );

		auto	buffer = std::vector<BYTE> ( used );
		if ( EvtRender ( context.handle, event.handle, EvtRenderEventValues, used, buffer.data (), &used, &count ) == FALSE )
		{
			error = logError ( L"EvtRender" );
			return false;
		}

		const auto*	values = reinterpret_cast<const EVT_VARIANT*> ( buffer.data () );
		const auto&	provider = values[ EvtSystemProviderName ];
		const auto&	created = values[ EvtSystemTimeCreated ];

		found = whatHappened ( provider.Type == EvtVarTypeString ? provider.StringVal : L"" );

		if ( created.Type == EvtVarTypeFileTime )
			found += L" on " + localTime ( created.FileTimeVal );

		return true;
	}
}
//-----------------------------------------------------------------------------

namespace crashCheck
{
	bool findSinceLastApply ( std::wstring& found, std::wstring& error )
	{
		auto	applied = FILETIME {};
		return profile::appliedAt ( applied, error ) && findSince ( applied, found, error );
	}
}
//-----------------------------------------------------------------------------
