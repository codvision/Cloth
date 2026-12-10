#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <vector>

// Profiler de CPU por zonas, com histórico dos últimos quadros.
//
//   void Mundo::passo() {
//       IZI_PROFILE("Física");
//       ...
//   }
//
// Só a thread principal (a que chama beginFrame) grava zonas; nas outras, IZI_PROFILE não
// faz nada. Sem beginFrame (testes, ferramentas), nada é gravado. Os nomes precisam viver
// até o fim do programa: use literais ou intern() para nomes montados em tempo de execução.
namespace izi::profiler {

struct Zone {
    const char* name = "";
    std::int64_t start = 0; // ns desde o começo do quadro
    std::int64_t end = 0;
    std::uint16_t depth = 0;
};

// Tempo de uma etapa na GPU (medido com fences; veja SceneRenderer::setGpuTiming).
struct GpuPass {
    const char* name = "";
    double ms = 0.0;
};

struct Counter {
    const char* name = "";
    double value = 0.0;
};

struct Frame {
    std::uint64_t index = 0;
    std::int64_t start = 0;    // ns desde o primeiro quadro
    std::int64_t duration = 0; // ns até o começo do quadro seguinte
    std::vector<Zone> zones;   // em ordem de início
    std::vector<GpuPass> gpu;  // vazio quando a GPU não foi medida
    std::vector<Counter> counters;

    double ms() const { return static_cast<double>(duration) / 1e6; }
};

inline constexpr std::size_t kHistory = 300;
inline constexpr std::size_t kMaxZonesPerFrame = 4096;

// Fecha o quadro atual (vai para o histórico) e começa outro na thread que chamou.
void beginFrame();
// Para de gravar e esquece o quadro em andamento (o histórico fica).
void shutdown();
bool active();

// Pausado: os quadros continuam sendo medidos, mas o histórico fica congelado.
void setPaused(bool paused);
bool paused();
void clear();

const std::deque<Frame>& history(); // do mais antigo ao mais novo

// Guarda o texto e devolve um ponteiro estável (o mesmo para textos iguais).
const char* intern(std::string_view name);

void beginZone(const char* name);
void endZone();
void addGpu(const char* name, double ms);
void counter(const char* name, double value);

class Scope {
public:
    explicit Scope(const char* name) : on_(active()) {
        if (on_) {
            beginZone(name);
        }
    }
    ~Scope() {
        if (on_) {
            endZone();
        }
    }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

private:
    bool on_;
};

// ---- Resumos (para a janela Profiler e os testes)

// Uma zona agregada: zonas com o mesmo nome sob o mesmo caminho viram uma linha.
struct ZoneSummary {
    std::string path; // "Atualizar/Scripts/jogador.lua"
    const char* name = "";
    int depth = 0;
    double ms = 0.0;    // total no quadro (média, em averageZones)
    double maxMs = 0.0; // maior valor entre os quadros (averageZones)
    double calls = 0.0; // chamadas por quadro
    double selfMs = 0.0; // sem os filhos
};

// Em ordem de árvore (pai antes dos filhos, irmãos na ordem em que apareceram).
std::vector<ZoneSummary> summarize(const Frame& frame);
// Média dos últimos `count` quadros do histórico (todos, se count for 0).
std::vector<ZoneSummary> averageZones(const std::deque<Frame>& frames, std::size_t count);

struct FrameStats {
    double averageMs = 0.0;
    double minMs = 0.0;
    double maxMs = 0.0;
    double worstPercentMs = 0.0; // média do 1% mais lento ("1% low")
    std::size_t frames = 0;
};
FrameStats frameStats(const std::deque<Frame>& frames, std::size_t count);

// Formato Trace Event (JSON) que o Perfetto (ui.perfetto.dev) e o chrome://tracing abrem.
std::string toTraceJson(const std::deque<Frame>& frames);

} // namespace izi::profiler

#define IZI_PROFILE_CONCAT2(a, b) a##b
#define IZI_PROFILE_CONCAT(a, b) IZI_PROFILE_CONCAT2(a, b)
#define IZI_PROFILE(name) ::izi::profiler::Scope IZI_PROFILE_CONCAT(izi_profile_scope_, __LINE__)(name)
