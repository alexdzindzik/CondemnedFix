#include "save_fix.h"
#include "config.h"
#include "logger.h"
#include "memory.h"

#include <atomic>
#include <mutex>
#include <string>

namespace CondemnedFix::SaveFix {

namespace {

constexpr int kCsidlCommonDocuments = 0x002E;
constexpr int kCsidlFlagMask = 0xFF00;

using PFN_SHGetFolderPathA = HRESULT(WINAPI*)(HWND, int, HANDLE, DWORD, LPSTR);
using PFN_SHGetFolderPathW = HRESULT(WINAPI*)(HWND, int, HANDLE, DWORD, LPWSTR);

std::mutex g_hookMutex;
PFN_SHGetFolderPathA Real_SHGetFolderPathA = nullptr;
std::atomic<bool> g_redirectLogged{false};

HMODULE GetShell32Module() {
    HMODULE mod = GetModuleHandleW(L"shell32.dll");
    if (!mod) {
        mod = LoadLibraryW(L"shell32.dll");
    }
    return mod;
}

PFN_SHGetFolderPathA ResolveRealSHGetFolderPathA() {
    HMODULE shell32 = GetShell32Module();
    if (!shell32) {
        return nullptr;
    }
    return reinterpret_cast<PFN_SHGetFolderPathA>(GetProcAddress(shell32, "SHGetFolderPathA"));
}

PFN_SHGetFolderPathW ResolveRealSHGetFolderPathW() {
    HMODULE shell32 = GetShell32Module();
    if (!shell32) {
        return nullptr;
    }
    return reinterpret_cast<PFN_SHGetFolderPathW>(GetProcAddress(shell32, "SHGetFolderPathW"));
}

bool EnsureDirRecursive(const std::wstring& dir) {
    if (dir.empty()) {
        return false;
    }

    size_t start = 0;
    if (dir.size() >= 3 && dir[1] == L':' && (dir[2] == L'\\' || dir[2] == L'/')) {
        start = 3;
    } else if (dir.size() >= 2 && dir[0] == L'\\' && dir[1] == L'\\') {
        start = 2;
    }

    for (size_t i = start; i <= dir.size(); ++i) {
        if (i == dir.size() || dir[i] == L'\\' || dir[i] == L'/') {
            if (i > start) {
                std::wstring sub = dir.substr(0, i);
                DWORD attrs = GetFileAttributesW(sub.c_str());
                if (attrs == INVALID_FILE_ATTRIBUTES) {
                    if (!CreateDirectoryW(sub.c_str(), nullptr)) {
                        const DWORD err = GetLastError();
                        if (err != ERROR_ALREADY_EXISTS) {
                            return false;
                        }
                    }
                } else if ((attrs & FILE_ATTRIBUTE_DIRECTORY) == 0) {
                    return false;
                }
            }
        }
    }
    return true;
}

std::wstring GetPortableRootWide() {
    return Config::GetBaseDir() + L"\\Saves";
}

HRESULT WINAPI Hooked_SHGetFolderPathA(
    HWND hwnd,
    int csidl,
    HANDLE hToken,
    DWORD dwFlags,
    LPSTR pszPath
) {
    if (Config::Get().portableSaves &&
        (csidl & ~kCsidlFlagMask) == kCsidlCommonDocuments &&
        pszPath != nullptr) {
        const std::wstring root = GetPortableRootWide();
        EnsureDirRecursive(root);
        const int written = WideCharToMultiByte(
            CP_ACP, 0, root.c_str(), -1, pszPath, MAX_PATH, nullptr, nullptr);
        if (written > 0) {
            if (!g_redirectLogged.exchange(true, std::memory_order_relaxed)) {
                Logger::Info("PortableSaves: redirected CSIDL_COMMON_DOCUMENTS -> %s", pszPath);
            }
            return S_OK;
        }
    }

    PFN_SHGetFolderPathA fn = Real_SHGetFolderPathA;
    if (!fn) {
        fn = ResolveRealSHGetFolderPathA();
    }
    if (!fn) {
        return E_FAIL;
    }
    return fn(hwnd, csidl, hToken, dwFlags, pszPath);
}

void InstallHookForModule(HMODULE mod, const char* name) {
    if (!mod || !Config::Get().portableSaves) {
        return;
    }

    void* orig = nullptr;
    if (Memory::HookIAT(mod, "SHELL32.dll", "SHGetFolderPathA",
                        reinterpret_cast<void*>(&Hooked_SHGetFolderPathA), &orig)) {
        std::lock_guard<std::mutex> lock(g_hookMutex);
        if (!Real_SHGetFolderPathA && orig) {
            Real_SHGetFolderPathA = reinterpret_cast<PFN_SHGetFolderPathA>(orig);
        }
        Logger::Info("PortableSaves: hooked SHGetFolderPathA in %s.", name ? name : "<unknown>");
    }
}

void VerifySaveDirectory() {
    std::wstring baseRoot;
    if (Config::Get().portableSaves) {
        baseRoot = GetPortableRootWide();
        EnsureDirRecursive(baseRoot);
    } else {
        PFN_SHGetFolderPathW fnW = ResolveRealSHGetFolderPathW();
        if (!fnW) {
            Logger::Warn("VerifySaveDirectory: could not resolve SHGetFolderPathW.");
            return;
        }
        wchar_t buf[MAX_PATH] = {};
        HRESULT hr = fnW(nullptr, kCsidlCommonDocuments, nullptr, 0, buf);
        if (FAILED(hr) || !buf[0]) {
            Logger::Warn("VerifySaveDirectory: SHGetFolderPathW(CSIDL_COMMON_DOCUMENTS) failed (0x%08lX).", hr);
            return;
        }
        baseRoot = buf;
    }

    const std::wstring target = baseRoot + L"\\Monolith Productions\\Condemned";
    EnsureDirRecursive(target);
    EnsureDirRecursive(target + L"\\Profiles");
    EnsureDirRecursive(target + L"\\Save");

    const std::wstring testFile = target + L"\\.condemnedfix_write_test";
    HANDLE hFile = CreateFileW(
        testFile.c_str(),
        GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_HIDDEN | FILE_FLAG_DELETE_ON_CLOSE,
        nullptr);

    if (hFile != INVALID_HANDLE_VALUE) {
        CloseHandle(hFile);
        Logger::Info("Save directory verified writable: %s", Logger::WideToUtf8(target.c_str()).c_str());
    } else {
        const DWORD err = GetLastError();
        Logger::Warn("Save directory is NOT writable (%s, err=%lu). Check UAC / Windows Defender Controlled Folder Access or enable PortableSaves = 1.",
                     Logger::WideToUtf8(target.c_str()).c_str(), err);
    }
}

} // namespace

void Init(HMODULE exeModule) {
    if (Config::Get().portableSaves) {
        InstallHookForModule(exeModule, "Condemned.exe");
        if (HMODULE mod = GetModuleHandleW(L"EngineServer.dll")) {
            InstallHookForModule(mod, "EngineServer.dll");
        }
        if (HMODULE mod = GetModuleHandleW(L"GameClient.dll")) {
            InstallHookForModule(mod, "GameClient.dll");
        }
        if (HMODULE mod = GetModuleHandleW(L"GameServer.dll")) {
            InstallHookForModule(mod, "GameServer.dll");
        }
    }

    if (Config::Get().verifySaveDirectory) {
        VerifySaveDirectory();
    }
}

void OnModuleLoaded(HMODULE module, const char* moduleName) {
    InstallHookForModule(module, moduleName);
}

} // namespace CondemnedFix::SaveFix
