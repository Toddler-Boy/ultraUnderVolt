#pragma once

#include <string>

//-----------------------------------------------------------------------------

// The "Quiet" handle position per desktop card, from community undervolt reports. The undervolt limits still apply, so a
// card whose own curve can't take it gets less

namespace presets
{
	struct Quiet
	{
		const wchar_t*	gpuName;	// as the driver reports it
		int				capUv;
		int				clockKhz;
	};

	// Exact name match, so laptop parts ("... Laptop GPU") get none
	[[ nodiscard ]] const Quiet* findQuiet ( const std::wstring& gpuName );
}
//-----------------------------------------------------------------------------
