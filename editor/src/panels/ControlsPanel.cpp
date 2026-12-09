#include "panels/Panels.h"

#include "Editor.h"
#include "Theme.h"
#include "Widgets.h"

#include <izi/app/Input.h>
#include <izi/scene/InputMap.h>

#include <imgui.h>
#include <imgui_stdlib.h>

#include <algorithm>

namespace izi::editor {

namespace {

// Uma ligação como "botão" com o nome legível; clicar tira a ligação.
bool bindingChip(const std::string& binding) {
    const std::string label = Input::bindingLabel(binding) + "  x##" + binding;
    const bool valid = Input::isValidBinding(binding);
    if (!valid) {
        ImGui::PushStyleColor(ImGuiCol_Text, theme::kError);
    }
    const bool clicked = ImGui::SmallButton(label.c_str());
    if (!valid) {
        ImGui::PopStyleColor();
    }
    ImGui::SetItemTooltip("%s\nClique para tirar", binding.c_str());
    return clicked;
}

} // namespace

void ControlsPanel::draw(Editor& editor, const Input& input, bool* open) {
    if (!ImGui::Begin(window::kControls, open)) {
        capture_.reset();
        ImGui::End();
        return;
    }
    InputMap map = editor.inputMap();
    bool changed = false;

    // ---- Esperando uma tecla ou botão
    if (capture_) {
        if (capture_->action >= map.actions.size() || input.pressed(SDL_SCANCODE_ESCAPE)) {
            capture_.reset();
        } else if (ImGui::GetFrameCount() > capture_->sinceFrame) {
            if (const auto binding = input.capturedBinding();
                binding && Input::isGamepadBinding(*binding) == capture_->gamepad) {
                auto& bindings = map.actions[capture_->action].bindings;
                if (std::find(bindings.begin(), bindings.end(), *binding) == bindings.end()) {
                    bindings.push_back(*binding);
                    changed = true;
                }
                capture_.reset();
            }
        }
    }

    ImGui::TextWrapped("Os scripts perguntam pela ação, não pela tecla: input.pressed(\"pular\"). "
                       "Quem joga pode trocar as teclas no menu de pausa (Esc ou Start).");
    ImGui::Spacing();

    const PlayerInput live = input.playerInput();
    std::optional<std::size_t> toRemove;
    constexpr ImGuiTableFlags kFlags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                       ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_PadOuterX;
    if (ImGui::BeginTable("acoes", 5, kFlags)) {
        ImGui::TableSetupColumn("Ação", ImGuiTableColumnFlags_WidthStretch, 1.5f);
        ImGui::TableSetupColumn("No script", ImGuiTableColumnFlags_WidthStretch, 0.7f);
        ImGui::TableSetupColumn("Teclado", ImGuiTableColumnFlags_WidthStretch, 1.6f);
        ImGui::TableSetupColumn("Controle", ImGuiTableColumnFlags_WidthStretch, 1.8f);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, ui::em(1.6f));
        ImGui::TableHeadersRow();
        for (std::size_t i = 0; i < map.actions.size(); ++i) {
            InputAction& action = map.actions[i];
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextRow();

            // Nome mostrado ao jogador + luz acesa quando a ação está acionada agora.
            ImGui::TableNextColumn();
            const ActionState* state = live.action(action.name);
            const float value = state ? state->value : 0.0f;
            const ImVec2 dot = ImGui::GetCursorScreenPos();
            const float radius = ui::em(0.28f);
            ImGui::GetWindowDrawList()->AddCircleFilled(
                {dot.x + radius, dot.y + ImGui::GetFrameHeight() * 0.5f}, radius,
                value > 0.0f ? ui::color(theme::kSuccess, 0.35f + 0.65f * value)
                             : ImGui::GetColorU32(ImGuiCol_FrameBg));
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + radius * 2.0f + ui::em(0.4f));
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::InputText("##label", &action.label)) {
                changed = true; // o mapa é relido a cada quadro: cada edição já vai para o projeto
            }

            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%s", action.name.c_str());
            if (InputMap::isBuiltin(action.name)) {
                ImGui::SetItemTooltip("Ação do personagem (sempre existe)");
            }

            // Ligações: teclado e controle em colunas separadas.
            for (const bool gamepad : {false, true}) {
                ImGui::TableNextColumn();
                std::optional<std::string> removed;
                for (const std::string& binding : action.bindings) {
                    if (Input::isGamepadBinding(binding) != gamepad) {
                        continue;
                    }
                    if (bindingChip(binding)) {
                        removed = binding;
                    }
                    ImGui::SameLine(0.0f, ui::em(0.3f));
                    if (ImGui::GetContentRegionAvail().x < ui::em(4.0f)) {
                        ImGui::NewLine();
                    }
                }
                if (removed) {
                    std::erase(action.bindings, *removed);
                    changed = true;
                }
                const bool waiting = capture_ && capture_->action == i && capture_->gamepad == gamepad;
                if (waiting) {
                    ImGui::TextColored(theme::kAccent, gamepad ? "aperte um botão..." : "aperte uma tecla...");
                } else if (ImGui::SmallButton(gamepad ? "+##pad" : "+##tecla")) {
                    capture_ = Capture{i, gamepad, ImGui::GetFrameCount()};
                }
                if (!waiting) {
                    ImGui::SetItemTooltip(gamepad ? "Adicionar botão ou analógico do controle"
                                                  : "Adicionar tecla");
                }
            }

            ImGui::TableNextColumn();
            if (!InputMap::isBuiltin(action.name)) {
                if (ImGui::SmallButton("x")) {
                    toRemove = i;
                }
                ImGui::SetItemTooltip("Apagar a ação");
            } else if (action.bindings != InputMap::defaultBindings(action.name)) {
                if (ImGui::SmallButton("<")) {
                    action.bindings = InputMap::defaultBindings(action.name);
                    changed = true;
                }
                ImGui::SetItemTooltip("Voltar às teclas padrão");
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (capture_) {
        ImGui::TextColored(theme::kAccent, "Esc cancela.");
    }
    if (toRemove) {
        map.actions.erase(map.actions.begin() + static_cast<std::ptrdiff_t>(*toRemove));
        capture_.reset();
        changed = true;
    }

    // ---- Nova ação
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    ImGui::SetNextItemWidth(ui::em(12.0f));
    const bool enter = ImGui::InputTextWithHint("##nova", "nome no script (ex.: atacar)", &newName_,
                                                ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if (ImGui::Button("Nova ação") || enter) {
        if (!InputMap::validName(newName_)) {
            error_ = "Use letras minúsculas sem acento, números e _, começando por letra.";
        } else if (map.find(newName_)) {
            error_ = "Já existe uma ação '" + newName_ + "'.";
        } else {
            std::string label = newName_;
            label[0] = static_cast<char>(label[0] - 'a' + 'A');
            std::replace(label.begin(), label.end(), '_', ' ');
            map.actions.push_back({newName_, label, {}});
            capture_ = Capture{map.actions.size() - 1, false, ImGui::GetFrameCount()};
            newName_.clear();
            error_.clear();
            changed = true;
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Restaurar padrão")) {
        ImGui::OpenPopup("restaurar");
    }
    if (ImGui::BeginPopup("restaurar")) {
        ImGui::TextUnformatted("Apagar as ações criadas e voltar às teclas padrão?");
        if (ImGui::Button("Restaurar")) {
            map = InputMap::defaults();
            capture_.reset();
            changed = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancelar")) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (!error_.empty()) {
        ImGui::TextColored(theme::kError, "%s", error_.c_str());
    }

    if (changed) {
        editor.setInputMap(std::move(map));
    }
    ImGui::End();
}

} // namespace izi::editor
