#pragma once

#include <string>
#include <vector>

#include <windows.h>

//-----------------------------------------------------------------------------

// The last applied curve in %APPDATA%\ultraUnderVolt: the handle, and per voltage point the absolute clock and the offset
// that went to the driver

namespace profile
{
	struct Data
	{
		int					capUv;
		int					targetKhz;
		std::vector<int>	uv;
		std::vector<int>	clockKhz;
		std::vector<int>	offsetKhz;	// empty from a file saved before 1.0.5
	};

	[[ nodiscard ]] std::wstring file ();

	// Creates the folder
	[[ nodiscard ]] bool save ( const std::wstring& path, const Data& data );
	[[ nodiscard ]] bool load ( const std::wstring& path, Data& data );

	// The profile and the crash notice mark
	void remove ();

	// Every Apply rewrites the profile, so its write time is when the curve was last applied
	[[ nodiscard ]] bool appliedAt ( FILETIME& time, std::wstring& error );

	// The logon run tells the user about a skipped curve once; Apply and Reset to stock clear the mark
	[[ nodiscard ]] bool isCrashNoticeShown ();
	void markCrashNoticeShown ();
	void clearCrashNotice ();
}
//-----------------------------------------------------------------------------
