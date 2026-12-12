#include "qol_fix.h"
#include "config.h"
#include "logger.h"
#include "memory.h"

#include <algorithm>
#include <cstdint>
#include <string>

namespace CondemnedFix::QoLFix {

void ApplyExePatches(HMODULE exeModule) {
    if (!exeModule) {
        return;
    }

    const int afCfg = Config::Get().anisotropicFiltering;
    if (afCfg >= 2) {
        const uint32_t af = static_cast<uint32_t>(std::clamp(afCfg, 2, 16));
        // Condemned.exe 0x507DD1: mov eax, [g_CV_Anisotropic] ... clamp against MaxAnisotropy
        const uintptr_t addr = Memory::FindPattern(
            exeModule,
            "A1 ? ? ? ? 85 C0 74 37 83 F8 02 7D 05 B8 02 00 00 00 8B 1D ? ? ? ? 3B D8 7C 02 8B D8");
        if (addr) {
            const auto* bytes = reinterpret_cast<const uint8_t*>(addr);
            if (bytes[0] == 0xA1) {
                const uint8_t patch[5] = {
                    0xB8,
                    static_cast<uint8_t>(af & 0xFF),
                    static_cast<uint8_t>((af >> 8) & 0xFF),
                    static_cast<uint8_t>((af >> 16) & 0xFF),
                    static_cast<uint8_t>((af >> 24) & 0xFF)
                };
                if (Memory::PatchBytes(addr, patch, sizeof(patch))) {
                    Logger::Info("Patched AnisotropicFiltering at 0x%p -> %ux (clamped to GPU MaxAnisotropy).",
                                 reinterpret_cast<void*>(addr), af);
                } else {
                    Logger::Error("Failed to patch AnisotropicFiltering at 0x%p.",
                                  reinterpret_cast<void*>(addr));
                }
            } else {
                Logger::Warn("AnisotropicFiltering opcode mismatch at 0x%p (got 0x%02X).",
                             reinterpret_cast<void*>(addr), bytes[0]);
            }
        } else {
            Logger::Warn("AnisotropicFiltering AoB pattern not found.");
        }
    }

    const int msaaCfg = Config::Get().msaa;
    if (msaaCfg >= 2) {
        const uint32_t samples = static_cast<uint32_t>(std::clamp(msaaCfg, 2, 8));
        // Condemned.exe 0x507A08: FillPresentationParameters MSAA & SwapEffect setup
        const uintptr_t addr = Memory::FindPattern(
            exeModule,
            "8A 4C 24 1C 84 C9 57 C7 44 24 10 01 00 00 00 BA 03 00 00 00 74 04 89 54 24 10 A1 ? ? ? ? 85 C0");
        if (addr) {
            const auto* b = reinterpret_cast<const uint8_t*>(addr);
            if (b[20] == 0x74 && b[21] == 0x04 &&
                b[55] == 0x75 && b[56] == 0x0F &&
                b[57] == 0xA1 && b[65] == 0xE8) {
                const uint32_t cvarAddr = *reinterpret_cast<const uint32_t*>(addr + 58);
                if (cvarAddr) {
                    *reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(cvarAddr)) = samples;
                }

                const uint8_t kJmpDiscard = 0xEB;
                constexpr uint8_t kTwoNops[2] = {0x90, 0x90};
                const uint8_t movEaxSamples[5] = {
                    0xB8,
                    static_cast<uint8_t>(samples & 0xFF),
                    static_cast<uint8_t>((samples >> 8) & 0xFF),
                    static_cast<uint8_t>((samples >> 16) & 0xFF),
                    static_cast<uint8_t>((samples >> 24) & 0xFF)
                };

                const bool okSwap = Memory::WriteValue<uint8_t>(addr + 20, kJmpDiscard);
                const bool okWin = Memory::PatchBytes(addr + 55, kTwoNops, sizeof(kTwoNops));
                const bool okSamples = Memory::PatchBytes(addr + 57, movEaxSamples, sizeof(movEaxSamples));

                bool borderlessMsPatched = false;
                if (Config::Get().borderlessWindowed) {
                    const int32_t rel = *reinterpret_cast<const int32_t*>(addr + 66);
                    const uintptr_t msCheckFn = (addr + 65) + 5 + static_cast<intptr_t>(rel);
                    const auto* fnBytes = reinterpret_cast<const uint8_t*>(msCheckFn);
                    if (fnBytes[0x2A] == 0x6A && fnBytes[0x2B] == 0x00 &&
                        fnBytes[0x2C] == 0x56 && fnBytes[0x2D] == 0x6A &&
                        fnBytes[0x2E] == 0x00 && fnBytes[0x2F] == 0x52) {
                        borderlessMsPatched = Memory::WriteValue<uint8_t>(msCheckFn + 0x2E, 0x01);
                    } else {
                        Logger::Warn("GetSupportedMultiSampleType bytes mismatch at 0x%p.",
                                     reinterpret_cast<void*>(msCheckFn));
                    }
                }

                if (okSwap && okWin && okSamples) {
                    Logger::Info("Patched Hardware MSAA at 0x%p -> %ux (SwapEffect=DISCARD, BorderlessMS=%d).",
                                 reinterpret_cast<void*>(addr), samples, borderlessMsPatched ? 1 : 0);
                } else {
                    Logger::Error("Failed to patch Hardware MSAA at 0x%p (%d, %d, %d).",
                                  reinterpret_cast<void*>(addr), okSwap, okWin, okSamples);
                }
            } else {
                Logger::Warn("FillPP_MSAA bytes mismatch at 0x%p ([20]=%02X %02X, [55]=%02X %02X, [57]=%02X, [65]=%02X).",
                             reinterpret_cast<void*>(addr), b[20], b[21], b[55], b[56], b[57], b[65]);
            }
        } else {
            Logger::Warn("FillPP_MSAA AoB pattern not found.");
        }
    }
}

void ApplyGameClientPatches(HMODULE gameClientModule) {
    if (!gameClientModule) {
        return;
    }

    if (Config::Get().skipIntro) {
        // GameClient.dll 0x1006BC4B: SplashMovies playback loop check
        // 8A 4C 24 18 | 84 C9 | 89 44 24 10 | 75 68 (jne +0x68) | 39 86 34 39 00 00 | 7D 60
        const uintptr_t addr = Memory::FindPattern(
            gameClientModule,
            "8A 4C 24 18 84 C9 89 44 24 10 75 68 39 86 34 39 00 00 7D 60");
        if (addr) {
            const auto* bytes = reinterpret_cast<const uint8_t*>(addr);
            if (bytes[10] == 0x75 && bytes[11] == 0x68) {
                if (Memory::WriteValue<uint8_t>(addr + 10, 0xEB)) {
                    Logger::Info("Patched GameClient SplashMovies at 0x%p (SkipIntro active).",
                                 reinterpret_cast<void*>(addr + 10));
                } else {
                    Logger::Error("Failed to patch GameClient SplashMovies at 0x%p.",
                                  reinterpret_cast<void*>(addr + 10));
                }
            } else {
                Logger::Warn("GameClient SplashMovies branch mismatch at 0x%p (%02X %02X).",
                             reinterpret_cast<void*>(addr), bytes[10], bytes[11]);
            }
        } else {
            Logger::Warn("GameClient SplashMovies AoB pattern not found.");
        }
    }
}

void OnSoundDriverLoaded() {
    const std::wstring& baseDir = Config::GetBaseDir();
    const bool hasDsound = GetFileAttributesW((baseDir + L"\\dsound.dll").c_str()) != INVALID_FILE_ATTRIBUTES;
    const bool hasDsoal = GetFileAttributesW((baseDir + L"\\dsoal-aldrv.dll").c_str()) != INVALID_FILE_ATTRIBUTES;

    if (hasDsound && hasDsoal) {
        Logger::Info("Audio subsystem: DSOAL / OpenAL Soft wrapper detected (hardware EAX 3D audio enabled).");
    } else if (hasDsound) {
        Logger::Info("Audio subsystem: Custom dsound.dll wrapper detected.");
    } else {
        Logger::Info("Audio subsystem: Native DirectSound/EAX (optional DSOAL + OpenAL Soft supported for EAX 4.0).");
    }
}

} // namespace CondemnedFix::QoLFix
