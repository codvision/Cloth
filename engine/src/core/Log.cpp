#include "cloth/core/Log.h"

#include <chrono>
#include <cstdio>
#include <mutex>

namespace cloth::log {

namespace {
const char* label(Level level) {
    switch (level) {
    case Level::Trace: return "trace";
    case Level::Info:  return "info ";
    case Level::Warn:  return "warn ";
    case Level::Error: return "error";
    }
    return "?";
}
} // namespace

void write(Level level, std::string_view message) {
    static std::mutex mutex;
    static const auto start = std::chrono::steady_clock::now();
    const double seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();

    std::lock_guard lock(mutex);
    std::FILE* out = level >= Level::Warn ? stderr : stdout;
    std::fprintf(out, "[%9.3f] [%s] %.*s\n", seconds, label(level),
                 static_cast<int>(message.size()), message.data());
    std::fflush(out);
}

} // namespace cloth::log
