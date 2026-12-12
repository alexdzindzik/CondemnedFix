# CondemnedFix

[![Build](https://github.com/alexdzindzik/CondemnedFix/actions/workflows/build.yml/badge.svg)](https://github.com/alexdzindzik/CondemnedFix/actions/workflows/build.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

**English** | [Português (Brasil)](README.pt-BR.md)

A **100% non-destructive** modernization and bugfix wrapper (`dinput8.dll`) for **Condemned: Criminal Origins** (Steam, x86) on Windows 10/11.

> Zero modifications are made to `Condemned.exe` or any original game file. All fixes are applied dynamically in memory at runtime via AoB pattern scanning, COM wrapping, and IAT/call-site hooking.

---

## Key Features

- **DirectInput HID FPS Fix (`DirectInputFpsFix`):** Caches `IDirectInput8::EnumDevices` and filters extra Windows 10/11 HID devices, completely eliminating the progressive FPS drop to < 15 FPS after a few minutes of gameplay.
- **High-Precision Frame Limiter (`MaxFPS`):** Uses `QueryPerformanceCounter` + `timeBeginPeriod(1)` on the engine's internal `EnginePresent` call site, defaulting to `60` FPS (preventing LithTech ladder/slope physics glitches) while staying compatible with Steam Overlay, DXVK, and ReShade.
- **True Borderless Windowed + Safe Alt+Tab + DPI Awareness:** Forces native engine windowed mode (`g_CV_Windowed = 1`), bypasses `ShutdownRenderer` / `ReinitRenderer` on focus loss/regain (eliminating `D3DERR_DEVICELOST` and alt-tab crashes even during loading screens), and enables Per-Monitor V2 DPI Awareness.
- **Native Monitor Resolution + True Hor+ + Custom FOV (`Width`, `Height`, `FixAspectRatio`, `FovY`):** Detects your desktop resolution (`1080p`, `1440p`, `4K`, `21:9`, `32:9`) before `GameClient.dll` initializes `CInterfaceResMgr`, scaling both menus and HUD properly, removing black bars with true Hor+ framing, and supporting optional custom vertical FOV.
- **Hardware Graphics Enhancements (`AnisotropicFiltering`, `MSAA`):** Forces up to **16x** Anisotropic Filtering and hardware **MSAA** (`2x`, `4x`, `8x`) even in Borderless Windowed mode.
- **Smart Intro Skip (`SkipIntro`):** Skips initial publisher splash videos while keeping story cutscenes and credits intact.
- **Mouse Input Fixes (`MouseBufferFix`, `RawMouseInput`):** Expands the DirectInput mouse buffer (`DIPROP_BUFFERSIZE` from `16` to `256`) to stop stutter on 500–1000 Hz mice, with optional `WM_INPUT` raw mouse delta injection.
- **Save Directory Guard & Portable Saves (`VerifySaveDirectory`, `PortableSaves`):** Validates write access to `Public\Documents\Monolith Productions\Condemned` on startup and optionally redirects saves and `settings.cfg` to `<GameDir>\Saves` via dynamic IAT hooks (`SHELL32.dll!SHGetFolderPathA`).
- **Optional XInput Controller Support (`EnableXInput`):** Built-in opt-in XInput-to-PC translator via `SendInput` (disabled by default so it never conflicts with Steam Input).
- **Full Diagnostics (`CondemnedFix.log`):** Logs applied memory patches, dynamically loaded game DLLs (including `SndDrv.dll` / DSOAL detection), and Vectored Exception Handler (VEH) crash telemetry.

---

## Installation (Users)

1. Download the latest release ZIP and copy `dinput8.dll` (and optionally `CondemnedFix.ini`) into the game folder next to `Condemned.exe`  
   (default Steam path: `...\SteamLibrary\steamapps\common\Condemned Criminal Origins\`).
2. Launch the game normally from Steam (**Play Condemned: Criminal Origins**). If `CondemnedFix.ini` is missing, it is generated automatically on first launch.
3. To uninstall, simply delete `dinput8.dll`, `CondemnedFix.ini`, and `CondemnedFix.log` (plus the `Saves` folder if you enabled `PortableSaves = 1`).

---

## Configuration Reference (`CondemnedFix.ini`)

| Section | Key | Default | Values / Description |
| :--- | :--- | :---: | :--- |
| `[Fixes]` | `DirectInputFpsFix` | `1` | `1` enables DirectInput HID cache/filter; `0` disables |
| `[Fixes]` | `AllowDirectInputGamepads` | `0` | `1` allows DirectInput gamepads/joysticks; `0` filters extra HID devices |
| `[Performance]` | `MaxFPS` | `60` | `0` = uncapped; `1..1000` = FPS cap (`60` recommended) |
| `[Display]` | `Width` / `Height` | `0` | `0` = auto native monitor resolution; `-1` = game `settings.cfg`; `>= 640x480` = custom |
| `[Display]` | `FixAspectRatio` | `1` | `1` applies true Hor+ without black bars on any aspect ratio; `0` disables |
| `[Display]` | `FovY` | `0` | `0` = authentic Hor+ default (`~64.37°` V / `~96.3°` H on 16:9); or `45..110` degrees |
| `[Display]` | `BorderlessWindowed` | `1` | `1` forces Borderless Windowed and safe Alt+Tab; `0` disables |
| `[Display]` | `VSync` | `-1` | `-1` = game default; `0` = forced off; `1` = forced on |
| `[Display]` | `DpiAware` | `1` | `1` enables Per-Monitor V2 DPI Awareness; `0` disables |
| `[Graphics]` | `AnisotropicFiltering` | `16` | `0` = game default; `2..16` = forced AF level (clamped to GPU max) |
| `[Graphics]` | `MSAA` | `4` | `0` = game default/off; `2..8` = forced hardware MSAA samples |
| `[QoL]` | `SkipIntro` | `1` | `1` skips publisher logos only; `0` plays all intro videos |
| `[Input]` | `MouseBufferFix` | `1` | `1` boosts mouse `DIPROP_BUFFERSIZE` to `256`; `0` disables |
| `[Input]` | `RawMouseInput` | `0` | `1` injects raw `WM_INPUT` mouse deltas; `0` uses standard DirectInput |
| `[Save]` | `VerifySaveDirectory` | `1` | `1` checks write permissions on save directory at startup; `0` disables |
| `[Save]` | `PortableSaves` | `0` | `1` redirects saves & `settings.cfg` to `<GameDir>\Saves`; `0` uses `Public\Documents` |
| `[Gamepad]` | `EnableXInput` | `0` | `0` = off (recommended with Steam Input); `1` = enables built-in XInput translator |
| `[Gamepad]` | `Deadzone` | `0.18` | Radial thumbstick deadzone (`0.05` to `0.50`) |
| `[Gamepad]` | `LookSensitivity` | `1.0` | Right-stick camera sensitivity multiplier (`0.1` to `5.0`) |
| `[Gamepad]` | `InvertY` | `0` | `1` inverts right-stick Y axis; `0` normal |
| `[Debug]` | `EnableLog` | `1` | `1` writes `CondemnedFix.log`; `0` disables |
| `[Debug]` | `LogLevel` | `2` | `0` = Off, `1` = Warn/Error, `2` = Info, `3` = Debug |

---

## Compatibility & Tips

### Soft Shadows vs MSAA
In the LithTech Jupiter EX engine, the in-game **Soft Shadows** option conflicts visually with hardware anti-aliasing (`MSAA > 0`). When using `MSAA = 4` (default), keep **Soft Shadows OFF** in the in-game graphics menu (standard stencil shadows work cleanly with MSAA).

### Steam Overlay, DXVK, and ReShade
Because `CondemnedFix` wraps `dinput8.dll` and hooks `EnginePresent` internally inside `Condemned.exe`, it **does not** occupy `d3d9.dll`. You can freely combine it with **Steam Overlay**, **DXVK** (`d3d9.dll`), or **ReShade**.

### EAX 4.0 3D Audio (DSOAL + OpenAL Soft)
The original PC port uses DirectSound3D + EAX 4.0 (removed from Windows since Vista). While software audio works out of the box, you can restore full HRTF positional audio and EAX reverb:
1. Download the latest **x86 (32-bit)** release of **DSOAL**.
2. Copy `dsound.dll`, `dsoal-aldrv.dll`, and `alsoft.ini` next to `Condemned.exe`.
3. `CondemnedFix.log` will automatically detect and log the wrapper when `SndDrv.dll` loads.

### Controllers (Steam Input vs `EnableXInput = 1`)
- If you already use **Steam Input**, leave **`EnableXInput = 0`** (default) to avoid double input.
- If playing without Steam Input and setting **`EnableXInput = 1`**, the default mapping translates Xbox controls to PC keys/mouse:
  - **Left Stick:** `W/A/S/D` | **LS Click:** Sprint (`Left Shift`) | **Right Stick:** Camera Look (Mouse)
  - **RT:** Attack / Fire / Menu Click (`Left Mouse`) | **LT:** Block (`Right Mouse`) | **Y:** Taser (`Middle Mouse`)
  - **A:** Use / Pick up (`E`) | **B:** Crouch (`C`) | **X:** Reload / Check Ammo (`R`)
  - **LB:** Flashlight (`F`) | **RB:** Kick (`Space`) | **RS Click:** Forensic Tool (`T`)
  - **Start:** Pause / Menu (`Esc`) | **Back:** Objectives (`Tab`) | **D-Pad:** Arrow Keys
- **PC Port Note:** Fresh PC profiles in Condemned often leave *Fire/Attack*, *Block*, and *Taser* unbound by default. Open **Options > Controls** in-game and bind **Attack = Left Mouse**, **Block = Right Mouse**, and **Taser = Middle Mouse**.

### Missing Cutscenes on Steam (Note)
Some Steam installs ship missing or corrupted `.bik` cutscene files compared to the retail disc version. For copyright reasons, **this repository does not redistribute any original game assets**; check the **PCGamingWiki** page for Condemned: Criminal Origins for details on restoring missing cutscenes if needed.

---

## Building from Source

Requires **Visual Studio 2022** (or Build Tools with **MSVC x86** toolset & Windows SDK) and **CMake 3.20+** + **Ninja**.

> **Note for non-English Windows locales:** set `VSLANG=1033` before configuring/building so Ninja properly parses MSVC `/showIncludes` header dependencies and never leaves stale `.obj` files after header edits.

```bat
set VSLANG=1033
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars32.bat"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --clean-first
```

The compiled output will be at `build\dinput8.dll` (x86, static CRT `/MT`, linked only against native Windows system DLLs).

---

## License

Licensed under the **MIT License**. See [LICENSE](LICENSE) for details.
