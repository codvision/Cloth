#include <izi/core/Profiler.h>

#include <doctest/doctest.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <string>
#include <thread>

using namespace izi;

namespace {

// Começa do zero e garante que o profiler para no fim do teste.
struct Fresh {
    Fresh() {
        profiler::shutdown();
        profiler::setPaused(false);
        profiler::clear();
    }
    ~Fresh() {
        profiler::shutdown();
        profiler::setPaused(false);
        profiler::clear();
    }
};

void work(const char* name, int microseconds) {
    IZI_PROFILE(name);
    const auto until = std::chrono::steady_clock::now() + std::chrono::microseconds(microseconds);
    while (std::chrono::steady_clock::now() < until) {
    }
}

} // namespace

TEST_CASE("profiler: sem beginFrame nada é gravado") {
    Fresh fresh;
    CHECK_FALSE(profiler::active());
    { IZI_PROFILE("solto"); }
    profiler::counter("x", 1.0);
    CHECK(profiler::history().empty());
}

TEST_CASE("profiler: zonas aninhadas, profundidade e histórico") {
    Fresh fresh;
    profiler::beginFrame();
    CHECK(profiler::active());
    {
        IZI_PROFILE("Atualizar");
        work("Scripts", 200);
        work("Física", 300);
    }
    profiler::counter("Objetos", 12.0);
    profiler::addGpu("Cena", 1.5);
    profiler::beginFrame(); // fecha o primeiro quadro

    REQUIRE(profiler::history().size() == 1);
    const profiler::Frame& frame = profiler::history().back();
    REQUIRE(frame.zones.size() == 3);
    CHECK(std::string(frame.zones[0].name) == "Atualizar");
    CHECK(frame.zones[0].depth == 0);
    CHECK(frame.zones[1].depth == 1);
    CHECK(frame.zones[2].depth == 1);
    CHECK(frame.zones[1].start >= frame.zones[0].start);
    CHECK(frame.zones[2].end <= frame.zones[0].end);
    CHECK(frame.zones[2].end - frame.zones[2].start >= 300'000);
    CHECK(frame.duration >= frame.zones[0].end);
    REQUIRE(frame.counters.size() == 1);
    CHECK(frame.counters[0].value == doctest::Approx(12.0));
    REQUIRE(frame.gpu.size() == 1);
    CHECK(frame.gpu[0].ms == doctest::Approx(1.5));
}

TEST_CASE("profiler: resumo junta chamadas repetidas e separa o tempo próprio") {
    profiler::Frame frame;
    frame.duration = 10'000'000;
    // Atualizar [0, 6ms] com Script 2x (1ms cada) e Física (2ms); Desenhar [6, 9ms]
    frame.zones = {
        {"Atualizar", 0, 6'000'000, 0},
        {"Script", 0, 1'000'000, 1},
        {"Física", 1'000'000, 3'000'000, 1},
        {"Script", 3'000'000, 4'000'000, 1},
        {"Desenhar", 6'000'000, 9'000'000, 0},
    };
    const auto summary = profiler::summarize(frame);
    REQUIRE(summary.size() == 4);
    CHECK(summary[0].path == "Atualizar");
    CHECK(summary[0].ms == doctest::Approx(6.0));
    CHECK(summary[0].selfMs == doctest::Approx(2.0));
    CHECK(summary[1].path == "Atualizar/Script");
    CHECK(summary[1].calls == doctest::Approx(2.0));
    CHECK(summary[1].ms == doctest::Approx(2.0));
    CHECK(summary[2].path == "Atualizar/Física");
    CHECK(summary[3].path == "Desenhar");
    CHECK(summary[3].depth == 0);
}

TEST_CASE("profiler: média de vários quadros mantém a árvore") {
    std::deque<profiler::Frame> frames(2);
    frames[0].duration = 4'000'000;
    frames[0].zones = {{"A", 0, 2'000'000, 0}, {"B", 2'000'000, 3'000'000, 0}};
    frames[1].duration = 6'000'000;
    // No segundo quadro aparece um filho novo de A: entra logo depois de A, antes de B.
    frames[1].zones = {{"A", 0, 4'000'000, 0}, {"C", 0, 1'000'000, 1}, {"B", 4'000'000, 5'000'000, 0}};
    const auto avg = profiler::averageZones(frames, 0);
    REQUIRE(avg.size() == 3);
    CHECK(avg[0].path == "A");
    CHECK(avg[0].ms == doctest::Approx(3.0));
    CHECK(avg[0].maxMs == doctest::Approx(4.0));
    CHECK(avg[1].path == "A/C");
    CHECK(avg[1].ms == doctest::Approx(0.5));
    CHECK(avg[2].path == "B");
    CHECK(avg[2].calls == doctest::Approx(1.0));

    const auto stats = profiler::frameStats(frames, 0);
    CHECK(stats.frames == 2);
    CHECK(stats.averageMs == doctest::Approx(5.0));
    CHECK(stats.minMs == doctest::Approx(4.0));
    CHECK(stats.maxMs == doctest::Approx(6.0));
    CHECK(stats.worstPercentMs == doctest::Approx(6.0));
}

TEST_CASE("profiler: 1% mais lento usa os piores quadros") {
    std::deque<profiler::Frame> frames(200);
    for (std::size_t i = 0; i < frames.size(); ++i) {
        frames[i].duration = i < 198 ? 10'000'000 : 50'000'000; // dois engasgos de 50 ms
    }
    const auto stats = profiler::frameStats(frames, 0);
    CHECK(stats.worstPercentMs == doctest::Approx(50.0));
    CHECK(stats.averageMs == doctest::Approx(10.4));
    CHECK(profiler::frameStats(frames, 100).maxMs == doctest::Approx(50.0));
}

TEST_CASE("profiler: pausado congela o histórico e o limite descarta quadros antigos") {
    Fresh fresh;
    for (std::size_t i = 0; i < profiler::kHistory + 10; ++i) {
        profiler::beginFrame();
    }
    CHECK(profiler::history().size() == profiler::kHistory);
    const std::uint64_t last = profiler::history().back().index;
    CHECK(profiler::history().front().index == last - (profiler::kHistory - 1));

    profiler::setPaused(true);
    profiler::beginFrame();
    profiler::beginFrame();
    CHECK(profiler::history().back().index == last);
    profiler::setPaused(false);
    profiler::beginFrame();
    CHECK(profiler::history().back().index > last);
}

TEST_CASE("profiler: outras threads não gravam e nomes guardados são estáveis") {
    Fresh fresh;
    profiler::beginFrame();
    std::thread other([] {
        CHECK_FALSE(profiler::active());
        IZI_PROFILE("na outra thread");
    });
    other.join();
    const std::string name = std::string("script/") + "jogador.lua";
    const char* a = profiler::intern(name);
    const char* b = profiler::intern("script/jogador.lua");
    CHECK(a == b);
    { IZI_PROFILE(a); }
    profiler::beginFrame();
    const profiler::Frame& frame = profiler::history().back();
    REQUIRE(frame.zones.size() == 1);
    CHECK(frame.zones[0].name == a);
}

TEST_CASE("profiler: zonas demais num quadro são descartadas sem desalinhar") {
    Fresh fresh;
    profiler::beginFrame();
    {
        IZI_PROFILE("pai");
        for (std::size_t i = 0; i < profiler::kMaxZonesPerFrame + 50; ++i) {
            IZI_PROFILE("filho");
        }
    }
    { IZI_PROFILE("depois"); } // não cabe mais
    profiler::beginFrame();
    const profiler::Frame& frame = profiler::history().back();
    CHECK(frame.zones.size() == profiler::kMaxZonesPerFrame);
    CHECK(std::string(frame.zones.front().name) == "pai");
    CHECK(frame.zones.front().end >= frame.zones.back().end); // o pai fechou no lugar certo
}

TEST_CASE("profiler: captura no formato Trace Event") {
    std::deque<profiler::Frame> frames(1);
    frames[0].index = 7;
    frames[0].start = 1'000'000;
    frames[0].duration = 16'000'000;
    frames[0].zones = {{"Atualizar \"x\"", 0, 2'000'000, 0}};
    frames[0].gpu = {{"Cena", 3.0}, {"Bloom", 0.5}};
    frames[0].counters = {{"Objetos", 42.0}};
    const nlohmann::json json = nlohmann::json::parse(profiler::toTraceJson(frames));
    const auto& events = json.at("traceEvents");
    int complete = 0;
    double gpuStart = -1.0;
    for (const auto& event : events) {
        if (event.at("ph") == "X") {
            ++complete;
        }
        if (event.value("name", "") == "Atualizar \"x\"") {
            CHECK(event.at("ts").get<double>() == doctest::Approx(1000.0));
            CHECK(event.at("dur").get<double>() == doctest::Approx(2000.0));
        }
        if (event.value("name", "") == "Bloom") {
            gpuStart = event.at("ts").get<double>();
        }
        if (event.at("ph") == "C") {
            CHECK(event.at("args").at("valor").get<double>() == doctest::Approx(42.0));
        }
    }
    CHECK(complete == 4); // quadro, zona e duas etapas da GPU
    CHECK(gpuStart == doctest::Approx(1000.0 + 3000.0)); // em fila depois da Cena
}
