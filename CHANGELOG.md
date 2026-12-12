# Changelog

## v1.0.0 (2026-12-12)

First public release of **CondemnedFix** — non-destructive runtime `dinput8.dll` wrapper for the Steam release of **Condemned: Criminal Origins** (x86) on Windows 10/11.

### Stability & Crash Fixes
- **DirectInput HID FPS Fix (`DirectInputFpsFix`):** Caches `IDirectInput8::EnumDevices` and filters non-essential HID devices (`DI8DEVTYPE_DEVICE`, etc.), eliminating the progressive FPS drop caused by Windows 10/11 HID polling.
- **High-Precision Frame Limiter (`MaxFPS`):** `QueryPerformanceCounter` + `timeBeginPeriod(1)` pacing on the internal `EnginePresent` call site (`MaxFPS = 60` default to prevent LithTech ladder/slope physics glitches), compatible with Steam Overlay, DXVK, and ReShade.
- **Borderless Windowed & Safe Alt+Tab (`BorderlessWindowed`, `DpiAware`):** Forces native engine windowed mode (`g_CV_Windowed = 1`), skips `ShutdownRenderer` / `ReinitRenderer` on focus changes so `Alt+Tab` works cleanly during loading and gameplay without `D3DERR_DEVICELOST`, and enables Per-Monitor V2 DPI Awareness.
- **Save Directory Guard & Portable Saves (`VerifySaveDirectory`, `PortableSaves`):** Validates write access to the save/profile directory on startup and optionally redirects `CSIDL_COMMON_DOCUMENTS` (`Public\Documents`) to `<GameDir>\Saves` via dynamic IAT hooks on `SHELL32.dll!SHGetFolderPathA` across `Condemned.exe`, `EngineServer.dll`, `GameClient.dll`, and `GameServer.dll`.
- **Crash Telemetry:** Vectored Exception Handler (VEH) and IAT hooks (`PostQuitMessage`, `MessageBoxA/W`) logging module+RVA and CPU registers to `CondemnedFix.log` on fatal crashes.

### Display, Aspect Ratio & Visuals
- **Native Monitor Resolution (`Width`, `Height`):** Automatically detects the desktop resolution (`0 = auto`) before `GameClient.dll` initializes `CInterfaceResMgr`, scaling both the main menu UI and in-game HUD cleanly.
- **True Hor+ Widescreen / Ultrawide (`FixAspectRatio`, `FovY`):** Patches `GameClient.dll` `GetAspectRect` for native 16:9, 16:10, 21:9, and 32:9 framing without black bars, plus optional custom vertical FOV (`FovY`).
- **Hardware Graphics Enhancements (`AnisotropicFiltering`, `MSAA`):** Forces up to 16x Anisotropic Filtering and hardware MSAA (`2x`, `4x`, `8x`) even in Borderless Windowed mode.

### Quality of Life & Input
- **Smart Intro Skip (`SkipIntro`):** Skips initial publisher splash logos while preserving story cutscenes and credits.
- **Mouse Input Improvements (`MouseBufferFix`, `RawMouseInput`):** Boosts DirectInput mouse `DIPROP_BUFFERSIZE` (`16 -> 256`) to prevent high-polling-rate stutter, with optional `WM_INPUT` raw mouse delta injection.
- **Optional XInput Translator (`EnableXInput`):** Built-in opt-in Xbox controller support (`SendInput` with scan codes, radial deadzone, and quadratic look curve), disabled by default to avoid double-input with Steam Input.
- **Audio / EAX Diagnostics:** Detects external `dsound.dll` / DSOAL OpenAL Soft wrappers when `SndDrv.dll` loads and logs the active 3D audio path.
