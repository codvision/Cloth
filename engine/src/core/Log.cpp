#include "izi/core/Log.h"

#include "izi/core/Assert.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace izi::log {

namespace {

struct State {
    std::mutex mutex;
    std::vector<std::shared_ptr<Sink>> sinks;
    bool console = true;
#ifdef NDEBUG
    Level minLevel = Level::Info;
#else
    Level minLevel = Level::Trace;
#endif
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
};

State& state() {
    static State instance;
    return instance;
}

} // namespace

const char* levelName(Level level) {
    switch (level) {
    case Level::Trace: return "trace";
    case Level::Info:  return "info";
    case Level::Warn:  return "aviso";
    case Level::Error: return "erro";
    }
    return "?";
}

void addSink(std::shared_ptr<Sink> sink) {
    State& s = state();
    std::lock_guard lock(s.mutex);
    s.sinks.push_back(std::move(sink));
}

void removeSink(const std::shared_ptr<Sink>& sink) {
    State& s = state();
    std::lock_guard lock(s.mutex);
    std::erase(s.sinks, sink);
}

void setConsoleOutput(bool enabled) {
    State& s = state();
    std::lock_guard lock(s.mutex);
    s.console = enabled;
}

void setMinLevel(Level level) {
    State& s = state();
    std::lock_guard lock(s.mutex);
    s.minLevel = level;
}

void write(Level level, std::string message) {
    State& s = state();
    const double seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - s.start).count();
    const Record record{level, seconds, std::move(message)};

    std::lock_guard lock(s.mutex);
    if (level < s.minLevel) {
        return;
    }
    if (s.console) {
        std::FILE* out = level >= Level::Warn ? stderr : stdout;
        std::fprintf(out, "[%9.3f] [%-5s] %s\n", record.time, levelName(level),
                     record.message.c_str());
        std::fflush(out);
    }
    for (const auto& sink : s.sinks) {
        sink->write(record);
    }
}

MemorySink::MemorySink(std::size_t capacity) : capacity_(std::max<std::size_t>(capacity, 1)) {}

void MemorySink::write(const Record& record) {
    std::lock_guard lock(mutex_);
    if (records_.size() == capacity_) {
        records_.pop_front();
    }
    records_.push_back(record);
}

void MemorySink::clear() {
    std::lock_guard lock(mutex_);
    records_.clear();
}

} // namespace izi::log

namespace izi::detail {

void assertionFailed(const char* expression, std::string_view message, const char* file,
                     int line) {
    log::error("Asserção falhou: {} ({}) em {}:{}", expression, message, file, line);
    std::abort();
}

} // namespace izi::detail
