// ultraUnderVolt: a one-handle editor for the NVIDIA voltage/frequency curve.
//
//   ultraUnderVolt            editor
//   ultraUnderVolt --apply    write the last applied curve and exit (used by the logon task)
//   ultraUnderVolt --demo     editor on a synthetic curve, no driver access
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <dwmapi.h>
#include <d2d1.h>
#include <dwrite.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "com.h"
#include "crash_check.h"
#include "curve.h"
#include "driver.h"
#include "presets.h"
#include "profile.h"
#include "startup_task.h"

namespace
{

//==============================================================================
namespace colour
{
    constexpr uint32_t window   = 0x14161A;
    constexpr uint32_t plot     = 0x1B1E24;
    constexpr uint32_t grid     = 0x2A2E37;
    constexpr uint32_t outline  = 0x3A404B;
    constexpr uint32_t text     = 0xD5D9E0;
    constexpr uint32_t dim      = 0x808896;
    constexpr uint32_t stock    = 0x8D95A3;
    constexpr uint32_t accent   = 0x4CC2FF;
    constexpr uint32_t active   = 0xB79CFF;
    constexpr uint32_t good     = 0x5FD38D;
    constexpr uint32_t warn     = 0xF2B94B;
    constexpr uint32_t bad      = 0xFF6B6B;
    constexpr uint32_t control  = 0x242830;
    constexpr uint32_t black    = 0x000000;
}

constexpr float barHeight       = 64.0f;
constexpr float handleRadius    = 7.0f;
constexpr float handleGrab      = 16.0f;
constexpr int   dragStepKhz     = 5'000;
constexpr int   minTargetKhz    = 100'000;
constexpr int   maxUndervoltUv  = 100'000;
constexpr int   matchToleranceKhz = 16'000;

struct Rect
{
    float l = 0, t = 0, r = 0, b = 0;

    float w() const { return r - l; }
    float h() const { return b - t; }
    bool contains (const float x, const float y) const { return x >= l && x < r && y >= t && y < b; }
    D2D1_RECT_F d2d() const { return D2D1::RectF (l, t, r, b); }
};

enum class Focus { none, voltage, clock };
enum class Hot   { none, handle, voltage, clock, checkbox, quiet, reset, apply };

std::wstring mhz (const int khz) { return std::to_wstring ((khz + (khz >= 0 ? 500 : -500)) / 1000); }
std::wstring mv (const int uv)   { return std::to_wstring ((uv + 500) / 1000); }

std::wstring signedMhz (const int khz)
{
    return (khz >= 0 ? L"+" : L"") + mhz (khz) + L" MHz";
}

std::filesystem::path profilePath()
{
    PWSTR roaming = nullptr;
    std::filesystem::path path;

    if (SUCCEEDED (SHGetKnownFolderPath (FOLDERID_RoamingAppData, 0, nullptr, &roaming)))
        path = std::filesystem::path (roaming) / L"ultraUnderVolt" / L"profile.txt";

    CoTaskMemFree (roaming);
    return path;
}

// Present once the logon run has told the user about a skipped curve.
std::filesystem::path crashNoticePath()
{
    return profilePath().parent_path() / L"crash_notice.txt";
}

// Every Apply rewrites the profile, so its write time is when the curve was last applied.
bool findCrashSinceApply (std::wstring& found, std::wstring& error)
{
    WIN32_FILE_ATTRIBUTE_DATA data = {};

    if (! GetFileAttributesExW (profilePath().c_str(), GetFileExInfoStandard, &data))
    {
        const auto code = GetLastError();
        error = L"Could not read when the curve was last applied (error " + std::to_wstring (code) + L").";
        return false;
    }

    return crashcheck::findCrashSince (data.ftLastWriteTime, found, error);
}

std::wstring exePath()
{
    std::wstring path (32768, L'\0');
    path.resize (GetModuleFileNameW (nullptr, path.data(), static_cast<DWORD> (path.size())));
    return path;
}

bool isElevated()
{
    HANDLE token = nullptr;
    TOKEN_ELEVATION elevation = {};
    DWORD size = 0;

    if (! OpenProcessToken (GetCurrentProcess(), TOKEN_QUERY, &token))
        return false;

    const bool ok = GetTokenInformation (token, TokenElevation, &elevation, sizeof (elevation), &size) != 0;
    CloseHandle (token);

    return ok && elevation.TokenIsElevated != 0;
}

void relaunchElevated (const wchar_t* const arguments)
{
    const std::wstring exe = exePath();

    SHELLEXECUTEINFOW info = {};
    info.cbSize = sizeof (info);
    info.lpVerb = L"runas";
    info.lpFile = exe.c_str();
    info.lpParameters = arguments;
    info.nShow = SW_SHOWNORMAL;

    ShellExecuteExW (&info);
}

template <typename Points>
bool sameVoltages (const Points& points, const vf::Profile& profile)
{
    if (points.size() != profile.uv.size())
        return false;

    for (size_t i = 0; i < points.size(); ++i)
        if (points[i].uv != profile.uv[i])
            return false;

    return true;
}

bool sameReadings (const std::vector<vf::Reading>& a, const std::vector<vf::Reading>& b)
{
    if (a.size() != b.size())
        return false;

    for (size_t i = 0; i < a.size(); ++i)
        if (a[i].uv != b[i].uv || a[i].effectiveKhz != b[i].effectiveKhz || a[i].deltaKhz != b[i].deltaKhz)
            return false;

    return true;
}

// The clocks can trail a write by a moment: reads until two in a row agree.
bool readSettled (vf::Driver& driver, std::vector<vf::Reading>& readings, std::wstring& error)
{
    std::vector<vf::Reading> previous;

    for (int attempt = 0; attempt < 40; ++attempt)
    {
        if (! driver.read (readings, error))
            return false;

        if (sameReadings (readings, previous))
            return true;

        previous = readings;
        Sleep (50);
    }

    error = L"The curve kept changing after the offsets were set to zero, so the stock curve could not be read.";
    return false;
}

// Driver boundary, read side: the curve as absolute clocks. The driver holds some points at a floor
// clock whatever their offset, so stock is read with every offset at zero (the live offsets are put
// back afterwards), and the live clock is stock plus the live offset.
bool readCurve (vf::Driver& driver, std::vector<vf::Anchor>& anchors, std::wstring& error)
{
    std::vector<vf::Reading> live;

    if (! driver.read (live, error))
        return false;

    std::vector<int> liveDeltas;

    for (const auto& r : live)
        liveDeltas.push_back (r.deltaKhz);

    std::vector<vf::Reading> stock;
    const bool hasOffsets = std::ranges::any_of (liveDeltas, [] (const int d) { return d != 0; });

    if (! hasOffsets)
    {
        if (! readSettled (driver, stock, error))
            return false;
    }
    else
    {
        const bool measured = driver.write (std::vector<int> (live.size(), 0), error) && readSettled (driver, stock, error);
        std::wstring restoreError;

        if (! driver.write (liveDeltas, restoreError))
        {
            error = L"The card was set to stock to read its curve, and the previous offsets could not be put back.\n\n" + restoreError;
            return false;
        }

        if (! measured)
            return false;
    }

    if (stock.size() != live.size())
    {
        error = L"The curve changed while it was read. Open ultraUnderVolt again.";
        return false;
    }

    anchors.clear();

    for (size_t i = 0; i < live.size(); ++i)
        anchors.push_back ({ stock[i].uv, stock[i].effectiveKhz, stock[i].effectiveKhz + liveDeltas[i] });

    return true;
}

// Driver boundary, write side: absolute clocks in, offsets from stock to the driver.
bool writeCurve (vf::Driver& driver, const std::vector<vf::Anchor>& anchors, const std::vector<int>& clocksKhz,
                 std::wstring& error)
{
    std::vector<int> deltas;

    for (size_t i = 0; i < anchors.size(); ++i)
        deltas.push_back (clocksKhz[i] - anchors[i].stockKhz);

    return driver.write (deltas, error);
}

std::vector<int> stockClocks (const std::vector<vf::Anchor>& anchors)
{
    std::vector<int> clocks;

    for (const auto& a : anchors)
        clocks.push_back (a.stockKhz);

    return clocks;
}

//==============================================================================
class App
{
public:
    App (std::unique_ptr<vf::Driver> driverToUse, const bool isDemo)
        : driver (std::move (driverToUse)), demo (isDemo)
    {
    }

    bool load (std::wstring& error)
    {
        if (! readCurve (*driver, anchors, error))
            return false;

        updateRange();
        quietPreset = vf::findQuietPreset (driver->name());

        vf::Profile profile;
        const bool haveProfile = ! demo && vf::loadProfile (profilePath(), profile) && sameVoltages (anchors, profile);
        bool profileIsActive = haveProfile;

        for (size_t i = 0; profileIsActive && i < anchors.size(); ++i)
            profileIsActive = std::abs (anchors[i].liveKhz - profile.clockKhz[i]) <= matchToleranceKhz;

        if (haveProfile)
        {
            // Start from the last curve applied here, whether or not it is still in the driver.
            cap = clampCap (vf::nearestAnchor (anchors, profile.capUv));
            targetKhz = clampTarget (profile.targetKhz);
        }
        else
        {
            vf::inferPlateau (anchors, cap, targetKhz);
            cap = clampCap (cap);
            targetKhz = clampTarget (targetKhz);
        }

        if (profileIsActive)
        {
            // Our own curve is in the driver: show it as applied, exactly as it was written.
            for (size_t i = 0; i < anchors.size(); ++i)
                anchors[i].liveKhz = profile.clockKhz[i];

            planned = profile.clockKhz;
        }
        else
        {
            replan();
        }

        if (! demo)
        {
            logonTask = startup::isRegistered();

            // Keeps the task pointing at this exe if it was moved.
            if (logonTask)
            {
                std::wstring ignored;
                startup::registerTask (exePath(), L"--apply", ignored);
            }

            std::wstring crash, crashError;

            if (logonTask && haveProfile)
            {
                if (! findCrashSinceApply (crash, crashError))
                    setMessage (crashError);
                else if (! crash.empty())
                    setMessage (L"Skipped at logon: " + crash + L" followed this curve. Lower the clock, then Apply.");
            }
        }

        return true;
    }

    bool createWindow (const HINSTANCE instance, const int show)
    {
        if (FAILED (D2D1CreateFactory (D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof (ID2D1Factory), nullptr,
                                       reinterpret_cast<void**> (d2d.put())))
            || FAILED (DWriteCreateFactory (DWRITE_FACTORY_TYPE_SHARED, __uuidof (IDWriteFactory),
                                            reinterpret_cast<IUnknown**> (dwrite.put()))))
            return false;

        makeFormat (fontTitle, 16.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        makeFormat (fontBody, 13.0f, DWRITE_FONT_WEIGHT_NORMAL);
        makeFormat (fontSmall, 11.0f, DWRITE_FONT_WEIGHT_NORMAL);

        const float dashes[] = { 4.0f, 3.0f };
        d2d->CreateStrokeStyle (D2D1::StrokeStyleProperties (D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                                                             D2D1_LINE_JOIN_ROUND),
                                nullptr, 0, strokeRound.put());
        d2d->CreateStrokeStyle (D2D1::StrokeStyleProperties (D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT,
                                                             D2D1_LINE_JOIN_ROUND, 10.0f, D2D1_DASH_STYLE_CUSTOM),
                                dashes, 2, strokeDashed.put());

        WNDCLASSEXW wc = {};
        wc.cbSize = sizeof (wc);
        wc.lpfnWndProc = staticProc;
        wc.hInstance = instance;
        wc.hCursor = LoadCursorW (nullptr, IDC_ARROW);
        wc.hIcon = LoadIconW (nullptr, IDI_APPLICATION);
        wc.lpszClassName = L"ultraUnderVolt";
        RegisterClassExW (&wc);

        const UINT systemDpi = GetDpiForSystem();

        hwnd = CreateWindowExW (0, wc.lpszClassName, L"ultraUnderVolt", WS_OVERLAPPEDWINDOW,
                                CW_USEDEFAULT, CW_USEDEFAULT,
                                MulDiv (1060, systemDpi, 96), MulDiv (680, systemDpi, 96),
                                nullptr, nullptr, instance, this);
        if (hwnd == nullptr)
            return false;

        const BOOL dark = TRUE;
        DwmSetWindowAttribute (hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof (dark));

        ShowWindow (hwnd, show);
        return true;
    }

private:
    //==========================================================================
    // Model

    void updateRange()
    {
        int top = 0;

        for (const auto& a : anchors)
            top = std::max (top, a.stockKhz);

        maxKhz = ((top + top / 8) / 250'000 + 1) * 250'000;
    }

    void replan()
    {
        planned = vf::planPlateau (anchors, cap, targetKhz);
    }

    // Undervolt only, and a mild one: the plateau never runs faster than stock reaches at the cap
    // voltage plus maxUndervoltUv, and never so slow that the curve climbs again above the cap.
    vf::ClockRange allowedClocks (const size_t capIndex) const
    {
        const auto range = vf::plateauClockRange (anchors, capIndex, maxUndervoltUv);
        return { std::min (std::max (minTargetKhz, range.loKhz), range.hiKhz), range.hiKhz };
    }

    int clampTarget (const int khz) const
    {
        const auto range = allowedClocks (cap);
        return std::clamp (khz, range.loKhz, range.hiKhz);
    }

    // Below this cap no plateau clock keeps the curve flat above the cap.
    size_t clampCap (const size_t index) const
    {
        return std::clamp (index, vf::firstUsableCap (anchors, maxUndervoltUv), anchors.size() - 1);
    }

    void setHandle (const size_t newCap, const int newTargetKhz)
    {
        cap = clampCap (newCap);
        targetKhz = clampTarget (newTargetKhz);
        message.clear();
        replan();
        repaint();
    }

    bool isDirty() const
    {
        for (size_t i = 0; i < anchors.size(); ++i)
            if (planned[i] != anchors[i].liveKhz)
                return true;

        return false;
    }

    bool isOffStock() const
    {
        return std::ranges::any_of (anchors, [] (const vf::Anchor& a) { return a.liveKhz != a.stockKhz; });
    }

    void apply()
    {
        std::wstring error;

        if (! writeCurve (*driver, anchors, planned, error))
        {
            setMessage (error);
            return;
        }

        for (size_t i = 0; i < anchors.size(); ++i)
            anchors[i].liveKhz = planned[i];

        if (! demo)
        {
            vf::Profile profile;
            profile.capUv = anchors[cap].uv;
            profile.targetKhz = targetKhz;

            for (size_t i = 0; i < anchors.size(); ++i)
            {
                profile.uv.push_back (anchors[i].uv);
                profile.clockKhz.push_back (planned[i]);
            }

            if (! vf::saveProfile (profilePath(), profile))
            {
                setMessage (L"Applied, but the profile could not be saved; the logon run will not have it.");
                return;
            }

            std::error_code ec;
            std::filesystem::remove (crashNoticePath(), ec);
        }

        clearMessage();
    }

    void resetToStock()
    {
        std::wstring error;

        if (! writeCurve (*driver, anchors, stockClocks (anchors), error))
        {
            setMessage (error);
            return;
        }

        if (! demo)
        {
            std::error_code ec;
            std::filesystem::remove (profilePath(), ec);
            std::filesystem::remove (crashNoticePath(), ec);
        }

        std::vector<vf::Anchor> fresh;
        std::wstring readError;

        if (readCurve (*driver, fresh, readError) && fresh.size() == anchors.size())
        {
            anchors = std::move (fresh);
            updateRange();
        }

        for (auto& a : anchors)
            a.liveKhz = a.stockKhz;

        // The handle goes to the stock position, so the new curve is the stock curve.
        vf::inferPlateau (anchors, cap, targetKhz);
        cap = clampCap (cap);
        targetKhz = clampTarget (targetKhz);
        replan();

        if (readError.empty())
            clearMessage();
        else
            setMessage (readError);
    }

    void toggleLogonTask()
    {
        std::wstring error;
        const bool wanted = ! logonTask;

        if (! demo)
        {
            const bool ok = wanted ? startup::registerTask (exePath(), L"--apply", error)
                                   : startup::unregisterTask (error);
            if (! ok)
            {
                setMessage (error);
                return;
            }
        }

        logonTask = wanted;
        repaint();
    }

    void setMessage (const std::wstring& errorText)
    {
        message = errorText;
        repaint();
    }

    void clearMessage()
    {
        message.clear();
        repaint();
    }

    //==========================================================================
    // Numeric fields

    void beginEdit (const Focus field)
    {
        focus = field;
        editText = field == Focus::voltage ? mv (anchors[cap].uv) : mhz (targetKhz);
        editFresh = true;
        repaint();
    }

    void commitEdit (const bool keepFocus)
    {
        if (focus == Focus::none)
            return;

        if (! editText.empty() && ! editFresh)
        {
            const int value = std::stoi (editText);

            if (focus == Focus::voltage)
                setHandle (vf::nearestAnchor (anchors, value * 1000), targetKhz);
            else
                setHandle (cap, value * 1000);
        }

        if (keepFocus)
            beginEdit (focus);
        else
            focus = Focus::none;

        repaint();
    }

    void step (const int direction, const bool fine)
    {
        const bool voltage = focus == Focus::voltage;

        commitEdit (true);

        if (voltage)
        {
            if (direction > 0 || cap > 0)
                setHandle (direction > 0 ? cap + 1 : cap - 1, targetKhz);
        }
        else
        {
            setHandle (cap, targetKhz + direction * (fine ? 1'000 : dragStepKhz));
        }

        if (focus != Focus::none)
            beginEdit (focus);
    }

    //==========================================================================
    // Geometry

    // Clock runs across, voltage up: the plot reads as the voltage each clock needs.
    float xOf (const int khz) const
    {
        return plot.l + static_cast<float> (khz) / static_cast<float> (maxKhz) * plot.w();
    }

    float yOf (const int uv) const
    {
        const float span = static_cast<float> (anchors.back().uv - anchors.front().uv);
        return plot.b - static_cast<float> (uv - anchors.front().uv) / span * plot.h();
    }

    int khzAt (const float x) const
    {
        const float t = std::clamp ((x - plot.l) / plot.w(), 0.0f, 1.0f);
        return static_cast<int> (t * static_cast<float> (maxKhz));
    }

    int uvAt (const float y) const
    {
        const float t = std::clamp ((plot.b - y) / plot.h(), 0.0f, 1.0f);
        return anchors.front().uv + static_cast<int> (t * static_cast<float> (anchors.back().uv - anchors.front().uv));
    }

    float textWidth (IDWriteTextFormat* const format, const std::wstring& text) const
    {
        ComPtr<IDWriteTextLayout> textLayout;
        DWRITE_TEXT_METRICS metrics = {};

        if (SUCCEEDED (dwrite->CreateTextLayout (text.c_str(), static_cast<UINT32> (text.size()), format, 4096.0f, 64.0f, textLayout.put())))
            textLayout->GetMetrics (&metrics);

        return metrics.widthIncludingTrailingWhitespace;
    }

    void layout()
    {
        plot = { 72.0f, 104.0f, width - 28.0f, height - barHeight - 40.0f };

        const float cy = height - barHeight * 0.5f;
        const float top = cy - 16.0f, bottom = cy + 16.0f;
        const float fieldWidth = 76.0f;
        float x = 24.0f;

        const auto place = [&x, top, bottom] (Rect& r, const float w, const float gapAfter)
        {
            r = { x, top, x + w, bottom };
            x += w + gapAfter;
        };

        place (labelVoltage, textWidth (fontBody.get(), L"Voltage cap"), 10.0f);
        place (fieldVoltage, fieldWidth, 8.0f);
        place (unitVoltage, textWidth (fontBody.get(), L"mV"), 28.0f);
        place (labelClock, textWidth (fontBody.get(), L"Clock"), 10.0f);
        place (fieldClock, fieldWidth, 8.0f);
        place (unitClock, textWidth (fontBody.get(), L"MHz"), 32.0f);

        checkbox = { x, cy - 9.0f, x + 18.0f, cy + 9.0f };
        labelCheckbox = { x + 26.0f, top, x + 26.0f + textWidth (fontBody.get(), L"Apply at logon"), bottom };
        checkboxHit = { checkbox.l - 4.0f, top, labelCheckbox.r + 4.0f, bottom };

        buttonApply = { width - 24.0f - 104.0f, top, width - 24.0f, bottom };
        buttonReset = { buttonApply.l - 12.0f - 132.0f, top, buttonApply.l - 12.0f, bottom };
        buttonQuiet = quietPreset != nullptr ? Rect { buttonReset.l - 12.0f - 80.0f, top, buttonReset.l - 12.0f, bottom } : Rect {};
    }

    Hot hitTest (const float x, const float y) const
    {
        const float dx = x - xOf (targetKhz), dy = y - yOf (anchors[cap].uv);

        if (dx * dx + dy * dy <= handleGrab * handleGrab)  return Hot::handle;
        if (fieldVoltage.contains (x, y))                  return Hot::voltage;
        if (fieldClock.contains (x, y))                    return Hot::clock;
        if (checkboxHit.contains (x, y))                   return Hot::checkbox;
        if (buttonQuiet.contains (x, y))                   return Hot::quiet;
        if (buttonReset.contains (x, y))                   return Hot::reset;
        if (buttonApply.contains (x, y))                   return Hot::apply;

        return Hot::none;
    }

    //==========================================================================
    // Drawing

    void makeFormat (ComPtr<IDWriteTextFormat>& format, const float size, const DWRITE_FONT_WEIGHT weight)
    {
        dwrite->CreateTextFormat (L"Segoe UI", nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                  size, L"en-us", format.put());
        format->SetParagraphAlignment (DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        format->SetWordWrapping (DWRITE_WORD_WRAPPING_NO_WRAP);
    }

    ID2D1SolidColorBrush* fill (const uint32_t rgb, const float alpha = 1.0f)
    {
        brush->SetColor (D2D1::ColorF (rgb, alpha));
        return brush.get();
    }

    void text (const std::wstring& string, const Rect& area, IDWriteTextFormat* const format, const uint32_t rgb,
               const DWRITE_TEXT_ALIGNMENT alignment = DWRITE_TEXT_ALIGNMENT_LEADING)
    {
        format->SetTextAlignment (alignment);
        target->DrawText (string.c_str(), static_cast<UINT32> (string.size()), format, area.d2d(), fill (rgb),
                          D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }

    void polyline (const std::vector<D2D1_POINT_2F>& points, const uint32_t rgb, const float thickness,
                   ID2D1StrokeStyle* const style, const float alpha = 1.0f)
    {
        ComPtr<ID2D1PathGeometry> path;
        ComPtr<ID2D1GeometrySink> sink;

        if (points.size() < 2 || FAILED (d2d->CreatePathGeometry (path.put())) || FAILED (path->Open (sink.put())))
            return;

        sink->BeginFigure (points.front(), D2D1_FIGURE_BEGIN_HOLLOW);
        sink->AddLines (points.data() + 1, static_cast<UINT32> (points.size() - 1));
        sink->EndFigure (D2D1_FIGURE_END_OPEN);
        sink->Close();

        target->DrawGeometry (path.get(), fill (rgb, alpha), thickness, style);
    }

    // Where the handle can go: for every usable cap, the clocks between its lowest and highest
    // allowed plateau.
    void drawAllowedArea()
    {
        std::vector<D2D1_POINT_2F> outline;
        const size_t first = vf::firstUsableCap (anchors, maxUndervoltUv);

        for (size_t i = first; i < anchors.size(); ++i)
            outline.push_back (D2D1::Point2F (xOf (allowedClocks (i).hiKhz), yOf (anchors[i].uv)));

        for (size_t i = anchors.size(); i-- > first;)
            outline.push_back (D2D1::Point2F (xOf (allowedClocks (i).loKhz), yOf (anchors[i].uv)));

        ComPtr<ID2D1PathGeometry> path;
        ComPtr<ID2D1GeometrySink> sink;

        if (outline.size() < 3 || FAILED (d2d->CreatePathGeometry (path.put())) || FAILED (path->Open (sink.put())))
            return;

        sink->BeginFigure (outline.front(), D2D1_FIGURE_BEGIN_FILLED);
        sink->AddLines (outline.data() + 1, static_cast<UINT32> (outline.size() - 1));
        sink->EndFigure (D2D1_FIGURE_END_CLOSED);
        sink->Close();

        target->FillGeometry (path.get(), fill (colour::accent, 0.10f));
    }

    // The lowest voltage at which each clock is reached; flat runs, where more voltage brings no
    // more clock, are left out.
    template <typename ClockAt>
    std::vector<D2D1_POINT_2F> curvePoints (const ClockAt clockAt) const
    {
        std::vector<D2D1_POINT_2F> points;
        int top = -1;

        for (size_t i = 0; i < anchors.size(); ++i)
        {
            if (const int khz = clockAt (i); khz > top)
            {
                points.push_back (D2D1::Point2F (xOf (khz), yOf (anchors[i].uv)));
                top = khz;
            }
        }

        return points;
    }

    Rect pillArea (const std::wstring& string, const float cx, const float cy) const
    {
        const float w = textWidth (fontSmall.get(), string) + 14.0f;
        return { cx - w * 0.5f, cy - 10.0f, cx + w * 0.5f, cy + 10.0f };
    }

    void pill (const std::wstring& string, const Rect& r, const uint32_t rgb)
    {
        target->FillRoundedRectangle (D2D1::RoundedRect (r.d2d(), 10.0f, 10.0f), fill (rgb));
        text (string, r, fontSmall.get(), colour::window, DWRITE_TEXT_ALIGNMENT_CENTER);
    }

    void drawHeader()
    {
        const bool dirty = isDirty();
        const bool active = isOffStock();

        const wchar_t* const chipText = dirty ? L"Not applied" : active ? L"Active" : L"Stock";
        const uint32_t chipColour = dirty ? colour::warn : active ? colour::good : colour::dim;
        const float chipWidth = textWidth (fontBody.get(), chipText) + 34.0f;
        const Rect chip { width - 28.0f - chipWidth, 20.0f, width - 28.0f, 46.0f };

        target->DrawRoundedRectangle (D2D1::RoundedRect (chip.d2d(), 13.0f, 13.0f), fill (chipColour, 0.6f));
        target->FillEllipse (D2D1::Ellipse (D2D1::Point2F (chip.l + 14.0f, 33.0f), 4.0f, 4.0f), fill (chipColour));
        text (chipText, { chip.l + 24.0f, chip.t, chip.r, chip.b }, fontBody.get(), chipColour);

        text (driver->name(), { 28.0f, 18.0f, chip.l - 16.0f, 48.0f }, fontTitle.get(), colour::text);

        const Rect line { 28.0f, 50.0f, width - 28.0f, 74.0f };

        if (! message.empty())
        {
            text (message, line, fontBody.get(), colour::bad);
            return;
        }

        const int stockKhz = anchors[cap].stockKhz;
        std::wstring summary = mv (anchors[cap].uv) + L" mV cap at " + mhz (targetKhz) + L" MHz.  Stock at this voltage: "
                             + mhz (stockKhz) + L" MHz (" + signedMhz (targetKhz - stockKhz) + L").";

        if (const size_t same = vf::stockIndexFor (anchors, targetKhz); same < anchors.size() && same > cap)
            summary += L"  Stock needs " + mv (anchors[same].uv) + L" mV for this clock (-"
                     + mv (anchors[same].uv - anchors[cap].uv) + L" mV).";

        text (summary, line, fontBody.get(), colour::dim);
    }

    void drawPlot()
    {
        target->FillRoundedRectangle (D2D1::RoundedRect (plot.d2d(), 6.0f, 6.0f), fill (colour::plot));

        const float hx = xOf (targetKhz), hy = yOf (anchors[cap].uv);
        const bool dirty = isDirty();

        const std::wstring clockPill = mhz (targetKhz) + L" MHz", voltagePill = mv (anchors[cap].uv);
        const Rect clockPillArea = pillArea (clockPill, std::clamp (hx, plot.l + 40.0f, plot.r - 40.0f), plot.b + 16.0f);
        // Right-aligned so its text ends where the axis numbers end and covers the one at its height.
        Rect voltagePillArea = pillArea (voltagePill, 0.0f, std::clamp (hy, plot.t + 10.0f, plot.b - 10.0f));
        const float shift = plot.l - 3.0f - voltagePillArea.r;
        voltagePillArea.l += shift;
        voltagePillArea.r += shift;

        for (int khz = 500'000; khz < maxKhz; khz += 500'000)
        {
            const float x = std::floor (xOf (khz)) + 0.5f;

            target->DrawLine (D2D1::Point2F (x, plot.t), D2D1::Point2F (x, plot.b), fill (colour::grid));
            text (mhz (khz), { x - 30.0f, plot.b + 6.0f, x + 30.0f, plot.b + 26.0f }, fontSmall.get(), colour::dim, DWRITE_TEXT_ALIGNMENT_CENTER);
        }

        for (int uv = (anchors.front().uv / 50'000 + 1) * 50'000; uv < anchors.back().uv; uv += 50'000)
        {
            const float y = std::floor (yOf (uv)) + 0.5f;

            target->DrawLine (D2D1::Point2F (plot.l, y), D2D1::Point2F (plot.r, y), fill (colour::grid));
            text (mv (uv), { 0.0f, y - 10.0f, plot.l - 10.0f, y + 10.0f }, fontSmall.get(), colour::dim, DWRITE_TEXT_ALIGNMENT_TRAILING);
        }

        text (L"mV", { 0.0f, plot.t - 26.0f, plot.l - 10.0f, plot.t - 6.0f }, fontSmall.get(), colour::dim, DWRITE_TEXT_ALIGNMENT_TRAILING);
        text (L"MHz", { plot.r - 40.0f, plot.b + 6.0f, plot.r, plot.b + 26.0f }, fontSmall.get(), colour::dim, DWRITE_TEXT_ALIGNMENT_TRAILING);

        target->PushAxisAlignedClip (plot.d2d(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

        // Voltages the card will no longer use.
        if (hy > plot.t + 1.0f)
        {
            target->FillRectangle (D2D1::RectF (plot.l, plot.t, plot.r, hy), fill (colour::black, 0.30f));

            if (hy - plot.t > 40.0f)
                text (L"above the cap: not used", { plot.l + 12.0f, hy - 30.0f, plot.r - 12.0f, hy - 8.0f }, fontSmall.get(), colour::dim,
                      DWRITE_TEXT_ALIGNMENT_TRAILING);
        }

        drawAllowedArea();

        polyline (curvePoints ([this] (const size_t i) { return anchors[i].stockKhz; }), colour::stock, 1.5f, strokeRound.get());

        if (dirty && isOffStock())
            polyline (curvePoints ([this] (const size_t i) { return anchors[i].liveKhz; }),
                      colour::active, 1.5f, strokeDashed.get());

        polyline (curvePoints ([this] (const size_t i) { return planned[i]; }),
                  dirty ? colour::accent : colour::good, 2.5f, strokeRound.get());

        target->DrawLine (D2D1::Point2F (hx, hy), D2D1::Point2F (hx, plot.b), fill (colour::accent, 0.55f), 1.0f, strokeDashed.get());
        target->DrawLine (D2D1::Point2F (plot.l, hy), D2D1::Point2F (hx, hy), fill (colour::accent, 0.55f), 1.0f, strokeDashed.get());

        target->PopAxisAlignedClip();

        if (hot == Hot::handle || dragging)
            target->FillEllipse (D2D1::Ellipse (D2D1::Point2F (hx, hy), handleGrab, handleGrab), fill (colour::accent, 0.18f));

        target->FillEllipse (D2D1::Ellipse (D2D1::Point2F (hx, hy), handleRadius, handleRadius), fill (colour::window));
        target->DrawEllipse (D2D1::Ellipse (D2D1::Point2F (hx, hy), handleRadius, handleRadius), fill (colour::accent), 2.5f);

        pill (clockPill, clockPillArea, colour::accent);
        pill (voltagePill, voltagePillArea, colour::accent);

        drawLegend (dirty);
    }

    void drawLegend (const bool dirty)
    {
        float x = plot.l + 16.0f;
        const float y = plot.t + 20.0f;

        const auto entry = [this, &x, y] (const wchar_t* const label, const uint32_t rgb, ID2D1StrokeStyle* const style)
        {
            target->DrawLine (D2D1::Point2F (x, y), D2D1::Point2F (x + 20.0f, y), fill (rgb), 2.0f, style);

            const float w = textWidth (fontSmall.get(), label);
            text (label, { x + 26.0f, y - 10.0f, x + 26.0f + w, y + 10.0f }, fontSmall.get(), colour::dim);
            x += 26.0f + w + 18.0f;
        };

        entry (L"Stock", colour::stock, strokeRound.get());

        if (dirty && isOffStock())
            entry (L"In the driver now", colour::active, strokeDashed.get());

        entry (dirty ? L"New" : L"Applied", dirty ? colour::accent : colour::good, strokeRound.get());
    }

    void drawField (const Rect& area, const Focus field, const std::wstring& value)
    {
        const bool focused = focus == field;
        const bool hovered = hot == (field == Focus::voltage ? Hot::voltage : Hot::clock);
        const std::wstring& shown = focused ? editText : value;

        target->FillRoundedRectangle (D2D1::RoundedRect (area.d2d(), 5.0f, 5.0f), fill (colour::control));
        target->DrawRoundedRectangle (D2D1::RoundedRect (area.d2d(), 5.0f, 5.0f),
                                      fill (focused ? colour::accent : hovered ? colour::dim : colour::outline), focused ? 1.5f : 1.0f);

        const float w = textWidth (fontBody.get(), shown);
        const float cx = (area.l + area.r) * 0.5f;

        if (focused && editFresh)
            target->FillRectangle (D2D1::RectF (cx - w * 0.5f - 2.0f, area.t + 6.0f, cx + w * 0.5f + 2.0f, area.b - 6.0f), fill (colour::accent, 0.35f));

        text (shown, area, fontBody.get(), colour::text, DWRITE_TEXT_ALIGNMENT_CENTER);

        if (focused && ! editFresh)
            target->DrawLine (D2D1::Point2F (cx + w * 0.5f + 1.5f, area.t + 8.0f), D2D1::Point2F (cx + w * 0.5f + 1.5f, area.b - 8.0f), fill (colour::text));
    }

    void drawButton (const Rect& area, const wchar_t* const label, const Hot id, const bool enabled, const bool primary)
    {
        const bool hovered = enabled && hot == id;
        const bool down = hovered && pressed == id;
        const D2D1_ROUNDED_RECT shape = D2D1::RoundedRect (area.d2d(), 5.0f, 5.0f);

        if (primary && enabled)
        {
            target->FillRoundedRectangle (shape, fill (colour::accent, down ? 0.75f : hovered ? 1.0f : 0.9f));
            text (label, area, fontBody.get(), colour::window, DWRITE_TEXT_ALIGNMENT_CENTER);
            return;
        }

        target->FillRoundedRectangle (shape, fill (colour::control, down ? 0.6f : 1.0f));
        target->DrawRoundedRectangle (shape, fill (hovered ? colour::dim : colour::outline));
        text (label, area, fontBody.get(), enabled ? colour::text : colour::outline, DWRITE_TEXT_ALIGNMENT_CENTER);
    }

    void drawBar()
    {
        const float top = std::floor (height - barHeight) + 0.5f;
        target->DrawLine (D2D1::Point2F (0.0f, top), D2D1::Point2F (width, top), fill (colour::grid));

        text (L"Voltage cap", labelVoltage, fontBody.get(), colour::dim);
        drawField (fieldVoltage, Focus::voltage, mv (anchors[cap].uv));
        text (L"mV", unitVoltage, fontBody.get(), colour::dim);

        text (L"Clock", labelClock, fontBody.get(), colour::dim);
        drawField (fieldClock, Focus::clock, mhz (targetKhz));
        text (L"MHz", unitClock, fontBody.get(), colour::dim);

        const D2D1_ROUNDED_RECT box = D2D1::RoundedRect (checkbox.d2d(), 4.0f, 4.0f);

        if (logonTask)
        {
            target->FillRoundedRectangle (box, fill (colour::accent));
            target->DrawLine (D2D1::Point2F (checkbox.l + 4.5f, checkbox.t + 9.5f), D2D1::Point2F (checkbox.l + 7.5f, checkbox.t + 12.5f), fill (colour::window), 2.0f, strokeRound.get());
            target->DrawLine (D2D1::Point2F (checkbox.l + 7.5f, checkbox.t + 12.5f), D2D1::Point2F (checkbox.l + 13.5f, checkbox.t + 5.5f), fill (colour::window), 2.0f, strokeRound.get());
        }
        else
        {
            target->FillRoundedRectangle (box, fill (colour::control));
            target->DrawRoundedRectangle (box, fill (hot == Hot::checkbox ? colour::dim : colour::outline));
        }

        text (L"Apply at logon", labelCheckbox, fontBody.get(), colour::text);

        if (quietPreset != nullptr)
            drawButton (buttonQuiet, L"Quiet", Hot::quiet, true, false);

        drawButton (buttonReset, L"Reset to stock", Hot::reset, isOffStock(), false);
        drawButton (buttonApply, L"Apply", Hot::apply, isDirty(), true);
    }

    void paint()
    {
        if (! target)
        {
            RECT client;
            GetClientRect (hwnd, &client);

            if (FAILED (d2d->CreateHwndRenderTarget (D2D1::RenderTargetProperties(),
                                                     D2D1::HwndRenderTargetProperties (hwnd, D2D1::SizeU (static_cast<UINT32> (client.right), static_cast<UINT32> (client.bottom))),
                                                     target.put())))
                return;

            target->SetDpi (dpi, dpi);
            target->CreateSolidColorBrush (D2D1::ColorF (0), brush.put());
        }

        layout();

        target->BeginDraw();
        target->Clear (D2D1::ColorF (colour::window));

        drawHeader();
        drawPlot();
        drawBar();

        if (target->EndDraw() == static_cast<HRESULT> (D2DERR_RECREATE_TARGET))
        {
            brush.reset();
            target.reset();
            repaint();
        }
    }

    void repaint()
    {
        if (hwnd != nullptr)
            InvalidateRect (hwnd, nullptr, FALSE);
    }

    //==========================================================================
    // Input

    void mouseMove (const float x, const float y)
    {
        if (dragging)
        {
            const size_t newCap = vf::nearestAnchor (anchors, uvAt (y + dragOffsetY));
            const int khz = khzAt (x + dragOffsetX);

            setHandle (newCap, (khz + dragStepKhz / 2) / dragStepKhz * dragStepKhz);
            return;
        }

        if (const Hot now = hitTest (x, y); now != hot)
        {
            hot = now;
            repaint();
        }

        TRACKMOUSEEVENT track = {};
        track.cbSize = sizeof (track);
        track.dwFlags = TME_LEAVE;
        track.hwndTrack = hwnd;
        TrackMouseEvent (&track);
    }

    void mouseDown (const float x, const float y)
    {
        const Hot hit = hitTest (x, y);
        const Focus wanted = hit == Hot::voltage ? Focus::voltage : hit == Hot::clock ? Focus::clock : Focus::none;

        if (focus != wanted)
            commitEdit (false);

        pressed = hit;

        if (hit == Hot::handle)
        {
            dragging = true;
            dragOffsetX = xOf (targetKhz) - x;
            dragOffsetY = yOf (anchors[cap].uv) - y;
            SetCapture (hwnd);
        }
        else if (wanted != Focus::none && focus != wanted)
        {
            beginEdit (wanted);
        }

        repaint();
    }

    void mouseUp (const float x, const float y)
    {
        if (dragging)
        {
            dragging = false;
            ReleaseCapture();
        }
        else if (const Hot hit = hitTest (x, y); hit == pressed)
        {
            if (hit == Hot::checkbox)                       toggleLogonTask();
            else if (hit == Hot::quiet)                     setHandle (vf::nearestAnchor (anchors, quietPreset->capUv), quietPreset->clockKhz);
            else if (hit == Hot::apply && isDirty())        apply();
            else if (hit == Hot::reset && isOffStock()) resetToStock();
        }

        pressed = Hot::none;
        hot = hitTest (x, y);
        repaint();
    }

    void keyDown (const WPARAM key)
    {
        const bool shift = GetKeyState (VK_SHIFT) < 0;

        switch (key)
        {
            case VK_ESCAPE:  focus = Focus::none; repaint(); break;
            case VK_RETURN:  commitEdit (false); break;
            case VK_UP:
            case VK_DOWN:
            {
                const int direction = key == VK_UP ? 1 : -1;

                if (focus != Focus::none)
                    step (direction, shift);
                else if (direction > 0 || cap > 0)
                    setHandle (direction > 0 ? cap + 1 : cap - 1, targetKhz);
                break;
            }

            case VK_TAB:
            {
                const Focus next = focus == Focus::none ? Focus::voltage : focus == Focus::voltage ? Focus::clock : Focus::none;
                commitEdit (false);

                if (next != Focus::none)
                    beginEdit (next);
                break;
            }

            case VK_LEFT:
            case VK_RIGHT:
                if (focus == Focus::none)
                    setHandle (cap, targetKhz + (key == VK_RIGHT ? 1 : -1) * (shift ? 1'000 : dragStepKhz));
                break;

            case VK_BACK:
                if (focus != Focus::none)
                {
                    if (editFresh)
                        editText.clear();
                    else if (! editText.empty())
                        editText.pop_back();

                    editFresh = false;
                    repaint();
                }
                break;

            default: break;
        }
    }

    void character (const wchar_t c)
    {
        if (focus == Focus::none || c < L'0' || c > L'9')
            return;

        if (editFresh)
            editText.clear();

        editFresh = false;

        if (editText.size() < 4)
            editText += c;

        repaint();
    }

    LRESULT proc (const UINT msg, const WPARAM wp, const LPARAM lp)
    {
        const auto dipX = [this, lp] { return static_cast<float> (GET_X_LPARAM (lp)) * 96.0f / dpi; };
        const auto dipY = [this, lp] { return static_cast<float> (GET_Y_LPARAM (lp)) * 96.0f / dpi; };

        switch (msg)
        {
            case WM_CREATE:
                dpi = static_cast<float> (GetDpiForWindow (hwnd));
                return 0;

            case WM_SIZE:
                width = static_cast<float> (LOWORD (lp)) * 96.0f / dpi;
                height = static_cast<float> (HIWORD (lp)) * 96.0f / dpi;

                if (target)
                    target->Resize (D2D1::SizeU (LOWORD (lp), HIWORD (lp)));

                repaint();
                return 0;

            case WM_DPICHANGED:
            {
                dpi = static_cast<float> (HIWORD (wp));
                const RECT* const r = reinterpret_cast<const RECT*> (lp);
                SetWindowPos (hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);

                if (target)
                    target->SetDpi (dpi, dpi);
                return 0;
            }

            case WM_GETMINMAXINFO:
            {
                MINMAXINFO* const info = reinterpret_cast<MINMAXINFO*> (lp);
                info->ptMinTrackSize.x = MulDiv (980, static_cast<int> (dpi), 96);
                info->ptMinTrackSize.y = MulDiv (560, static_cast<int> (dpi), 96);
                return 0;
            }

            case WM_PAINT:
                paint();
                ValidateRect (hwnd, nullptr);
                return 0;

            case WM_ERASEBKGND:   return 1;
            case WM_MOUSEMOVE:    mouseMove (dipX(), dipY()); return 0;
            case WM_LBUTTONDOWN:  mouseDown (dipX(), dipY()); return 0;
            case WM_LBUTTONUP:    mouseUp (dipX(), dipY()); return 0;
            case WM_KEYDOWN:      keyDown (wp); return 0;
            case WM_CHAR:         character (static_cast<wchar_t> (wp)); return 0;

            case WM_MOUSELEAVE:
                hot = Hot::none;
                repaint();
                return 0;

            case WM_CAPTURECHANGED:
                dragging = false;
                return 0;

            case WM_SETCURSOR:
                if (LOWORD (lp) == HTCLIENT)
                {
                    const wchar_t* const cursor = (hot == Hot::handle || dragging) ? IDC_SIZEALL
                                                : (hot == Hot::voltage || hot == Hot::clock) ? IDC_IBEAM
                                                : hot != Hot::none ? IDC_HAND : IDC_ARROW;
                    SetCursor (LoadCursorW (nullptr, cursor));
                    return TRUE;
                }
                break;

            case WM_DESTROY:
                PostQuitMessage (0);
                return 0;

            default: break;
        }

        return DefWindowProcW (hwnd, msg, wp, lp);
    }

    static LRESULT CALLBACK staticProc (const HWND window, const UINT msg, const WPARAM wp, const LPARAM lp)
    {
        if (msg == WM_NCCREATE)
        {
            App* const app = static_cast<App*> (reinterpret_cast<const CREATESTRUCTW*> (lp)->lpCreateParams);
            app->hwnd = window;
            SetWindowLongPtrW (window, GWLP_USERDATA, reinterpret_cast<LONG_PTR> (app));
        }

        if (App* const app = reinterpret_cast<App*> (GetWindowLongPtrW (window, GWLP_USERDATA)))
            return app->proc (msg, wp, lp);

        return DefWindowProcW (window, msg, wp, lp);
    }

    //==========================================================================
    std::unique_ptr<vf::Driver> driver;
    const bool demo;

    std::vector<vf::Anchor> anchors;   // stock and live clock per voltage point
    std::vector<int> planned;          // clock per point the handle asks for
    size_t cap = 0;
    int targetKhz = 0;
    int maxKhz = 1;
    bool logonTask = false;

    std::wstring message;              // last error, shown in place of the summary line

    Focus focus = Focus::none;
    std::wstring editText;
    bool editFresh = false;

    Hot hot = Hot::none, pressed = Hot::none;
    bool dragging = false;
    float dragOffsetX = 0, dragOffsetY = 0;

    HWND hwnd = nullptr;
    float dpi = 96.0f, width = 0, height = 0;
    Rect plot, labelVoltage, fieldVoltage, unitVoltage, labelClock, fieldClock, unitClock;
    Rect checkbox, checkboxHit, labelCheckbox, buttonQuiet, buttonReset, buttonApply;
    const vf::QuietPreset* quietPreset = nullptr; // none for cards without one

    ComPtr<ID2D1Factory> d2d;
    ComPtr<IDWriteFactory> dwrite;
    ComPtr<ID2D1HwndRenderTarget> target;
    ComPtr<ID2D1SolidColorBrush> brush;
    ComPtr<ID2D1StrokeStyle> strokeRound, strokeDashed;
    ComPtr<IDWriteTextFormat> fontTitle, fontBody, fontSmall;
};

//==============================================================================
// Logon run: write the stored offsets and exit. Silent unless something is wrong.
int applyProfile()
{
    vf::Profile profile;

    if (! vf::loadProfile (profilePath(), profile))
        return 0; // nothing applied yet, or reset to stock

    std::wstring error, crash;

    // A curve that may have crashed the card stays off until it is applied again in the editor.
    if (! findCrashSinceApply (crash, error))
    {
        MessageBoxW (nullptr, error.c_str(), L"ultraUnderVolt: curve not applied", MB_ICONERROR | MB_OK);
        return 1;
    }

    if (! crash.empty())
    {
        // Said once per skipped curve; the marker goes with the next Apply or Reset to stock.
        std::error_code ec;

        if (const auto notice = crashNoticePath(); ! std::filesystem::exists (notice, ec))
        {
            std::ofstream (notice) << "shown\n";

            const std::wstring text = L"Your undervolt was not applied: Windows recorded " + crash
                                    + L" after it was applied.\n\nOpen ultraUnderVolt, lower the clock, then Apply to use it again.";
            MessageBoxW (nullptr, text.c_str(), L"ultraUnderVolt: curve not applied", MB_ICONWARNING | MB_OK);
        }

        return 0;
    }

    // The driver can still be coming up right after logon.
    for (int attempt = 0; attempt < 20; ++attempt)
    {
        std::vector<vf::Anchor> anchors;

        if (auto driver = vf::makeNvapiDriver (error); driver != nullptr && readCurve (*driver, anchors, error))
        {
            if (! sameVoltages (anchors, profile))
                error = L"The saved curve does not match this GPU's voltage points any more (new card or driver?). "
                        L"Open ultraUnderVolt and apply again.";
            else if (writeCurve (*driver, anchors, profile.clockKhz, error))
                return 0;

            break;
        }

        Sleep (500);
    }

    MessageBoxW (nullptr, error.c_str(), L"ultraUnderVolt: curve not applied", MB_ICONERROR | MB_OK);
    return 1;
}

} // namespace

int WINAPI wWinMain (const HINSTANCE instance, HINSTANCE, PWSTR, const int show)
{
    int argc = 0;
    wchar_t** const argv = CommandLineToArgvW (GetCommandLineW(), &argc);
    bool demo = false, applyOnly = false;

    for (int i = 1; i < argc; ++i)
    {
        demo = demo || std::wstring (argv[i]) == L"--demo";
        applyOnly = applyOnly || std::wstring (argv[i]) == L"--apply";
    }

    LocalFree (argv);

    // The driver refuses curve writes from an unelevated process.
    if (! demo && ! isElevated())
    {
        relaunchElevated (applyOnly ? L"--apply" : L"");
        return 0;
    }

    if (applyOnly)
        return applyProfile();

    SetProcessDpiAwarenessContext (DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    std::wstring error;
    auto driver = demo ? vf::makeDemoDriver() : vf::makeNvapiDriver (error);

    if (driver == nullptr)
    {
        MessageBoxW (nullptr, error.c_str(), L"ultraUnderVolt", MB_ICONERROR | MB_OK);
        return 1;
    }

    App app (std::move (driver), demo);

    if (! app.load (error))
    {
        MessageBoxW (nullptr, error.c_str(), L"ultraUnderVolt", MB_ICONERROR | MB_OK);
        return 1;
    }

    if (! app.createWindow (instance, show))
        return 1;

    MSG msg;

    while (GetMessageW (&msg, nullptr, 0, 0) > 0)
    {
        TranslateMessage (&msg);
        DispatchMessageW (&msg);
    }

    return 0;
}
