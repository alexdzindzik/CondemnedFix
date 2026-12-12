#include "window_fix.h"
#include "config.h"
#include "logger.h"
#include "memory.h"
#include "runtime.h"

#include <atomic>
#include <cstdint>

namespace CondemnedFix::WindowFix {

namespace {

using PFN_CreateWindowExA = HWND(WINAPI*)(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
using PFN_SetWindowPos = BOOL(WINAPI*)(HWND, HWND, int, int, int, int, UINT);
using PFN_AdjustWindowRect = BOOL(WINAPI*)(LPRECT, DWORD, BOOL);

PFN_CreateWindowExA Real_CreateWindowExA = nullptr;
PFN_SetWindowPos Real_SetWindowPos = nullptr;
PFN_AdjustWindowRect Real_AdjustWindowRect = nullptr;

std::atomic<HWND> g_gameHwnd{nullptr};
thread_local bool g_inWindowFix = false;

constexpr DWORD kStripStyles =
    WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU | WS_BORDER | WS_DLGFRAME;
constexpr DWORD kStripExStyles =
    WS_EX_DLGMODALFRAME | WS_EX_CLIENTEDGE | WS_EX_STATICEDGE | WS_EX_WINDOWEDGE;

bool LooksLikeGameWindow(DWORD dwStyle, HWND hWndParent, int nWidth, int nHeight) {
    if ((dwStyle & WS_CHILD) != 0 || hWndParent != nullptr) {
        return false;
    }
    if (nWidth == CW_USEDEFAULT || nHeight == CW_USEDEFAULT) {
        return true;
    }
    return nWidth >= 320 && nHeight >= 240;
}

HWND WINAPI Hooked_CreateWindowExA(
    DWORD dwExStyle,
    LPCSTR lpClassName,
    LPCSTR lpWindowName,
    DWORD dwStyle,
    int X,
    int Y,
    int nWidth,
    int nHeight,
    HWND hWndParent,
    HMENU hMenu,
    HINSTANCE hInstance,
    LPVOID lpParam
) {
    EnsureInitialized();

    const bool borderless = Config::Get().borderlessWindowed;
    const bool candidate = LooksLikeGameWindow(dwStyle, hWndParent, nWidth, nHeight);

    if (borderless && candidate) {
        RECT monRect{};
        POINT origin{0, 0};
        HMONITOR mon = MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(mon, &mi)) {
            monRect = mi.rcMonitor;
            X = monRect.left;
            Y = monRect.top;
            nWidth = monRect.right - monRect.left;
            nHeight = monRect.bottom - monRect.top;
        }
        dwStyle = (dwStyle & ~kStripStyles) | WS_POPUP | WS_CLIPSIBLINGS | WS_CLIPCHILDREN;
        dwExStyle &= ~kStripExStyles;
    }

    HWND hwnd = Real_CreateWindowExA(
        dwExStyle, lpClassName, lpWindowName, dwStyle,
        X, Y, nWidth, nHeight, hWndParent, hMenu, hInstance, lpParam);

    if (hwnd && candidate) {
        g_gameHwnd.store(hwnd, std::memory_order_relaxed);
        Logger::Info("CreateWindowExA created candidate game window HWND=0x%p title=\"%s\" (%dx%d)",
                     hwnd, lpWindowName ? lpWindowName : "", nWidth, nHeight);
        if (borderless) {
            ApplyBorderlessStyle(hwnd);
        }
    }

    return hwnd;
}

BOOL WINAPI Hooked_SetWindowPos(HWND hWnd, HWND hWndInsertAfter, int X, int Y, int cx, int cy, UINT uFlags) {
    if (!g_inWindowFix && Config::Get().borderlessWindowed && hWnd && hWnd == g_gameHwnd.load(std::memory_order_relaxed)) {
        RECT rc{};
        if (GetMonitorRectForWindow(hWnd, &rc)) {
            if ((uFlags & SWP_NOMOVE) == 0) {
                X = rc.left;
                Y = rc.top;
            }
            if ((uFlags & SWP_NOSIZE) == 0) {
                cx = rc.right - rc.left;
                cy = rc.bottom - rc.top;
            }
            if (hWndInsertAfter == HWND_TOPMOST) {
                hWndInsertAfter = HWND_TOP;
            }
        }
    }
    return Real_SetWindowPos(hWnd, hWndInsertAfter, X, Y, cx, cy, uFlags);
}

BOOL WINAPI Hooked_AdjustWindowRect(LPRECT lpRect, DWORD dwStyle, BOOL bMenu) {
    if (!g_inWindowFix && Config::Get().borderlessWindowed) {
        dwStyle = (dwStyle & ~kStripStyles) | WS_POPUP;
        bMenu = FALSE;
    }
    return Real_AdjustWindowRect(lpRect, dwStyle, bMenu);
}

} // namespace

void EnableDpiAwareness() {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
        using PFN_SetProcessDpiAwarenessContext = BOOL(WINAPI*)(HANDLE);
        auto pSetContext = reinterpret_cast<PFN_SetProcessDpiAwarenessContext>(
            GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
        // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 == (HANDLE)-4
        if (pSetContext && pSetContext(reinterpret_cast<HANDLE>(static_cast<intptr_t>(-4)))) {
            Logger::Info("Enabled DPI awareness: Per-Monitor V2.");
            return;
        }

        using PFN_SetProcessDPIAware = BOOL(WINAPI*)();
        auto pSetAware = reinterpret_cast<PFN_SetProcessDPIAware>(
            GetProcAddress(user32, "SetProcessDPIAware"));
        if (pSetAware && pSetAware()) {
            Logger::Info("Enabled DPI awareness: legacy SetProcessDPIAware.");
            return;
        }
    }
    Logger::Warn("Could not enable DPI awareness.");
}

bool GetMonitorRectForWindow(HWND hwnd, RECT* outRect) {
    if (!outRect) {
        return false;
    }
    HMONITOR mon = hwnd
        ? MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST)
        : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) {
        return false;
    }
    *outRect = mi.rcMonitor;
    return true;
}

void SetGameHwnd(HWND hwnd) {
    if (hwnd) {
        g_gameHwnd.store(hwnd, std::memory_order_relaxed);
    }
}

HWND GetGameHwnd() {
    return g_gameHwnd.load(std::memory_order_relaxed);
}

void ApplyBorderlessStyle(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd) || g_inWindowFix) {
        return;
    }

    g_inWindowFix = true;
    g_gameHwnd.store(hwnd, std::memory_order_relaxed);

    LONG style = GetWindowLongW(hwnd, GWL_STYLE);
    LONG newStyle = (style & ~static_cast<LONG>(kStripStyles)) |
                    static_cast<LONG>(WS_POPUP | WS_VISIBLE | WS_CLIPSIBLINGS | WS_CLIPCHILDREN);
    if (newStyle != style) {
        SetWindowLongW(hwnd, GWL_STYLE, newStyle);
    }

    LONG exStyle = GetWindowLongW(hwnd, GWL_EXSTYLE);
    LONG newExStyle = exStyle & ~static_cast<LONG>(kStripExStyles);
    if (newExStyle != exStyle) {
        SetWindowLongW(hwnd, GWL_EXSTYLE, newExStyle);
    }

    RECT rc{};
    if (GetMonitorRectForWindow(hwnd, &rc)) {
        auto fnSetPos = Real_SetWindowPos ? Real_SetWindowPos : &SetWindowPos;
        fnSetPos(hwnd, HWND_TOP, rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top,
                 SWP_FRAMECHANGED | SWP_NOOWNERZORDER | SWP_SHOWWINDOW);
    }

    g_inWindowFix = false;
}

void InstallHooks(HMODULE exeModule) {
    Memory::HookIAT(exeModule, "USER32.dll", "CreateWindowExA",
                    reinterpret_cast<void*>(&Hooked_CreateWindowExA),
                    reinterpret_cast<void**>(&Real_CreateWindowExA));
    Memory::HookIAT(exeModule, "USER32.dll", "SetWindowPos",
                    reinterpret_cast<void*>(&Hooked_SetWindowPos),
                    reinterpret_cast<void**>(&Real_SetWindowPos));
    Memory::HookIAT(exeModule, "USER32.dll", "AdjustWindowRect",
                    reinterpret_cast<void*>(&Hooked_AdjustWindowRect),
                    reinterpret_cast<void**>(&Real_AdjustWindowRect));
}

void ApplyEngineFocusPatches(HMODULE exeModule) {
    if (!exeModule) {
        return;
    }

    // AoB 1: Regained focus handler -> skips ReinitRenderer() in borderless windowed mode
    // 0047C5FC: A1 ? ? ? ? 85 C0 75 34 68 ? ? ? ? FF 15 ? ? ? ? E8 ? ? ? ? 85 C0 74 20
    const uintptr_t regainAddr = Memory::FindPattern(
        exeModule,
        "A1 ? ? ? ? 85 C0 75 34 68 ? ? ? ? FF 15 ? ? ? ? E8 ? ? ? ? 85 C0 74 20");
    if (regainAddr) {
        const auto* bytes = reinterpret_cast<const uint8_t*>(regainAddr);
        if (bytes[7] == 0x75 && bytes[8] == 0x34) {
            if (Memory::WriteValue<uint8_t>(regainAddr + 7, 0xEB)) {
                Logger::Info("Patched Alt+Tab RegainedFocus at 0x%p (jne -> jmp, ReinitRenderer skipped).",
                             reinterpret_cast<void*>(regainAddr + 7));
            } else {
                Logger::Error("Failed to write Alt+Tab RegainedFocus patch at 0x%p.",
                              reinterpret_cast<void*>(regainAddr + 7));
            }
        } else {
            Logger::Warn("Alt+Tab RegainedFocus bytes mismatch at 0x%p (got %02X %02X).",
                         reinterpret_cast<void*>(regainAddr), bytes[7], bytes[8]);
        }
    } else {
        Logger::Warn("Alt+Tab RegainedFocus AoB pattern not found.");
    }

    // AoB 2: Losing focus handler -> NOPs ShutdownRenderer() call in borderless windowed mode
    // 0047C6B5: 68 ? ? ? ? FF 15 ? ? ? ? E8 ? ? ? ? A1 ? ? ? ? 85 C0 75 1B
    const uintptr_t loseAddr = Memory::FindPattern(
        exeModule,
        "68 ? ? ? ? FF 15 ? ? ? ? E8 ? ? ? ? A1 ? ? ? ? 85 C0 75 1B");
    if (loseAddr) {
        const auto* bytes = reinterpret_cast<const uint8_t*>(loseAddr);
        if (bytes[11] == 0xE8) {
            constexpr uint8_t kNops[5] = {0x90, 0x90, 0x90, 0x90, 0x90};
            if (Memory::PatchBytes(loseAddr + 11, kNops, sizeof(kNops))) {
                Logger::Info("Patched Alt+Tab LosingFocus at 0x%p (NOP ShutdownRenderer).",
                             reinterpret_cast<void*>(loseAddr + 11));
            } else {
                Logger::Error("Failed to write Alt+Tab LosingFocus patch at 0x%p.",
                              reinterpret_cast<void*>(loseAddr + 11));
            }
        } else {
            Logger::Warn("Alt+Tab LosingFocus byte mismatch at 0x%p (got %02X).",
                         reinterpret_cast<void*>(loseAddr), bytes[11]);
        }
    } else {
        Logger::Warn("Alt+Tab LosingFocus AoB pattern not found.");
    }

    // AoB 3: Force native Windowed mode inside engine renderer init/reset (00506B49)
    // 8B 0D [g_CV_Windowed] | 85 C9 | A3 ... | A1 ... | 0F 95 C3 (setne bl) | 85 C0 | 88 5C 24 10
    const uintptr_t forceWinAddr = Memory::FindPattern(
        exeModule,
        "8B 0D ? ? ? ? 85 C9 A3 ? ? ? ? A1 ? ? ? ? 0F 95 C3 85 C0 88 5C 24 10");
    if (forceWinAddr) {
        const auto* bytes = reinterpret_cast<const uint8_t*>(forceWinAddr);
        if (bytes[18] == 0x0F && bytes[19] == 0x95 && bytes[20] == 0xC3) {
            constexpr uint8_t kMovBl1Nop[3] = {0xB3, 0x01, 0x90};
            if (Memory::PatchBytes(forceWinAddr + 18, kMovBl1Nop, sizeof(kMovBl1Nop))) {
                const uint32_t cvarAddr = *reinterpret_cast<const uint32_t*>(forceWinAddr + 2);
                if (cvarAddr) {
                    *reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(cvarAddr)) = 1;
                }
                Logger::Info("Patched Engine ForceWindowed at 0x%p (setne bl -> mov bl, 1; g_CV_Windowed=0x%08X).",
                             reinterpret_cast<void*>(forceWinAddr + 18), cvarAddr);
            } else {
                Logger::Error("Failed to write Engine ForceWindowed patch at 0x%p.",
                              reinterpret_cast<void*>(forceWinAddr + 18));
            }
        } else {
            Logger::Warn("Engine ForceWindowed bytes mismatch at 0x%p (got %02X %02X %02X).",
                         reinterpret_cast<void*>(forceWinAddr), bytes[18], bytes[19], bytes[20]);
        }
    } else {
        Logger::Warn("Engine ForceWindowed AoB pattern not found.");
    }
}

} // namespace CondemnedFix::WindowFix
