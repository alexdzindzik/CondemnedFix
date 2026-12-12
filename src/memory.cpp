#include "memory.h"
#include "logger.h"

#include <algorithm>
#include <cstring>
#include <cwctype>
#include <mutex>
#include <vector>

namespace CondemnedFix::Memory {

namespace {

struct PatternByte {
    uint8_t value;
    bool wildcard;
};

std::vector<PatternByte> ParsePattern(const char* pattern) {
    std::vector<PatternByte> result;
    if (!pattern) {
        return result;
    }

    const char* p = pattern;
    while (*p) {
        while (*p == ' ' || *p == '\t') {
            ++p;
        }
        if (!*p) {
            break;
        }
        if (*p == '?') {
            result.push_back({0, true});
            ++p;
            if (*p == '?') {
                ++p;
            }
        } else {
            char* end = nullptr;
            unsigned long val = std::strtoul(p, &end, 16);
            if (end == p) {
                break;
            }
            result.push_back({static_cast<uint8_t>(val & 0xFF), false});
            p = end;
        }
    }
    return result;
}

int CompareInsensitive(const char* a, const char* b) {
    return _stricmp(a, b);
}

// ntdll LdrRegisterDllNotification structures
struct UNICODE_STRING_LDR {
    USHORT Length;
    USHORT MaximumLength;
    PWSTR Buffer;
};

struct LDR_DLL_LOADED_NOTIFICATION_DATA {
    ULONG Flags;
    const UNICODE_STRING_LDR* FullDllName;
    const UNICODE_STRING_LDR* BaseDllName;
    PVOID DllBase;
    ULONG SizeOfImage;
};

struct LDR_DLL_UNLOADED_NOTIFICATION_DATA {
    ULONG Flags;
    const UNICODE_STRING_LDR* FullDllName;
    const UNICODE_STRING_LDR* BaseDllName;
    PVOID DllBase;
    ULONG SizeOfImage;
};

union LDR_DLL_NOTIFICATION_DATA {
    LDR_DLL_LOADED_NOTIFICATION_DATA Loaded;
    LDR_DLL_UNLOADED_NOTIFICATION_DATA Unloaded;
};

constexpr ULONG LDR_DLL_NOTIFICATION_REASON_LOADED = 1;

using PLDR_DLL_NOTIFICATION_FUNCTION = VOID(CALLBACK*)(ULONG NotificationReason, const LDR_DLL_NOTIFICATION_DATA* NotificationData, PVOID Context);
using PFN_LdrRegisterDllNotification = LONG(NTAPI*)(ULONG Flags, PLDR_DLL_NOTIFICATION_FUNCTION NotificationFunction, PVOID Context, PVOID* Cookie);
using PFN_LdrUnregisterDllNotification = LONG(NTAPI*)(PVOID Cookie);

std::mutex g_observerMutex;
DllLoadCallback g_dllCallback;
PVOID g_ldrCookie = nullptr;

VOID CALLBACK OnLdrDllNotification(ULONG reason, const LDR_DLL_NOTIFICATION_DATA* data, PVOID /*context*/) {
    if (reason != LDR_DLL_NOTIFICATION_REASON_LOADED || !data) {
        return;
    }

    const auto& loaded = data->Loaded;
    if (!loaded.BaseDllName || !loaded.BaseDllName->Buffer || loaded.BaseDllName->Length == 0) {
        return;
    }

    std::wstring baseName(loaded.BaseDllName->Buffer, loaded.BaseDllName->Length / sizeof(wchar_t));
    DllLoadCallback cbCopy;
    {
        std::lock_guard<std::mutex> lock(g_observerMutex);
        cbCopy = g_dllCallback;
    }
    if (cbCopy) {
        cbCopy(baseName, reinterpret_cast<HMODULE>(loaded.DllBase), loaded.SizeOfImage);
    }
}

} // namespace

size_t GetModuleImageSize(HMODULE module) {
    if (!module) {
        return 0;
    }
    auto base = reinterpret_cast<const uint8_t*>(module);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
        return 0;
    }
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) {
        return 0;
    }
    return nt->OptionalHeader.SizeOfImage;
}

uintptr_t FindPattern(uintptr_t start, size_t size, const char* pattern) {
    auto bytes = ParsePattern(pattern);
    if (bytes.empty() || size < bytes.size() || start == 0) {
        return 0;
    }

    const auto* mem = reinterpret_cast<const uint8_t*>(start);
    const size_t limit = size - bytes.size();
    const size_t patLen = bytes.size();

    for (size_t i = 0; i <= limit; ++i) {
        bool matched = true;
        for (size_t j = 0; j < patLen; ++j) {
            if (!bytes[j].wildcard && mem[i + j] != bytes[j].value) {
                matched = false;
                break;
            }
        }
        if (matched) {
            return start + i;
        }
    }
    return 0;
}

uintptr_t FindPattern(HMODULE module, const char* pattern) {
    size_t imgSize = GetModuleImageSize(module);
    if (imgSize == 0) {
        return 0;
    }
    return FindPattern(reinterpret_cast<uintptr_t>(module), imgSize, pattern);
}

bool PatchBytes(uintptr_t address, const void* bytes, size_t size) {
    if (!address || !bytes || size == 0) {
        return false;
    }
    DWORD oldProtect = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(address), size, PAGE_EXECUTE_READWRITE, &oldProtect)) {
        return false;
    }
    std::memcpy(reinterpret_cast<void*>(address), bytes, size);
    DWORD dummy = 0;
    VirtualProtect(reinterpret_cast<void*>(address), size, oldProtect, &dummy);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<const void*>(address), size);
    return true;
}

bool HookIAT(HMODULE targetModule, const char* importDll, const char* funcName, void* detour, void** originalOut) {
    if (!targetModule || !importDll || !funcName || !detour) {
        return false;
    }

    auto base = reinterpret_cast<uint8_t*>(targetModule);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
        return false;
    }
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) {
        return false;
    }

    const auto& impDir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (impDir.VirtualAddress == 0 || impDir.Size == 0) {
        return false;
    }

    const auto* desc = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + impDir.VirtualAddress);
    while (desc->Name != 0) {
        const char* dllName = reinterpret_cast<const char*>(base + desc->Name);
        if (CompareInsensitive(dllName, importDll) == 0) {
            auto* oft = reinterpret_cast<const IMAGE_THUNK_DATA*>(
                base + (desc->OriginalFirstThunk ? desc->OriginalFirstThunk : desc->FirstThunk));
            auto* ft = reinterpret_cast<IMAGE_THUNK_DATA*>(base + desc->FirstThunk);

            while (oft->u1.AddressOfData != 0) {
                if (!IMAGE_SNAP_BY_ORDINAL(oft->u1.Ordinal)) {
                    const auto* impByName = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + oft->u1.AddressOfData);
                    if (std::strcmp(reinterpret_cast<const char*>(impByName->Name), funcName) == 0) {
                        DWORD oldProtect = 0;
                        if (!VirtualProtect(&ft->u1.Function, sizeof(uintptr_t), PAGE_READWRITE, &oldProtect)) {
                            return false;
                        }
                        if (originalOut) {
                            *originalOut = reinterpret_cast<void*>(static_cast<uintptr_t>(ft->u1.Function));
                        }
                        ft->u1.Function = static_cast<DWORD>(reinterpret_cast<uintptr_t>(detour));
                        DWORD dummy = 0;
                        VirtualProtect(&ft->u1.Function, sizeof(uintptr_t), oldProtect, &dummy);
                        return true;
                    }
                }
                ++oft;
                ++ft;
            }
        }
        ++desc;
    }

    return false;
}

bool RegisterDllObserver(DllLoadCallback callback) {
    std::lock_guard<std::mutex> lock(g_observerMutex);
    g_dllCallback = std::move(callback);
    if (g_ldrCookie) {
        return true;
    }

    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (!ntdll) {
        return false;
    }
    auto pRegister = reinterpret_cast<PFN_LdrRegisterDllNotification>(
        GetProcAddress(ntdll, "LdrRegisterDllNotification"));
    if (!pRegister) {
        return false;
    }
    LONG status = pRegister(0, OnLdrDllNotification, nullptr, &g_ldrCookie);
    return status == 0;
}

void UnregisterDllObserver() {
    std::lock_guard<std::mutex> lock(g_observerMutex);
    if (g_ldrCookie) {
        HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        if (ntdll) {
            auto pUnregister = reinterpret_cast<PFN_LdrUnregisterDllNotification>(
                GetProcAddress(ntdll, "LdrUnregisterDllNotification"));
            if (pUnregister) {
                pUnregister(g_ldrCookie);
            }
        }
        g_ldrCookie = nullptr;
    }
    g_dllCallback = nullptr;
}

} // namespace CondemnedFix::Memory
