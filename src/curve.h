// Plateau planning for a GPU voltage/frequency curve. Platform-independent. Every clock here is
// absolute; offsets exist only where the driver is read and written.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <vector>

namespace vf
{

struct Anchor
{
    int uv = 0;        // anchor voltage in microvolts (fixed by the driver)
    int stockKhz = 0;  // stock clock at this voltage
    int liveKhz = 0;   // clock the driver holds for this voltage now
};

// Per-point offset range the driver accepts on current cards (+-1000 MHz).
inline constexpr int defaultDeltaLimitKhz = 1'000'000;

// The lowest anchor is left at stock. The open-source tool this table layout was verified with
// never writes that entry, so nothing here depends on the driver accepting it.
inline constexpr size_t firstEditableAnchor = 1;

// Stock clock at any voltage, read off the stock curve between anchors; flat beyond both ends.
inline int stockKhzAt (const std::vector<Anchor>& anchors, const int uv)
{
    if (uv <= anchors.front().uv)
        return anchors.front().stockKhz;

    for (size_t i = 1; i < anchors.size(); ++i)
    {
        const auto& lo = anchors[i - 1];
        const auto& hi = anchors[i];

        if (uv <= hi.uv)
            return hi.uv == lo.uv ? hi.stockKhz
                                  : lo.stockKhz + static_cast<int> (static_cast<long long> (hi.stockKhz - lo.stockKhz)
                                                                    * (uv - lo.uv) / (hi.uv - lo.uv));
    }

    return anchors.back().stockKhz;
}

// Lowest voltage at which the stock curve reaches khz, between anchors; the top anchor's voltage
// when stock never gets there.
inline int stockUvFor (const std::vector<Anchor>& anchors, const int khz)
{
    if (anchors.front().stockKhz >= khz)
        return anchors.front().uv;

    for (size_t i = 1; i < anchors.size(); ++i)
    {
        const auto& lo = anchors[i - 1];
        const auto& hi = anchors[i];

        if (hi.stockKhz >= khz)
            return lo.uv + static_cast<int> (static_cast<long long> (hi.uv - lo.uv) * (khz - lo.stockKhz)
                                             / (hi.stockKhz - lo.stockKhz));
    }

    return anchors.back().uv;
}

// The clock per anchor for a plateau: the anchor at capIndex and everything above it run at
// targetKhz. Below the cap every anchor runs the stock clock of the voltage that is as much
// higher as the cap anchor needs for targetKhz, so no anchor is cut deeper than the cap anchor.
// Each clock stays within limitKhz of stock, the most the driver can move a point.
inline std::vector<int> planPlateau (const std::vector<Anchor>& anchors,
                                     const size_t capIndex,
                                     const int targetKhz,
                                     const int limitKhz = defaultDeltaLimitKhz)
{
    std::vector<int> clocks;

    for (const auto& a : anchors)
        clocks.push_back (a.stockKhz);

    if (capIndex >= anchors.size())
        return clocks;

    const int cutUv = std::max (0, stockUvFor (anchors, targetKhz) - anchors[capIndex].uv);

    for (size_t i = firstEditableAnchor; i < anchors.size(); ++i)
    {
        const int stock = anchors[i].stockKhz;
        const int wanted = i < capIndex ? std::min (stockKhzAt (anchors, anchors[i].uv + cutUv), targetKhz)
                                        : targetKhz;

        clocks[i] = std::clamp (wanted, stock - limitKhz, stock + limitKhz);
    }

    return clocks;
}

// Recovers the plateau handle from the live curve (set by this tool or another one). A live curve
// at stock gives the top anchor at its stock clock, which plans exactly the stock curve.
inline void inferPlateau (const std::vector<Anchor>& anchors,
                          size_t& capIndex,
                          int& targetKhz,
                          const int toleranceKhz = 8'000)
{
    capIndex = 0;
    targetKhz = 0;

    if (anchors.empty())
        return;

    capIndex = anchors.size() - 1;

    const bool isStock = std::ranges::all_of (anchors, [] (const Anchor& a) { return a.liveKhz == a.stockKhz; });

    if (isStock)
    {
        targetKhz = anchors[capIndex].stockKhz;
        return;
    }

    targetKhz = anchors[capIndex].liveKhz;

    while (capIndex > 0 && std::abs (anchors[capIndex - 1].liveKhz - targetKhz) <= toleranceKhz)
        --capIndex;
}

// Lowest stock anchor that reaches khz, or anchors.size() when stock never gets there.
inline size_t stockIndexFor (const std::vector<Anchor>& anchors, const int khz)
{
    for (size_t i = 0; i < anchors.size(); ++i)
        if (anchors[i].stockKhz >= khz)
            return i;

    return anchors.size();
}

struct ClockRange
{
    int loKhz = 0;
    int hiKhz = 0;

    [[nodiscard]] bool isEmpty() const { return loKhz > hiKhz; }
};

// Plateau clocks possible at capIndex. Low end: every anchor from the cap up must reach the
// plateau within limitKhz of its stock clock, or the curve climbs again above the cap. High end:
// at most maxCutUv below what stock needs for the clock.
inline ClockRange plateauClockRange (const std::vector<Anchor>& anchors, const size_t capIndex, const int maxCutUv,
                                     const int limitKhz = defaultDeltaLimitKhz)
{
    int topKhz = 0;

    for (size_t i = capIndex; i < anchors.size(); ++i)
        topKhz = std::max (topKhz, anchors[i].stockKhz);

    return { topKhz - limitKhz,
             std::min (stockKhzAt (anchors, anchors[capIndex].uv + maxCutUv), anchors[capIndex].stockKhz + limitKhz) };
}

// Lowest cap anchor with any possible plateau clock.
inline size_t firstUsableCap (const std::vector<Anchor>& anchors, const int maxCutUv, const int limitKhz = defaultDeltaLimitKhz)
{
    for (size_t i = 0; i < anchors.size(); ++i)
        if (! plateauClockRange (anchors, i, maxCutUv, limitKhz).isEmpty())
            return i;

    return anchors.size() - 1;
}

inline size_t nearestAnchor (const std::vector<Anchor>& anchors, const int uv)
{
    size_t best = 0;

    for (size_t i = 1; i < anchors.size(); ++i)
        if (std::abs (anchors[i].uv - uv) < std::abs (anchors[best].uv - uv))
            best = i;

    return best;
}

} // namespace vf
