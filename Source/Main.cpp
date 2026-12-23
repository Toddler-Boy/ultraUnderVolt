#include <string>
#include <string_view>

#include <windows.h>
#include <shellapi.h>

#include "AppUpdate.h"
#include "GUI_EditorWindow.h"
#include "LogonRun.h"
#include "Tuning.h"

//-----------------------------------------------------------------------------

// ultraUnderVolt              the editor
// ultraUnderVolt --apply      writes the last applied curve, checks for an update and exits (the startup task runs this)
// ultraUnderVolt --demo       the editor on a synthetic curve, no driver access

namespace
{
	struct Arguments
	{
		bool	isDemo = false;
		bool	isApply = false;
	};

	Arguments parseArguments ()
	{
		auto		arguments = Arguments {};
		auto		count = 0;
		auto* const	list = CommandLineToArgvW ( GetCommandLineW (), &count );

		for ( auto i = 1; i < count; ++i )
		{
			const auto	argument = std::wstring_view ( list[ i ] );
			arguments.isDemo = arguments.isDemo || argument == L"--demo";
			arguments.isApply = arguments.isApply || argument == L"--apply";
		}

		LocalFree ( list );
		return arguments;
	}

	bool isElevated ()
	{
		auto	token = HANDLE ( nullptr );
		if ( OpenProcessToken ( GetCurrentProcess (), TOKEN_QUERY, &token ) == FALSE )
			return false;

		auto		elevation = TOKEN_ELEVATION {};
		auto		size = DWORD ( 0 );
		const auto	isRead = GetTokenInformation ( token, TokenElevation, &elevation, sizeof ( elevation ), &size ) != FALSE;

		CloseHandle ( token );
		return isRead && elevation.TokenIsElevated != 0;
	}

	void relaunchElevated ( const wchar_t* arguments )
	{
		auto	exe = std::wstring ( 32768, L'\0' );
		exe.resize ( GetModuleFileNameW ( nullptr, exe.data (), DWORD ( exe.size () ) ) );

		auto	info = SHELLEXECUTEINFOW {};
		info.cbSize = sizeof ( info );
		info.lpVerb = L"runas";
		info.lpFile = exe.c_str ();
		info.lpParameters = arguments;
		info.nShow = SW_SHOWNORMAL;
		ShellExecuteExW ( &info );
	}
}
//-----------------------------------------------------------------------------

int WINAPI wWinMain ( HINSTANCE, HINSTANCE, PWSTR, int )
{
	SetProcessDpiAwarenessContext ( DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 );

	const auto	arguments = parseArguments ();

	// The driver refuses curve writes from a process that is not elevated
	if ( ! arguments.isDemo && ! isElevated () )
	{
		relaunchElevated ( arguments.isApply ? L"--apply" : L"" );
		return 0;
	}

	// The curve first, the update has to wait for the network; the new version runs from the next start on
	if ( arguments.isApply )
	{
		const auto	result = logonRun::run ();
		updater::checkOnce ( appUpdate::config () );
		return result;
	}

	auto	tuning = Tuning {};
	auto	error = std::wstring {};

	if ( ! tuning.open ( arguments.isDemo, error ) )
	{
		MessageBoxW ( nullptr, error.c_str (), L"ultraUnderVolt", MB_ICONERROR | MB_OK );
		return 1;
	}

	return editorWindow::run ( tuning );
}
//-----------------------------------------------------------------------------
