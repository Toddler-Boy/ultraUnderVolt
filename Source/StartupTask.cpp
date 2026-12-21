#include <windows.h>
#define SECURITY_WIN32
#include <oleauto.h>
#include <security.h>
#include <taskschd.h>
#include <wrl/client.h>

#include "StartupTask.h"

//-----------------------------------------------------------------------------

namespace
{
	constexpr auto	taskName = L"ultraUnderVolt apply at logon";
	constexpr auto	taskArguments = L"--apply";

	// Set once the first launch has enabled the entry, so a user's "off" stays off
	constexpr auto	appKey = L"Software\\ultraUnderVolt";
	constexpr auto	initializedValue = L"StartupTaskInitialized";

	struct ComApartment
	{
		HRESULT	result = CoInitializeEx ( nullptr, COINIT_APARTMENTTHREADED );

		~ComApartment () { if ( SUCCEEDED ( result ) ) CoUninitialize (); }
	};

	struct Bstr
	{
		BSTR	value;

		explicit Bstr ( const wchar_t* text ) : value ( SysAllocString ( text ) ) {}
		~Bstr () { SysFreeString ( value ); }

		Bstr ( const Bstr& ) = delete;
		Bstr& operator= ( const Bstr& ) = delete;
	};

	std::wstring exePath ()
	{
		auto	path = std::wstring ( 32768, L'\0' );
		path.resize ( GetModuleFileNameW ( nullptr, path.data (), DWORD ( path.size () ) ) );
		return path;
	}

	bool fail ( std::wstring& error, const wchar_t* what, HRESULT result )
	{
		wchar_t	code[ 16 ] = {};
		wsprintfW ( code, L"0x%08X", unsigned ( result ) );
		error = std::wstring ( L"Task Scheduler failed " ) + what + L".\n\nError " + code;
		return false;
	}

	bool openRootFolder ( Microsoft::WRL::ComPtr<ITaskService>& service, Microsoft::WRL::ComPtr<ITaskFolder>& folder, std::wstring& error )
	{
		auto	result = CoCreateInstance ( CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS ( service.ReleaseAndGetAddressOf () ) );
		if ( FAILED ( result ) )
			return fail ( error, L"starting", result );

		auto	empty = VARIANT {};
		VariantInit ( &empty );

		result = service->Connect ( empty, empty, empty, empty );
		if ( FAILED ( result ) )
			return fail ( error, L"connecting", result );

		result = service->GetFolder ( Bstr ( L"\\" ).value, folder.ReleaseAndGetAddressOf () );
		if ( FAILED ( result ) )
			return fail ( error, L"opening its root folder", result );

		return true;
	}

	bool registerTask ( std::wstring& error )
	{
		const auto	apartment = ComApartment {};
		auto		service = Microsoft::WRL::ComPtr<ITaskService> {};
		auto		folder = Microsoft::WRL::ComPtr<ITaskFolder> {};

		if ( ! openRootFolder ( service, folder, error ) )
			return false;

		auto	definition = Microsoft::WRL::ComPtr<ITaskDefinition> {};
		auto	result = service->NewTask ( 0, definition.GetAddressOf () );
		if ( FAILED ( result ) )
			return fail ( error, L"creating the task", result );

		// The user's full token, so the driver accepts the write
		auto	principal = Microsoft::WRL::ComPtr<IPrincipal> {};
		result = definition->get_Principal ( principal.GetAddressOf () );
		if ( SUCCEEDED ( result ) )
			result = principal->put_LogonType ( TASK_LOGON_INTERACTIVE_TOKEN );
		if ( SUCCEEDED ( result ) )
			result = principal->put_RunLevel ( TASK_RUNLEVEL_HIGHEST );
		if ( FAILED ( result ) )
			return fail ( error, L"setting the run level", result );

		auto	settings = Microsoft::WRL::ComPtr<ITaskSettings> {};
		result = definition->get_Settings ( settings.GetAddressOf () );
		if ( SUCCEEDED ( result ) )
			result = settings->put_DisallowStartIfOnBatteries ( VARIANT_FALSE );
		if ( SUCCEEDED ( result ) )
			result = settings->put_StopIfGoingOnBatteries ( VARIANT_FALSE );
		if ( SUCCEEDED ( result ) )
			result = settings->put_StartWhenAvailable ( VARIANT_TRUE );
		if ( SUCCEEDED ( result ) )
			result = settings->put_ExecutionTimeLimit ( Bstr ( L"PT5M" ).value );
		if ( FAILED ( result ) )
			return fail ( error, L"configuring the task", result );

		wchar_t	user[ 512 ] = {};
		auto	userLength = ULONG ( 512 );
		if ( GetUserNameExW ( NameSamCompatible, user, &userLength ) == FALSE )
			return fail ( error, L"reading the user name", HRESULT_FROM_WIN32 ( GetLastError () ) );

		// Fires at any logon; the task only runs in the session of the user it is registered for
		auto	triggers = Microsoft::WRL::ComPtr<ITriggerCollection> {};
		auto	trigger = Microsoft::WRL::ComPtr<ITrigger> {};
		result = definition->get_Triggers ( triggers.GetAddressOf () );
		if ( SUCCEEDED ( result ) )
			result = triggers->Create ( TASK_TRIGGER_LOGON, trigger.GetAddressOf () );
		if ( FAILED ( result ) )
			return fail ( error, L"creating the logon trigger", result );

		auto	actions = Microsoft::WRL::ComPtr<IActionCollection> {};
		auto	action = Microsoft::WRL::ComPtr<IAction> {};
		auto	execAction = Microsoft::WRL::ComPtr<IExecAction> {};
		result = definition->get_Actions ( actions.GetAddressOf () );
		if ( SUCCEEDED ( result ) )
			result = actions->Create ( TASK_ACTION_EXEC, action.GetAddressOf () );
		if ( SUCCEEDED ( result ) )
			result = action.As ( &execAction );
		if ( SUCCEEDED ( result ) )
			result = execAction->put_Path ( Bstr ( exePath ().c_str () ).value );
		if ( SUCCEEDED ( result ) )
			result = execAction->put_Arguments ( Bstr ( taskArguments ).value );
		if ( FAILED ( result ) )
			return fail ( error, L"creating the action", result );

		auto	empty = VARIANT {};
		VariantInit ( &empty );

		const auto	userName = Bstr ( user );
		auto		userId = VARIANT {};
		VariantInit ( &userId );
		userId.vt = VT_BSTR;
		userId.bstrVal = userName.value;

		auto	registered = Microsoft::WRL::ComPtr<IRegisteredTask> {};
		result = folder->RegisterTaskDefinition ( Bstr ( taskName ).value, definition.Get (), TASK_CREATE_OR_UPDATE, userId, empty,
												  TASK_LOGON_INTERACTIVE_TOKEN, empty, registered.GetAddressOf () );
		if ( FAILED ( result ) )
			return fail ( error, L"registering the task", result );

		return true;
	}

	bool unregisterTask ( std::wstring& error )
	{
		const auto	apartment = ComApartment {};
		auto		service = Microsoft::WRL::ComPtr<ITaskService> {};
		auto		folder = Microsoft::WRL::ComPtr<ITaskFolder> {};

		if ( ! openRootFolder ( service, folder, error ) )
			return false;

		const auto	result = folder->DeleteTask ( Bstr ( taskName ).value, 0 );
		if ( FAILED ( result ) && result != HRESULT_FROM_WIN32 ( ERROR_FILE_NOT_FOUND ) )
			return fail ( error, L"removing the task", result );

		return true;
	}
}
//-----------------------------------------------------------------------------

namespace startupTask
{
	bool isEnabled ()
	{
		const auto	apartment = ComApartment {};
		auto		service = Microsoft::WRL::ComPtr<ITaskService> {};
		auto		folder = Microsoft::WRL::ComPtr<ITaskFolder> {};
		auto		ignored = std::wstring {};

		if ( ! openRootFolder ( service, folder, ignored ) )
			return false;

		auto	task = Microsoft::WRL::ComPtr<IRegisteredTask> {};
		return SUCCEEDED ( folder->GetTask ( Bstr ( taskName ).value, task.GetAddressOf () ) );
	}

	bool setEnabled ( bool enabled, std::wstring& error )
	{
		return enabled ? registerTask ( error ) : unregisterTask ( error );
	}

	bool initialize ( std::wstring& error )
	{
		auto	initialized = DWORD ( 0 );
		auto	size = DWORD ( sizeof ( initialized ) );
		const auto	isFirstLaunch = RegGetValueW ( HKEY_CURRENT_USER, appKey, initializedValue, RRF_RT_REG_DWORD, nullptr, &initialized, &size ) != ERROR_SUCCESS;

		if ( ! isFirstLaunch )
			return ! isEnabled () || registerTask ( error );

		if ( ! registerTask ( error ) )
			return false;

		initialized = 1;
		RegSetKeyValueW ( HKEY_CURRENT_USER, appKey, initializedValue, REG_DWORD, &initialized, sizeof ( initialized ) );
		return true;
	}
}
//-----------------------------------------------------------------------------
