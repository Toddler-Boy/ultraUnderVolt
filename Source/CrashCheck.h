#pragma once

#include <string>

//-----------------------------------------------------------------------------

// The Windows System log's crashes and unexpected restarts, so a curve that may have caused one is not applied again at
// logon

namespace crashCheck
{
	// found = what happened first after the last Apply, and when; empty when nothing did. false = the log could not be read
	[[ nodiscard ]] bool findSinceLastApply ( std::wstring& found, std::wstring& error );
}
//-----------------------------------------------------------------------------
