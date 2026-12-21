// Looks in the Windows System log for crashes and unexpected restarts, so a curve that may have
// caused one is not applied again at logon.
#pragma once

#include <string>

struct _FILETIME;

namespace crashcheck
{

// Sets found to a description of the first crash or unexpected restart logged at or after since
// (UTC), or clears it when there was none. Returns false when the log could not be read.
[[nodiscard]] bool findCrashSince (const _FILETIME& since, std::wstring& found, std::wstring& error);

} // namespace crashcheck
