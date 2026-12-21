#pragma once

#include <string>

//-----------------------------------------------------------------------------

// "Apply at logon": a Task Scheduler entry that runs this exe with --apply, elevated and without a UAC prompt

namespace startupTask
{
	[[ nodiscard ]] bool isEnabled ();
	[[ nodiscard ]] bool setEnabled ( bool enabled, std::wstring& error );

	// Points an existing entry at the running exe, in case it was moved
	[[ nodiscard ]] bool refresh ( std::wstring& error );
}
//-----------------------------------------------------------------------------
