#pragma once

#include <cstdint>
#include <deque>
#include <format>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

namespace izi::log {

enum class Level : std::uint8_t { Trace, Info, Warn, Error };

const char* levelName(Level level);

struct Record {
    Level level = Level::Info;
    double time = 0.0; // segundos desde o início do programa
    std::string message;
};

// Destino das mensagens (console, arquivo, painel do editor...).
// write() é chamado com o lock do log adquirido: uma sink nunca deve logar de dentro dele.
class Sink {
public:
    virtual ~Sink() = default;
    virtual void write(const Record& record) = 0;
};

void addSink(std::shared_ptr<Sink> sink);
void removeSink(const std::shared_ptr<Sink>& sink);
void setConsoleOutput(bool enabled);
void setMinLevel(Level level);

void write(Level level, std::string message);

template <class... Args>
void trace(std::format_string<Args...> fmt, Args&&... args) {
    write(Level::Trace, std::format(fmt, std::forward<Args>(args)...));
}
template <class... Args>
void info(std::format_string<Args...> fmt, Args&&... args) {
    write(Level::Info, std::format(fmt, std::forward<Args>(args)...));
}
template <class... Args>
void warn(std::format_string<Args...> fmt, Args&&... args) {
    write(Level::Warn, std::format(fmt, std::forward<Args>(args)...));
}
template <class... Args>
void error(std::format_string<Args...> fmt, Args&&... args) {
    write(Level::Error, std::format(fmt, std::forward<Args>(args)...));
}

// Guarda as últimas N mensagens em memória (usado pelo console do editor).
class MemorySink final : public Sink {
public:
    explicit MemorySink(std::size_t capacity = 2000);

    void write(const Record& record) override;
    void clear();

    // Leitura sob lock. Não chame o log de dentro de fn.
    template <class F>
    void read(F&& fn) const {
        std::lock_guard lock(mutex_);
        fn(records_);
    }

private:
    mutable std::mutex mutex_;
    std::deque<Record> records_;
    std::size_t capacity_;
};

} // namespace izi::log
