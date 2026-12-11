#include "izi/core/Profiler.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <functional>
#include <set>
#include <thread>
#include <unordered_map>

namespace izi::profiler {
namespace {

using Clock = std::chrono::steady_clock;

struct State {
    bool recording = false;
    bool paused = false;
    std::thread::id owner;
    Clock::time_point epoch{};
    Clock::time_point frameStart{};
    std::uint64_t nextIndex = 0;
    Frame current;
    std::vector<std::size_t> open; // zonas abertas (índices em current.zones)
    std::size_t dropped = 0;       // zonas a mais no quadro (passou do limite)
    std::deque<Frame> history;
    std::set<std::string, std::less<>> names;
};

State& state() {
    static State s;
    return s;
}

std::int64_t nanos(Clock::duration d) {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(d).count();
}

std::int64_t sinceFrame(const State& s) {
    return nanos(Clock::now() - s.frameStart);
}

void finishFrame(State& s, Clock::time_point now) {
    const std::int64_t end = nanos(now - s.frameStart);
    for (const std::size_t index : s.open) { // zonas que ficaram abertas fecham com o quadro
        s.current.zones[index].end = end;
    }
    s.open.clear();
    s.current.duration = end;
    if (s.paused) {
        return;
    }
    Frame recycled;
    if (s.history.size() >= kHistory) {
        recycled = std::move(s.history.front());
        s.history.pop_front();
    }
    s.history.push_back(std::move(s.current));
    s.current = std::move(recycled);
}

} // namespace

void beginFrame() {
    State& s = state();
    const Clock::time_point now = Clock::now();
    if (!s.recording) {
        s.recording = true;
        s.owner = std::this_thread::get_id();
        s.epoch = now;
    } else if (std::this_thread::get_id() == s.owner) {
        finishFrame(s, now);
    } else {
        return;
    }
    s.current.zones.clear();
    s.current.gpu.clear();
    s.current.counters.clear();
    s.current.index = s.nextIndex++;
    s.current.start = nanos(now - s.epoch);
    s.current.duration = 0;
    s.frameStart = now;
    s.dropped = 0;
}

void shutdown() {
    State& s = state();
    s.recording = false;
    s.open.clear();
    s.current = {};
}

bool active() {
    const State& s = state();
    return s.recording && std::this_thread::get_id() == s.owner;
}

void setPaused(bool paused) {
    state().paused = paused;
}

bool paused() {
    return state().paused;
}

void clear() {
    state().history.clear();
}

const std::deque<Frame>& history() {
    return state().history;
}

const char* intern(std::string_view name) {
    State& s = state();
    auto it = s.names.find(name);
    if (it == s.names.end()) {
        it = s.names.emplace(name).first;
    }
    return it->c_str();
}

void beginZone(const char* name) {
    State& s = state();
    if (s.current.zones.size() >= kMaxZonesPerFrame) {
        ++s.dropped;
        return;
    }
    Zone zone;
    zone.name = name;
    zone.start = sinceFrame(s);
    zone.end = zone.start;
    zone.depth = static_cast<std::uint16_t>(std::min<std::size_t>(s.open.size(), 0xFFFF));
    s.open.push_back(s.current.zones.size());
    s.current.zones.push_back(zone);
}

void endZone() {
    State& s = state();
    if (s.dropped > 0) { // a zona que fecha é uma das que não couberam
        --s.dropped;
        return;
    }
    if (s.open.empty()) {
        return;
    }
    s.current.zones[s.open.back()].end = sinceFrame(s);
    s.open.pop_back();
}

void addGpu(const char* name, double ms) {
    if (active()) {
        state().current.gpu.push_back({name, ms});
    }
}

void counter(const char* name, double value) {
    if (!active()) {
        return;
    }
    for (Counter& c : state().current.counters) {
        if (c.name == name) {
            c.value = value;
            return;
        }
    }
    state().current.counters.push_back({name, value});
}

// ---------------------------------------------------------------------------
// Resumos
// ---------------------------------------------------------------------------
std::vector<ZoneSummary> summarize(const Frame& frame) {
    // Monta a árvore juntando irmãos com o mesmo nome; a saída sai em pré-ordem.
    struct Node {
        ZoneSummary summary;
        std::vector<std::size_t> children;
    };
    std::vector<Node> nodes(1); // 0 = raiz
    std::vector<std::size_t> stack{0};
    std::vector<std::int64_t> stackEnd{frame.duration};
    for (const Zone& zone : frame.zones) {
        while (stack.size() > static_cast<std::size_t>(zone.depth) + 1) {
            stack.pop_back();
        }
        const std::size_t parent = stack.back();
        std::size_t found = 0;
        for (const std::size_t child : nodes[parent].children) {
            if (nodes[child].summary.name == zone.name ||
                std::string_view(nodes[child].summary.name) == zone.name) {
                found = child;
                break;
            }
        }
        if (found == 0) {
            Node node;
            node.summary.name = zone.name;
            node.summary.depth = zone.depth;
            node.summary.path = parent == 0 ? std::string(zone.name)
                                            : nodes[parent].summary.path + "/" + zone.name;
            nodes.push_back(std::move(node));
            found = nodes.size() - 1;
            nodes[parent].children.push_back(found);
        }
        const double ms = static_cast<double>(zone.end - zone.start) / 1e6;
        nodes[found].summary.ms += ms;
        nodes[found].summary.calls += 1.0;
        stack.push_back(found);
    }
    std::vector<ZoneSummary> out;
    out.reserve(nodes.size() - 1);
    std::function<void(std::size_t)> visit = [&](std::size_t index) {
        for (const std::size_t child : nodes[index].children) {
            ZoneSummary summary = nodes[child].summary;
            double childMs = 0.0;
            for (const std::size_t grandChild : nodes[child].children) {
                childMs += nodes[grandChild].summary.ms;
            }
            summary.selfMs = std::max(summary.ms - childMs, 0.0);
            summary.maxMs = summary.ms;
            out.push_back(std::move(summary));
            visit(child);
        }
    };
    visit(0);
    return out;
}

std::vector<ZoneSummary> averageZones(const std::deque<Frame>& frames, std::size_t count) {
    if (count == 0 || count > frames.size()) {
        count = frames.size();
    }
    std::vector<ZoneSummary> out;
    std::unordered_map<std::string, std::size_t> byPath;
    for (std::size_t i = frames.size() - count; i < frames.size(); ++i) {
        // Caminhos novos entram logo depois do pai (ou no fim), mantendo a ordem de árvore.
        for (ZoneSummary& summary : summarize(frames[i])) {
            const auto it = byPath.find(summary.path);
            if (it != byPath.end()) {
                ZoneSummary& total = out[it->second];
                total.ms += summary.ms;
                total.selfMs += summary.selfMs;
                total.calls += summary.calls;
                total.maxMs = std::max(total.maxMs, summary.ms);
                continue;
            }
            std::size_t insertAt = out.size();
            const std::size_t slash = summary.path.rfind('/');
            if (slash != std::string::npos) {
                const auto parent = byPath.find(summary.path.substr(0, slash));
                if (parent != byPath.end()) {
                    insertAt = parent->second + 1;
                    while (insertAt < out.size() && out[insertAt].depth > summary.depth - 1) {
                        ++insertAt; // depois dos irmãos que já existem (e dos filhos deles)
                    }
                }
            }
            out.insert(out.begin() + static_cast<std::ptrdiff_t>(insertAt), std::move(summary));
            for (auto& [path, index] : byPath) {
                if (index >= insertAt) {
                    ++index;
                }
            }
            byPath[out[insertAt].path] = insertAt;
        }
    }
    if (count > 0) {
        const double n = static_cast<double>(count);
        for (ZoneSummary& summary : out) {
            summary.ms /= n;
            summary.selfMs /= n;
            summary.calls /= n;
        }
    }
    return out;
}

FrameStats frameStats(const std::deque<Frame>& frames, std::size_t count) {
    FrameStats stats;
    if (count == 0 || count > frames.size()) {
        count = frames.size();
    }
    if (count == 0) {
        return stats;
    }
    std::vector<double> ms;
    ms.reserve(count);
    for (std::size_t i = frames.size() - count; i < frames.size(); ++i) {
        ms.push_back(frames[i].ms());
    }
    double sum = 0.0;
    for (const double v : ms) {
        sum += v;
    }
    std::sort(ms.begin(), ms.end());
    stats.frames = count;
    stats.averageMs = sum / static_cast<double>(count);
    stats.minMs = ms.front();
    stats.maxMs = ms.back();
    const std::size_t worst = std::max<std::size_t>(1, count / 100);
    double worstSum = 0.0;
    for (std::size_t i = count - worst; i < count; ++i) {
        worstSum += ms[i];
    }
    stats.worstPercentMs = worstSum / static_cast<double>(worst);
    return stats;
}

std::string toTraceJson(const std::deque<Frame>& frames) {
    nlohmann::json events = nlohmann::json::array();
    const auto us = [](std::int64_t ns) { return static_cast<double>(ns) / 1000.0; };
    events.push_back({{"name", "thread_name"}, {"ph", "M"}, {"pid", 1}, {"tid", 1},
                      {"args", {{"name", "Principal"}}}});
    events.push_back({{"name", "thread_name"}, {"ph", "M"}, {"pid", 1}, {"tid", 2},
                      {"args", {{"name", "GPU (etapas, em sequência)"}}}});
    for (const Frame& frame : frames) {
        events.push_back({{"name", "Quadro " + std::to_string(frame.index)}, {"cat", "quadro"}, {"ph", "X"},
                          {"pid", 1}, {"tid", 1}, {"ts", us(frame.start)}, {"dur", us(frame.duration)}});
        for (const Zone& zone : frame.zones) {
            events.push_back({{"name", zone.name}, {"cat", "cpu"}, {"ph", "X"}, {"pid", 1}, {"tid", 1},
                              {"ts", us(frame.start + zone.start)}, {"dur", us(zone.end - zone.start)}});
        }
        // A GPU não dá o instante de cada etapa: elas aparecem em fila a partir do quadro.
        double at = us(frame.start);
        for (const GpuPass& pass : frame.gpu) {
            events.push_back({{"name", pass.name}, {"cat", "gpu"}, {"ph", "X"}, {"pid", 1}, {"tid", 2},
                              {"ts", at}, {"dur", pass.ms * 1000.0}});
            at += pass.ms * 1000.0;
        }
        for (const Counter& c : frame.counters) {
            events.push_back({{"name", c.name}, {"ph", "C"}, {"pid", 1}, {"ts", us(frame.start)},
                              {"args", {{"valor", c.value}}}});
        }
    }
    nlohmann::json root;
    root["traceEvents"] = std::move(events);
    root["displayTimeUnit"] = "ms";
    return root.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
}

} // namespace izi::profiler
