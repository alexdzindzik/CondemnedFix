#include "d3d9_fix.h"
#include "config.h"
#include "logger.h"
#include "memory.h"
#include "runtime.h"
#include "window_fix.h"
#include "xinput_fix.h"

#include <d3d9.h>
#include <mmsystem.h>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>

namespace CondemnedFix::D3D9Fix {

namespace {

using PFN_Direct3DCreate9 = IDirect3D9*(WINAPI*)(UINT);
using PFN_CreateDevice = HRESULT(STDMETHODCALLTYPE*)(
    IDirect3D9*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*, IDirect3DDevice9**);
using PFN_Reset = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
using PFN_EnginePresent = HRESULT(__thiscall*)(void*);

constexpr size_t kIdxCreateDevice = 16;
constexpr size_t kIdxDeviceReset = 16;

PFN_Direct3DCreate9 Real_Direct3DCreate9 = nullptr;
PFN_CreateDevice Real_CreateDevice = nullptr;
PFN_Reset Real_Reset = nullptr;
PFN_EnginePresent Real_EnginePresent = nullptr;

std::mutex g_hookMutex;
std::atomic<bool> g_firstPresentLogged{false};
std::atomic<int> g_presentErrCount{0};

LARGE_INTEGER g_qpcFreq{};
LARGE_INTEGER g_nextFrameTime{};
bool g_timerInitialized = false;
bool g_periodSet = false;

bool PatchVtableSlot(void** vtable, size_t index, void* detour, void** originalOut) {
    if (!vtable || !detour) {
        return false;
    }
    if (vtable[index] == detour) {
        return true;
    }
    DWORD oldProtect = 0;
    if (!VirtualProtect(&vtable[index], sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProtect)) {
        return false;
    }
    if (originalOut && !*originalOut) {
        *originalOut = vtable[index];
    }
    vtable[index] = detour;
    DWORD dummy = 0;
    VirtualProtect(&vtable[index], sizeof(void*), oldProtect, &dummy);
    return true;
}

void ApplyPresentationOverrides(D3DPRESENT_PARAMETERS* pp, HWND fallbackHwnd) {
    if (!pp) {
        return;
    }

    HWND targetHwnd = pp->hDeviceWindow ? pp->hDeviceWindow : fallbackHwnd;
    if (targetHwnd) {
        WindowFix::SetGameHwnd(targetHwnd);
    }

    const auto& cfg = Config::Get();
    if (cfg.borderlessWindowed) {
        pp->Windowed = TRUE;
        pp->FullScreen_RefreshRateInHz = 0;
        if (targetHwnd) {
            WindowFix::ApplyBorderlessStyle(targetHwnd);
        }
    }

    if (cfg.vsync == 0) {
        pp->PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
    } else if (cfg.vsync == 1) {
        pp->PresentationInterval = D3DPRESENT_INTERVAL_ONE;
    }
}

void PaceFrame() {
    const int maxFps = Config::Get().maxFps;
    if (maxFps <= 0) {
        return;
    }

    if (!g_timerInitialized) {
        QueryPerformanceFrequency(&g_qpcFreq);
        QueryPerformanceCounter(&g_nextFrameTime);
        g_timerInitialized = true;
    }

    const LONGLONG ticksPerFrame = g_qpcFreq.QuadPart / maxFps;
    if (ticksPerFrame <= 0) {
        return;
    }

    g_nextFrameTime.QuadPart += ticksPerFrame;

    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);

    // If we stalled for > 250ms (loading screen, Alt+Tab, etc.), resync instead of bursting
    const LONGLONG maxCatchup = g_qpcFreq.QuadPart / 4;
    if (now.QuadPart - g_nextFrameTime.QuadPart > maxCatchup) {
        g_nextFrameTime.QuadPart = now.QuadPart;
        return;
    }

    const LONGLONG twoMsTicks = (g_qpcFreq.QuadPart * 2) / 1000;
    while (now.QuadPart < g_nextFrameTime.QuadPart) {
        const LONGLONG remaining = g_nextFrameTime.QuadPart - now.QuadPart;
        if (remaining > twoMsTicks) {
            Sleep(1);
        } else {
            YieldProcessor();
        }
        QueryPerformanceCounter(&now);
    }
}

HRESULT STDMETHODCALLTYPE Hooked_Reset(IDirect3DDevice9* device, D3DPRESENT_PARAMETERS* pPresentationParameters) {
    HWND targetHwnd = pPresentationParameters && pPresentationParameters->hDeviceWindow
        ? pPresentationParameters->hDeviceWindow
        : WindowFix::GetGameHwnd();

    if (pPresentationParameters) {
        Logger::Info("IDirect3DDevice9::Reset(%ux%u, Windowed=%d, MS=%d, Swap=%d, Interval=0x%lX)",
                     pPresentationParameters->BackBufferWidth,
                     pPresentationParameters->BackBufferHeight,
                     pPresentationParameters->Windowed,
                     static_cast<int>(pPresentationParameters->MultiSampleType),
                     static_cast<int>(pPresentationParameters->SwapEffect),
                     pPresentationParameters->PresentationInterval);
    }

    ApplyPresentationOverrides(pPresentationParameters, targetHwnd);

    HRESULT hr = Real_Reset(device, pPresentationParameters);
    Logger::Info("IDirect3DDevice9::Reset -> 0x%08lX", hr);

    if (SUCCEEDED(hr) && Config::Get().borderlessWindowed && targetHwnd) {
        WindowFix::ApplyBorderlessStyle(targetHwnd);
    }
    return hr;
}

HRESULT __fastcall Hooked_EnginePresent(void* thisPtr, void* /*edx*/) {
    HRESULT hr = Real_EnginePresent(thisPtr);
    if (!g_firstPresentLogged.exchange(true, std::memory_order_relaxed)) {
        Logger::Info("First EnginePresent() reached -> 0x%08lX (FPS limiter active, MaxFPS=%d).",
                     hr, Config::Get().maxFps);
    }
    if (FAILED(hr)) {
        int errCount = g_presentErrCount.fetch_add(1, std::memory_order_relaxed);
        if (errCount < 5) {
            Logger::Warn("EnginePresent() failed: 0x%08lX", hr);
        }
    }
    XInputFix::Poll();
    PaceFrame();
    return hr;
}

void InstallDeviceHooks(IDirect3DDevice9* device) {
    if (!device) {
        return;
    }
    std::lock_guard<std::mutex> lock(g_hookMutex);
    void** vtable = *reinterpret_cast<void***>(device);
    if (vtable[kIdxDeviceReset] == reinterpret_cast<void*>(&Hooked_Reset)) {
        return;
    }

    if (PatchVtableSlot(vtable, kIdxDeviceReset, reinterpret_cast<void*>(&Hooked_Reset),
                        reinterpret_cast<void**>(&Real_Reset))) {
        Logger::Info("Hooked IDirect3DDevice9::Reset (Device=0x%p, Real=0x%p).",
                     device, reinterpret_cast<void*>(Real_Reset));
    } else {
        Logger::Error("Failed to hook IDirect3DDevice9::Reset vtable.");
    }
}

HRESULT STDMETHODCALLTYPE Hooked_CreateDevice(
    IDirect3D9* d3d9,
    UINT Adapter,
    D3DDEVTYPE DeviceType,
    HWND hFocusWindow,
    DWORD BehaviorFlags,
    D3DPRESENT_PARAMETERS* pPresentationParameters,
    IDirect3DDevice9** ppReturnedDeviceInterface
) {
    if (pPresentationParameters) {
        Logger::Info("IDirect3D9::CreateDevice(Adapter=%u, Type=%d, HWND=0x%p, %ux%u, Windowed=%d, MS=%d, Swap=%d, Interval=0x%lX)",
                     Adapter, static_cast<int>(DeviceType), hFocusWindow,
                     pPresentationParameters->BackBufferWidth,
                     pPresentationParameters->BackBufferHeight,
                     pPresentationParameters->Windowed,
                     static_cast<int>(pPresentationParameters->MultiSampleType),
                     static_cast<int>(pPresentationParameters->SwapEffect),
                     pPresentationParameters->PresentationInterval);
    }

    ApplyPresentationOverrides(pPresentationParameters, hFocusWindow);

    HRESULT hr = Real_CreateDevice(d3d9, Adapter, DeviceType, hFocusWindow, BehaviorFlags,
                                   pPresentationParameters, ppReturnedDeviceInterface);
    Logger::Info("IDirect3D9::CreateDevice -> 0x%08lX", hr);

    if (SUCCEEDED(hr) && ppReturnedDeviceInterface && *ppReturnedDeviceInterface) {
        if (Config::Get().borderlessWindowed) {
            HWND targetHwnd = (pPresentationParameters && pPresentationParameters->hDeviceWindow)
                ? pPresentationParameters->hDeviceWindow
                : hFocusWindow;
            if (targetHwnd) {
                WindowFix::ApplyBorderlessStyle(targetHwnd);
            }
        }
        InstallDeviceHooks(*ppReturnedDeviceInterface);
    }

    return hr;
}

IDirect3D9* WINAPI Hooked_Direct3DCreate9(UINT SDKVersion) {
    EnsureInitialized();

    if (!g_periodSet && Config::Get().maxFps > 0) {
        timeBeginPeriod(1);
        g_periodSet = true;
    }

    IDirect3D9* d3d9 = Real_Direct3DCreate9(SDKVersion);
    Logger::Info("Direct3DCreate9(SDK=0x%X) -> 0x%p", SDKVersion, d3d9);

    if (d3d9) {
        std::lock_guard<std::mutex> lock(g_hookMutex);
        void** vtable = *reinterpret_cast<void***>(d3d9);
        if (vtable[kIdxCreateDevice] != reinterpret_cast<void*>(&Hooked_CreateDevice)) {
            if (PatchVtableSlot(vtable, kIdxCreateDevice, reinterpret_cast<void*>(&Hooked_CreateDevice),
                                reinterpret_cast<void**>(&Real_CreateDevice))) {
                Logger::Info("Hooked IDirect3D9::CreateDevice (D3D9=0x%p, Real=0x%p).",
                             d3d9, reinterpret_cast<void*>(Real_CreateDevice));
            } else {
                Logger::Error("Failed to hook IDirect3D9::CreateDevice.");
            }
        }
    }

    return d3d9;
}

} // namespace

void InstallHooks(HMODULE exeModule) {
    Memory::HookIAT(exeModule, "d3d9.dll", "Direct3DCreate9",
                    reinterpret_cast<void*>(&Hooked_Direct3DCreate9),
                    reinterpret_cast<void**>(&Real_Direct3DCreate9));
}

void InstallEnginePresentHook(HMODULE exeModule) {
    if (!exeModule) {
        return;
    }

    if (!g_periodSet && Config::Get().maxFps > 0) {
        timeBeginPeriod(1);
        g_periodSet = true;
    }

    // Call site inside Condemned.exe render flip path: 005029DC -> call 00507360
    const uintptr_t match = Memory::FindPattern(
        exeModule,
        "B9 ? ? ? ? E8 ? ? ? ? B9 ? ? ? ? E8 ? ? ? ? E8 ? ? ? ? 8B C8 E8 ? ? ? ? 33 C0 5E C3");
    if (!match) {
        Logger::Warn("EnginePresent call site AoB pattern not found.");
        return;
    }

    const uintptr_t callSite = match + 5;
    if (*reinterpret_cast<const uint8_t*>(callSite) != 0xE8) {
        Logger::Warn("EnginePresent expected 0xE8 at 0x%p.", reinterpret_cast<void*>(callSite));
        return;
    }

    const int32_t origRel = *reinterpret_cast<const int32_t*>(callSite + 1);
    const uintptr_t targetFn = callSite + 5 + static_cast<intptr_t>(origRel);

    constexpr uint8_t kExpectedPresentFn[17] = {
        0x8B, 0x01, 0x8B, 0x08, 0x6A, 0x00, 0x6A, 0x00,
        0x6A, 0x00, 0x6A, 0x00, 0x50, 0xFF, 0x51, 0x44, 0xC3
    };
    if (std::memcmp(reinterpret_cast<const void*>(targetFn), kExpectedPresentFn, sizeof(kExpectedPresentFn)) != 0) {
        Logger::Warn("EnginePresent target bytes mismatch at 0x%p.", reinterpret_cast<void*>(targetFn));
        return;
    }

    Real_EnginePresent = reinterpret_cast<PFN_EnginePresent>(targetFn);
    const intptr_t newRel = reinterpret_cast<intptr_t>(&Hooked_EnginePresent) - static_cast<intptr_t>(callSite + 5);
    if (Memory::WriteValue<int32_t>(callSite + 1, static_cast<int32_t>(newRel))) {
        Logger::Info("Hooked EnginePresent call site at 0x%p -> 0x%p (Real=0x%p).",
                     reinterpret_cast<void*>(callSite),
                     reinterpret_cast<void*>(&Hooked_EnginePresent),
                     reinterpret_cast<void*>(targetFn));
    } else {
        Logger::Error("Failed to patch EnginePresent call site at 0x%p.", reinterpret_cast<void*>(callSite));
    }
}

void Shutdown() {
    if (g_periodSet) {
        timeEndPeriod(1);
        g_periodSet = false;
    }
}

} // namespace CondemnedFix::D3D9Fix
