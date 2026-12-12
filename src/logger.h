#pragma once

#include <string>

namespace CondemnedFix {

enum class LogLevel {
    Off = 0,
    Warn = 1,
    Info = 2,
    Debug = 3
};

class Logger {
public:
    static void Init(const std::wstring& logPath, bool enabled, int level);
    static void Shutdown();

    static void Error(const char* fmt, ...);
    static void Warn(const char* fmt, ...);
    static void Info(const char* fmt, ...);
    static void Debug(const char* fmt, ...);

    static std::string WideToUtf8(const wchar_t* wstr);

private:
    static void Write(LogLevel msgLevel, const char* tag, const char* fmt, va_list args);
};

} // namespace CondemnedFix
