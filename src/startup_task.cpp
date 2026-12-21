#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define SECURITY_WIN32
#include <windows.h>
#include <security.h>
#include <taskschd.h>

#include "com.h"
#include "startup_task.h"

namespace startup
{

namespace
{

const wchar_t* const taskName = L"ultraUnderVolt apply at logon";

struct ComApartment
{
    ComApartment() : hr (CoInitializeEx (nullptr, COINIT_APARTMENTTHREADED)) {}
    ~ComApartment()
    {
        if (SUCCEEDED (hr))
            CoUninitialize();
    }

    HRESULT hr;
};

bool fail (std::wstring& error, const wchar_t* const what, const HRESULT hr)
{
    wchar_t code[16];
    wsprintfW (code, L"0x%08X", static_cast<unsigned> (hr));
    error = std::wstring (L"Task Scheduler: ") + what + L" failed (" + code + L").";
    return false;
}

bool openRootFolder (ComPtr<ITaskService>& service, ComPtr<ITaskFolder>& folder, std::wstring& error)
{
    HRESULT hr = CoCreateInstance (CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER,
                                   IID_ITaskService, reinterpret_cast<void**> (service.put()));
    if (FAILED (hr))
        return fail (error, L"creating the service", hr);

    VARIANT empty;
    VariantInit (&empty);

    hr = service->Connect (empty, empty, empty, empty);
    if (FAILED (hr))
        return fail (error, L"connecting", hr);

    hr = service->GetFolder (Bstr (L"\\"), folder.put());
    if (FAILED (hr))
        return fail (error, L"opening the root folder", hr);

    return true;
}

} // namespace

bool isRegistered()
{
    const ComApartment apartment;
    ComPtr<ITaskService> service;
    ComPtr<ITaskFolder> folder;
    std::wstring ignored;

    if (! openRootFolder (service, folder, ignored))
        return false;

    ComPtr<IRegisteredTask> task;
    return SUCCEEDED (folder->GetTask (Bstr (taskName), task.put()));
}

bool registerTask (const std::wstring& exePath, const std::wstring& arguments, std::wstring& error)
{
    const ComApartment apartment;
    ComPtr<ITaskService> service;
    ComPtr<ITaskFolder> folder;

    if (! openRootFolder (service, folder, error))
        return false;

    ComPtr<ITaskDefinition> definition;
    HRESULT hr = service->NewTask (0, definition.put());
    if (FAILED (hr))
        return fail (error, L"creating the task", hr);

    // Run with the user's full token, so the driver accepts the write.
    ComPtr<IPrincipal> principal;
    hr = definition->get_Principal (principal.put());
    if (SUCCEEDED (hr)) hr = principal->put_LogonType (TASK_LOGON_INTERACTIVE_TOKEN);
    if (SUCCEEDED (hr)) hr = principal->put_RunLevel (TASK_RUNLEVEL_HIGHEST);
    if (FAILED (hr))
        return fail (error, L"setting the run level", hr);

    ComPtr<ITaskSettings> settings;
    hr = definition->get_Settings (settings.put());
    if (SUCCEEDED (hr)) hr = settings->put_DisallowStartIfOnBatteries (VARIANT_FALSE);
    if (SUCCEEDED (hr)) hr = settings->put_StopIfGoingOnBatteries (VARIANT_FALSE);
    if (SUCCEEDED (hr)) hr = settings->put_StartWhenAvailable (VARIANT_TRUE);
    if (SUCCEEDED (hr)) hr = settings->put_ExecutionTimeLimit (Bstr (L"PT5M"));
    if (FAILED (hr))
        return fail (error, L"configuring the task", hr);

    wchar_t user[512] = {};
    ULONG userLength = 512;
    if (! GetUserNameExW (NameSamCompatible, user, &userLength))
        return fail (error, L"reading the user name", HRESULT_FROM_WIN32 (GetLastError()));

    // Fires at any logon; the task itself only runs in the session of the user registered below.
    ComPtr<ITriggerCollection> triggers;
    ComPtr<ITrigger> trigger;
    hr = definition->get_Triggers (triggers.put());
    if (SUCCEEDED (hr)) hr = triggers->Create (TASK_TRIGGER_LOGON, trigger.put());
    if (FAILED (hr))
        return fail (error, L"creating the logon trigger", hr);

    ComPtr<IActionCollection> actions;
    ComPtr<IAction> action;
    ComPtr<IExecAction> execAction;
    hr = definition->get_Actions (actions.put());
    if (SUCCEEDED (hr)) hr = actions->Create (TASK_ACTION_EXEC, action.put());
    if (SUCCEEDED (hr)) hr = action->QueryInterface (IID_IExecAction, reinterpret_cast<void**> (execAction.put()));
    if (SUCCEEDED (hr)) hr = execAction->put_Path (Bstr (exePath.c_str()));
    if (SUCCEEDED (hr)) hr = execAction->put_Arguments (Bstr (arguments.c_str()));
    if (FAILED (hr))
        return fail (error, L"creating the action", hr);

    VARIANT empty;
    VariantInit (&empty);

    VARIANT userId;
    VariantInit (&userId);
    const Bstr userBstr (user);
    userId.vt = VT_BSTR;
    userId.bstrVal = userBstr;

    ComPtr<IRegisteredTask> registered;
    hr = folder->RegisterTaskDefinition (Bstr (taskName), definition.get(), TASK_CREATE_OR_UPDATE,
                                         userId, empty, TASK_LOGON_INTERACTIVE_TOKEN, empty,
                                         registered.put());
    if (FAILED (hr))
        return fail (error, L"registering the task", hr);

    return true;
}

bool unregisterTask (std::wstring& error)
{
    const ComApartment apartment;
    ComPtr<ITaskService> service;
    ComPtr<ITaskFolder> folder;

    if (! openRootFolder (service, folder, error))
        return false;

    const HRESULT hr = folder->DeleteTask (Bstr (taskName), 0);

    if (FAILED (hr) && hr != HRESULT_FROM_WIN32 (ERROR_FILE_NOT_FOUND))
        return fail (error, L"removing the task", hr);

    return true;
}

} // namespace startup
