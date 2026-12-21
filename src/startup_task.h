// "Apply at logon": a Task Scheduler entry that runs the exe elevated without a UAC prompt.
#pragma once

#include <string>

namespace startup
{

bool isRegistered();
bool registerTask (const std::wstring& exePath, const std::wstring& arguments, std::wstring& error);
bool unregisterTask (std::wstring& error);

} // namespace startup
