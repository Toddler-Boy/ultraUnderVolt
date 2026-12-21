# ultraUnderVolt

One-handle editor for the NVIDIA GPU voltage/frequency curve. Drag the handle (or type the two
numbers): the handle's voltage becomes the cap, its clock becomes the plateau. Everything above the
cap is flattened to that clock; the curve below moves to lower voltages by as much as the cap point
was cut, so no point runs further below its stock voltage than the cap point.

## Build (Windows, x64)

    cmake --preset vs
    cmake --build --preset vs

Visual Studio 2026 with clang-cl. No dependencies beyond the Windows SDK; the C++ runtime is linked
into the exe.

## Run

    ultraUnderVolt            editor (asks for elevation; the driver refuses curve writes without it)
    ultraUnderVolt --demo     editor on a synthetic curve, no driver access, no elevation
    ultraUnderVolt --apply    write the last applied curve and exit; this is what "Apply at logon" runs

"Quiet" moves the handle to a mild undervolt for the detected card (RTX 5090, 5080, 5070 Ti, 5070,
5060 Ti, 5060 and 4090 desktop cards; see `Source/Presets.cpp`). Apply writes it.

The plot shows clock across and voltage up: each line is the voltage the card needs for a clock.

Keys: Left/Right change the clock by 5 MHz (Shift: 1 MHz), Up/Down move the cap one voltage point,
Tab cycles the two number fields (Up/Down step the focused one).

"Apply at logon" registers a Task Scheduler entry ("ultraUnderVolt apply at logon") that runs
`ultraUnderVolt --apply` elevated, without a UAC prompt. The applied curve is stored in
`%APPDATA%\ultraUnderVolt\profile.txt`. "Reset to stock" zeroes the offsets and deletes that file.

If the Windows System log shows an unexpected restart, a blue screen or a graphics driver crash
after the last Apply, the logon run leaves the card at stock and the editor says why. Applying
again in the editor turns the logon run back on.

## How it talks to the driver

`nvapi64.dll` exports `nvapi_QueryInterface(id)`; the undocumented ClkVfPoints calls are fetched by
id (see `Source/VfBuffers.h`). Voltages are fixed per point; the only writable value is a signed kHz
clock offset per point. Offsets live in driver memory and are gone after a reboot or driver restart.

Everything inside the tool works with absolute clocks. Offsets appear only in `card::read` and
`card::write` (`Source/Card.cpp`): the stock curve is read with every offset at zero (the driver holds
some points at a floor clock whatever their offset, so it can't be worked out from the live curve),
and a write sends each wanted clock minus its stock clock. The profile stores absolute clocks too.

The struct layouts are version 1 of each call, as confirmed against Afterburner on RTX 50 cards by
simple-nvidia-undervolt (MIT) and the vfctl write-up. NVIDIA can change them in any driver release.
Guards: a read that does not decode as a real curve is rejected, only core-clock points are written,
the table is read-modify-written, and every write is read back (on a mismatch the previous offsets
are restored).

## Notes

- Uses the first GPU NVAPI enumerates.
- The lowest voltage point is never written (the reference tool never writes that entry).
- Undervolt only, at most 100 mV: the clock can't be set higher than what the stock curve reaches
  100 mV above the cap voltage. That also keeps it at or below the stock curve's top clock.
- Offsets are clamped to +-1000 MHz per point. So the clock can't go lower than the stock curve's
  top clock minus 1000 MHz (lower, the top points can't reach the plateau and the curve climbs
  again above the cap), and caps too low for any allowed clock can't be picked.
- Under load, RTX 50 cards settle about one voltage step below the first point of the flat section,
  the same as with a flattened Afterburner curve.
- Any other tool that applies its own curve (Afterburner at startup) overwrites this one, and the
  other way round. The last writer wins.
- GTX 10 cards store the curve in half-kHz units; that is not handled. RTX 20 and newer only.

## Files

    Source/Main.cpp              command line, elevation
    Source/GUI_EditorWindow.cpp  Win32 + Direct2D editor window
    Source/Tuning.cpp            the editor's state: curve, handle, limits, Apply, Reset to stock
    Source/LogonRun.cpp          --apply, what the startup task runs
    Source/Curve.cpp             plateau planning on absolute clocks
    Source/Card.cpp              absolute clocks to driver offsets and back
    Source/Driver.cpp            NVAPI access + demo driver
    Source/VfBuffers.cpp         NVAPI ids and byte layouts
    Source/Profile.cpp           last applied curve on disk
    Source/CrashCheck.cpp        crashes since the last Apply, from the System event log
    Source/StartupTask.cpp       Task Scheduler registration
    Source/Presets.cpp           "Quiet" handle position per card
    Tests/Tests.cpp              tests for Curve, VfBuffers and Profile
