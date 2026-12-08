#include "panels/Panels.h"

#include "Editor.h"
#include "Theme.h"
#include "Widgets.h"

#include <izi/core/Text.h>
#include <izi/script/LuaSyntax.h>

#include <imgui_stdlib.h>

#include <vector>

namespace izi::editor {

void ConsolePanel::draw(Editor& editor, bool* open, ImFont* monospace) {
    if (!ImGui::Begin(window::kConsole, open)) {
        ImGui::End();
        return;
    }
    log::MemorySink& sink = editor.logSink();

    if (ImGui::Button("Limpar")) {
        sink.clear();
    }
    ImGui::SameLine();
    ImGui::Checkbox("Erros", &showError_);
    ImGui::SameLine();
    ImGui::Checkbox("Avisos", &showWarn_);
    ImGui::SameLine();
    ImGui::Checkbox("Info", &showInfo_);
    ImGui::SameLine();
    ImGui::Checkbox("Trace", &showTrace_);
    ImGui::SameLine();
    ImGui::Checkbox("Rolar", &autoScroll_);
    ImGui::SetItemTooltip("Acompanhar as mensagens novas");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##filtro", "Filtrar...", &filter_);

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4{0.06f, 0.067f, 0.08f, 1.0f});
    ImGui::BeginChild("##mensagens", {0, 0}, ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
    if (monospace) {
        ImGui::PushFont(monospace, 0.0f);
    }

    sink.read([&](const std::deque<log::Record>& records) {
        std::vector<const log::Record*> visible;
        visible.reserve(records.size());
        for (const log::Record& record : records) {
            const bool levelVisible = (record.level == log::Level::Trace && showTrace_) ||
                                      (record.level == log::Level::Info && showInfo_) ||
                                      (record.level == log::Level::Warn && showWarn_) ||
                                      (record.level == log::Level::Error && showError_);
            if (levelVisible && (filter_.empty() || record.message.find(filter_) != std::string::npos)) {
                visible.push_back(&record);
            }
        }

        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(visible.size()));
        while (clipper.Step()) {
            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                const log::Record& r = *visible[static_cast<std::size_t>(i)];
                ImVec4 color = ImGui::GetStyleColorVec4(ImGuiCol_Text);
                if (r.level == log::Level::Error) {
                    color = theme::kError;
                } else if (r.level == log::Level::Warn) {
                    color = theme::kWarning;
                } else if (r.level == log::Level::Trace) {
                    color = theme::kTextMuted;
                }
                ImGui::TextDisabled("%8.2f", r.time);
                ImGui::SameLine();
                ImGui::TextColored(color, "%s", r.message.c_str());
                // "scripts/x.lua:12: ..." abre o script na linha.
                if (ImGui::IsItemHovered() && r.message.find(".lua:") != std::string::npos) {
                    if (const auto location = code::findErrorLocation(r.message)) {
                        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                        ImGui::SetTooltip("Clique para abrir %s na linha %d", location->path.c_str(), location->line);
                        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                            editor.openCode(editor.projectRoot() / text::toPath(location->path), location->line);
                        }
                    }
                }
            }
        }
    });

    if (autoScroll_ && ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4.0f) {
        ImGui::SetScrollHereY(1.0f);
    }
    if (monospace) {
        ImGui::PopFont();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::End();
}

} // namespace izi::editor
