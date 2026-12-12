#include "runtime.h"
#include "config.h"
#include "d3d9_fix.h"
#include "diagnostics.h"
#include "dinput_fix.h"
#include "display_fix.h"
#include "logger.h"
#include "memory.h"
#include "qol_fix.h"
#include "save_fix.h"
#include "window_fix.h"
#include "xinput_fix.h"

#include <dinput.h>
#include <mutex>
#include <string>

namespace {

using PFN_DirectInput8Create = HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
using PFN_DllCanUnloadNow = HRESULT(STDAPICALLTYPE*)();
using PFN_DllGetClassObject = HRESULT(STDAPICALLTYPE*)(REFCLSID, REFIID, LPVOID*);
using PFN_DllRegisterServer = HRESULT(STDAPICALLTYPE*)();
using PFN_DllUnregisterServer = HRESULT(STDAPICALLTYPE*)();
using PFN_GetdfDIJoystick = LPCDIDATAFORMAT(WINAPI*)();

HMODULE g_selfModule = nullptr;
HMODULE g_realDInput8 = nullptr;

PFN_DirectInput8Create Real_DirectInput8Create = nullptr;
PFN_DllCanUnloadNow Real_DllCanUnloadNow = nullptr;
PFN_DllGetClassObject Real_DllGetClassObject = nullptr;
PFN_DllRegisterServer Real_DllRegisterServer = nullptr;
PFN_DllUnregisterServer Real_DllUnregisterServer = nullptr;
PFN_GetdfDIJoystick Real_GetdfDIJoystick = nullptr;

std::once_flag g_sysLoadOnce;
std::once_flag g_initOnce;

bool EnsureSystemDInput8Loaded() {
    std::call_once(g_sysLoadOnce, []() {
        wchar_t sysDir[MAX_PATH] = {};
        UINT len = GetSystemDirectoryW(sysDir, MAX_PATH);
        if (len == 0 || len >= MAX_PATH) {
            return;
        }
        std::wstring path = std::wstring(sysDir, len) + L"\\dinput8.dll";
        g_realDInput8 = LoadLibraryW(path.c_str());
        if (!g_realDInput8) {
            return;
        }
        Real_DirectInput8Create = reinterpret_cast<PFN_DirectInput8Create>(
            GetProcAddress(g_realDInput8, "DirectInput8Create"));
        Real_DllCanUnloadNow = reinterpret_cast<PFN_DllCanUnloadNow>(
            GetProcAddress(g_realDInput8, "DllCanUnloadNow"));
        Real_DllGetClassObject = reinterpret_cast<PFN_DllGetClassObject>(
            GetProcAddress(g_realDInput8, "DllGetClassObject"));
        Real_DllRegisterServer = reinterpret_cast<PFN_DllRegisterServer>(
            GetProcAddress(g_realDInput8, "DllRegisterServer"));
        Real_DllUnregisterServer = reinterpret_cast<PFN_DllUnregisterServer>(
            GetProcAddress(g_realDInput8, "DllUnregisterServer"));
        Real_GetdfDIJoystick = reinterpret_cast<PFN_GetdfDIJoystick>(
            GetProcAddress(g_realDInput8, "GetdfDIJoystick"));
    });
    return g_realDInput8 != nullptr;
}

void OnModuleLoaded(const std::wstring& dllName, HMODULE baseAddr, size_t imageSize) {
    const std::string utf8Name = CondemnedFix::Logger::WideToUtf8(dllName.c_str());
    if (_wcsicmp(dllName.c_str(), L"GameClient.dll") == 0 ||
        _wcsicmp(dllName.c_str(), L"GameServer.dll") == 0 ||
        _wcsicmp(dllName.c_str(), L"EngineServer.dll") == 0 ||
        _wcsicmp(dllName.c_str(), L"SndDrv.dll") == 0 ||
        _wcsicmp(dllName.c_str(), L"binkw32.dll") == 0 ||
        _wcsicmp(dllName.c_str(), L"d3d9.dll") == 0 ||
        _wcsicmp(dllName.c_str(), L"GameOverlayRenderer.dll") == 0) {
        CondemnedFix::Logger::Info("Module loaded: %s (Base=0x%p, Size=0x%zX)",
                                   utf8Name.c_str(), baseAddr, imageSize);
        if (_wcsicmp(dllName.c_str(), L"GameClient.dll") == 0) {
            CondemnedFix::DisplayFix::OnGameClientLoaded(baseAddr);
            CondemnedFix::QoLFix::ApplyGameClientPatches(baseAddr);
            CondemnedFix::SaveFix::OnModuleLoaded(baseAddr, "GameClient.dll");
        } else if (_wcsicmp(dllName.c_str(), L"GameServer.dll") == 0) {
            CondemnedFix::SaveFix::OnModuleLoaded(baseAddr, "GameServer.dll");
        } else if (_wcsicmp(dllName.c_str(), L"EngineServer.dll") == 0) {
            CondemnedFix::SaveFix::OnModuleLoaded(baseAddr, "EngineServer.dll");
        } else if (_wcsicmp(dllName.c_str(), L"SndDrv.dll") == 0) {
            CondemnedFix::QoLFix::OnSoundDriverLoaded();
        }
    } else {
        CondemnedFix::Logger::Debug("Module loaded: %s (Base=0x%p, Size=0x%zX)",
                                    utf8Name.c_str(), baseAddr, imageSize);
    }
}

} // namespace

namespace CondemnedFix {

HMODULE GetSelfModule() {
    return g_selfModule;
}

void EnsureInitialized() {
    std::call_once(g_initOnce, []() {
        Config::Init(g_selfModule);
        const auto& cfg = Config::Get();
        Logger::Init(Config::GetLogPath(), cfg.enableLog, cfg.logLevel);

        Logger::Info("Base directory: %s", Logger::WideToUtf8(Config::GetBaseDir().c_str()).c_str());
        Logger::Info("Config %s: %s",
                     Config::WasIniGenerated() ? "generated" : "loaded",
                     Logger::WideToUtf8(Config::GetIniPath().c_str()).c_str());
        Logger::Info("Active settings: DirectInputFpsFix=%d, AllowGamepads=%d, MaxFPS=%d, Width=%d, Height=%d, FixAspectRatio=%d, FovY=%.2f, Borderless=%d, VSync=%d, DpiAware=%d, AF=%d, MSAA=%d, SkipIntro=%d, MouseBufferFix=%d, RawMouseInput=%d, VerifySave=%d, PortableSaves=%d, EnableXInput=%d",
                     cfg.directInputFpsFix ? 1 : 0,
                     cfg.allowDirectInputGamepads ? 1 : 0,
                     cfg.maxFps,
                     cfg.width,
                     cfg.height,
                     cfg.fixAspectRatio ? 1 : 0,
                     cfg.fovY,
                     cfg.borderlessWindowed ? 1 : 0,
                     cfg.vsync,
                     cfg.dpiAware ? 1 : 0,
                     cfg.anisotropicFiltering,
                     cfg.msaa,
                     cfg.skipIntro ? 1 : 0,
                     cfg.mouseBufferFix ? 1 : 0,
                     cfg.rawMouseInput ? 1 : 0,
                     cfg.verifySaveDirectory ? 1 : 0,
                     cfg.portableSaves ? 1 : 0,
                     cfg.enableXInput ? 1 : 0);

        HMODULE exe = GetModuleHandleW(nullptr);
        Logger::Info("Host EXE Base=0x%p, SizeOfImage=0x%zX", exe, Memory::GetModuleImageSize(exe));

        // Sanity check for AoB scanner: IID_IDirectInput8A in Condemned.exe
        uintptr_t iidAddr = Memory::FindPattern(exe, "30 80 79 BF 3A 48 A2 4D AA 99 5D 64 ED 36 97 00");
        if (iidAddr) {
            Logger::Debug("AoB sanity check OK: IID_IDirectInput8A found at 0x%p", reinterpret_cast<void*>(iidAddr));
        } else {
            Logger::Warn("AoB sanity check: IID_IDirectInput8A not found in host image.");
        }

        if (cfg.dpiAware) {
            WindowFix::EnableDpiAwareness();
        }
        Diagnostics::InstallExceptionHandler();
        if (cfg.borderlessWindowed) {
            WindowFix::ApplyEngineFocusPatches(exe);
        }
        D3D9Fix::InstallEnginePresentHook(exe);
        DisplayFix::InstallExeHooks(exe);
        QoLFix::ApplyExePatches(exe);
        SaveFix::Init(exe);
        XInputFix::Init();
        if (HMODULE gc = GetModuleHandleW(L"GameClient.dll")) {
            DisplayFix::OnGameClientLoaded(gc);
            QoLFix::ApplyGameClientPatches(gc);
            SaveFix::OnModuleLoaded(gc, "GameClient.dll");
        }
    });
}

} // namespace CondemnedFix

extern "C" HRESULT WINAPI DirectInput8Create(
    HINSTANCE hinst,
    DWORD dwVersion,
    REFIID riidltf,
    LPVOID* ppvOut,
    LPUNKNOWN punkOuter
) {
    CondemnedFix::EnsureInitialized();
    if (!EnsureSystemDInput8Loaded() || !Real_DirectInput8Create) {
        CondemnedFix::Logger::Error("Failed to load system dinput8.dll or DirectInput8Create.");
        return E_FAIL;
    }

    HRESULT hr = Real_DirectInput8Create(hinst, dwVersion, riidltf, ppvOut, punkOuter);
    CondemnedFix::Logger::Info("DirectInput8Create(ver=0x%04lX) -> 0x%08lX", dwVersion, hr);
    return CondemnedFix::DInputFix::HandleDirectInput8Create(hr, riidltf, ppvOut);
}

extern "C" HRESULT STDAPICALLTYPE DllCanUnloadNow() {
    if (!EnsureSystemDInput8Loaded() || !Real_DllCanUnloadNow) {
        return S_FALSE;
    }
    return Real_DllCanUnloadNow();
}

extern "C" HRESULT STDAPICALLTYPE DllGetClassObject(REFCLSID rclsid, REFIID riid, LPVOID* ppv) {
    if (!EnsureSystemDInput8Loaded() || !Real_DllGetClassObject) {
        return CLASS_E_CLASSNOTAVAILABLE;
    }
    return Real_DllGetClassObject(rclsid, riid, ppv);
}

extern "C" HRESULT STDAPICALLTYPE DllRegisterServer() {
    if (!EnsureSystemDInput8Loaded() || !Real_DllRegisterServer) {
        return E_FAIL;
    }
    return Real_DllRegisterServer();
}

extern "C" HRESULT STDAPICALLTYPE DllUnregisterServer() {
    if (!EnsureSystemDInput8Loaded() || !Real_DllUnregisterServer) {
        return E_FAIL;
    }
    return Real_DllUnregisterServer();
}

extern "C" LPCDIDATAFORMAT WINAPI GetdfDIJoystick() {
    if (!EnsureSystemDInput8Loaded() || !Real_GetdfDIJoystick) {
        return nullptr;
    }
    return Real_GetdfDIJoystick();
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        g_selfModule = hModule;
        DisableThreadLibraryCalls(hModule);

        // Minimal, loader-lock-safe IAT patching in the already-mapped host executable
        HMODULE exe = GetModuleHandleW(nullptr);
        CondemnedFix::Diagnostics::InstallHooks(exe);
        CondemnedFix::WindowFix::InstallHooks(exe);
        CondemnedFix::D3D9Fix::InstallHooks(exe);
        CondemnedFix::Memory::RegisterDllObserver(OnModuleLoaded);
    } else if (ul_reason_for_call == DLL_PROCESS_DETACH) {
        CondemnedFix::Memory::UnregisterDllObserver();
        if (!lpReserved) {
            CondemnedFix::DInputFix::Shutdown();
        }
        CondemnedFix::Diagnostics::Shutdown();
        CondemnedFix::D3D9Fix::Shutdown();
        CondemnedFix::XInputFix::Shutdown(lpReserved != nullptr);
        CondemnedFix::Logger::Shutdown();
        if (!lpReserved && g_realDInput8) {
            FreeLibrary(g_realDInput8);
            g_realDInput8 = nullptr;
        }
    }
    return TRUE;
}
