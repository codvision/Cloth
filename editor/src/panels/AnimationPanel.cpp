#include "panels/Panels.h"

#include "Editor.h"
#include "Theme.h"
#include "Widgets.h"

#include <izi/asset/Animation.h>
#include <izi/render/AssetManager.h>
#include <izi/render/ModelLibrary.h>
#include <izi/scene/Components.h>
#include <izi/scene/Scene.h>

#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <format>

namespace izi::editor {

namespace {

constexpr float kNodeWidth = 150.0f;
constexpr float kNodeHeight = 46.0f;
const glm::vec2 kAnyPosition{-220.0f, 0.0f}; // nó "Qualquer estado" (fixo)
constexpr const char* kUndo = "Editar máquina de estados";

float distanceToSegment(ImVec2 p, ImVec2 a, ImVec2 b) {
    const ImVec2 ab{b.x - a.x, b.y - a.y};
    const float length2 = ab.x * ab.x + ab.y * ab.y;
    float t = length2 > 1e-6f ? ((p.x - a.x) * ab.x + (p.y - a.y) * ab.y) / length2 : 0.0f;
    t = std::clamp(t, 0.0f, 1.0f);
    const float dx = a.x + ab.x * t - p.x;
    const float dy = a.y + ab.y * t - p.y;
    return std::sqrt(dx * dx + dy * dy);
}

// Animador da seleção: a própria entidade ou o primeiro descendente com um.
Entity findAnimated(Scene& scene, Entity entity) {
    if (!entity || entity.has<AnimatorComponent>()) {
        return entity;
    }
    for (const entt::entity child : scene.childrenOf(entity.handle())) {
        if (Entity found = findAnimated(scene, scene.wrap(child)); found && found.has<AnimatorComponent>()) {
            return found;
        }
    }
    return {};
}

const GpuModel* modelOf(Editor& editor, const Entity& entity) {
    const auto* renderer = entity.tryGet<MeshRendererComponent>();
    return renderer ? editor.assets().model(renderer->mesh) : nullptr;
}

// Combo de clipes do modelo (sem modelo, campo de texto).
void clipCombo(Editor& editor, const GpuModel* model, const char* id, std::string& value) {
    ImGui::PushID(id);
    if (!model || model->animations.empty()) {
        ImGui::InputText("##clipe", &value);
        editor.trackItem(kUndo, ImGui::IsItemDeactivatedAfterEdit());
        ImGui::PopID();
        return;
    }
    const int found = findClip(model->animations, value);
    const std::string preview =
        found >= 0 ? model->animations[static_cast<std::size_t>(found)].name : value + " (não existe)";
    if (ImGui::BeginCombo("##clipe", preview.c_str())) {
        for (const AnimationClip& clip : model->animations) {
            const std::string text = std::format("{}  ({:.2f} s)", clip.name, clip.duration);
            if (ImGui::Selectable(text.c_str(), clip.name == value) && clip.name != value) {
                const std::string name = clip.name;
                editor.execute(kUndo, [&] { value = name; });
            }
        }
        ImGui::EndCombo();
    }
    ImGui::PopID();
}

// Combo de parâmetros: os declarados e os automáticos do personagem.
void paramCombo(Editor& editor, const AnimationGraph& graph, const char* id, std::string& value, bool allowNone) {
    ImGui::PushID(id);
    const char* preview = value.empty() ? (allowNone ? "(nenhum)" : "(escolha)") : value.c_str();
    if (ImGui::BeginCombo("##param", preview)) {
        if (allowNone && ImGui::Selectable("(nenhum)", value.empty())) {
            editor.execute(kUndo, [&] { value.clear(); });
        }
        const auto option = [&](const std::string& name, const char* hint) {
            if (ImGui::Selectable(name.c_str(), name == value) && name != value) {
                editor.execute(kUndo, [&] { value = name; });
            }
            if (hint) {
                ImGui::SameLine();
                ImGui::TextDisabled("%s", hint);
            }
        };
        for (const AnimParam& param : graph.params) {
            option(param.name, animParamTypeLabel(param.type));
        }
        ImGui::Separator();
        for (const char* builtin : kBuiltinParams) {
            option(builtin, "personagem");
        }
        ImGui::EndCombo();
    }
    ImGui::PopID();
}

bool paramIsBool(const AnimationGraph& graph, const std::string& name) {
    if (name == kParamGrounded) {
        return true;
    }
    const AnimParam* param = graph.findParam(name);
    return param && param->type != AnimParamType::Number;
}

std::string uniqueName(const AnimationGraph& graph, const std::string& base) {
    std::string name = base;
    for (int i = 2; graph.findState(name); ++i) {
        name = std::format("{} {}", base, i);
    }
    return name;
}

} // namespace

void AnimationPanel::draw(Editor& editor, bool* open) {
    ImGui::SetNextWindowSize(ImVec2(1180.0f, 520.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin(window::kAnimation, open)) {
        ImGui::End();
        return;
    }
    Scene& scene = editor.scene();
    Entity entity = findAnimated(scene, editor.selected());
    if (!entity) {
        ImGui::TextDisabled("Selecione uma entidade com o componente Animação (modelo com esqueleto).");
        ImGui::TextDisabled("Ela pode ser o personagem: o modelo filho dele é encontrado sozinho.");
        ImGui::End();
        return;
    }
    if (entity.id() != entity_) {
        entity_ = entity.id();
        pick_ = Pick::None;
        linkFrom_.reset();
        dragging_.reset();
        fitPending_ = true;
    }
    AnimatorComponent& animator = entity.get<AnimatorComponent>();
    AnimationGraph& graph = animator.graph;
    const GpuModel* model = modelOf(editor, entity);
    const auto* live = scene.isPlaying() ? entity.tryGet<AnimatorStateComponent>() : nullptr;

    // ---- Barra de cima
    ImGui::TextUnformatted(entity.name().c_str());
    ImGui::SameLine();
    bool enabled = graph.enabled;
    if (ImGui::Checkbox("Usar máquina de estados", &enabled)) {
        editor.execute(kUndo, [&] { graph.enabled = enabled; });
    }
    ImGui::SetItemTooltip("Ligada, os estados abaixo comandam a animação (no lugar de \"Seguir personagem\").");
    ImGui::SameLine();
    if (ImGui::Button("Gerar do personagem")) {
        editor.execute("Gerar estados do personagem", [&] {
            const glm::vec2 keep = graph.states.empty() ? glm::vec2(0.0f) : graph.states.front().position;
            graph = AnimationGraph::characterDefault(animator.idleClip, animator.runClip, animator.jumpClip,
                                                     animator.fallClip, animator.crossfade);
            for (AnimStateNode& node : graph.states) {
                node.position += keep;
            }
        });
        pick_ = Pick::None;
        fitPending_ = true;
    }
    ImGui::SetItemTooltip("Parado, Correndo, Pulando e Caindo com os clipes do componente e os parâmetros "
                          "automáticos do personagem. Substitui o que houver aqui (Ctrl+Z desfaz).");
    ImGui::SameLine();
    if (ImGui::Button("+ Estado")) {
        editor.execute("Novo estado", [&] {
            AnimStateNode node;
            node.name = uniqueName(graph, "Estado");
            node.clip = animator.idleClip;
            node.position = glm::vec2(40.0f, 200.0f) - pan_ + glm::vec2(20.0f * static_cast<float>(graph.states.size()));
            graph.states.push_back(node);
        });
        pick_ = Pick::State;
        index_ = graph.states.size() - 1;
    }
    ImGui::SameLine();
    if (ImGui::Button("Enquadrar")) {
        fitPending_ = true;
    }
    ImGui::SetItemTooltip("Centraliza o grafo na área de desenho (F com o mouse sobre o grafo).");
    if (live) {
        ImGui::SameLine();
        ImGui::TextColored(theme::kSuccess, "Agora: %s", live->node.empty() ? live->clip.c_str() : live->node.c_str());
    }
    if (!graph.enabled && !graph.states.empty()) {
        ImGui::SameLine();
        ImGui::TextColored(theme::kWarning, "desligada");
    }

    const float sideWidth = 250.0f;
    const float propsWidth = 280.0f;

    // ---- Esquerda: parâmetros e eventos
    ImGui::BeginChild("lado", ImVec2(sideWidth, 0.0f), ImGuiChildFlags_Borders);
    drawParams(editor, graph, live);
    drawEvents(editor, graph, model);
    ImGui::EndChild();
    ImGui::SameLine();

    // ---- Centro: o grafo
    const float canvasWidth = std::max(ImGui::GetContentRegionAvail().x - propsWidth - ImGui::GetStyle().ItemSpacing.x, 100.0f);
    ImGui::BeginChild("grafo", ImVec2(canvasWidth, 0.0f), ImGuiChildFlags_Borders,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    drawGraph(editor, animator, model, live);
    ImGui::EndChild();
    ImGui::SameLine();

    // ---- Direita: o que está selecionado
    ImGui::BeginChild("props", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders);
    drawSelection(editor, graph, model);
    ImGui::EndChild();
    ImGui::End();
}

void AnimationPanel::drawParams(Editor& editor, AnimationGraph& graph, const AnimatorStateComponent* live) {
    ImGui::SeparatorText("Parâmetros");
    std::optional<std::size_t> remove;
    for (std::size_t i = 0; i < graph.params.size(); ++i) {
        AnimParam& param = graph.params[i];
        ImGui::PushID(static_cast<int>(i));
        ImGui::SetNextItemWidth(92.0f);
        std::string name = param.name;
        if (ImGui::InputText("##nome", &name, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll) ||
            (ImGui::IsItemDeactivatedAfterEdit() && name != param.name)) {
            if (!name.empty() && !graph.findParam(name)) {
                const std::string old = param.name;
                editor.execute("Renomear parâmetro", [&] {
                    param.name = name;
                    for (AnimTransition& t : graph.transitions) {
                        for (AnimCondition& c : t.conditions) {
                            if (c.param == old) {
                                c.param = name;
                            }
                        }
                    }
                    for (AnimStateNode& node : graph.states) {
                        if (node.speedParam == old) {
                            node.speedParam = name;
                        }
                    }
                });
            }
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(70.0f);
        if (ImGui::BeginCombo("##tipo", animParamTypeLabel(param.type), ImGuiComboFlags_NoArrowButton)) {
            for (const AnimParamType type : {AnimParamType::Number, AnimParamType::Bool, AnimParamType::Trigger}) {
                if (ImGui::Selectable(animParamTypeLabel(type), type == param.type) && type != param.type) {
                    editor.execute(kUndo, [&] { param.type = type; });
                }
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        if (live) {
            const auto it = live->params.find(param.name);
            ImGui::TextColored(theme::kSuccess, "%.2f", it != live->params.end() ? it->second : 0.0f);
        } else if (param.type == AnimParamType::Number) {
            ImGui::SetNextItemWidth(44.0f);
            ImGui::DragFloat("##valor", &param.value, 0.05f, 0.0f, 0.0f, "%.1f");
            editor.trackItem(kUndo, ImGui::IsItemDeactivatedAfterEdit());
            ImGui::SetItemTooltip("Valor inicial");
        } else if (param.type == AnimParamType::Bool) {
            bool on = param.value > 0.5f;
            if (ImGui::Checkbox("##valor", &on)) {
                editor.execute(kUndo, [&] { param.value = on ? 1.0f : 0.0f; });
            }
        } else {
            ImGui::Dummy(ImVec2(18.0f, 0.0f));
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("x")) {
            remove = i;
        }
        ImGui::PopID();
    }
    if (remove) {
        editor.execute("Excluir parâmetro", [&] { graph.params.erase(graph.params.begin() + static_cast<long>(*remove)); });
    }
    if (ImGui::SmallButton("+ parâmetro")) {
        editor.execute("Novo parâmetro", [&] {
            std::string name = "parametro";
            for (int i = 2; graph.findParam(name); ++i) {
                name = std::format("parametro{}", i);
            }
            graph.params.push_back({name, AnimParamType::Number, 0.0f});
        });
    }
    ImGui::TextDisabled("Do personagem:");
    for (const char* builtin : kBuiltinParams) {
        if (live) {
            const auto it = live->params.find(builtin);
            ImGui::TextDisabled("  %s", builtin);
            ImGui::SameLine();
            ImGui::TextColored(theme::kSuccess, "%.2f", it != live->params.end() ? it->second : 0.0f);
        } else {
            ImGui::TextDisabled("  %s", builtin);
        }
    }
    ImGui::Spacing();
}

void AnimationPanel::drawEvents(Editor& editor, AnimationGraph& graph, const GpuModel* model) {
    ImGui::SeparatorText("Eventos");
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextDisabled("O script recebe onAnimationEvent(nome) quando o clipe passa pelo tempo.");
    ImGui::PopTextWrapPos();
    std::optional<std::size_t> remove;
    for (std::size_t i = 0; i < graph.events.size(); ++i) {
        AnimEvent& event = graph.events[i];
        ImGui::PushID(static_cast<int>(i) + 1000);
        ImGui::SetNextItemWidth(-28.0f);
        clipCombo(editor, model, "clipe", event.clip);
        ImGui::SameLine();
        if (ImGui::SmallButton("x")) {
            remove = i;
        }
        ImGui::SetNextItemWidth(60.0f);
        ImGui::DragFloat("##tempo", &event.time, 0.01f, 0.0f, 600.0f, "%.2f s");
        editor.trackItem(kUndo, ImGui::IsItemDeactivatedAfterEdit());
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##nome", "nome", &event.name);
        editor.trackItem(kUndo, ImGui::IsItemDeactivatedAfterEdit());
        ImGui::Separator();
        ImGui::PopID();
    }
    if (remove) {
        editor.execute("Excluir evento", [&] { graph.events.erase(graph.events.begin() + static_cast<long>(*remove)); });
    }
    if (ImGui::SmallButton("+ evento")) {
        editor.execute("Novo evento", [&] {
            AnimEvent event;
            event.clip = graph.states.empty() ? std::string() : graph.states.front().clip;
            event.name = "passo";
            graph.events.push_back(event);
        });
    }
}

void AnimationPanel::drawGraph(Editor& editor, AnimatorComponent& animator, const GpuModel* model,
                               const AnimatorStateComponent* live) {
    AnimationGraph& graph = animator.graph;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 canvasMin = ImGui::GetCursorScreenPos();
    const ImVec2 canvasSize = ImGui::GetContentRegionAvail();
    const ImVec2 canvasMax{canvasMin.x + canvasSize.x, canvasMin.y + canvasSize.y};
    dl->AddRectFilled(canvasMin, canvasMax, ui::color({0.09f, 0.10f, 0.12f, 1.0f}));
    // Grade
    const float grid = 32.0f;
    for (float x = std::fmod(pan_.x, grid); x < canvasSize.x; x += grid) {
        dl->AddLine({canvasMin.x + x, canvasMin.y}, {canvasMin.x + x, canvasMax.y}, ui::color({1, 1, 1, 0.04f}));
    }
    for (float y = std::fmod(pan_.y, grid); y < canvasSize.y; y += grid) {
        dl->AddLine({canvasMin.x, canvasMin.y + y}, {canvasMax.x, canvasMin.y + y}, ui::color({1, 1, 1, 0.04f}));
    }

    ImGui::SetNextItemAllowOverlap();
    ImGui::InvisibleButton("##canvas", ImVec2(std::max(canvasSize.x, 1.0f), std::max(canvasSize.y, 1.0f)),
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
                               ImGuiButtonFlags_MouseButtonMiddle);
    const bool canvasHovered = ImGui::IsItemHovered();
    if (canvasHovered && !ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_F, false)) {
        fitPending_ = true;
    }
    if (fitPending_ && canvasSize.x > 60.0f && canvasSize.y > 60.0f) {
        // Enquadra todos os nós (inclusive "Qualquer estado") no centro da área.
        glm::vec2 lo = kAnyPosition;
        glm::vec2 hi = kAnyPosition + glm::vec2(kNodeWidth, kNodeHeight);
        for (const AnimStateNode& node : graph.states) {
            lo = glm::min(lo, node.position);
            hi = glm::max(hi, node.position + glm::vec2(kNodeWidth, kNodeHeight));
        }
        pan_ = glm::vec2(canvasSize.x, canvasSize.y) * 0.5f - (lo + hi) * 0.5f;
        fitPending_ = false;
    }
    const ImVec2 origin{canvasMin.x + pan_.x, canvasMin.y + pan_.y};
    const ImVec2 mouse = ImGui::GetMousePos();
    const auto nodeMin = [&](const glm::vec2& position) { return ImVec2(origin.x + position.x, origin.y + position.y); };
    const auto nodeCenter = [&](const glm::vec2& position) {
        return ImVec2(origin.x + position.x + kNodeWidth * 0.5f, origin.y + position.y + kNodeHeight * 0.5f);
    };
    const auto positionOf = [&](const std::string& name) -> std::optional<glm::vec2> {
        if (name == kAnyState) {
            return kAnyPosition;
        }
        const AnimStateNode* node = graph.findState(name);
        return node ? std::optional<glm::vec2>(node->position) : std::nullopt;
    };
    const auto inside = [&](const glm::vec2& position) {
        const ImVec2 min = nodeMin(position);
        return mouse.x >= min.x && mouse.x <= min.x + kNodeWidth && mouse.y >= min.y && mouse.y <= min.y + kNodeHeight;
    };

    dl->PushClipRect(canvasMin, canvasMax, true);

    // ---- Transições (setas)
    std::optional<std::size_t> hoveredTransition;
    for (std::size_t i = 0; i < graph.transitions.size(); ++i) {
        const AnimTransition& t = graph.transitions[i];
        const auto from = positionOf(t.from);
        const auto to = positionOf(t.to);
        if (!from || !to) {
            continue;
        }
        ImVec2 a = nodeCenter(*from);
        ImVec2 b = nodeCenter(*to);
        // Desloca para o lado: ida e volta entre os mesmos estados não se sobrepõem.
        const float dx = b.x - a.x;
        const float dy = b.y - a.y;
        const float length = std::max(std::sqrt(dx * dx + dy * dy), 1.0f);
        const ImVec2 side{-dy / length * 7.0f, dx / length * 7.0f};
        a = {a.x + side.x, a.y + side.y};
        b = {b.x + side.x, b.y + side.y};
        const bool selected = pick_ == Pick::Transition && index_ == i;
        const bool hovered = canvasHovered && !linkFrom_ && distanceToSegment(mouse, a, b) < 6.0f;
        if (hovered) {
            hoveredTransition = i;
        }
        const ImVec4 tint = selected ? theme::kAccent : hovered ? ImVec4(0.9f, 0.9f, 0.9f, 1.0f)
                            : t.from == kAnyState ? ImVec4(0.6f, 0.6f, 0.65f, 0.6f)
                                                  : ImVec4(0.75f, 0.78f, 0.85f, 0.9f);
        dl->AddLine(a, b, ui::color(tint), selected ? 2.5f : 1.6f);
        // Ponta da seta no meio do caminho.
        const ImVec2 mid{(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f};
        const ImVec2 dir{dx / length, dy / length};
        const ImVec2 normal{-dir.y, dir.x};
        dl->AddTriangleFilled({mid.x + dir.x * 7.0f, mid.y + dir.y * 7.0f},
                              {mid.x - dir.x * 5.0f + normal.x * 5.0f, mid.y - dir.y * 5.0f + normal.y * 5.0f},
                              {mid.x - dir.x * 5.0f - normal.x * 5.0f, mid.y - dir.y * 5.0f - normal.y * 5.0f},
                              ui::color(tint));
    }

    // ---- Nós
    std::optional<std::size_t> hoveredNode;
    bool hoveredAny = false;
    const auto drawNode = [&](const glm::vec2& position, const char* title, const char* subtitle, ImU32 fill,
                              ImU32 border, float borderWidth, float progress) {
        const ImVec2 min = nodeMin(position);
        const ImVec2 max{min.x + kNodeWidth, min.y + kNodeHeight};
        dl->AddRectFilled(min, max, fill, 6.0f);
        if (progress >= 0.0f) {
            dl->AddRectFilled({min.x + 4.0f, max.y - 6.0f}, {min.x + 4.0f + (kNodeWidth - 8.0f) * progress, max.y - 3.0f},
                              ui::color(theme::kSuccess), 1.5f);
        }
        dl->AddRect(min, max, border, 6.0f, 0, borderWidth);
        dl->AddText({min.x + 10.0f, min.y + 6.0f}, ui::color({0.95f, 0.95f, 0.96f, 1.0f}), title);
        dl->AddText({min.x + 10.0f, min.y + 24.0f}, ui::color(theme::kTextMuted), subtitle);
    };
    {
        hoveredAny = canvasHovered && inside(kAnyPosition);
        const bool selectedAny = linkFrom_ && *linkFrom_ == kAnyIndex;
        drawNode(kAnyPosition, "Qualquer estado", "transições de todos",
                 ui::color({0.16f, 0.17f, 0.20f, 1.0f}),
                 ui::color(selectedAny || hoveredAny ? theme::kAccent : ImVec4(0.4f, 0.4f, 0.45f, 1.0f)), 1.0f, -1.0f);
    }
    const AnimStateNode* entry = graph.entryState();
    for (std::size_t i = 0; i < graph.states.size(); ++i) {
        const AnimStateNode& node = graph.states[i];
        const bool hovered = canvasHovered && inside(node.position);
        if (hovered) {
            hoveredNode = i;
        }
        const bool active = live && live->node == node.name;
        const bool selected = pick_ == Pick::State && index_ == i;
        float progress = -1.0f;
        if (active && model) {
            const int clip = findClip(model->animations, node.clip);
            if (clip >= 0) {
                const float duration = model->animations[static_cast<std::size_t>(clip)].duration;
                if (duration > 0.0f) {
                    progress = node.loop ? std::fmod(live->time, duration) / duration : std::min(live->time / duration, 1.0f);
                }
            }
        }
        const ImU32 fill = active ? ui::color({0.16f, 0.32f, 0.22f, 1.0f}) : ui::color({0.18f, 0.19f, 0.23f, 1.0f});
        const ImU32 border = selected ? ui::color(theme::kAccent)
                             : &node == entry ? ui::color({0.98f, 0.78f, 0.30f, 0.9f})
                             : hovered        ? ui::color({0.8f, 0.8f, 0.85f, 1.0f})
                                              : ui::color({0.35f, 0.36f, 0.42f, 1.0f});
        const std::string subtitle = node.clip.empty() ? std::string("(sem clipe)")
                                     : node.loop        ? node.clip
                                                        : node.clip + "  (uma vez)";
        drawNode(node.position, node.name.c_str(), subtitle.c_str(), fill, border, selected || &node == entry ? 2.0f : 1.0f,
                 progress);
        if (&node == entry) {
            const ImVec2 min = nodeMin(node.position);
            dl->AddText({min.x + kNodeWidth - 46.0f, min.y + 6.0f}, ui::color({0.98f, 0.78f, 0.30f, 0.9f}), "início");
        }
    }

    // ---- Criando uma transição: linha até o mouse
    if (linkFrom_) {
        const std::string fromName = *linkFrom_ == kAnyIndex
                                         ? std::string(kAnyState)
                                         : (*linkFrom_ < graph.states.size() ? graph.states[*linkFrom_].name : "");
        if (const auto from = positionOf(fromName)) {
            dl->AddLine(nodeCenter(*from), mouse, ui::color(theme::kAccent), 2.0f);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            linkFrom_.reset();
        } else if (canvasHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            if (hoveredNode && graph.states[*hoveredNode].name != fromName) {
                const std::string to = graph.states[*hoveredNode].name;
                const float crossfade = animator.crossfade;
                editor.execute("Nova transição", [&] {
                    AnimTransition transition;
                    transition.from = fromName;
                    transition.to = to;
                    transition.crossfade = crossfade;
                    graph.transitions.push_back(transition);
                });
                pick_ = Pick::Transition;
                index_ = graph.transitions.size() - 1;
            }
            linkFrom_.reset();
        }
        dl->PopClipRect();
        return;
    }

    // ---- Clique, arrastar e menus
    if (canvasHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (hoveredNode) {
            pick_ = Pick::State;
            index_ = *hoveredNode;
            dragging_ = *hoveredNode;
            dragMoved_ = false;
        } else if (hoveredTransition) {
            pick_ = Pick::Transition;
            index_ = *hoveredTransition;
        } else if (!hoveredAny) {
            pick_ = Pick::None;
        }
    }
    if (dragging_) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left) && *dragging_ < graph.states.size()) {
            const ImVec2 delta = ImGui::GetIO().MouseDelta;
            if (delta.x != 0.0f || delta.y != 0.0f) {
                if (!dragMoved_) {
                    editor.beginContinuousEdit(); // só vira desfazer se mexeu
                    dragMoved_ = true;
                }
                graph.states[*dragging_].position += glm::vec2(delta.x, delta.y);
            }
        } else {
            if (dragMoved_) {
                for (AnimStateNode& node : graph.states) {
                    node.position = glm::round(node.position / 8.0f) * 8.0f; // alinha na grade fina
                }
                editor.endContinuousEdit("Mover estado");
                editor.markDirty();
            }
            dragging_.reset();
        }
    }
    if (canvasHovered && ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f)) {
        pan_ += glm::vec2(ImGui::GetIO().MouseDelta.x, ImGui::GetIO().MouseDelta.y);
    }
    if (canvasHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        menuNode_ = hoveredNode;
        menuAny_ = hoveredAny;
        menuTransition_ = hoveredNode || hoveredAny ? std::nullopt : hoveredTransition;
        menuAt_ = glm::vec2(mouse.x - origin.x - kNodeWidth * 0.5f, mouse.y - origin.y - kNodeHeight * 0.5f);
        ImGui::OpenPopup("menu_grafo");
    }
    dl->PopClipRect();

    if (ImGui::BeginPopup("menu_grafo")) {
        if (menuNode_ && *menuNode_ < graph.states.size()) {
            const std::size_t i = *menuNode_;
            ImGui::TextDisabled("%s", graph.states[i].name.c_str());
            if (ImGui::MenuItem("Nova transição daqui...")) {
                linkFrom_ = i;
            }
            if (ImGui::MenuItem("Estado inicial", nullptr, graph.entryState() == &graph.states[i])) {
                const std::string name = graph.states[i].name;
                editor.execute(kUndo, [&] { graph.entry = name; });
            }
            if (ImGui::MenuItem("Excluir estado")) {
                const std::string name = graph.states[i].name;
                editor.execute("Excluir estado", [&] {
                    std::erase_if(graph.transitions,
                                  [&](const AnimTransition& t) { return t.from == name || t.to == name; });
                    graph.states.erase(graph.states.begin() + static_cast<long>(i));
                });
                pick_ = Pick::None;
            }
        } else if (menuAny_) {
            if (ImGui::MenuItem("Nova transição de qualquer estado...")) {
                linkFrom_ = kAnyIndex;
            }
        } else if (menuTransition_ && *menuTransition_ < graph.transitions.size()) {
            if (ImGui::MenuItem("Excluir transição")) {
                const std::size_t i = *menuTransition_;
                editor.execute("Excluir transição", [&] { graph.transitions.erase(graph.transitions.begin() + static_cast<long>(i)); });
                pick_ = Pick::None;
            }
        } else if (ImGui::MenuItem("Novo estado aqui")) {
            const glm::vec2 at = glm::round(menuAt_ / 8.0f) * 8.0f;
            editor.execute("Novo estado", [&] {
                AnimStateNode node;
                node.name = uniqueName(graph, "Estado");
                node.clip = animator.idleClip;
                node.position = at;
                graph.states.push_back(node);
            });
            pick_ = Pick::State;
            index_ = graph.states.size() - 1;
        }
        ImGui::EndPopup();
    }

    if (graph.states.empty()) {
        ImGui::SetCursorScreenPos({canvasMin.x + 16.0f, canvasMin.y + 16.0f});
        ImGui::TextDisabled("Sem estados. Clique direito para criar um, ou use \"Gerar do personagem\".");
    }
    ImGui::SetCursorScreenPos({canvasMin.x + 8.0f, canvasMax.y - ImGui::GetTextLineHeight() - 6.0f});
    ImGui::TextDisabled("Arraste os estados  ·  clique direito: criar e ligar  ·  botão do meio: mover a vista");
}

void AnimationPanel::drawSelection(Editor& editor, AnimationGraph& graph, const GpuModel* model) {
    if (pick_ == Pick::State && index_ < graph.states.size()) {
        AnimStateNode& node = graph.states[index_];
        ImGui::SeparatorText("Estado");
        if (ui::beginProperties("estado")) {
            ui::propertyRow("Nome");
            if (renameBuffer_.empty() || !ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) ||
                renameIndex_ != index_) {
                renameBuffer_ = node.name;
                renameIndex_ = index_;
            }
            ImGui::InputText("##nome", &renameBuffer_);
            if (ImGui::IsItemDeactivatedAfterEdit() && renameBuffer_ != node.name && !renameBuffer_.empty() &&
                renameBuffer_ != kAnyState && !graph.findState(renameBuffer_)) {
                const std::string old = node.name;
                const std::string name = renameBuffer_;
                editor.execute("Renomear estado", [&] {
                    node.name = name;
                    for (AnimTransition& t : graph.transitions) {
                        t.from = t.from == old ? name : t.from;
                        t.to = t.to == old ? name : t.to;
                    }
                    if (graph.entry == old) {
                        graph.entry = name;
                    }
                });
            }
            ui::propertyRow("Clipe");
            clipCombo(editor, model, "clipe", node.clip);
            ui::floatProperty(editor, "Velocidade", node.speed, 0.01f, 0.0f, 10.0f, kUndo, "%.2f");
            ui::checkboxProperty(editor, "Repetir", node.loop, kUndo, "Desligado: toca uma vez e segura a última pose.");
            ui::propertyRow("Velocidade por", "Multiplica a velocidade pelo valor de um parâmetro (ritmo acompanha "
                                              "a corrida do personagem).");
            paramCombo(editor, graph, "veloc", node.speedParam, true);
            ui::endProperties();
        }
        return;
    }
    if (pick_ == Pick::Transition && index_ < graph.transitions.size()) {
        AnimTransition& t = graph.transitions[index_];
        ImGui::SeparatorText("Transição");
        ImGui::Text("%s  ->  %s", t.from == kAnyState ? "Qualquer estado" : t.from.c_str(), t.to.c_str());
        if (ui::beginProperties("transicao")) {
            ui::floatProperty(editor, "Mistura", t.crossfade, 0.005f, 0.0f, 3.0f, kUndo, "%.2f s");
            ui::floatProperty(editor, "Tempo de saída", t.exitTime, 0.01f, 0.0f, 10.0f, kUndo, "%.2f",
                              "0 = a qualquer momento. 1 = só no fim do clipe (0,5 = na metade). Sem "
                              "condições, a transição acontece sozinha nesse ponto.");
            ui::endProperties();
        }
        ImGui::SeparatorText("Condições (todas)");
        std::optional<std::size_t> remove;
        for (std::size_t i = 0; i < t.conditions.size(); ++i) {
            AnimCondition& c = t.conditions[i];
            ImGui::PushID(static_cast<int>(i));
            ImGui::SetNextItemWidth(110.0f);
            paramCombo(editor, graph, "param", c.param, false);
            ImGui::SameLine();
            ImGui::SetNextItemWidth(62.0f);
            if (ImGui::BeginCombo("##cmp", animCompareLabel(c.compare), ImGuiComboFlags_NoArrowButton)) {
                const bool boolean = paramIsBool(graph, c.param);
                for (const AnimCompare compare : {AnimCompare::Greater, AnimCompare::Less, AnimCompare::Equal,
                                                  AnimCompare::NotEqual, AnimCompare::IsTrue, AnimCompare::IsFalse}) {
                    if (boolean != !animCompareUsesValue(compare)) {
                        continue; // sim/não usa "é sim/é não"; números usam comparações
                    }
                    if (ImGui::Selectable(animCompareLabel(compare), compare == c.compare) && compare != c.compare) {
                        editor.execute(kUndo, [&] { c.compare = compare; });
                    }
                }
                ImGui::EndCombo();
            }
            if (animCompareUsesValue(c.compare)) {
                ImGui::SameLine();
                ImGui::SetNextItemWidth(52.0f);
                ImGui::DragFloat("##v", &c.value, 0.05f, 0.0f, 0.0f, "%.2f");
                editor.trackItem(kUndo, ImGui::IsItemDeactivatedAfterEdit());
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("x")) {
                remove = i;
            }
            ImGui::PopID();
        }
        if (remove) {
            editor.execute(kUndo, [&] { t.conditions.erase(t.conditions.begin() + static_cast<long>(*remove)); });
        }
        if (ImGui::SmallButton("+ condição")) {
            editor.execute(kUndo, [&] {
                AnimCondition condition;
                if (!graph.params.empty()) {
                    condition.param = graph.params.front().name;
                    condition.compare =
                        graph.params.front().type == AnimParamType::Number ? AnimCompare::Greater : AnimCompare::IsTrue;
                } else {
                    condition.param = kParamSpeed;
                }
                t.conditions.push_back(condition);
            });
        }
        if (t.conditions.empty() && t.exitTime <= 0.0f) {
            ImGui::TextColored(theme::kWarning, "Sem condição nem tempo de saída: dispara na hora.");
        }
        ImGui::Spacing();
        if (ImGui::Button("Excluir transição")) {
            const std::size_t i = index_;
            editor.execute("Excluir transição", [&] { graph.transitions.erase(graph.transitions.begin() + static_cast<long>(i)); });
            pick_ = Pick::None;
        }
        return;
    }
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextDisabled("Clique num estado ou numa seta para editar.");
    ImGui::Spacing();
    ImGui::TextDisabled("As transições são testadas na ordem em que foram criadas; vale a primeira cujas "
                        "condições são todas verdadeiras. \"Qualquer estado\" vale de todos os estados.");
    ImGui::Spacing();
    ImGui::TextDisabled("Scripts: e:setAnimParam(nome, valor), e:triggerAnim(nome), e:animState(), "
                        "e:setAnimState(nome).");
    ImGui::PopTextWrapPos();
}

} // namespace izi::editor
