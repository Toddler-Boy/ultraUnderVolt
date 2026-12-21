#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winevt.h>

#include <cstdio>
#include <vector>

#include "crash_check.h"

namespace crashcheck
{

namespace
{

struct EventHandle
{
    EVT_HANDLE handle = nullptr;

    EventHandle() = default;
    explicit EventHandle (const EVT_HANDLE h) : handle (h) {}
    ~EventHandle() { if (handle != nullptr) EvtClose (handle); }

    EventHandle (const EventHandle&) = delete;
    EventHandle& operator= (const EventHandle&) = delete;
};

std::wstring isoUtc (const FILETIME& time)
{
    SYSTEMTIME s = {};
    FileTimeToSystemTime (&time, &s);

    wchar_t text[40] = {};
    std::swprintf (text, 40, L"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",
                   s.wYear, s.wMonth, s.wDay, s.wHour, s.wMinute, s.wSecond, s.wMilliseconds);
    return text;
}

std::wstring localTime (const ULONGLONG fileTime)
{
    FILETIME utc = {};
    utc.dwLowDateTime = static_cast<DWORD> (fileTime);
    utc.dwHighDateTime = static_cast<DWORD> (fileTime >> 32);

    SYSTEMTIME s = {}, local = {};
    FileTimeToSystemTime (&utc, &s);
    SystemTimeToTzSpecificLocalTime (nullptr, &s, &local);

    wchar_t text[32] = {};
    std::swprintf (text, 32, L"%04u-%02u-%02u %02u:%02u", local.wYear, local.wMonth, local.wDay, local.wHour, local.wMinute);
    return text;
}

const wchar_t* whatHappened (const std::wstring& provider)
{
    if (provider == L"Microsoft-Windows-WER-SystemErrorReporting")
        return L"a system crash (blue screen)";

    if (provider == L"Display" || provider == L"nvlddmkm")
        return L"a graphics driver crash";

    return L"an unexpected restart";
}

std::wstring errorText (const wchar_t* const what)
{
    const auto code = GetLastError();

    return std::wstring (L"Could not read the Windows event log to check for crashes (") + what
         + L" failed, error " + std::to_wstring (code) + L").";
}

} // namespace

bool findCrashSince (const FILETIME& since, std::wstring& found, std::wstring& error)
{
    found.clear();

    const std::wstring query =
        L"*[System[TimeCreated[@SystemTime>='" + isoUtc (since) + L"'] and ("
        L"(Provider[@Name='Microsoft-Windows-Kernel-Power'] and EventID=41)"
        L" or (Provider[@Name='EventLog'] and EventID=6008)"
        L" or (Provider[@Name='Microsoft-Windows-WER-SystemErrorReporting'] and EventID=1001)"
        L" or (Provider[@Name='Display'] and EventID=4101)"
        L" or (Provider[@Name='nvlddmkm'] and (Level=1 or Level=2))"
        L")]]";

    const EventHandle results (EvtQuery (nullptr, L"System", query.c_str(), EvtQueryChannelPath | EvtQueryForwardDirection));

    if (results.handle == nullptr)
    {
        error = errorText (L"EvtQuery");
        return false;
    }

    EVT_HANDLE raw = nullptr;
    DWORD returned = 0;

    if (! EvtNext (results.handle, 1, &raw, INFINITE, 0, &returned))
    {
        if (GetLastError() == ERROR_NO_MORE_ITEMS)
            return true;

        error = errorText (L"EvtNext");
        return false;
    }

    const EventHandle event (raw);
    const EventHandle context (EvtCreateRenderContext (0, nullptr, EvtRenderContextSystem));

    if (context.handle == nullptr)
    {
        error = errorText (L"EvtCreateRenderContext");
        return false;
    }

    DWORD used = 0, count = 0;
    EvtRender (context.handle, event.handle, EvtRenderEventValues, 0, nullptr, &used, &count);

    std::vector<BYTE> buffer (used);

    if (! EvtRender (context.handle, event.handle, EvtRenderEventValues, used, buffer.data(), &used, &count))
    {
        error = errorText (L"EvtRender");
        return false;
    }

    const auto* const values = reinterpret_cast<const EVT_VARIANT*> (buffer.data());
    const auto& provider = values[EvtSystemProviderName];
    const auto& created = values[EvtSystemTimeCreated];

    found = whatHappened (provider.Type == EvtVarTypeString ? provider.StringVal : L"");

    if (created.Type == EvtVarTypeFileTime)
        found += L" on " + localTime (created.FileTimeVal);

    return true;
}

} // namespace crashcheck
