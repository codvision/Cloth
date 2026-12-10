#include "panels/Panels.h"

#include "Editor.h"
#include "PlatformShell.h"
#include "Theme.h"
#include "Widgets.h"

#include <izi/core/Log.h>
#include <izi/core/Profiler.h>
#include <izi/render/SceneRenderer.h>

#include <imgui.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <format>
#include <fstream>
#include <functional>
#include <string_view>

namespace izi::editor {
namespace {

constexpr std::size_t kAverageFrames = 120;

// Cor estável por nome: a mesma zona tem a mesma cor no gráfico, na linha do tempo e na tabela.
ImU32 zoneColor(std::string_view name, float alpha = 1.0f) {
    const std::size_t hash = std::hash<std::string_view>{}(name);
    const float hue = static_cast<float>(hash % 360) / 360.0f;
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    ImGui::ColorConvertHSVtoRGB(hue, 0.50f, 0.85f, r, g, b);
    return ImGui::GetColorU32(ImVec4(r, g, b, alpha));
}

// As zonas de primeiro nível com nome conhecido têm cores fixas (a espera é cinza).
ImU32 topColor(std::string_view name) {
    if (name == "Esperar GPU e vsync") {
        return ImGui::GetColorU32(ImVec4(0.42f, 0.44f, 0.48f, 1.0f));
    }
    return zoneColor(name);
}

std::string timestamp() {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    char text[32];
    std::strftime(text, sizeof(text), "%Y%m%d-%H%M%S", &local);
    return text;
}

} // namespace

void ProfilerPanel::draw(Editor& editor, SceneRenderer& renderer, bool* open) {
    ImGui::SetNextWindowSize(ImVec2(900.0f, 560.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin(window::kProfiler, open)) {
        ImGui::End();
        return;
    }
    const std::deque<profiler::Frame>& frames = profiler::history();

    // ---- Barra de cima
    bool paused = profiler::paused();
    if (ImGui::Button(paused ? "Continuar" : "Pausar")) {
        profiler::setPaused(!paused);
        paused = !paused;
        if (!paused) {
            selected_.reset();
        }
    }
    ImGui::SetItemTooltip("Congela o histórico para examinar um quadro. Clique numa barra do gráfico para "
                          "escolher o quadro (pausa sozinho).");
    ImGui::SameLine();
    bool gpu = renderer.gpuTiming();
    if (ImGui::Checkbox("Medir GPU por etapa", &gpu)) {
        renderer.setGpuTiming(gpu);
    }
    ImGui::SetItemTooltip("Mede quanto cada etapa do desenho (sombras, cena, névoa, bloom...) leva na GPU.\n"
                          "Enquanto ligado, a CPU espera a GPU a cada etapa: o jogo fica um pouco mais lento\n"
                          "e o tempo total do quadro deixa de valer como referência.");
    ImGui::SameLine();
    if (ImGui::Button("Limpar")) {
        profiler::clear();
        selected_.reset();
    }
    ImGui::SameLine();
    if (ImGui::Button("Salvar captura")) {
        const std::filesystem::path folder = editor.projectRoot() / "perfil";
        std::error_code ec;
        std::filesystem::create_directories(folder, ec);
        const std::filesystem::path file = folder / std::format("captura-{}.json", timestamp());
        std::ofstream out(file, std::ios::binary);
        out << profiler::toTraceJson(frames);
        if (out) {
            lastCapture_ = file;
            log::info("Captura do profiler salva em {} (abra em ui.perfetto.dev)", file.string());
        } else {
            log::error("Não foi possível salvar a captura em {}", file.string());
        }
    }
    ImGui::SetItemTooltip("Grava os últimos %zu quadros em perfil/captura-....json, no formato que o Perfetto "
                          "(ui.perfetto.dev) e o chrome://tracing abrem.",
                          profiler::kHistory);
    if (!lastCapture_.empty()) {
        ImGui::SameLine();
        if (ImGui::Button("Mostrar arquivo")) {
            revealInExplorer(lastCapture_);
        }
    }

    if (frames.empty()) {
        ImGui::TextDisabled("Sem quadros medidos ainda.");
        ImGui::End();
        return;
    }
    if (selected_ && *selected_ >= frames.size()) {
        selected_.reset();
    }
    const std::size_t current = selected_.value_or(frames.size() - 1);
    const profiler::Frame& frame = frames[current];

    // ---- Números
    const profiler::FrameStats stats = profiler::frameStats(frames, kAverageFrames);
    ImGui::TextUnformatted(std::format("Média {:.2f} ms ({:.0f} FPS)", stats.averageMs,
                                       1000.0 / std::max(stats.averageMs, 0.001))
                               .c_str());
    ImGui::SameLine();
    ImGui::TextDisabled("mín %.2f   máx %.2f   1%% mais lentos %.2f ms   (últimos %zu quadros)", stats.minMs,
                        stats.maxMs, stats.worstPercentMs, stats.frames);

    drawHistory(frames, current);
    drawTimeline(frame);

    // ---- Tabelas
    if (ImGui::BeginTabBar("abas")) {
        if (ImGui::BeginTabItem("CPU")) {
            ImGui::Checkbox("Média dos últimos quadros", &average_);
            ImGui::SetItemTooltip("Desligado, mostra só o quadro escolhido no gráfico.");
            const std::vector<profiler::ZoneSummary> zones =
                average_ ? profiler::averageZones(frames, kAverageFrames) : profiler::summarize(frame);
            const double total = average_ ? stats.averageMs : frame.ms();
            drawZoneTable(zones, total);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("GPU")) {
            drawGpu(frames, frame, renderer.gpuTiming());
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Contadores")) {
            if (frame.counters.empty()) {
                ImGui::TextDisabled("Nenhum contador neste quadro.");
            }
            for (const profiler::Counter& c : frame.counters) {
                ImGui::TextUnformatted(c.name);
                ImGui::SameLine(ui::em(14.0f));
                ImGui::Text("%.0f", c.value);
            }
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::End();
}

void ProfilerPanel::drawHistory(const std::deque<profiler::Frame>& frames, std::size_t current) {
    const float height = ui::em(5.5f);
    const ImVec2 size{ImGui::GetContentRegionAvail().x, height};
    const ImVec2 min = ImGui::GetCursorScreenPos();
    const ImVec2 max{min.x + size.x, min.y + size.y};
    ImGui::InvisibleButton("##historico", ImVec2(std::max(size.x, 1.0f), size.y));
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(min, max, ImGui::GetColorU32(ImVec4(0.08f, 0.09f, 0.11f, 1.0f)));

    double peak = 1000.0 / 30.0;
    for (const profiler::Frame& f : frames) {
        peak = std::max(peak, f.ms());
    }
    peak = std::min(peak, 200.0);
    const auto yOf = [&](double ms) {
        return max.y - static_cast<float>(std::min(ms / peak, 1.0)) * (size.y - 4.0f);
    };
    // Referências de 60 e 30 FPS (o texto some quando as linhas ficam coladas)
    const bool roomForLabels = yOf(1000.0 / 60.0) - yOf(1000.0 / 30.0) > ImGui::GetTextLineHeight();
    for (const double ms : {1000.0 / 60.0, 1000.0 / 30.0}) {
        const float y = yOf(ms);
        dl->AddLine({min.x, y}, {max.x, y}, ImGui::GetColorU32(ImVec4(1, 1, 1, 0.12f)));
        if (roomForLabels || ms > 20.0) {
            dl->AddText({min.x + 4.0f, y - ImGui::GetTextLineHeight()}, ImGui::GetColorU32(ImVec4(1, 1, 1, 0.35f)),
                        ms < 20.0 ? "60 FPS" : "30 FPS");
        }
    }

    const float barWidth = size.x / static_cast<float>(profiler::kHistory);
    const float startX = max.x - barWidth * static_cast<float>(frames.size());
    std::optional<std::size_t> hoveredFrame;
    for (std::size_t i = 0; i < frames.size(); ++i) {
        const profiler::Frame& f = frames[i];
        const float x0 = startX + barWidth * static_cast<float>(i);
        const float x1 = x0 + std::max(barWidth - 1.0f, 1.0f);
        // A barra é empilhada com as zonas de primeiro nível; o resto do quadro fica escuro.
        float y = max.y;
        for (const profiler::Zone& zone : f.zones) {
            if (zone.depth != 0) {
                continue;
            }
            const float h = static_cast<float>(static_cast<double>(zone.end - zone.start) / 1e6 / peak) *
                            (size.y - 4.0f);
            dl->AddRectFilled({x0, std::max(y - h, min.y)}, {x1, y}, topColor(zone.name));
            y -= h;
        }
        if (yOf(f.ms()) < y) {
            dl->AddRectFilled({x0, yOf(f.ms())}, {x1, y}, ImGui::GetColorU32(ImVec4(0.3f, 0.3f, 0.34f, 0.6f)));
        }
        if (i == current && selected_) {
            dl->AddRect({x0 - 1.0f, min.y}, {x1 + 1.0f, max.y}, ImGui::GetColorU32(theme::kAccent), 0.0f, 0, 1.5f);
        }
        if (hovered && ImGui::GetMousePos().x >= x0 && ImGui::GetMousePos().x < x0 + barWidth) {
            hoveredFrame = i;
        }
    }
    if (hoveredFrame) {
        const profiler::Frame& f = frames[*hoveredFrame];
        ImGui::SetTooltip("Quadro %llu: %.2f ms\nClique para examinar", static_cast<unsigned long long>(f.index),
                          f.ms());
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            selected_ = *hoveredFrame;
            profiler::setPaused(true);
        }
    }
}

void ProfilerPanel::drawTimeline(const profiler::Frame& frame) {
    int rows = 1;
    for (const profiler::Zone& zone : frame.zones) {
        rows = std::max(rows, zone.depth + 1);
    }
    rows = std::min(rows, 8);
    const float rowHeight = ImGui::GetTextLineHeight() + 6.0f;
    const ImVec2 size{ImGui::GetContentRegionAvail().x, rowHeight * static_cast<float>(rows) + 4.0f};
    const ImVec2 min = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##linha", ImVec2(std::max(size.x, 1.0f), size.y));
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(min, {min.x + size.x, min.y + size.y}, ImGui::GetColorU32(ImVec4(0.08f, 0.09f, 0.11f, 1.0f)));
    const double duration = std::max<double>(static_cast<double>(frame.duration), 1.0);
    const ImVec2 mouse = ImGui::GetMousePos();
    const profiler::Zone* under = nullptr;
    dl->PushClipRect(min, {min.x + size.x, min.y + size.y}, true);
    for (const profiler::Zone& zone : frame.zones) {
        if (zone.depth >= rows) {
            continue;
        }
        const float x0 = min.x + static_cast<float>(static_cast<double>(zone.start) / duration) * size.x;
        const float x1 = std::max(min.x + static_cast<float>(static_cast<double>(zone.end) / duration) * size.x,
                                  x0 + 1.0f);
        const float y0 = min.y + 2.0f + rowHeight * static_cast<float>(zone.depth);
        const float y1 = y0 + rowHeight - 2.0f;
        dl->AddRectFilled({x0, y0}, {x1, y1}, zone.depth == 0 ? topColor(zone.name) : zoneColor(zone.name));
        const std::string label = std::format("{} {:.2f}", zone.name, static_cast<double>(zone.end - zone.start) / 1e6);
        if (ImGui::CalcTextSize(label.c_str()).x + 6.0f < x1 - x0) {
            dl->AddText({x0 + 3.0f, y0 + 2.0f}, IM_COL32(16, 16, 20, 255), label.c_str());
        } else if (ImGui::CalcTextSize(zone.name).x + 6.0f < x1 - x0) {
            dl->AddText({x0 + 3.0f, y0 + 2.0f}, IM_COL32(16, 16, 20, 255), zone.name);
        }
        if (hovered && mouse.x >= x0 && mouse.x <= x1 && mouse.y >= y0 && mouse.y <= y1) {
            under = &zone;
        }
    }
    dl->PopClipRect();
    if (under) {
        ImGui::SetTooltip("%s\n%.3f ms (início em %.3f ms)", under->name,
                          static_cast<double>(under->end - under->start) / 1e6,
                          static_cast<double>(under->start) / 1e6);
    }
}

void ProfilerPanel::drawZoneTable(const std::vector<profiler::ZoneSummary>& zones, double totalMs) {
    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
                                  ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable;
    if (!ImGui::BeginTable("zonas", 5, flags)) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Zona", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("ms", ImGuiTableColumnFlags_WidthFixed, ui::em(5.0f));
    ImGui::TableSetupColumn("Próprio", ImGuiTableColumnFlags_WidthFixed, ui::em(5.0f));
    ImGui::TableSetupColumn("Máx", ImGuiTableColumnFlags_WidthFixed, ui::em(5.0f));
    ImGui::TableSetupColumn("Vezes", ImGuiTableColumnFlags_WidthFixed, ui::em(4.0f));
    ImGui::TableHeadersRow();
    int skipDeeperThan = -1;
    for (std::size_t i = 0; i < zones.size(); ++i) {
        const profiler::ZoneSummary& z = zones[i];
        if (skipDeeperThan >= 0) {
            if (z.depth > skipDeeperThan) {
                continue;
            }
            skipDeeperThan = -1;
        }
        const bool leaf = i + 1 >= zones.size() || zones[i + 1].depth <= z.depth;
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::PushID(z.path.c_str());
        ImGuiTreeNodeFlags nodeFlags = ImGuiTreeNodeFlags_SpanAllColumns | ImGuiTreeNodeFlags_NoTreePushOnOpen;
        if (leaf) {
            nodeFlags |= ImGuiTreeNodeFlags_Leaf;
        }
        if (z.depth < 2) {
            nodeFlags |= ImGuiTreeNodeFlags_DefaultOpen;
        }
        ImGui::Indent(static_cast<float>(z.depth) * ui::em(0.9f));
        // Faixa colorida com a fração do quadro, atrás do nome.
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float width = ImGui::GetContentRegionAvail().x;
        const float fraction = totalMs > 0.0 ? static_cast<float>(std::min(z.ms / totalMs, 1.0)) : 0.0f;
        ImGui::GetWindowDrawList()->AddRectFilled(at, {at.x + width * fraction, at.y + ImGui::GetTextLineHeight()},
                                                  zoneColor(z.name, 0.28f));
        const bool open = ImGui::TreeNodeEx("##no", nodeFlags, "%s", z.name);
        ImGui::Unindent(static_cast<float>(z.depth) * ui::em(0.9f));
        ImGui::PopID();
        if (!leaf && !open) {
            skipDeeperThan = z.depth;
        }
        ImGui::TableNextColumn();
        ImGui::Text("%.3f", z.ms);
        ImGui::TableNextColumn();
        ImGui::TextDisabled("%.3f", z.selfMs);
        ImGui::TableNextColumn();
        ImGui::TextDisabled("%.3f", z.maxMs);
        ImGui::TableNextColumn();
        if (z.calls == std::floor(z.calls)) {
            ImGui::TextDisabled("%.0f", z.calls);
        } else {
            ImGui::TextDisabled("%.1f", z.calls);
        }
    }
    ImGui::EndTable();
}

void ProfilerPanel::drawGpu(const std::deque<profiler::Frame>& frames, const profiler::Frame& frame, bool measuring) {
    if (!measuring) {
        ImGui::TextWrapped("Ligue \"Medir GPU por etapa\" para ver quanto cada etapa do desenho leva na GPU.");
        ImGui::Spacing();
        ImGui::TextDisabled("Sem a medição, a zona \"Esperar GPU e vsync\" da aba CPU mostra quanto a CPU ficou "
                            "parada esperando a GPU (ou o vsync).");
        if (frame.gpu.empty()) {
            return;
        }
    }
    // Média das etapas nos últimos quadros que mediram a GPU.
    std::vector<profiler::GpuPass> average;
    std::size_t measured = 0;
    for (std::size_t i = frames.size() > kAverageFrames ? frames.size() - kAverageFrames : 0; i < frames.size(); ++i) {
        if (frames[i].gpu.empty()) {
            continue;
        }
        ++measured;
        for (const profiler::GpuPass& pass : frames[i].gpu) {
            auto it = std::find_if(average.begin(), average.end(),
                                   [&](const profiler::GpuPass& p) { return std::string_view(p.name) == pass.name; });
            if (it == average.end()) {
                average.push_back({pass.name, 0.0});
                it = average.end() - 1;
            }
            it->ms += pass.ms;
        }
    }
    if (measured == 0) {
        ImGui::TextDisabled("Esperando o primeiro quadro medido...");
        return;
    }
    double total = 0.0;
    for (profiler::GpuPass& pass : average) {
        pass.ms /= static_cast<double>(measured);
        total += pass.ms;
    }
    ImGui::Text("GPU: %.2f ms por quadro (média de %zu quadros)", total, measured);
    ImGui::TextDisabled("Cada etapa é enviada e esperada sozinha: os números servem para comparar as etapas.");
    if (!ImGui::BeginTable("gpu", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
        return;
    }
    ImGui::TableSetupColumn("Etapa", ImGuiTableColumnFlags_WidthFixed, ui::em(12.0f));
    ImGui::TableSetupColumn("ms", ImGuiTableColumnFlags_WidthFixed, ui::em(5.0f));
    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableHeadersRow();
    for (const profiler::GpuPass& pass : average) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(pass.name);
        ImGui::TableNextColumn();
        ImGui::Text("%.3f", pass.ms);
        ImGui::TableNextColumn();
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float width = ImGui::GetContentRegionAvail().x;
        const float fraction = total > 0.0 ? static_cast<float>(pass.ms / total) : 0.0f;
        ImGui::GetWindowDrawList()->AddRectFilled(
            {at.x, at.y + 2.0f}, {at.x + width * fraction, at.y + ImGui::GetTextLineHeight() - 2.0f}, zoneColor(pass.name));
        ImGui::Dummy(ImVec2(width, ImGui::GetTextLineHeight()));
    }
    ImGui::EndTable();
}

} // namespace izi::editor
