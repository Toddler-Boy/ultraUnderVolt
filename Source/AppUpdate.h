#pragma once

#include "Updater.h"

//-----------------------------------------------------------------------------

namespace appUpdate
{
	[[ nodiscard ]] inline updater::Config config ( HWND window = nullptr, UINT message = 0 )
	{
		return { L"Toddler-Boy/ultraUnderVolt", L"ultraUnderVolt.exe", L"ultraUnderVolt", L"" APP_VERSION, window, message };
	}
}
//-----------------------------------------------------------------------------
