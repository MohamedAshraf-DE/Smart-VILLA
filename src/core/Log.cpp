#include "core/Log.h"

#include <cstdarg>
#include <cstdio>
#include <mutex>

namespace sv {

static FILE*      g_file = nullptr;
static std::mutex g_mutex;
static int        g_errors = 0;

void logInit(const std::string& filePath) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file) fclose(g_file);
    g_file = fopen(filePath.c_str(), "w");
}

void logShutdown() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file) { fclose(g_file); g_file = nullptr; }
}

int logErrorCount() { return g_errors; }

void logMessage(LogLevel level, const char* fmt, ...) {
    char buffer[4096];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);

    const char* tag = level == LogLevel::Info ? "[info] " : level == LogLevel::Warn ? "[warn] " : "[ERROR] ";
    std::lock_guard<std::mutex> lock(g_mutex);
    if (level == LogLevel::Error) ++g_errors;
    fprintf(level == LogLevel::Info ? stdout : stderr, "%s%s\n", tag, buffer);
    if (g_file) { fprintf(g_file, "%s%s\n", tag, buffer); fflush(g_file); }
}

} // namespace sv
