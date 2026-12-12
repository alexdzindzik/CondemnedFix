#include "xinput_fix.h"
#include "config.h"
#include "logger.h"
#include "window_fix.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <windows.h>

namespace CondemnedFix::XInputFix {

namespace {

// Minimal local XInput layout to avoid any static dependency on xinput.lib
struct XInputGamepad {
    WORD wButtons;
    BYTE bLeftTrigger;
    BYTE bRightTrigger;
    SHORT sThumbLX;
    SHORT sThumbLY;
    SHORT sThumbRX;
    SHORT sThumbRY;
};

struct XInputState {
    DWORD dwPacketNumber;
    XInputGamepad Gamepad;
};

constexpr WORD kBtnDpadUp = 0x0001;
constexpr WORD kBtnDpadDown = 0x0002;
constexpr WORD kBtnDpadLeft = 0x0004;
constexpr WORD kBtnDpadRight = 0x0008;
constexpr WORD kBtnStart = 0x0010;
constexpr WORD kBtnBack = 0x0020;
constexpr WORD kBtnLeftThumb = 0x0040;
constexpr WORD kBtnRightThumb = 0x0080;
constexpr WORD kBtnLeftShoulder = 0x0100;
constexpr WORD kBtnRightShoulder = 0x0200;
constexpr WORD kBtnA = 0x1000;
constexpr WORD kBtnB = 0x2000;
constexpr WORD kBtnX = 0x4000;
constexpr WORD kBtnY = 0x8000;

constexpr BYTE kTriggerThreshold = 30;
constexpr float kStickMoveThreshold = 0.35f;
constexpr float kBaseLookSpeed = 900.0f;

using PFN_XInputGetState = DWORD(WINAPI*)(DWORD, XInputState*);

HMODULE g_xinputDll = nullptr;
PFN_XInputGetState Real_XInputGetState = nullptr;
std::atomic<bool> g_active{false};

LARGE_INTEGER g_qpcFreq{};
LARGE_INTEGER g_lastPollTime{};

uint32_t g_heldMask = 0;
uint8_t g_heldMouseMask = 0;
float g_accumX = 0.0f;
float g_accumY = 0.0f;

struct KeyBinding {
    WORD vk;
    bool extended;
};

constexpr KeyBinding kKeyMap[] = {
    {'W', false},         // 0: Left stick up
    {'S', false},         // 1: Left stick down
    {'A', false},         // 2: Left stick left
    {'D', false},         // 3: Left stick right
    {VK_LSHIFT, false},   // 4: LS click (Sprint)
    {'C', false},         // 5: B (Crouch)
    {VK_SPACE, false},    // 6: RB (Kick)
    {'F', false},         // 7: LB (Flashlight)
    {'E', false},         // 8: A (Use / Pick up)
    {'R', false},         // 9: X (Reload / Check Ammo)
    {'T', false},         // 10: RS click (Forensic Tool)
    {VK_ESCAPE, false},   // 11: Start (Menu)
    {VK_TAB, false},      // 12: Back (Objectives)
    {VK_UP, true},        // 13: D-Pad Up
    {VK_DOWN, true},      // 14: D-Pad Down
    {VK_LEFT, true},      // 15: D-Pad Left
    {VK_RIGHT, true},     // 16: D-Pad Right
};

constexpr uint8_t kMouseLeftBit = 1u << 0;   // RT: Attack / Fire / Menu click
constexpr uint8_t kMouseRightBit = 1u << 1;  // LT: Block
constexpr uint8_t kMouseMiddleBit = 1u << 2; // Y: Taser

void SendKeyAction(const KeyBinding& kb, bool down) {
    INPUT input{};
    input.type = INPUT_KEYBOARD;
    input.ki.wVk = kb.vk;
    input.ki.wScan = static_cast<WORD>(MapVirtualKeyW(kb.vk, MAPVK_VK_TO_VSC));
    DWORD flags = KEYEVENTF_SCANCODE;
    if (kb.extended) {
        flags |= KEYEVENTF_EXTENDEDKEY;
    }
    if (!down) {
        flags |= KEYEVENTF_KEYUP;
    }
    input.ki.dwFlags = flags;
    SendInput(1, &input, sizeof(INPUT));
}

void SendMouseButton(DWORD flag) {
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = flag;
    SendInput(1, &input, sizeof(INPUT));
}

void ReleaseAllInputs() {
    if (g_heldMask != 0) {
        for (size_t i = 0; i < (sizeof(kKeyMap) / sizeof(kKeyMap[0])); ++i) {
            const uint32_t bit = 1u << i;
            if ((g_heldMask & bit) != 0) {
                SendKeyAction(kKeyMap[i], false);
            }
        }
        g_heldMask = 0;
    }

    if (g_heldMouseMask != 0) {
        if ((g_heldMouseMask & kMouseLeftBit) != 0) {
            SendMouseButton(MOUSEEVENTF_LEFTUP);
        }
        if ((g_heldMouseMask & kMouseRightBit) != 0) {
            SendMouseButton(MOUSEEVENTF_RIGHTUP);
        }
        if ((g_heldMouseMask & kMouseMiddleBit) != 0) {
            SendMouseButton(MOUSEEVENTF_MIDDLEUP);
        }
        g_heldMouseMask = 0;
    }

    g_accumX = 0.0f;
    g_accumY = 0.0f;
}

void ApplyRadialDeadzone(SHORT rawX, SHORT rawY, float deadzone, float* outX, float* outY) {
    const float fx = static_cast<float>(rawX) / 32767.0f;
    const float fy = static_cast<float>(rawY) / 32767.0f;
    const float mag = std::sqrt(fx * fx + fy * fy);
    if (mag <= deadzone || mag <= 1e-6f) {
        *outX = 0.0f;
        *outY = 0.0f;
        return;
    }

    const float clampedMag = (std::min)(mag, 1.0f);
    const float norm = (clampedMag - deadzone) / (1.0f - deadzone);
    const float scale = norm / mag;
    *outX = fx * scale;
    *outY = fy * scale;
}

} // namespace

void Init() {
    const auto& cfg = Config::Get();
    if (!cfg.enableXInput) {
        return;
    }

    constexpr const wchar_t* kCandidates[] = {
        L"xinput1_4.dll",
        L"xinput1_3.dll",
        L"xinput9_1_0.dll"
    };

    const char* loadedName = nullptr;
    constexpr const char* kCandidateNames[] = {
        "xinput1_4.dll",
        "xinput1_3.dll",
        "xinput9_1_0.dll"
    };

    for (size_t i = 0; i < (sizeof(kCandidates) / sizeof(kCandidates[0])); ++i) {
        HMODULE mod = LoadLibraryW(kCandidates[i]);
        if (mod) {
            auto fn = reinterpret_cast<PFN_XInputGetState>(GetProcAddress(mod, "XInputGetState"));
            if (fn) {
                g_xinputDll = mod;
                Real_XInputGetState = fn;
                loadedName = kCandidateNames[i];
                break;
            }
            FreeLibrary(mod);
        }
    }

    if (!Real_XInputGetState) {
        Logger::Warn("XInput gamepad support requested, but no xinput DLL could be loaded.");
        return;
    }

    QueryPerformanceFrequency(&g_qpcFreq);
    QueryPerformanceCounter(&g_lastPollTime);
    g_active.store(true, std::memory_order_release);

    Logger::Info("XInput gamepad support active (%s, Deadzone=%.2f, Sensitivity=%.2f, InvertY=%d).",
                 loadedName, cfg.xinputDeadzone, cfg.xinputLookSensitivity, cfg.xinputInvertY ? 1 : 0);
}

void Poll() {
    if (!g_active.load(std::memory_order_relaxed) || !Real_XInputGetState) {
        return;
    }

    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    float dt = 1.0f / 60.0f;
    if (g_qpcFreq.QuadPart > 0) {
        dt = static_cast<float>(now.QuadPart - g_lastPollTime.QuadPart) /
             static_cast<float>(g_qpcFreq.QuadPart);
    }
    g_lastPollTime = now;
    dt = std::clamp(dt, 0.001f, 0.05f);

    HWND gameHwnd = WindowFix::GetGameHwnd();
    if (!gameHwnd || GetForegroundWindow() != gameHwnd) {
        ReleaseAllInputs();
        return;
    }

    XInputState state{};
    if (Real_XInputGetState(0, &state) != ERROR_SUCCESS) {
        ReleaseAllInputs();
        return;
    }

    const auto& cfg = Config::Get();
    const XInputGamepad& gp = state.Gamepad;

    float lx = 0.0f;
    float ly = 0.0f;
    ApplyRadialDeadzone(gp.sThumbLX, gp.sThumbLY, cfg.xinputDeadzone, &lx, &ly);

    uint32_t newMask = 0;
    if (ly > kStickMoveThreshold)  newMask |= (1u << 0);
    if (ly < -kStickMoveThreshold) newMask |= (1u << 1);
    if (lx < -kStickMoveThreshold) newMask |= (1u << 2);
    if (lx > kStickMoveThreshold)  newMask |= (1u << 3);

    const WORD btns = gp.wButtons;
    if ((btns & kBtnLeftThumb) != 0)     newMask |= (1u << 4);
    if ((btns & kBtnB) != 0)             newMask |= (1u << 5);
    if ((btns & kBtnRightShoulder) != 0) newMask |= (1u << 6);
    if ((btns & kBtnLeftShoulder) != 0)  newMask |= (1u << 7);
    if ((btns & kBtnA) != 0)             newMask |= (1u << 8);
    if ((btns & kBtnX) != 0)             newMask |= (1u << 9);
    if ((btns & kBtnRightThumb) != 0)    newMask |= (1u << 10);
    if ((btns & kBtnStart) != 0)         newMask |= (1u << 11);
    if ((btns & kBtnBack) != 0)          newMask |= (1u << 12);
    if ((btns & kBtnDpadUp) != 0)        newMask |= (1u << 13);
    if ((btns & kBtnDpadDown) != 0)      newMask |= (1u << 14);
    if ((btns & kBtnDpadLeft) != 0)      newMask |= (1u << 15);
    if ((btns & kBtnDpadRight) != 0)     newMask |= (1u << 16);

    const uint32_t changed = g_heldMask ^ newMask;
    if (changed != 0) {
        for (size_t i = 0; i < (sizeof(kKeyMap) / sizeof(kKeyMap[0])); ++i) {
            const uint32_t bit = 1u << i;
            if ((changed & bit) != 0) {
                SendKeyAction(kKeyMap[i], (newMask & bit) != 0);
            }
        }
        g_heldMask = newMask;
    }

    uint8_t newMouseMask = 0;
    if (gp.bRightTrigger > kTriggerThreshold) newMouseMask |= kMouseLeftBit;
    if (gp.bLeftTrigger > kTriggerThreshold)  newMouseMask |= kMouseRightBit;
    if ((btns & kBtnY) != 0)                  newMouseMask |= kMouseMiddleBit;

    const uint8_t mouseChanged = g_heldMouseMask ^ newMouseMask;
    if ((mouseChanged & kMouseLeftBit) != 0) {
        SendMouseButton((newMouseMask & kMouseLeftBit) != 0 ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP);
    }
    if ((mouseChanged & kMouseRightBit) != 0) {
        SendMouseButton((newMouseMask & kMouseRightBit) != 0 ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP);
    }
    if ((mouseChanged & kMouseMiddleBit) != 0) {
        SendMouseButton((newMouseMask & kMouseMiddleBit) != 0 ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP);
    }
    g_heldMouseMask = newMouseMask;

    float rx = 0.0f;
    float ry = 0.0f;
    ApplyRadialDeadzone(gp.sThumbRX, gp.sThumbRY, cfg.xinputDeadzone, &rx, &ry);

    const float rMag = std::sqrt(rx * rx + ry * ry);
    if (rMag > 0.0f) {
        // Quadratic response curve for fine micro-aim + fast turn
        const float curve = rMag * rMag;
        const float dirX = rx / rMag;
        const float dirY = ry / rMag;
        const float speed = kBaseLookSpeed * cfg.xinputLookSensitivity * dt;

        g_accumX += dirX * curve * speed;
        g_accumY += (cfg.xinputInvertY ? dirY : -dirY) * curve * speed;

        const LONG ix = static_cast<LONG>(g_accumX);
        const LONG iy = static_cast<LONG>(g_accumY);
        if (ix != 0 || iy != 0) {
            g_accumX -= static_cast<float>(ix);
            g_accumY -= static_cast<float>(iy);

            INPUT mouseMove{};
            mouseMove.type = INPUT_MOUSE;
            mouseMove.mi.dx = ix;
            mouseMove.mi.dy = iy;
            mouseMove.mi.dwFlags = MOUSEEVENTF_MOVE;
            SendInput(1, &mouseMove, sizeof(INPUT));
        }
    } else {
        g_accumX = 0.0f;
        g_accumY = 0.0f;
    }
}

void Shutdown(bool processTerminating) {
    g_active.store(false, std::memory_order_release);
    if (!processTerminating) {
        ReleaseAllInputs();
        if (g_xinputDll) {
            FreeLibrary(g_xinputDll);
            g_xinputDll = nullptr;
        }
    }
    Real_XInputGetState = nullptr;
}

} // namespace CondemnedFix::XInputFix
