#include "logger.h"

#include <cstdarg>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <windows.h>

namespace CondemnedFix {

namespace {

std::mutex g_logMutex;
std::ofstream g_logFile;
bool g_enabled = false;
int g_level = 0;

const char* LevelToName(int lvl) {
    switch (lvl) {
        case 0: return "Off";
        case 1: return "Warn/Error";
        case 2: return "Info";
        case 3: return "Debug";
        default: return "Unknown";
    }
}

} // namespace

std::string Logger::WideToUtf8(const wchar_t* wstr) {
    if (!wstr || !*wstr) {
        return {};
    }
    int size = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) {
        return {};
    }
    std::string out(static_cast<size_t>(size - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr, -1, out.data(), size, nullptr, nullptr);
    return out;
}

void Logger::Init(const std::wstring& logPath, bool enabled, int level) {
    std::lock_guard<std::mutex> lock(g_logMutex);
    g_enabled = enabled && level > 0;
    g_level = level;

    if (!g_enabled) {
        if (g_logFile.is_open()) {
            g_logFile.close();
        }
        return;
    }

    g_logFile.open(logPath, std::ios::out | std::ios::trunc);
    if (!g_logFile.is_open()) {
        g_enabled = false;
        return;
    }

    SYSTEMTIME st = {};
    GetLocalTime(&st);
    g_logFile << "============================================================\n";
    g_logFile << "CondemnedFix v1.0.0 (x86)\n";
    char timeBuf[64];
    std::snprintf(timeBuf, sizeof(timeBuf), "%04u-%02u-%02u %02u:%02u:%02u.%03u",
                  st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    g_logFile << "Started: " << timeBuf << " | LogLevel: " << LevelToName(level) << "\n";
    g_logFile << "============================================================\n";
    g_logFile.flush();
}

void Logger::Shutdown() {
    std::lock_guard<std::mutex> lock(g_logMutex);
    if (g_logFile.is_open()) {
        g_logFile << "[INFO] CondemnedFix shutting down.\n";
        g_logFile.flush();
        g_logFile.close();
    }
    g_enabled = false;
}

void Logger::Write(LogLevel msgLevel, const char* tag, const char* fmt, va_list args) {
    if (!g_enabled || static_cast<int>(msgLevel) > g_level) {
        return;
    }

    char msgBuf[2048];
    std::vsnprintf(msgBuf, sizeof(msgBuf), fmt, args);

    SYSTEMTIME st = {};
    GetLocalTime(&st);

    char lineBuf[2200];
    std::snprintf(lineBuf, sizeof(lineBuf), "[%02u:%02u:%02u.%03u] [%s] [T:%lu] %s\n",
                  st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
                  tag, GetCurrentThreadId(), msgBuf);

    std::lock_guard<std::mutex> lock(g_logMutex);
    if (g_logFile.is_open()) {
        g_logFile << lineBuf;
        g_logFile.flush();
    }
}

void Logger::Error(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    Write(LogLevel::Warn, "ERROR", fmt, args);
    va_end(args);
}

void Logger::Warn(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    Write(LogLevel::Warn, "WARN ", fmt, args);
    va_end(args);
}

void Logger::Info(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    Write(LogLevel::Info, "INFO ", fmt, args);
    va_end(args);
}

void Logger::Debug(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    Write(LogLevel::Debug, "DEBUG", fmt, args);
    va_end(args);
}

} // namespace CondemnedFix
