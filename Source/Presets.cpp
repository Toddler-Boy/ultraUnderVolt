#include <algorithm>
#include <array>

#include "Presets.h"

//-----------------------------------------------------------------------------

namespace
{
	constexpr auto	quietPresets = std::array {
		presets::Quiet { L"NVIDIA GeForce RTX 5090", 900'000, 2'700'000 },
		presets::Quiet { L"NVIDIA GeForce RTX 5080", 900'000, 2'800'000 },
		presets::Quiet { L"NVIDIA GeForce RTX 5070 Ti", 900'000, 2'800'000 },
		presets::Quiet { L"NVIDIA GeForce RTX 5070", 900'000, 2'700'000 },
		presets::Quiet { L"NVIDIA GeForce RTX 5060 Ti", 900'000, 2'650'000 },
		presets::Quiet { L"NVIDIA GeForce RTX 5060", 900'000, 2'650'000 },
		presets::Quiet { L"NVIDIA GeForce RTX 4090", 900'000, 2'550'000 } };
}
//-----------------------------------------------------------------------------

namespace presets
{
	const Quiet* findQuiet ( const std::wstring& gpuName )
	{
		const auto	it = std::ranges::find_if ( quietPresets, [ & ] ( const Quiet& preset ) { return gpuName == preset.gpuName; } );
		return it != quietPresets.end () ? &*it : nullptr;
	}
}
//-----------------------------------------------------------------------------
