#pragma once

#include <string>
#include <windows.h>

namespace CondemnedFix {

struct ConfigData {
    // [Fixes]
    bool directInputFpsFix = true;
    bool allowDirectInputGamepads = false;

    // [Performance]
    int maxFps = 60;

    // [Display]
    int width = 0;   // 0 = native monitor, -1 = game default, >= 640 = custom
    int height = 0;  // 0 = native monitor, -1 = game default, >= 480 = custom
    bool fixAspectRatio = true;
    float fovY = 0.0f; // 0 = engine default (~64.37 deg), else custom vertical FOV
    bool borderlessWindowed = true;
    int vsync = -1; // -1 = game default, 0 = off, 1 = on
    bool dpiAware = true;

    // [Graphics]
    int anisotropicFiltering = 16; // 0 = game default, 2..16 = force AF level
    int msaa = 4;                  // 0 = game default/off, 2..8 = hardware MSAA samples

    // [QoL]
    bool skipIntro = true;

    // [Input]
    bool mouseBufferFix = true;
    bool rawMouseInput = false;

    // [Save]
    bool verifySaveDirectory = true;
    bool portableSaves = false;

    // [Gamepad]
    bool enableXInput = false;
    float xinputDeadzone = 0.18f;
    float xinputLookSensitivity = 1.0f;
    bool xinputInvertY = false;

    // [Debug]
    bool enableLog = true;
    int logLevel = 2; // 0 = Off, 1 = Warn/Err, 2 = Info, 3 = Debug
};

class Config {
public:
    static void Init(HMODULE selfModule);
    static const ConfigData& Get();
    static const std::wstring& GetBaseDir();
    static const std::wstring& GetIniPath();
    static const std::wstring& GetLogPath();
    static bool WasIniGenerated();

private:
    static bool WriteDefaultIni(const std::wstring& path);
};

} // namespace CondemnedFix
