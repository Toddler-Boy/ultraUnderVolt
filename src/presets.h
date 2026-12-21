// The "Quiet" handle position per desktop card, from community undervolt reports. The editor's
// undervolt limit still applies, so a card whose own curve can't take a preset gets less.
#pragma once

#include <array>
#include <string>

namespace vf
{

struct QuietPreset
{
    const wchar_t* gpuName; // as the driver reports it
    int capUv;
    int clockKhz;
};

inline constexpr std::array quietPresets
{
    QuietPreset { L"NVIDIA GeForce RTX 5090",    900'000, 2'700'000 },
    QuietPreset { L"NVIDIA GeForce RTX 5080",    900'000, 2'800'000 },
    QuietPreset { L"NVIDIA GeForce RTX 5070 Ti", 900'000, 2'800'000 },
    QuietPreset { L"NVIDIA GeForce RTX 5070",    900'000, 2'700'000 },
    QuietPreset { L"NVIDIA GeForce RTX 5060 Ti", 900'000, 2'650'000 },
    QuietPreset { L"NVIDIA GeForce RTX 5060",    900'000, 2'650'000 },
    QuietPreset { L"NVIDIA GeForce RTX 4090",    900'000, 2'550'000 },
};

// Exact name match, so laptop parts ("... Laptop GPU") get no preset.
inline const QuietPreset* findQuietPreset (const std::wstring& gpuName)
{
    for (const auto& p : quietPresets)
        if (gpuName == p.gpuName)
            return &p;

    return nullptr;
}

} // namespace vf
