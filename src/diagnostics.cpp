#include "diagnostics.h"
#include "logger.h"
#include "memory.h"

#include <atomic>
#include <cstring>
#include <intrin.h>
#include <string>

#pragma intrinsic(_ReturnAddress)

namespace CondemnedFix::Diagnostics {

namespace {

using PFN_MessageBoxA = int(WINAPI*)(HWND, LPCSTR, LPCSTR, UINT);
using PFN_MessageBoxW = int(WINAPI*)(HWND, LPCWSTR, LPCWSTR, UINT);
using PFN_PostQuitMessage = void(WINAPI*)(int);
using PFN_OutputDebugStringA = void(WINAPI*)(LPCSTR);

PFN_MessageBoxA Real_MessageBoxA = nullptr;
PFN_MessageBoxW Real_MessageBoxW = nullptr;
PFN_PostQuitMessage Real_PostQuitMessage = nullptr;
PFN_OutputDebugStringA Real_OutputDebugStringA = nullptr;

PVOID g_vehHandle = nullptr;
std::atomic<int> g_dbgStringCount{0};
constexpr int kMaxDbgStrings = 200;

std::string FormatAddressModule(void* addr) {
    if (!addr) {
        return "0x00000000";
    }
    HMODULE mod = nullptr;
    if (GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(addr),
            &mod) && mod) {
        wchar_t path[MAX_PATH] = {};
        DWORD len = GetModuleFileNameW(mod, path, MAX_PATH);
        std::string modName = "unknown";
        if (len > 0 && len < MAX_PATH) {
            std::wstring full(path, len);
            size_t pos = full.find_last_of(L"\\/");
            std::wstring base = (pos != std::wstring::npos) ? full.substr(pos + 1) : full;
            modName = Logger::WideToUtf8(base.c_str());
        }
        uintptr_t rva = reinterpret_cast<uintptr_t>(addr) - reinterpret_cast<uintptr_t>(mod);
        char buf[320];
        std::snprintf(buf, sizeof(buf), "%s+0x%IX (0x%p)", modName.c_str(), rva, addr);
        return buf;
    }
    char buf[64];
    std::snprintf(buf, sizeof(buf), "0x%p", addr);
    return buf;
}

const char* ExceptionCodeName(DWORD code) {
    switch (code) {
        case EXCEPTION_ACCESS_VIOLATION: return "EXCEPTION_ACCESS_VIOLATION";
        case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: return "EXCEPTION_ARRAY_BOUNDS_EXCEEDED";
        case EXCEPTION_DATATYPE_MISALIGNMENT: return "EXCEPTION_DATATYPE_MISALIGNMENT";
        case EXCEPTION_FLT_DIVIDE_BY_ZERO: return "EXCEPTION_FLT_DIVIDE_BY_ZERO";
        case EXCEPTION_FLT_INVALID_OPERATION: return "EXCEPTION_FLT_INVALID_OPERATION";
        case EXCEPTION_ILLEGAL_INSTRUCTION: return "EXCEPTION_ILLEGAL_INSTRUCTION";
        case EXCEPTION_IN_PAGE_ERROR: return "EXCEPTION_IN_PAGE_ERROR";
        case EXCEPTION_INT_DIVIDE_BY_ZERO: return "EXCEPTION_INT_DIVIDE_BY_ZERO";
        case EXCEPTION_PRIV_INSTRUCTION: return "EXCEPTION_PRIV_INSTRUCTION";
        case EXCEPTION_STACK_OVERFLOW: return "EXCEPTION_STACK_OVERFLOW";
        default: return "FATAL_EXCEPTION";
    }
}

bool IsIgnoredException(DWORD code) {
    switch (code) {
        case 0x406D1388: // SetThreadName
        case 0xE06D7363: // MSVC C++ EH
        case 0x40010006: // OutputDebugStringA
        case 0x4001000A: // OutputDebugStringW
        case 0x80000003: // Breakpoint
        case 0x80000004: // Single step
        case 0x000006BA: // RPC server unavailable
        case 0x000006D9: // RPC endpoint mapper
            return true;
        default:
            return (code & 0xF0000000u) != 0xC0000000u;
    }
}

LONG CALLBACK VectoredHandler(PEXCEPTION_POINTERS info) {
    static thread_local bool inHandler = false;
    if (inHandler || !info || !info->ExceptionRecord) {
        return EXCEPTION_CONTINUE_SEARCH;
    }

    const DWORD code = info->ExceptionRecord->ExceptionCode;
    if (IsIgnoredException(code)) {
        return EXCEPTION_CONTINUE_SEARCH;
    }

    inHandler = true;
    const std::string loc = FormatAddressModule(info->ExceptionRecord->ExceptionAddress);

    if (code == EXCEPTION_ACCESS_VIOLATION && info->ExceptionRecord->NumberParameters >= 2) {
        const ULONG_PTR op = info->ExceptionRecord->ExceptionInformation[0];
        const ULONG_PTR target = info->ExceptionRecord->ExceptionInformation[1];
        const char* opStr = (op == 0) ? "READ" : (op == 1) ? "WRITE" : (op == 8) ? "DEP" : "OP";
        Logger::Error("VEH caught %s (0x%08lX) at %s [%s 0x%IX]",
                      ExceptionCodeName(code), code, loc.c_str(), opStr, target);
    } else {
        Logger::Error("VEH caught %s (0x%08lX) at %s",
                      ExceptionCodeName(code), code, loc.c_str());
    }

    if (info->ContextRecord) {
        const CONTEXT* c = info->ContextRecord;
        Logger::Error("Registers: EIP=0x%08lX ESP=0x%08lX EBP=0x%08lX EAX=0x%08lX EBX=0x%08lX ECX=0x%08lX EDX=0x%08lX ESI=0x%08lX EDI=0x%08lX",
                      c->Eip, c->Esp, c->Ebp, c->Eax, c->Ebx, c->Ecx, c->Edx, c->Esi, c->Edi);
    }
    inHandler = false;
    return EXCEPTION_CONTINUE_SEARCH;
}

int WINAPI Hooked_MessageBoxA(HWND hWnd, LPCSTR lpText, LPCSTR lpCaption, UINT uType) {
    Logger::Warn("MessageBoxA(type=0x%X) caption=\"%s\" text=\"%s\"",
                 uType, lpCaption ? lpCaption : "", lpText ? lpText : "");
    return Real_MessageBoxA(hWnd, lpText, lpCaption, uType);
}

int WINAPI Hooked_MessageBoxW(HWND hWnd, LPCWSTR lpText, LPCWSTR lpCaption, UINT uType) {
    std::string cap = Logger::WideToUtf8(lpCaption);
    std::string txt = Logger::WideToUtf8(lpText);
    Logger::Warn("MessageBoxW(type=0x%X) caption=\"%s\" text=\"%s\"",
                 uType, cap.c_str(), txt.c_str());
    return Real_MessageBoxW(hWnd, lpText, lpCaption, uType);
}

void WINAPI Hooked_PostQuitMessage(int nExitCode) {
    std::string caller = FormatAddressModule(_ReturnAddress());
    Logger::Info("PostQuitMessage(exitCode=%d) called from %s", nExitCode, caller.c_str());
    Real_PostQuitMessage(nExitCode);
}

void WINAPI Hooked_OutputDebugStringA(LPCSTR lpOutputString) {
    if (lpOutputString && *lpOutputString) {
        int count = g_dbgStringCount.fetch_add(1, std::memory_order_relaxed);
        if (count < kMaxDbgStrings) {
            std::string s(lpOutputString);
            while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) {
                s.pop_back();
            }
            if (!s.empty()) {
                Logger::Info("[EngineDbg] %s", s.c_str());
            }
        } else if (count == kMaxDbgStrings) {
            Logger::Warn("[EngineDbg] OutputDebugStringA limit (%d) reached; suppressing further messages.", kMaxDbgStrings);
        }
    }
    Real_OutputDebugStringA(lpOutputString);
}

} // namespace

void InstallHooks(HMODULE exeModule) {
    Memory::HookIAT(exeModule, "USER32.dll", "MessageBoxA",
                    reinterpret_cast<void*>(&Hooked_MessageBoxA),
                    reinterpret_cast<void**>(&Real_MessageBoxA));
    Memory::HookIAT(exeModule, "USER32.dll", "MessageBoxW",
                    reinterpret_cast<void*>(&Hooked_MessageBoxW),
                    reinterpret_cast<void**>(&Real_MessageBoxW));
    Memory::HookIAT(exeModule, "USER32.dll", "PostQuitMessage",
                    reinterpret_cast<void*>(&Hooked_PostQuitMessage),
                    reinterpret_cast<void**>(&Real_PostQuitMessage));
    Memory::HookIAT(exeModule, "KERNEL32.dll", "OutputDebugStringA",
                    reinterpret_cast<void*>(&Hooked_OutputDebugStringA),
                    reinterpret_cast<void**>(&Real_OutputDebugStringA));
}

void InstallExceptionHandler() {
    if (!g_vehHandle) {
        g_vehHandle = AddVectoredExceptionHandler(1, VectoredHandler);
        if (g_vehHandle) {
            Logger::Info("Installed Vectored Exception Handler (VEH) for crash diagnostics.");
        } else {
            Logger::Warn("Failed to install Vectored Exception Handler.");
        }
    }
}

void Shutdown() {
    if (g_vehHandle) {
        RemoveVectoredExceptionHandler(g_vehHandle);
        g_vehHandle = nullptr;
    }
}

} // namespace CondemnedFix::Diagnostics
