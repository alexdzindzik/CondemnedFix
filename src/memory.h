#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <windows.h>

namespace CondemnedFix::Memory {

// IDA-style pattern scan ("48 8B ? ? 89") inside a loaded module's image
uintptr_t FindPattern(HMODULE module, const char* pattern);
uintptr_t FindPattern(uintptr_t start, size_t size, const char* pattern);

// Memory patching with VirtualProtect
bool PatchBytes(uintptr_t address, const void* bytes, size_t size);

template <typename T>
bool WriteValue(uintptr_t address, const T& value) {
    return PatchBytes(address, &value, sizeof(T));
}

// IAT hook for an already-loaded module
bool HookIAT(HMODULE targetModule, const char* importDll, const char* funcName, void* detour, void** originalOut);

// Helper to get SizeOfImage from PE headers
size_t GetModuleImageSize(HMODULE module);

// Register callback for newly loaded DLLs (e.g. GameClient.dll, GameServer.dll, binkw32.dll)
using DllLoadCallback = std::function<void(const std::wstring& dllName, HMODULE baseAddr, size_t imageSize)>;
bool RegisterDllObserver(DllLoadCallback callback);
void UnregisterDllObserver();

} // namespace CondemnedFix::Memory
