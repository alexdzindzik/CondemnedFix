#include "display_fix.h"
#include "config.h"
#include "logger.h"
#include "memory.h"
#include "window_fix.h"

#include <algorithm>
#include <cstdint>
#include <mutex>

namespace CondemnedFix::DisplayFix {

namespace {

using PFN_InitRenderer = uint32_t(__cdecl*)(void* pRMode);

PFN_InitRenderer Real_InitRenderer = nullptr;
void* Real_FillStartupRMode = nullptr;
uint32_t* g_pScreenWidth = nullptr;
uint32_t* g_pScreenHeight = nullptr;

std::mutex g_mutex;
HMODULE g_gameClientModule = nullptr;
uintptr_t g_aspectRectAddr = 0;
bool g_fovPatched = false;

bool g_overrideResolution = false;
uint32_t g_activeW = 640;
uint32_t g_activeH = 480;

void ApplyAspectRatioPatchLocked() {
    if (!Config::Get().fixAspectRatio || !g_gameClientModule) {
        return;
    }

    if (!g_aspectRectAddr) {
        // GameClient.dll GetAspectRect (0x1006D5C0)
        // 83 EC 08 8B 0D ? ? ? ? 85 C9 C7 44 24 04 00 00 10 3F C7 04 24 39 8E E3 3F 74 1E
        const uintptr_t addr = Memory::FindPattern(
            g_gameClientModule,
            "83 EC 08 8B 0D ? ? ? ? 85 C9 C7 44 24 04 00 00 10 3F C7 04 24 39 8E E3 3F 74 1E");
        if (!addr) {
            Logger::Warn("GameClient GetAspectRect AoB pattern not found.");
            return;
        }
        const auto* b = reinterpret_cast<const uint8_t*>(addr);
        if (b[26] != 0x74 || b[27] != 0x1E) {
            Logger::Warn("GameClient GetAspectRect branch bytes mismatch at 0x%p (%02X %02X).",
                         reinterpret_cast<void*>(addr), b[26], b[27]);
            return;
        }
        g_aspectRectAddr = addr;
    }

    const uint32_t w = (g_activeW >= 320) ? g_activeW : 640;
    const uint32_t h = (g_activeH >= 240) ? g_activeH : 480;
    const float aspect = static_cast<float>(w) / static_cast<float>(h);
    const float invAspect = static_cast<float>(h) / static_cast<float>(w);

    constexpr uint8_t kJmpToUseAspect[2] = {0xEB, 0x2D}; // jmp 1006D609 (bypass 4:3 fallback)
    const bool okInv = Memory::WriteValue<float>(g_aspectRectAddr + 15, invAspect);
    const bool okAsp = Memory::WriteValue<float>(g_aspectRectAddr + 22, aspect);
    const bool okJmp = Memory::PatchBytes(g_aspectRectAddr + 26, kJmpToUseAspect, sizeof(kJmpToUseAspect));

    if (okInv && okAsp && okJmp) {
        Logger::Info("Patched GameClient GetAspectRect at 0x%p (aspect=%.4f, inv=%.4f for %ux%u).",
                     reinterpret_cast<void*>(g_aspectRectAddr), aspect, invAspect, w, h);
    } else {
        Logger::Error("Failed to patch GameClient GetAspectRect at 0x%p.",
                      reinterpret_cast<void*>(g_aspectRectAddr));
    }
}

void ApplyFovPatchLocked() {
    const float fovY = Config::Get().fovY;
    if (fovY <= 0.0f || !g_gameClientModule || g_fovPatched) {
        return;
    }

    // GameClient.dll DefaultFovY push 4280BB9Eh (64.36644 deg) at 0x10095BAD
    const uintptr_t addr = Memory::FindPattern(
        g_gameClientModule,
        "8B 07 68 9E BB 80 42 68 ? ? ? ? 8B CF FF 90 04 01 00 00");
    if (!addr) {
        Logger::Warn("GameClient DefaultFovY AoB pattern not found.");
        return;
    }
    const auto* b = reinterpret_cast<const uint8_t*>(addr);
    if (b[2] != 0x68) {
        Logger::Warn("GameClient DefaultFovY opcode mismatch at 0x%p (got 0x%02X).",
                     reinterpret_cast<void*>(addr), b[2]);
        return;
    }

    if (Memory::WriteValue<float>(addr + 3, fovY)) {
        g_fovPatched = true;
        Logger::Info("Patched GameClient DefaultFovY at 0x%p (64.37 -> %.2f deg).",
                     reinterpret_cast<void*>(addr + 3), fovY);
    } else {
        Logger::Error("Failed to patch GameClient DefaultFovY at 0x%p.",
                      reinterpret_cast<void*>(addr + 3));
    }
}

void __cdecl OverrideRModeResolution(void* pRMode, const char* tag) {
    if (!pRMode) {
        return;
    }

    auto* widthPtr = reinterpret_cast<uint32_t*>(reinterpret_cast<uintptr_t>(pRMode) + 0x84);
    auto* heightPtr = reinterpret_cast<uint32_t*>(reinterpret_cast<uintptr_t>(pRMode) + 0x88);
    auto* bppPtr = reinterpret_cast<uint32_t*>(reinterpret_cast<uintptr_t>(pRMode) + 0x8C);

    const uint32_t origW = *widthPtr;
    const uint32_t origH = *heightPtr;
    const uint32_t origBpp = *bppPtr;

    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_overrideResolution) {
        *widthPtr = g_activeW;
        *heightPtr = g_activeH;
        *bppPtr = 32;
        if (g_pScreenWidth) {
            *g_pScreenWidth = g_activeW;
        }
        if (g_pScreenHeight) {
            *g_pScreenHeight = g_activeH;
        }
        Logger::Info("%s resolution override: %ux%u@%u -> %ux%u@32",
                     tag, origW, origH, origBpp, g_activeW, g_activeH);
    } else {
        if (origW >= 320 && origH >= 240) {
            g_activeW = origW;
            g_activeH = origH;
            ApplyAspectRatioPatchLocked();
        }
        Logger::Info("%s using game resolution: %ux%u@%u", tag, origW, origH, origBpp);
    }
}

void __cdecl OverrideEarlyRMode(void* pRMode) {
    OverrideRModeResolution(pRMode, "EarlyFillRMode");
}

__declspec(naked) void Hooked_FillStartupRMode_Thunk() {
    __asm {
        push eax
        call dword ptr [Real_FillStartupRMode]
        call OverrideEarlyRMode
        pop eax
        ret
    }
}

uint32_t __cdecl Hooked_InitRenderer(void* pRMode) {
    OverrideRModeResolution(pRMode, "InitRenderer");
    return Real_InitRenderer(pRMode);
}

} // namespace

void InstallExeHooks(HMODULE exeModule) {
    if (!exeModule) {
        return;
    }

    const auto& cfg = Config::Get();
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (cfg.width >= 0 && cfg.height >= 0) {
            RECT monRc{};
            WindowFix::GetMonitorRectForWindow(nullptr, &monRc);
            const uint32_t monW = static_cast<uint32_t>(std::max<LONG>(640, monRc.right - monRc.left));
            const uint32_t monH = static_cast<uint32_t>(std::max<LONG>(480, monRc.bottom - monRc.top));

            g_activeW = (cfg.width > 0) ? static_cast<uint32_t>(std::max(640, cfg.width)) : monW;
            g_activeH = (cfg.height > 0) ? static_cast<uint32_t>(std::max(480, cfg.height)) : monH;
            g_overrideResolution = true;
            Logger::Info("Display target resolution: %ux%u (native monitor: %ux%u).",
                         g_activeW, g_activeH, monW, monH);
        } else {
            g_overrideResolution = false;
            Logger::Info("Display resolution override disabled (using settings.cfg).");
        }
    }

    // Locate ScreenWidth / ScreenHeight cvar addresses via StartupRMode (0x40DA2F)
    const uintptr_t rmodeAddr = Memory::FindPattern(
        exeModule,
        "A1 ? ? ? ? 89 86 84 00 00 00 8B 0D ? ? ? ? 89 8E 88 00 00 00 8B 15 ? ? ? ?");
    if (rmodeAddr) {
        g_pScreenWidth = reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(*reinterpret_cast<const uint32_t*>(rmodeAddr + 1)));
        g_pScreenHeight = reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(*reinterpret_cast<const uint32_t*>(rmodeAddr + 13)));
        Logger::Info("Located ScreenWidth=0x%p, ScreenHeight=0x%p.",
                     static_cast<void*>(g_pScreenWidth), static_cast<void*>(g_pScreenHeight));
        if (g_overrideResolution) {
            if (g_pScreenWidth) *g_pScreenWidth = g_activeW;
            if (g_pScreenHeight) *g_pScreenHeight = g_activeH;
        }
    } else {
        Logger::Warn("StartupRMode AoB pattern not found.");
    }

    // Hook InitRenderer(RMode*) call inside InitStartupRenderer (0x40DED0)
    const uintptr_t initStartup = Memory::FindPattern(
        exeModule,
        "81 EC 94 00 00 00 8D 04 24 E8 ? ? ? ? 8D 04 24 50 E8 ? ? ? ? 81 C4 98 00 00 00 C3");
    if (initStartup) {
        const uintptr_t callSite = initStartup + 18;
        if (*reinterpret_cast<const uint8_t*>(callSite) == 0xE8) {
            const int32_t origRel = *reinterpret_cast<const int32_t*>(callSite + 1);
            const uintptr_t targetFn = callSite + 5 + static_cast<intptr_t>(origRel);
            Real_InitRenderer = reinterpret_cast<PFN_InitRenderer>(targetFn);

            const intptr_t newRel = reinterpret_cast<intptr_t>(&Hooked_InitRenderer) - static_cast<intptr_t>(callSite + 5);
            if (Memory::WriteValue<int32_t>(callSite + 1, static_cast<int32_t>(newRel))) {
                Logger::Info("Hooked InitStartupRenderer call site at 0x%p -> 0x%p (Real=0x%p).",
                             reinterpret_cast<void*>(callSite),
                             reinterpret_cast<void*>(&Hooked_InitRenderer),
                             reinterpret_cast<void*>(targetFn));
            } else {
                Logger::Error("Failed to patch InitStartupRenderer call site at 0x%p.",
                              reinterpret_cast<void*>(callSite));
            }
        } else {
            Logger::Warn("InitStartupRenderer expected 0xE8 at 0x%p.", reinterpret_cast<void*>(callSite));
        }
    } else {
        Logger::Warn("InitStartupRenderer AoB pattern not found.");
    }

    // Hook EarlyFillRMode (0x40E8C5): runs before GameClient::OnEngineInitialized
    const uintptr_t earlyFill = Memory::FindPattern(
        exeModule,
        "8D 44 24 70 E8 ? ? ? ? 8B 0D ? ? ? ? 8B 11 81 C3 88 00 00 00 53 8D 44 24 74 50 FF 52 14");
    if (earlyFill) {
        const uintptr_t callSite = earlyFill + 4;
        if (*reinterpret_cast<const uint8_t*>(callSite) == 0xE8) {
            const int32_t origRel = *reinterpret_cast<const int32_t*>(callSite + 1);
            const uintptr_t targetFn = callSite + 5 + static_cast<intptr_t>(origRel);
            Real_FillStartupRMode = reinterpret_cast<void*>(targetFn);

            const intptr_t newRel = reinterpret_cast<intptr_t>(&Hooked_FillStartupRMode_Thunk) - static_cast<intptr_t>(callSite + 5);
            if (Memory::WriteValue<int32_t>(callSite + 1, static_cast<int32_t>(newRel))) {
                Logger::Info("Hooked EarlyFillRMode call site at 0x%p -> 0x%p (Real=0x%p).",
                             reinterpret_cast<void*>(callSite),
                             reinterpret_cast<void*>(&Hooked_FillStartupRMode_Thunk),
                             reinterpret_cast<void*>(targetFn));
            } else {
                Logger::Error("Failed to patch EarlyFillRMode call site at 0x%p.",
                              reinterpret_cast<void*>(callSite));
            }
        } else {
            Logger::Warn("EarlyFillRMode expected 0xE8 at 0x%p.", reinterpret_cast<void*>(callSite));
        }
    } else {
        Logger::Warn("EarlyFillRMode AoB pattern not found.");
    }

    // Hook SetRenderMode (0x40A736): two InitRenderer(RMode*) call sites (+20 and +41)
    const uintptr_t setMode = Memory::FindPattern(
        exeModule,
        "8B 45 08 B9 25 00 00 00 BE ? ? ? ? 8D 7C 24 08 50 F3 A5 E8 ? ? ? ? 83 C4 04");
    if (setMode) {
        const uintptr_t cs1 = setMode + 20;
        const uintptr_t cs2 = setMode + 41;
        if (*reinterpret_cast<const uint8_t*>(cs1) == 0xE8 && *reinterpret_cast<const uint8_t*>(cs2) == 0xE8) {
            const int32_t rel1 = *reinterpret_cast<const int32_t*>(cs1 + 1);
            const int32_t rel2 = *reinterpret_cast<const int32_t*>(cs2 + 1);
            const uintptr_t tgt1 = cs1 + 5 + static_cast<intptr_t>(rel1);
            const uintptr_t tgt2 = cs2 + 5 + static_cast<intptr_t>(rel2);

            if (!Real_InitRenderer) {
                Real_InitRenderer = reinterpret_cast<PFN_InitRenderer>(tgt1);
            }
            if (tgt1 == reinterpret_cast<uintptr_t>(Real_InitRenderer) && tgt2 == tgt1) {
                const intptr_t nrel1 = reinterpret_cast<intptr_t>(&Hooked_InitRenderer) - static_cast<intptr_t>(cs1 + 5);
                const intptr_t nrel2 = reinterpret_cast<intptr_t>(&Hooked_InitRenderer) - static_cast<intptr_t>(cs2 + 5);
                const bool ok1 = Memory::WriteValue<int32_t>(cs1 + 1, static_cast<int32_t>(nrel1));
                const bool ok2 = Memory::WriteValue<int32_t>(cs2 + 1, static_cast<int32_t>(nrel2));
                if (ok1 && ok2) {
                    Logger::Info("Hooked SetRenderMode call sites at 0x%p and 0x%p -> 0x%p.",
                                 reinterpret_cast<void*>(cs1),
                                 reinterpret_cast<void*>(cs2),
                                 reinterpret_cast<void*>(&Hooked_InitRenderer));
                } else {
                    Logger::Error("Failed to patch SetRenderMode call sites (%d, %d).", ok1, ok2);
                }
            } else {
                Logger::Warn("SetRenderMode targets mismatch (0x%p, 0x%p vs 0x%p).",
                             reinterpret_cast<void*>(tgt1), reinterpret_cast<void*>(tgt2),
                             reinterpret_cast<void*>(Real_InitRenderer));
            }
        } else {
            Logger::Warn("SetRenderMode expected 0xE8 at +20 and +41 (0x%p).", reinterpret_cast<void*>(setMode));
        }
    } else {
        Logger::Warn("SetRenderMode AoB pattern not found.");
    }
}

void OnGameClientLoaded(HMODULE gameClientModule) {
    if (!gameClientModule) {
        return;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_gameClientModule != gameClientModule) {
        g_gameClientModule = gameClientModule;
        g_aspectRectAddr = 0;
        g_fovPatched = false;
    }
    ApplyAspectRatioPatchLocked();
    ApplyFovPatchLocked();
}

} // namespace CondemnedFix::DisplayFix
