#include "config.h"

#include <algorithm>
#include <cstdlib>
#include <cwctype>
#include <fstream>
#include <string>

namespace CondemnedFix {

namespace {

ConfigData g_config;
std::wstring g_baseDir;
std::wstring g_iniPath;
std::wstring g_logPath;
bool g_iniGenerated = false;

constexpr const char* kDefaultIniContent =
R"([Fixes]
; Corrige o colapso progressivo de FPS causado pela enumeracao/polling continuo de dispositivos HID no DirectInput
DirectInputFpsFix = 1
; Permitir gamepads DirectInput na enumeracao (0 = bloqueia dispositivos HID extras; 1 = permite gamepads/joysticks)
AllowDirectInputGamepads = 0

[Performance]
; Limite de FPS de alta precisao (60 recomendado para evitar bug de fisica em escadas/rampas; 0 = ilimitado)
MaxFPS = 60

[Display]
; Resolucao customizada (0 = detecta automaticamente a resolucao nativa do monitor; -1 = usa settings.cfg do jogo)
Width = 0
Height = 0
; Corrige proporcao Hor+ e remove barras pretas em 16:9, 16:10, 21:9 e 32:9
FixAspectRatio = 1
; FOV vertical customizado em graus (0 = padrao autentico Hor+ 64.37 -> ~96.3 H em 16:9; ex: 70 ou 75)
FovY = 0
; Forca modo janela sem bordas (Borderless Windowed), eliminando crashes de Alt+Tab e Device Lost
BorderlessWindowed = 1
; Controle de V-Sync (-1 = padrao do jogo, 0 = desligado, 1 = ligado)
VSync = -1
; Declara o processo como DPI-Aware (evita escala/borramento no Windows 10/11 com DPI > 100%)
DpiAware = 1

[Graphics]
; Filtro anisotropico forcado na engine D3D9 (0 = padrao do jogo; 2..16 = nivel AF, limitado pelo hardware)
AnisotropicFiltering = 16
; Anti-aliasing nativo por hardware MSAA (0 = padrao/desligado; 2, 4 ou 8; funciona em Borderless Windowed)
; Nota: na engine LithTech, manter "Soft Shadows" desligado nas opcoes do jogo evita conflito visual com MSAA
MSAA = 4

[QoL]
; Pula apenas os videos de logotipos iniciais (mantem cutscenes da historia e creditos)
SkipIntro = 1

[Input]
; Amplia o buffer DirectInput do mouse (16 -> 256) para evitar engasgos em mouses de 500-1000 Hz
MouseBufferFix = 1
; Injeta deltas puros via WM_INPUT (Raw Input) no mouse DirectInput (0 = desligado, 1 = ativado)
RawMouseInput = 0

[Save]
; Verifica e garante permissao de escrita no diretorio de saves ao iniciar (0 = desativado, 1 = ativado)
VerifySaveDirectory = 1
; Redireciona saves e settings.cfg para <PastaDoJogo>\Saves (0 = usa Public\Documents padrao; 1 = modo portatil)
PortableSaves = 0

[Gamepad]
; Tradutor XInput nativo via SendInput (0 = desligado para evitar conflito com Steam Input; 1 = ativado)
EnableXInput = 0
; Zona morta radial dos analogicos (0.05 a 0.50; padrao = 0.18)
Deadzone = 0.18
; Multiplicador de sensibilidade da camera no analogico direito (0.1 a 5.0; padrao = 1.0)
LookSensitivity = 1.0
; Inverte o eixo Y do analogico direito (0 = normal, 1 = invertido)
InvertY = 0

[Debug]
; Gera CondemnedFix.log na pasta do jogo com diagnostico de hooks, modulos e patterns
EnableLog = 1
; 0 = Off, 1 = Errors/Warnings, 2 = Info, 3 = Verbose/Debug
LogLevel = 2
)";

int ReadIniInt(const wchar_t* section, const wchar_t* key, int defaultVal, const std::wstring& path) {
    return static_cast<int>(GetPrivateProfileIntW(section, key, defaultVal, path.c_str()));
}

bool ReadIniBool(const wchar_t* section, const wchar_t* key, bool defaultVal, const std::wstring& path) {
    return ReadIniInt(section, key, defaultVal ? 1 : 0, path) != 0;
}

float ReadIniFloat(const wchar_t* section, const wchar_t* key, float defaultVal, const std::wstring& path) {
    wchar_t buf[64] = {};
    DWORD n = GetPrivateProfileStringW(section, key, L"", buf, 64, path.c_str());
    if (n == 0) {
        return defaultVal;
    }
    wchar_t* end = nullptr;
    float val = std::wcstof(buf, &end);
    if (end == buf) {
        return defaultVal;
    }
    return val;
}

} // namespace

bool Config::WriteDefaultIni(const std::wstring& path) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return false;
    }
    out << kDefaultIniContent;
    return out.good();
}

void Config::Init(HMODULE selfModule) {
    wchar_t modulePath[MAX_PATH] = {};
    DWORD len = GetModuleFileNameW(selfModule, modulePath, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        g_baseDir = L".";
    } else {
        std::wstring full(modulePath, len);
        size_t pos = full.find_last_of(L"\\/");
        g_baseDir = (pos != std::wstring::npos) ? full.substr(0, pos) : L".";
    }

    g_iniPath = g_baseDir + L"\\CondemnedFix.ini";
    g_logPath = g_baseDir + L"\\CondemnedFix.log";

    DWORD attrs = GetFileAttributesW(g_iniPath.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        g_iniGenerated = WriteDefaultIni(g_iniPath);
    }

    g_config.directInputFpsFix = ReadIniBool(L"Fixes", L"DirectInputFpsFix", true, g_iniPath);
    g_config.allowDirectInputGamepads = ReadIniBool(L"Fixes", L"AllowDirectInputGamepads", false, g_iniPath);

    g_config.maxFps = std::clamp(ReadIniInt(L"Performance", L"MaxFPS", 60, g_iniPath), 0, 1000);

    g_config.width = ReadIniInt(L"Display", L"Width", 0, g_iniPath);
    g_config.height = ReadIniInt(L"Display", L"Height", 0, g_iniPath);
    g_config.fixAspectRatio = ReadIniBool(L"Display", L"FixAspectRatio", true, g_iniPath);
    g_config.fovY = ReadIniFloat(L"Display", L"FovY", 0.0f, g_iniPath);
    if (g_config.fovY > 0.0f) {
        g_config.fovY = std::clamp(g_config.fovY, 45.0f, 110.0f);
    } else {
        g_config.fovY = 0.0f;
    }
    g_config.borderlessWindowed = ReadIniBool(L"Display", L"BorderlessWindowed", true, g_iniPath);
    g_config.vsync = std::clamp(ReadIniInt(L"Display", L"VSync", -1, g_iniPath), -1, 1);
    g_config.dpiAware = ReadIniBool(L"Display", L"DpiAware", true, g_iniPath);

    g_config.anisotropicFiltering = ReadIniInt(L"Graphics", L"AnisotropicFiltering", 16, g_iniPath);
    if (g_config.anisotropicFiltering > 0) {
        g_config.anisotropicFiltering = std::clamp(g_config.anisotropicFiltering, 2, 16);
    } else {
        g_config.anisotropicFiltering = 0;
    }

    g_config.msaa = ReadIniInt(L"Graphics", L"MSAA", 4, g_iniPath);
    if (g_config.msaa > 0) {
        g_config.msaa = std::clamp(g_config.msaa, 2, 8);
    } else {
        g_config.msaa = 0;
    }

    g_config.skipIntro = ReadIniBool(L"QoL", L"SkipIntro", true, g_iniPath);

    g_config.mouseBufferFix = ReadIniBool(L"Input", L"MouseBufferFix", true, g_iniPath);
    g_config.rawMouseInput = ReadIniBool(L"Input", L"RawMouseInput", false, g_iniPath);

    g_config.verifySaveDirectory = ReadIniBool(L"Save", L"VerifySaveDirectory", true, g_iniPath);
    g_config.portableSaves = ReadIniBool(L"Save", L"PortableSaves", false, g_iniPath);

    g_config.enableXInput = ReadIniBool(L"Gamepad", L"EnableXInput", false, g_iniPath);
    g_config.xinputDeadzone = std::clamp(ReadIniFloat(L"Gamepad", L"Deadzone", 0.18f, g_iniPath), 0.05f, 0.50f);
    g_config.xinputLookSensitivity = std::clamp(ReadIniFloat(L"Gamepad", L"LookSensitivity", 1.0f, g_iniPath), 0.1f, 5.0f);
    g_config.xinputInvertY = ReadIniBool(L"Gamepad", L"InvertY", false, g_iniPath);

    g_config.enableLog = ReadIniBool(L"Debug", L"EnableLog", true, g_iniPath);
    g_config.logLevel = std::clamp(ReadIniInt(L"Debug", L"LogLevel", 2, g_iniPath), 0, 3);
}

const ConfigData& Config::Get() {
    return g_config;
}

const std::wstring& Config::GetBaseDir() {
    return g_baseDir;
}

const std::wstring& Config::GetIniPath() {
    return g_iniPath;
}

const std::wstring& Config::GetLogPath() {
    return g_logPath;
}

bool Config::WasIniGenerated() {
    return g_iniGenerated;
}

} // namespace CondemnedFix
