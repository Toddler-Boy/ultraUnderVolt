// Driver access: the real card through nvapi64.dll, and a synthetic one for UI work.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cmath>
#include <cstdlib>

#include "driver.h"
#include "vfbuffers.h"

namespace vf
{

namespace
{

using namespace layout;

using QueryFn  = void* (__cdecl*) (uint32_t);
using InitFn   = int (__cdecl*) ();
using EnumFn   = int (__cdecl*) (void**, uint32_t*);
using NameFn   = int (__cdecl*) (void*, char*);
using ErrorFn  = int (__cdecl*) (int, char*);
using StructFn = int (__cdecl*) (void*, void*);

constexpr int verifyToleranceKhz = 16'000; // the driver may round an offset by a clock bin

std::wstring widen (const char* const text)
{
    std::wstring out;

    for (const char* c = text; *c != 0; ++c)
        out += static_cast<wchar_t> (static_cast<unsigned char> (*c));

    return out;
}

class NvapiDriver final : public Driver
{
public:
    ~NvapiDriver() override
    {
        if (unload != nullptr)
            unload();

        if (dll != nullptr)
            FreeLibrary (dll);
    }

    bool open (std::wstring& error)
    {
        dll = LoadLibraryExW (L"nvapi64.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);

        if (dll == nullptr)
        {
            error = L"nvapi64.dll not found. Is an NVIDIA driver installed?";
            return false;
        }

        const auto query = reinterpret_cast<QueryFn> (reinterpret_cast<void*> (GetProcAddress (dll, "nvapi_QueryInterface")));

        if (query == nullptr)
        {
            error = L"nvapi64.dll has no nvapi_QueryInterface export.";
            return false;
        }

        const auto init     = reinterpret_cast<InitFn> (query (idInitialize));
        const auto enumGpus = reinterpret_cast<EnumFn> (query (idEnumPhysicalGpus));
        const auto fullName = reinterpret_cast<NameFn> (query (idGetFullName));

        errorMessage = reinterpret_cast<ErrorFn> (query (idGetErrorMessage));
        getInfo      = reinterpret_cast<StructFn> (query (idVfPointsInfo));
        getStatus    = reinterpret_cast<StructFn> (query (idVfPointsStatus));
        getControl   = reinterpret_cast<StructFn> (query (idVfPointsGetCtrl));
        setControl   = reinterpret_cast<StructFn> (query (idVfPointsSetCtrl));

        if (init == nullptr || enumGpus == nullptr || getInfo == nullptr || getStatus == nullptr
            || getControl == nullptr || setControl == nullptr)
        {
            error = L"This driver does not expose the V/F curve interface.";
            return false;
        }

        if (const int status = init(); status != 0)
        {
            error = L"NvAPI_Initialize failed: " + describe (status);
            return false;
        }

        unload = reinterpret_cast<InitFn> (query (idUnload));

        void* handles[64] = {};
        uint32_t count = 0;

        if (const int status = enumGpus (handles, &count); status != 0 || count == 0)
        {
            error = L"No NVIDIA GPU found: " + describe (status);
            return false;
        }

        gpu = handles[0];

        char text[64] = {};

        if (fullName != nullptr && fullName (gpu, text) == 0)
            gpuName = widen (text);

        return true;
    }

    std::wstring name() const override { return gpuName; }

    bool read (std::vector<Reading>& points, std::wstring& error) override
    {
        std::vector<uint8_t> mask, status, control;

        if (! readMask (mask, error)
            || ! get (getStatus, statusSize, mask, status, L"reading the V/F curve", error)
            || ! get (getControl, controlSize, mask, control, L"reading the curve offsets", error))
            return false;

        const auto decoded = decodeStatus (status);

        if (! isPlausible (decoded))
        {
            error = L"The V/F curve read back empty or collapsed. The struct layout may not match this driver.";
            return false;
        }

        points.clear();

        for (size_t i = 0; i < decoded.size(); ++i)
            points.push_back ({ decoded[i].uv, decoded[i].khz, readDelta (control, i) });

        return true;
    }

    bool write (const std::vector<int>& deltasKhz, std::wstring& error) override
    {
        std::vector<uint8_t> mask, status, control;

        if (! readMask (mask, error)
            || ! get (getStatus, statusSize, mask, status, L"reading the V/F curve", error)
            || ! get (getControl, controlSize, mask, control, L"reading the curve offsets", error))
            return false;

        // Only the core-clock points are ours to touch; the table also holds the memory clock.
        if (decodeStatus (status).size() != deltasKhz.size())
        {
            error = L"The curve changed since it was read. Nothing was written.";
            return false;
        }

        const std::vector<uint8_t> previous = control;

        for (size_t i = 0; i < deltasKhz.size(); ++i)
            writeDelta (control, i, deltasKhz[i]);

        if (! set (control, mask, error))
            return false;

        std::vector<uint8_t> check;

        if (! get (getControl, controlSize, mask, check, L"verifying the write", error))
            return false;

        for (size_t i = 0; i < deltasKhz.size(); ++i)
        {
            if (std::abs (readDelta (check, i) - deltasKhz[i]) > verifyToleranceKhz)
            {
                std::vector<uint8_t> restore = previous;
                std::wstring ignored;
                set (restore, mask, ignored);

                error = L"The driver did not keep the new offsets (point " + std::to_wstring (i)
                      + L": wrote " + std::to_wstring (deltasKhz[i] / 1000)
                      + L" MHz, read " + std::to_wstring (readDelta (check, i) / 1000)
                      + L" MHz). The previous curve was restored.";
                return false;
            }
        }

        return true;
    }

private:
    std::wstring describe (const int status) const
    {
        char text[64] = {};

        if (errorMessage != nullptr && errorMessage (status, text) == 0)
            return widen (text) + L" (" + std::to_wstring (status) + L")";

        return L"NVAPI status " + std::to_wstring (status);
    }

    bool readMask (std::vector<uint8_t>& mask, std::wstring& error)
    {
        std::vector<uint8_t> info;

        if (! get (getInfo, infoSize, {}, info, L"reading the point mask", error))
            return false;

        mask.assign (info.begin() + maskOffset, info.begin() + maskOffset + maskBytes);
        return true;
    }

    // The request mask names the point slots to fill; the driver fails the whole call when it
    // names a slot the card does not have, so it always comes from the card (readMask).
    bool get (const StructFn fn, const size_t size, const std::vector<uint8_t>& mask,
              std::vector<uint8_t>& out, const wchar_t* const what, std::wstring& error)
    {
        out.assign (size, 0);
        write32 (out.data(), static_cast<int32_t> (versionWord (size, 1)));

        if (! mask.empty())
            std::memcpy (out.data() + maskOffset, mask.data(), maskBytes);

        if (const int status = fn (gpu, out.data()); status != 0)
        {
            error = std::wstring (L"Failed ") + what + L": " + describe (status);
            return false;
        }

        return true;
    }

    bool set (std::vector<uint8_t>& control, const std::vector<uint8_t>& mask, std::wstring& error)
    {
        write32 (control.data(), static_cast<int32_t> (versionWord (controlSize, 1)));
        std::memcpy (control.data() + maskOffset, mask.data(), maskBytes);

        if (const int status = setControl (gpu, control.data()); status != 0)
        {
            error = L"Failed writing the curve offsets: " + describe (status);
            return false;
        }

        return true;
    }

    HMODULE dll = nullptr;
    void* gpu = nullptr;
    std::wstring gpuName = L"NVIDIA GPU";

    InitFn unload = nullptr;
    ErrorFn errorMessage = nullptr;
    StructFn getInfo = nullptr, getStatus = nullptr, getControl = nullptr, setControl = nullptr;
};

class DemoDriver final : public Driver
{
public:
    DemoDriver()
    {
        // Shaped like a 50-series table: 5-5-5-10 mV steps, clock flattening toward the top.
        int uv = 450'000;

        for (int i = 0; uv <= 1'075'000; ++i)
        {
            const double t = (uv - 450'000) / 625'000.0;
            const int khz = static_cast<int> (225'000.0 + 2'900'000.0 * std::pow (t, 0.62));

            points.push_back ({ uv, khz - khz % 7'500, 0 });
            uv += (i % 4 == 3) ? 10'000 : 5'000;
        }
    }

    std::wstring name() const override { return L"Demo GPU (no hardware access)"; }

    bool read (std::vector<Reading>& out, std::wstring&) override
    {
        out = points;
        return true;
    }

    bool write (const std::vector<int>& deltasKhz, std::wstring& error) override
    {
        if (deltasKhz.size() != points.size())
        {
            error = L"The curve changed since it was read. Nothing was written.";
            return false;
        }

        for (size_t i = 0; i < points.size(); ++i)
        {
            points[i].effectiveKhz += deltasKhz[i] - points[i].deltaKhz;
            points[i].deltaKhz = deltasKhz[i];
        }

        return true;
    }

private:
    std::vector<Reading> points;
};

} // namespace

std::unique_ptr<Driver> makeNvapiDriver (std::wstring& error)
{
    auto driver = std::make_unique<NvapiDriver>();

    if (! driver->open (error))
        return nullptr;

    return driver;
}

std::unique_ptr<Driver> makeDemoDriver()
{
    return std::make_unique<DemoDriver>();
}

} // namespace vf
