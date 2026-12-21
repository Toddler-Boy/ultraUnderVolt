#include <cstdio>
#include <cstdlib>

#include "curve.h"
#include "profile.h"
#include "vfbuffers.h"

#define CHECK(x) do { if (! (x)) { std::printf ("FAIL %s:%d  %s\n", __FILE__, __LINE__, #x); failures++; } } while (false)

static int failures = 0;

using namespace vf;
using namespace vf::layout;

// The same offset position, as the two independent write-ups of the control table describe it.
static_assert (controlDeltaBase + 5 * controlStride == 0x64 + (5 - 1) * 36 + 0x18); // "entry i-1, delta at +0x18, base 0x64"
static_assert (controlDeltaBase + 5 * controlStride == 0x44 + 5 * 36 + 20);         // "entry i, delta at +20, base 0x44"
static_assert (versionWord (statusSize, 1) == 0x00011C28);
static_assert (versionWord (controlSize, 1) == 0x00012420);

static std::vector<Anchor> stockCurve()
{
    std::vector<Anchor> a;
    int uv = 700'000;

    for (int i = 0; i < 60; ++i)
    {
        const int khz = 1'500'000 + i * 20'000;
        a.push_back ({ uv, khz, khz });
        uv += (i % 4 == 3) ? 10'000 : 5'000;
    }

    return a;
}

static std::vector<int> stockOf (const std::vector<Anchor>& a)
{
    std::vector<int> clocks;

    for (const auto& p : a)
        clocks.push_back (p.stockKhz);

    return clocks;
}

static void testPlateauAboveStock()
{
    const auto a = stockCurve();
    const size_t cap = 30;
    const int target = a[cap + 9].stockKhz;
    const int cutUv = a[cap + 9].uv - a[cap].uv;
    const auto c = planPlateau (a, cap, target);

    CHECK (c.size() == a.size());

    for (size_t i = 0; i < a.size(); ++i)
    {
        CHECK (c[i] <= target);

        if (i >= cap)       CHECK (c[i] == target);
        else if (i == 0)    CHECK (c[i] == a[i].stockKhz); // lowest anchor is never written
        else
        {
            CHECK (c[i] == stockKhzAt (a, a[i].uv + cutUv));
            CHECK (stockUvFor (a, c[i]) - a[i].uv <= cutUv); // no deeper cut than at the cap
        }

        if (i > 0)          CHECK (c[i] >= c[i - 1]); // never descends
    }
}

static void testPlateauBelowStock()
{
    const auto a = stockCurve();
    const size_t cap = 30;
    const int target = a[cap].stockKhz - 200'000;
    const auto c = planPlateau (a, cap, target);

    for (size_t i = 0; i < a.size(); ++i)
        CHECK (c[i] == std::min (a[i].stockKhz, target)); // stock curve, clipped
}

static void testLimitAndBounds()
{
    auto a = stockCurve();
    a.back().stockKhz = 5'000'000;

    const auto c = planPlateau (a, 10, a[10].stockKhz, 1'000'000);
    CHECK (c.back() == 4'000'000); // no more than the driver's limit below stock

    CHECK (planPlateau (a, a.size(), 1'000'000) == stockOf (a));
    CHECK (planPlateau ({}, 0, 1'000'000).empty());
}

static void testInferRoundTrip()
{
    auto a = stockCurve();
    const size_t cap = 22;
    const int target = a[cap].stockKhz + 95'000;
    const auto c = planPlateau (a, cap, target);

    for (size_t i = 0; i < a.size(); ++i)
        a[i].liveKhz = c[i] + ((i % 2) ? 3'000 : -3'000); // driver rounding

    size_t gotCap = 0;
    int gotTarget = 0;
    inferPlateau (a, gotCap, gotTarget);

    CHECK (gotCap == cap);
    CHECK (std::abs (gotTarget - target) <= 3'000);

    for (auto& p : a)
        p.liveKhz = p.stockKhz;

    // At stock the handle plans exactly the stock curve.
    inferPlateau (a, gotCap, gotTarget);
    CHECK (gotCap == a.size() - 1);
    CHECK (gotTarget == a.back().stockKhz);
    CHECK (planPlateau (a, gotCap, gotTarget) == stockOf (a));
}

static void testHelpers()
{
    const auto a = stockCurve();

    CHECK (nearestAnchor (a, a[17].uv + 2'000) == 17);
    CHECK (nearestAnchor (a, 0) == 0);
    CHECK (nearestAnchor (a, 9'000'000) == a.size() - 1);
    CHECK (stockIndexFor (a, a[40].stockKhz) == 40);
    CHECK (stockIndexFor (a, 99'000'000) == a.size());

    CHECK (stockKhzAt (a, a[12].uv) == a[12].stockKhz);
    CHECK (stockKhzAt (a, (a[12].uv + a[13].uv) / 2) == (a[12].stockKhz + a[13].stockKhz) / 2);
    CHECK (stockKhzAt (a, 0) == a.front().stockKhz);
    CHECK (stockKhzAt (a, 9'000'000) == a.back().stockKhz);
    CHECK (stockUvFor (a, a[12].stockKhz) == a[12].uv);
    CHECK (stockUvFor (a, (a[12].stockKhz + a[13].stockKhz) / 2) == (a[12].uv + a[13].uv) / 2);

    const auto range = plateauClockRange (a, 20, 100'000);
    CHECK (range.hiKhz == stockKhzAt (a, a[20].uv + 100'000));
    CHECK (stockUvFor (a, range.hiKhz) - a[20].uv <= 100'000);
    CHECK (range.loKhz == a.back().stockKhz - defaultDeltaLimitKhz);
    CHECK (firstUsableCap (a, 100'000) == 0);
}

static void testPlateauStaysFlatAboveCap()
{
    auto a = stockCurve();
    a.back().stockKhz = 5'000'000; // a top anchor no plateau near the cap can be pulled down to

    const size_t first = firstUsableCap (a, 100'000);
    CHECK (first == a.size() - 1);
    CHECK (plateauClockRange (a, a.size() - 2, 100'000).isEmpty());

    const auto b = stockCurve();
    const size_t cap = 20;
    const auto range = plateauClockRange (b, cap, 100'000);
    const auto c = planPlateau (b, cap, range.loKhz);

    for (size_t i = cap; i < b.size(); ++i)
        CHECK (c[i] == range.loKhz); // every anchor from the cap up reaches the plateau
}

static void testBuffers()
{
    std::vector<uint8_t> status (statusSize, 0), control (controlSize, 0);
    const int core = 127;

    for (int i = 0; i < core + 5; ++i)
    {
        uint8_t* const e = status.data() + statusBase + static_cast<size_t> (i) * statusStride;

        write32 (e + statusType, i < core ? 0 : 1);          // memory-domain slots follow the core ones
        write32 (e + statusFreq, 225'000 + i * 22'000);
        write32 (e + statusVolt, 450'000 + i * 5'000);
    }

    const auto points = decodeStatus (status);

    CHECK (points.size() == static_cast<size_t> (core));
    CHECK (points.front().uv == 450'000 && points.front().khz == 225'000);
    CHECK (points.back().uv == 450'000 + (core - 1) * 5'000);
    CHECK (isPlausible (points));

    // LACT's reading of the same buffer: frequency at 0x48 + i*0x1C, voltage right after it.
    CHECK (read32 (status.data() + 0x48 + 3 * 0x1C) == points[3].khz);
    CHECK (read32 (status.data() + 0x48 + 3 * 0x1C + 4) == points[3].uv);

    auto collapsed = status;
    for (int i = 0; i < core; ++i)
        write32 (collapsed.data() + statusBase + static_cast<size_t> (i) * statusStride + statusFreq, 300'000);
    CHECK (! isPlausible (decodeStatus (collapsed)));
    CHECK (decodeStatus (std::vector<uint8_t> (statusSize, 0)).empty());

    writeDelta (control, 0, 111);
    writeDelta (control, 80, -250'000);
    writeDelta (control, maxPoints - 1, 7);

    CHECK (readDelta (control, 0) == 111 && read32 (control.data() + 0x58) == 111);
    CHECK (readDelta (control, 80) == -250'000);
    CHECK (readDelta (control, maxPoints - 1) == 7);
    CHECK (readDelta (control, 79) == 0 && readDelta (control, 81) == 0);
}

static void testProfile()
{
    const auto file = std::filesystem::temp_directory_path() / "ultraUnderVolt_test" / "profile.txt";
    Profile out;
    out.capUv = 900'000;
    out.targetKhz = 2'650'000;
    out.uv = { 895'000, 900'000, 905'000 };
    out.clockKhz = { 2'640'000, 2'650'000, 2'650'000 };

    CHECK (saveProfile (file, out));

    Profile in;
    CHECK (loadProfile (file, in));
    CHECK (in.capUv == out.capUv && in.targetKhz == out.targetKhz && in.uv == out.uv && in.clockKhz == out.clockKhz);
    CHECK (! loadProfile (file.parent_path() / "missing.txt", in));

    // A version 1 file holds offsets, not clocks: never read.
    {
        std::ofstream (file) << "ultraUnderVolt 1\n900000 2650000\n1\n900000 180000\n";
    }
    CHECK (! loadProfile (file, in));

    std::filesystem::remove_all (file.parent_path());
}

int main()
{
    testPlateauAboveStock();
    testPlateauBelowStock();
    testLimitAndBounds();
    testInferRoundTrip();
    testHelpers();
    testPlateauStaysFlatAboveCap();
    testBuffers();
    testProfile();

    std::printf (failures == 0 ? "all tests passed\n" : "%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
