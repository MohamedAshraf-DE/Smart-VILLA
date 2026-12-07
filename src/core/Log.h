#pragma once
// Minimal logger: every message goes to the console and to logs/smartvilla.log.
#include <string>

namespace sv {

enum class LogLevel { Info, Warn, Error };

void logInit(const std::string& filePath);
void logShutdown();
void logMessage(LogLevel level, const char* fmt, ...);
int  logErrorCount();   // number of LOG_ERROR calls so far (used by the validation report)

} // namespace sv

#define LOG_INFO(...)  ::sv::logMessage(::sv::LogLevel::Info,  __VA_ARGS__)
#define LOG_WARN(...)  ::sv::logMessage(::sv::LogLevel::Warn,  __VA_ARGS__)
#define LOG_ERROR(...) ::sv::logMessage(::sv::LogLevel::Error, __VA_ARGS__)
