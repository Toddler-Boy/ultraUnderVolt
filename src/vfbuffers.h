// Byte layout of the undocumented NVAPI V/F-point structures. Platform-independent, so the
// encode/decode can be unit-tested without a GPU.
//
// Layouts are the ones open-source tools have confirmed against Afterburner on RTX 50 cards
// (version 1 of each struct). NVIDIA can change them in any driver release; every read is
// sanity-checked and every write is read back.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace vf::layout
{

// nvapi_QueryInterface ids
inline constexpr uint32_t idInitialize       = 0x0150E828;
inline constexpr uint32_t idUnload           = 0xD22BDD7E;
inline constexpr uint32_t idGetErrorMessage  = 0x6C2D048C;
inline constexpr uint32_t idEnumPhysicalGpus = 0xE5AC921F;
inline constexpr uint32_t idGetFullName      = 0xCEEE8E9F;
inline constexpr uint32_t idVfPointsInfo     = 0x507B4B59; // which point slots the card has
inline constexpr uint32_t idVfPointsStatus   = 0x21537AD4; // effective curve (stock + offsets)
inline constexpr uint32_t idVfPointsGetCtrl  = 0x23F1B133; // per-point offsets
inline constexpr uint32_t idVfPointsSetCtrl  = 0x0733E009;

inline constexpr size_t infoSize    = 6188;
inline constexpr size_t statusSize  = 7208;
inline constexpr size_t controlSize = 9248;

// Every struct starts with a version word; the V/F-point structs follow it with a slot mask.
inline constexpr size_t maskOffset = 4;
inline constexpr size_t maskBytes  = 32;

// Status: one 28-byte record per point slot.
inline constexpr size_t statusBase   = 0x40;
inline constexpr size_t statusStride = 28;
inline constexpr size_t statusType   = 0x04; // 0 = core clock, 1 = memory clock
inline constexpr size_t statusFreq   = 0x08; // kHz
inline constexpr size_t statusVolt   = 0x0C; // microvolts

// Control: one 36-byte record per point slot, signed kHz offset inside it.
inline constexpr size_t controlDeltaBase = 0x58;
inline constexpr size_t controlStride    = 36;

inline constexpr size_t maxPoints = 255;

static_assert (statusBase + maxPoints * statusStride <= statusSize);
static_assert (controlDeltaBase + (maxPoints - 1) * controlStride + 4 <= controlSize);

inline constexpr int minCoreUv   = 300'000;
inline constexpr int maxCoreUv   = 1'300'000;
inline constexpr int minBoostKhz = 1'200'000;

constexpr uint32_t versionWord (const size_t size, const uint32_t version)
{
    return static_cast<uint32_t> (size) | (version << 16);
}

inline int32_t read32 (const uint8_t* const p)
{
    int32_t v;
    std::memcpy (&v, p, sizeof (v));
    return v;
}

inline void write32 (uint8_t* const p, const int32_t v)
{
    std::memcpy (p, &v, sizeof (v));
}

struct StatusPoint
{
    int uv = 0;
    int khz = 0;
};

// Core-clock points of a status buffer, lowest voltage first. The core points come first; the walk
// ends at the first memory-domain slot, implausible voltage, or break in the ascent.
inline std::vector<StatusPoint> decodeStatus (const std::vector<uint8_t>& status)
{
    std::vector<StatusPoint> points;

    for (size_t i = 0; i < maxPoints; ++i)
    {
        const size_t at = statusBase + i * statusStride;

        if (at + statusStride > status.size())
            break;

        const int type = read32 (status.data() + at + statusType);
        const int khz  = read32 (status.data() + at + statusFreq);
        const int uv   = read32 (status.data() + at + statusVolt);

        if (type != 0 || uv < minCoreUv || uv > maxCoreUv)
            break;

        if (! points.empty() && uv <= points.back().uv)
            break;

        points.push_back ({ uv, khz < 0 ? 0 : khz });
    }

    return points;
}

// A real curve has a usable number of points and climbs to a boost clock. The frequency column
// can read back collapsed for a moment around a power-state change.
inline bool isPlausible (const std::vector<StatusPoint>& points)
{
    if (points.size() < 16)
        return false;

    int top = 0;

    for (const auto& p : points)
        top = p.khz > top ? p.khz : top;

    return top >= minBoostKhz;
}

inline int readDelta (const std::vector<uint8_t>& control, const size_t point)
{
    return read32 (control.data() + controlDeltaBase + point * controlStride);
}

inline void writeDelta (std::vector<uint8_t>& control, const size_t point, const int khz)
{
    write32 (control.data() + controlDeltaBase + point * controlStride, khz);
}

} // namespace vf::layout
