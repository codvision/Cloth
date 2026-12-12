// Janelas de gameplay do editor: Actors, Editor de Actor, Editor de Character, Editor de
// PlayerCharacter, Controllers e Jogo (GameMode/Início do jogador).
//
// Regras desta casa:
//  - Os dados vêm da cena e do gameplay framework (nada é copiado para "modelos de tela").
//    As janelas guardam só UUIDs e procuram tudo de novo a cada quadro.
//  - Toda mudança passa por Editor::execute ou pelos ui::*Property (desfazer/refazer e
//    "cena alterada").
//  - O que não dá para editar aqui diz por quê e leva até onde dá (ex.: teclas das ações
//    ficam em Janela > Controles do jogo).
//  - Durante o jogo, o que é estado temporário aparece separado e marcado como tal.
#include "panels/Panels.h"

#include "Editor.h"
#include "Theme.h"
#include "Widgets.h"

#include <izi/app/Input.h>
#include <izi/gameplay/GameMode.h>
#include <izi/gameplay/GameWorld.h>
#include <izi/scene/SceneSerializer.h>
#include <izi/world/DepthLayer.h>
#include <izi/core/Text.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <format>
#include <map>
#include <optional>

namespace izi::editor {

namespace gp = gameplay;

namespace {

constexpr const char* kViewportTitle = window::kViewport;

// ---------------------------------------------------------------------------
// Utilidades de desenho
// ---------------------------------------------------------------------------
const char* title(gp::Window window) { return gp::windowInfo(window).title; }

void emptyState(const char* line1, const char* line2 = nullptr) {
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    ImGui::Dummy({0.0f, avail.y * 0.12f});
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (avail.x - ImGui::CalcTextSize(line1).x) * 0.5f));
    ImGui::TextDisabled("%s", line1);
    if (line2) {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + avail.x);
        ImGui::TextDisabled("%s", line2);
        ImGui::PopTextWrapPos();
    }
    ImGui::Spacing();
}

// Bolinha colorida desenhada (a fonte do editor não tem "●").
void dot(const ImVec4& color) {
    const float size = ImGui::GetTextLineHeight();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddCircleFilled({p.x + size * 0.5f, p.y + size * 0.55f}, size * 0.24f, ui::color(color));
    ImGui::Dummy({size, size});
}

void hint(const char* text) {
    ImGui::PushStyleColor(ImGuiCol_Text, theme::kTextMuted);
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}

void warning(const std::string& text) {
    ImGui::PushStyleColor(ImGuiCol_Text, theme::kWarning);
    ImGui::TextWrapped("%s", text.c_str());
    ImGui::PopStyleColor();
}

// Faixa do topo: jogo rodando (edições temporárias) e cena com alterações.
void statusBanner(Editor& editor) {
    if (!editor.isEditing()) {
        ImGui::TextColored(theme::kWarning, "Jogo rodando: o que mudar aqui é descartado ao parar.");
    }
}

// Janelas sem cabeçalho de objeto: jogo rodando ou cena com alterações, numa linha.
void windowStatus(Editor& editor) {
    if (!editor.isEditing()) {
        statusBanner(editor);
    } else if (editor.isDirty()) {
        ImGui::TextDisabled("• cena com alterações não salvas (Ctrl+S)");
    }
}

void dirtyMark(Editor& editor) {
    if (editor.isDirty()) {
        ImGui::SameLine();
        dot(theme::kAccent);
        ImGui::SetItemTooltip("A cena tem alterações não salvas (Ctrl+S)");
    }
}

std::string nameOf(Scene& scene, UUID id, const char* none) {
    const Entity e = scene.findById(id);
    return e ? e.name() : std::string(none);
}

ImVec4 categoryColor(gp::Category category) {
    switch (category) {
    case gp::Category::PlayerCharacter: return {0.98f, 0.56f, 0.22f, 1.0f};
    case gp::Category::Character:       return {0.55f, 0.75f, 1.0f, 1.0f};
    case gp::Category::Pawn:            return {0.60f, 0.85f, 0.85f, 1.0f};
    case gp::Category::Controller:      return {0.80f, 0.70f, 1.0f, 1.0f};
    case gp::Category::PlayerStart:     return {0.45f, 0.90f, 0.55f, 1.0f};
    case gp::Category::Actor:           break;
    }
    return theme::kTextMuted;
}

// Seleciona, enquadra na vista e traz a aba "Cena" para frente.
void showInScene(Editor& editor, Entity entity) {
    if (!entity) {
        return;
    }
    editor.select(entity);
    editor.requestFocusOnSelection();
    ImGui::SetWindowFocus(kViewportTitle);
}

bool isCharacter(const Entity& e) { return e.has<CharacterControllerComponent>(); }
bool isActor(const Entity& e) { return e.has<ActorComponent>(); }

// Uma linha de propriedade só de leitura.
void readOnlyRow(const char* label, const std::string& value, const char* tooltip = nullptr) {
    ui::propertyRow(label, tooltip);
    ImGui::TextUnformatted(value.c_str());
}

// Combo de tipos de Actor que derivam de `base`.
bool actorTypeCombo(Editor& editor, const char* label, std::string& value, const char* base, const char* undo,
                    const char* tooltip) {
    ui::propertyRow(label, tooltip);
    ImGui::PushID(label);
    const ActorTypeRegistry& types = editor.scene().actorTypes();
    const std::string preview = types.derivesFrom(value, base) ? value : value + " (tipo inválido)";
    bool changed = false;
    if (ImGui::BeginCombo("##v", preview.c_str())) {
        for (const std::string& name : types.names()) {
            if (!types.derivesFrom(name, base)) {
                continue;
            }
            if (ImGui::Selectable(name.c_str(), name == value) && name != value) {
                editor.execute(undo, [&value, name] { value = name; });
                changed = true;
            }
        }
        ImGui::EndCombo();
    }
    ImGui::PopID();
    return changed;
}

// Rótulos legíveis das chaves de "o que mudou" ("characterController.runSpeed").
std::string componentLabel(std::string_view key) {
    for (const gp::ComponentInfo& info : gp::allComponents()) {
        if (info.key == key) {
            return info.label;
        }
    }
    return std::string(key);
}

std::string describeChange(const std::string& change) {
    if (change.starts_with('+')) {
        return "componente a mais: " + componentLabel(change.substr(1));
    }
    if (change.starts_with('-')) {
        return "componente do tipo removido: " + componentLabel(change.substr(1));
    }
    const auto dot = change.find('.');
    if (dot == std::string::npos) {
        return componentLabel(change);
    }
    return componentLabel(change.substr(0, dot)) + " » " + change.substr(dot + 1);
}

const char* moveStatusLabel(MoveStatus status) {
    switch (status) {
    case MoveStatus::Idle:    return "parado";
    case MoveStatus::Moving:  return "indo até o ponto";
    case MoveStatus::Arrived: return "chegou";
    }
    return "?";
}

// Teclas de uma ação, como o jogo as lê agora.
std::string bindingsOf(const InputMap& map, const std::string& action) {
    const InputAction* found = map.find(action);
    if (!found) {
        return "(ação não existe no projeto)";
    }
    if (found->bindings.empty()) {
        return "(sem teclas)";
    }
    std::string out;
    for (const std::string& binding : found->bindings) {
        if (!out.empty()) {
            out += ", ";
        }
        out += Input::bindingLabel(binding);
    }
    return out;
}

} // namespace

// ---------------------------------------------------------------------------
// Estado das janelas
// ---------------------------------------------------------------------------
struct GameplayWindows::State {
    // Actor Manager
    std::string search;
    std::string typeFilter;
    bool derived = true;
    UUID renaming = UUID::null();
    std::string renameBuffer;
    bool renameFocus = false;

    // Editores que seguem a seleção (ou um Actor fixado)
    struct Target {
        UUID pinned = UUID::null();
        UUID last = UUID::null();
    };
    Target actor;
    Target character;
    Target player;
    UUID controller = UUID::null();

    // Editor de Actor: componente aberto em detalhe
    UUID detailEntity = UUID::null();
    std::string detailKey;
    std::string addFilter;

    // "O que mudou" custa uma serialização: refeito no máximo a cada 0,25 s por entidade.
    struct Changes {
        UUID entity = UUID::null();
        double at = -1.0;
        std::vector<std::string> list;
    } changes;

    // Texto do script de uma entidade (para saber quais eventos ele implementa).
    struct ScriptText {
        std::string path;
        std::filesystem::file_time_type time{};
        double checkedAt = -1.0;
        std::string text;
    } script;
    std::string newScriptName;

    // Controller: Pawn escolhido para "Possuir agora" (jogo)
    UUID possessChoice = UUID::null();
    std::string possessError;

    // GameMode
    std::optional<gp::StartPreview> preview;
    std::string newTag;
};

GameplayWindows::GameplayWindows() : state_(std::make_unique<State>()) { requestedTab_.fill(-1); }
GameplayWindows::~GameplayWindows() = default;

namespace {

// A entidade que um editor mostra: a fixada; senão a selecionada (se servir); senão a
// última que serviu. Tudo por UUID, então entidades apagadas simplesmente somem.
template <class Accept>
Entity resolveTarget(Editor& editor, GameplayWindows::State::Target& target, Accept accept) {
    Scene& scene = editor.scene();
    if (!target.pinned.isNull()) {
        Entity pinned = scene.findById(target.pinned);
        if (pinned && accept(pinned)) {
            return pinned;
        }
        target.pinned = UUID::null(); // apagada ou mudou de natureza
    }
    if (Entity selected = editor.selected(); selected && accept(selected)) {
        target.last = selected.id();
        return selected;
    }
    if (Entity last = scene.findById(target.last); last && accept(last)) {
        return last;
    }
    target.last = UUID::null();
    return {};
}

// Cabeçalho comum dos editores: nome (renomeia com desfazer), tipo, ID, fixar, seleção.
void targetHeader(Editor& editor, GameplayWindows::State::Target& target, Entity entity) {
    Scene& scene = editor.scene();
    const gp::Category category = gp::categoryOf(scene, entity.handle());
    ImGui::TextColored(categoryColor(category), "%s", gp::categoryLabel(category));
    if (const auto* actor = entity.tryGet<ActorComponent>()) {
        ImGui::SameLine();
        ImGui::TextDisabled("tipo %s%s", actor->type.c_str(),
                            scene.actorTypes().contains(actor->type) ? "" : " (não registrado)");
    }
    dirtyMark(editor);

    const float pinWidth = ImGui::CalcTextSize("Fixado").x + ImGui::GetStyle().FramePadding.x * 2.0f;
    const float buttons = pinWidth + ImGui::GetFrameHeight() * 4.0f + ImGui::GetStyle().ItemSpacing.x * 2.0f;
    ImGui::SetNextItemWidth(std::max(ui::em(6.0f), ImGui::GetContentRegionAvail().x - buttons));
    const bool renamed = ImGui::InputText("##nome", &entity.name());
    editor.trackItem("Renomear", renamed);
    ImGui::SameLine();
    const bool pinned = target.pinned == entity.id();
    if (pinned) {
        ImGui::PushStyleColor(ImGuiCol_Button, theme::kAccentSoft);
    }
    if (ImGui::Button(pinned ? "Fixado" : "Fixar", {pinWidth, 0.0f})) {
        target.pinned = pinned ? UUID::null() : entity.id();
    }
    if (pinned) {
        ImGui::PopStyleColor();
    }
    ImGui::SetItemTooltip(pinned ? "Fixado neste objeto: a janela não acompanha a seleção. Clique para soltar."
                                 : "Fixar: a janela continua neste objeto mesmo selecionando outro.");
    ImGui::SameLine();
    if (ImGui::Button("Ver")) {
        showInScene(editor, entity);
    }
    ImGui::SetItemTooltip("Seleciona e enquadra na vista da cena (F)");
    ImGui::TextDisabled("ID %s", entity.id().toString().c_str());
    if (const Entity parent = scene.wrap(scene.parentOf(entity.handle()))) {
        ImGui::SameLine();
        ImGui::TextDisabled("· dentro de %s", parent.name().c_str());
    }
    statusBanner(editor);
}

// Lista de quem serve para o editor, para escolher quando nada está selecionado.
template <class Accept>
void pickList(Editor& editor, const char* heading, Accept accept) {
    Scene& scene = editor.scene();
    bool any = false;
    for (const entt::entity handle : scene.entities()) {
        Entity e = scene.wrap(handle);
        if (!accept(e)) {
            continue;
        }
        if (!any) {
            ImGui::SeparatorText(heading);
            any = true;
        }
        ImGui::PushID(static_cast<int>(entt::to_integral(handle)));
        const gp::Category category = gp::categoryOf(scene, handle);
        dot(categoryColor(category));
        ImGui::SameLine();
        if (ImGui::Selectable(e.name().c_str())) {
            editor.select(e);
        }
        ImGui::PopID();
    }
}

void createButton(Editor& editor, gp::Preset preset, bool sameLine = false) {
    if (sameLine) {
        ImGui::SameLine();
    }
    ImGui::BeginDisabled(!editor.isEditing());
    const std::string label = std::string("Criar ") + gp::presetLabel(preset);
    if (ImGui::Button(label.c_str())) {
        editor.createGameplay(preset);
    }
    ImGui::EndDisabled();
}

// Aba com seleção pedida de fora (openGameplayWindow(window, section)).
bool beginTab(const char* label, int index, int& requested) {
    const ImGuiTabItemFlags flags = requested == index ? ImGuiTabItemFlags_SetSelected : 0;
    const bool open = ImGui::BeginTabItem(label, nullptr, flags);
    if (open && requested == index) {
        requested = -1;
    }
    return open;
}

// Texto do script (para os eventos implementados), relido quando o arquivo muda.
const std::string& scriptSource(Editor& editor, GameplayWindows::State::ScriptText& cache, const std::string& path) {
    const double now = ImGui::GetTime();
    if (path != cache.path || now - cache.checkedAt > 1.0) {
        namespace fs = std::filesystem;
        const fs::path full = editor.projectRoot() / path;
        std::error_code ec;
        const auto time = fs::last_write_time(full, ec);
        if (path != cache.path || ec || time != cache.time) {
            cache.text.clear();
            if (!path.empty() && !ec) {
                cache.text = SceneSerializer::loadText(full).value_or(std::string());
            }
            cache.time = ec ? fs::file_time_type{} : time;
        }
        cache.path = path;
        cache.checkedAt = now;
    }
    return cache.text;
}

const std::vector<std::string>& cachedChanges(Editor& editor, GameplayWindows::State& state, Entity entity) {
    const double now = ImGui::GetTime();
    if (state.changes.entity != entity.id() || now - state.changes.at > 0.25) {
        state.changes.entity = entity.id();
        state.changes.at = now;
        state.changes.list = gp::changedFromType(editor.scene(), entity, editor.typeDefaults());
    }
    return state.changes.list;
}

// Movimento com marcas de "diferente do padrão" e restaurar por campo.
void movementSection(Editor& editor, Entity entity) {
    auto& c = entity.get<CharacterControllerComponent>();
    std::optional<CharacterControllerComponent> reference;
    std::string referenceName = "padrão do componente";
    if (const auto* actor = entity.tryGet<ActorComponent>()) {
        reference = editor.typeDefaults().component<CharacterControllerComponent>(editor.scene().actorTypes(), actor->type);
        if (reference) {
            referenceName = "padrão do tipo " + actor->type;
        }
    }
    if (!reference) {
        reference = CharacterControllerComponent{};
    }
    const auto changed = gp::changedMovementFields(c, *reference);
    if (changed.empty()) {
        ImGui::TextDisabled("Todos os valores herdados (%s).", referenceName.c_str());
    } else {
        dot(theme::kAccent);
        ImGui::SameLine();
        ImGui::Text("%zu valor(es) próprio(s) deste personagem; o resto vem do %s.", changed.size(),
                    referenceName.c_str());
        if (ImGui::SmallButton("Restaurar todos")) {
            editor.execute("Restaurar movimento", [&] {
                for (const gp::FloatField* field : changed) {
                    c.*(field->member) = (*reference).*(field->member);
                }
            });
        }
    }
    const char* group = nullptr;
    bool tableOpen = false;
    for (const gp::FloatField& field : gp::movementFields()) {
        if (!group || std::string_view(group) != field.group) {
            if (tableOpen) {
                ui::endProperties();
            }
            group = field.group;
            ImGui::SeparatorText(group);
            tableOpen = ui::beginProperties(group);
        }
        if (!tableOpen) {
            continue;
        }
        float& value = c.*(field.member);
        const float base = (*reference).*(field.member);
        const bool differs = std::abs(value - base) > 1e-5f;
        ImGui::PushID(field.key);
        ui::floatProperty(editor, field.label, value, field.speed, field.min, field.max, "Ajustar movimento",
                          field.format, field.tooltip);
        if (differs) {
            ImGui::SameLine();
            dot(theme::kAccent);
            const std::string tip = std::format("Próprio deste personagem. Padrão: {:.3g}. Clique para restaurar.", base);
            ImGui::SetItemTooltip("%s", tip.c_str());
            if (ImGui::IsItemClicked()) {
                editor.execute(std::string("Restaurar ") + field.label, [&value, base] { value = base; });
            }
        }
        ImGui::PopID();
    }
    if (tableOpen) {
        ui::endProperties();
    }
    if (ui::beginProperties("giro")) {
        ui::checkboxProperty(editor, "Virar ao andar", c.faceMovement, "Ajustar movimento",
                             "Gira o personagem (em Z) para onde anda. Modelos olham para -Y na rotação 0.");
        ui::endProperties();
    }
    if (const auto* state = entity.tryGet<CharacterStateComponent>()) {
        ImGui::SeparatorText("Agora (jogo)");
        ImGui::TextDisabled("%s, %.1f m/s%s · pulos %u · pousos %u", movementModeKey(state->mode),
                            glm::length(glm::vec2(state->velocity)), state->grounded ? ", no chão" : ", no ar",
                            state->jumps, state->landings);
    }
}

// Cápsula real (com a escala), em metros.
struct CapsuleSize {
    float radius = 0.3f;
    float height = 1.7f;
    bool component = false;
};
CapsuleSize capsuleOf(const Entity& e) {
    CapsuleSize size;
    const glm::vec3 scale = e.get<TransformComponent>().scale;
    if (const auto* capsule = e.tryGet<CapsuleColliderComponent>()) {
        size.radius = capsule->radius;
        size.height = capsule->height;
        size.component = true;
    }
    size.radius *= std::max(std::abs(scale.x), std::abs(scale.y));
    size.height *= std::abs(scale.z);
    return size;
}

void collisionSection(Editor& editor, Entity entity) {
    const CapsuleSize size = capsuleOf(entity);
    if (entity.has<CapsuleColliderComponent>()) {
        inspector::drawComponent(editor, entity, CapsuleColliderComponent::kKey);
    } else {
        warning("Sem \"Colisor cápsula\": o personagem usa uma cápsula padrão de 0,3 × 1,7 m com a origem nos pés.");
        ImGui::BeginDisabled(!editor.isEditing());
        if (ImGui::Button("Adicionar colisor cápsula")) {
            editor.execute("Adicionar Colisor cápsula", [&] { entity.add<CapsuleColliderComponent>(); });
        }
        ImGui::EndDisabled();
    }
    ImGui::TextDisabled("Tamanho real (com a escala): raio %.2f m, altura %.2f m", size.radius, size.height);

    ImGui::SeparatorText("Camadas");
    if (ui::beginProperties("camada")) {
        if (auto* layer = entity.tryGet<LayerComponent>()) {
            ui::propertyRow("Camada", "Camada de profundidade: plano da cena em que o personagem fica (desenho e "
                                                      "organização da hierarquia).");
            ImGui::TextUnformatted(depthLayerLabel(layer->layer));
        } else {
            readOnlyRow("Camada", "(sem: Área de jogo)");
        }
        ui::endProperties();
    }
    hint("A física não tem camadas ou máscaras de colisão configuráveis: corpos sólidos colidem com tudo no "
         "plano de jogo. Para detectar sem bloquear, use um Gatilho (onTriggerEnter no script).");

    ImGui::SeparatorText("Ver na cena");
    bool show = editor.tools().showColliders;
    if (ImGui::Checkbox("Mostrar todos os colisores na vista", &show)) {
        editor.tools().showColliders = show;
        editor.settings().showColliders = show;
        editor.saveSettings();
    }
    ImGui::SetItemTooltip("O selecionado sempre mostra o contorno; isto liga o de todos.");
    if (ImGui::Button("Selecionar e enquadrar")) {
        showInScene(editor, entity);
    }
}

void meshSection(Editor& editor, Entity entity) {
    Scene& scene = editor.scene();
    const gp::CharacterParts parts = gp::characterParts(scene, entity);
    ImGui::SeparatorText("Malha");
    if (parts.mesh) {
        if (parts.mesh != entity) {
            ImGui::TextDisabled("Em \"%s\" (filho que acompanha o personagem).", parts.mesh.name().c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton("Selecionar##malha")) {
                editor.select(parts.mesh);
            }
        }
        auto& mesh = parts.mesh.get<MeshRendererComponent>();
        if (!mesh.mesh.empty() && mesh.mesh.find('/') != std::string::npos) {
            const std::filesystem::path file = editor.projectRoot() / mesh.mesh;
            std::error_code ec;
            if (!std::filesystem::exists(file, ec)) {
                warning("Modelo não encontrado no projeto: " + mesh.mesh);
            } else if (ImGui::SmallButton("Mostrar arquivo no explorador")) {
                editor.revealInSystem(file);
            }
        }
        // O mesmo editor do inspetor (lista de modelos do projeto, arrastar do painel Assets).
        inspector::drawComponent(editor, parts.mesh, MeshRendererComponent::kKey);
    } else {
        hint("Sem malha: o personagem fica invisível no jogo. Arraste um modelo do painel Assets para a "
             "hierarquia como filho deste personagem, ou crie o corpo provisório.");
        ImGui::BeginDisabled(!editor.isEditing());
        if (ImGui::Button("Criar corpo provisório")) {
            editor.execute("Criar corpo", [&] {
                Entity body = scene.createEntity("Corpo");
                const CapsuleSize size = capsuleOf(entity);
                auto& t = body.get<TransformComponent>();
                t.position = entity.get<TransformComponent>().position + glm::vec3(0.0f, 0.0f, size.height * 0.5f);
                t.scale = {size.radius * 2.0f, size.radius * 1.5f, size.height};
                body.add<MeshRendererComponent>();
                scene.setParent(body, entity);
            });
        }
        ImGui::EndDisabled();
    }
    ImGui::SeparatorText("Animação");
    if (parts.animator) {
        if (parts.animator != entity) {
            ImGui::TextDisabled("Em \"%s\".", parts.animator.name().c_str());
        }
        if (ImGui::Button("Abrir máquina de estados (janela Animação)")) {
            editor.select(entity);
            editor.requestAnimationWindow();
        }
        inspector::drawComponent(editor, parts.animator, AnimatorComponent::kKey);
    } else if (parts.mesh) {
        hint("A malha não tem \"Animação\". Modelos animados (glTF com esqueleto) ganham animação ao "
             "adicionar o componente.");
        ImGui::BeginDisabled(!editor.isEditing());
        if (ImGui::Button("Adicionar Animação à malha")) {
            Entity target = parts.mesh;
            editor.execute("Adicionar Animação", [target]() mutable { target.add<AnimatorComponent>(); });
        }
        ImGui::EndDisabled();
    }
}

void cameraSection(Editor& editor, Entity entity) {
    Scene& scene = editor.scene();
    const gp::CharacterParts parts = gp::characterParts(scene, entity);
    if (parts.cameras.empty()) {
        hint("Nenhuma câmera segue este personagem.");
        const Entity primary = gp::primaryCamera(scene);
        if (primary) {
            const std::string text = std::format("Fazer a câmera \"{}\" seguir este personagem", primary.name());
            ImGui::BeginDisabled(!editor.isEditing());
            if (ImGui::Button(text.c_str())) {
                Entity camera = primary;
                const UUID id = entity.id();
                editor.execute("Câmera segue personagem", [camera, id]() mutable {
                    camera.get<CameraComponent>().target = id;
                });
            }
            ImGui::EndDisabled();
        } else {
            ImGui::BeginDisabled(!editor.isEditing());
            if (ImGui::Button("Criar câmera que segue")) {
                const UUID id = entity.id();
                const glm::vec3 at = entity.get<TransformComponent>().position;
                Entity created;
                editor.execute("Criar câmera", [&] {
                    created = scene.createEntity("Câmera");
                    created.get<TransformComponent>().position = at + glm::vec3(0.0f, -8.0f, 2.0f);
                    created.add<CameraComponent>().target = id;
                });
            }
            ImGui::EndDisabled();
        }
        hint("Com um controlador do jogador com \"Câmera segue\", a câmera principal passa a seguir o Pawn "
             "possuído quando o jogo começa.");
        return;
    }
    for (const Entity& camera : parts.cameras) {
        ImGui::PushID(static_cast<int>(entt::to_integral(camera.handle())));
        auto& c = camera.get<CameraComponent>();
        const std::string heading = std::format("{}{}", camera.name(), c.primary ? " (principal)" : "");
        ImGui::SeparatorText(heading.c_str());
        if (ImGui::SmallButton("Selecionar câmera")) {
            editor.select(camera);
        }
        if (ui::beginProperties("enquadramento")) {
            inspector::framingProperties(editor, c.framing, true, "Ajustar câmera");
            ui::endProperties();
        }
        hint("Zonas de câmera trocam este enquadramento enquanto o personagem está dentro delas.");
        ImGui::PopID();
    }
}

void audioSection(Editor& editor, Entity entity) {
    const gp::CharacterParts parts = gp::characterParts(editor.scene(), entity);
    if (parts.audio) {
        if (parts.audio != entity) {
            ImGui::TextDisabled("Em \"%s\".", parts.audio.name().c_str());
        }
        inspector::drawComponent(editor, parts.audio, CharacterAudioComponent::kKey);
        hint("Os sons tocam sozinhos: passo a cada \"Distância\" andada no chão, pulo e pouso.");
    } else {
        hint("Sem \"Sons do personagem\": pulo, pouso e passos ficam mudos.");
        ImGui::BeginDisabled(!editor.isEditing());
        if (ImGui::Button("Adicionar sons do personagem")) {
            editor.execute("Adicionar Sons do personagem", [&] { entity.add<CharacterAudioComponent>(); });
        }
        ImGui::EndDisabled();
    }
}

// Esquema 2D com as medidas reais (não é uma vista 3D): cápsula, degrau, rampa máxima,
// altura do pulo e para onde olha.
void movementSchematic(Entity entity) {
    const CapsuleSize size = capsuleOf(entity);
    const auto& c = entity.get<CharacterControllerComponent>();
    const float jump = c.gravity > 0.0f ? c.jumpSpeed * c.jumpSpeed / (2.0f * c.gravity) : 0.0f;
    const float yaw = entity.get<TransformComponent>().rotation.z;

    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float height = std::clamp(avail.x * 0.55f, ui::em(10.0f), ui::em(18.0f));
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 end{origin.x + avail.x, origin.y + height};
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(origin, end, ui::color({0.10f, 0.11f, 0.13f, 1.0f}), 4.0f);

    // Vista lateral à esquerda: metros » pixels pela maior altura.
    const float side = avail.x * 0.62f;
    const float worldTop = std::max(size.height + jump, 0.5f) * 1.15f;
    const float scale = (height - ui::em(2.4f)) / worldTop;
    const float groundY = end.y - ui::em(1.2f);
    const float cx = origin.x + side * 0.38f;
    const ImU32 muted = ui::color(theme::kTextMuted);
    const ImU32 accent = ui::color(theme::kAccent);
    dl->AddLine({origin.x + ui::em(0.5f), groundY}, {origin.x + side, groundY}, muted, 1.0f);

    // Cápsula
    const float r = size.radius * scale;
    const float h = std::max(size.height * scale, r * 2.0f);
    dl->AddRect({cx - r, groundY - h}, {cx + r, groundY}, accent, r, 0, 2.0f);
    dl->AddText({cx + r + ui::em(0.3f), groundY - h}, muted, std::format("{:.2f} m", size.height).c_str());

    // Degrau
    const float step = c.stepHeight * scale;
    const float stepX = cx + r + ui::em(1.5f);
    dl->AddRectFilled({stepX, groundY - step}, {stepX + ui::em(2.0f), groundY}, ui::color({0.4f, 0.45f, 0.5f, 1.0f}));
    dl->AddText({stepX, groundY - step - ImGui::GetTextLineHeight()}, muted,
                std::format("degrau {:.2f}", c.stepHeight).c_str());

    // Rampa máxima
    const float rampLen = ui::em(3.0f);
    const float angle = glm::radians(c.maxSlope);
    const ImVec2 rampStart{origin.x + ui::em(0.6f), groundY};
    const ImVec2 rampEnd{rampStart.x + rampLen * std::cos(angle), groundY - rampLen * std::sin(angle)};
    dl->AddLine(rampStart, rampEnd, ui::color({0.45f, 0.8f, 0.5f, 1.0f}), 2.0f);
    dl->AddText({rampStart.x, rampEnd.y - ImGui::GetTextLineHeight()}, muted, std::format("{:.0f}°", c.maxSlope).c_str());

    // Pulo
    if (jump > 0.0f) {
        const float apex = groundY - (size.height + jump) * scale;
        dl->AddLine({cx - r, apex}, {cx + r, apex}, ui::color(theme::kWarning), 1.5f);
        dl->AddLine({cx, groundY - h}, {cx, apex}, ui::color(theme::kWarning, 0.5f), 1.0f);
        dl->AddText({cx + r + ui::em(0.3f), apex - ImGui::GetTextLineHeight() * 0.5f}, ui::color(theme::kWarning),
                    std::format("pulo {:.2f} m", jump).c_str());
    }

    // Vista de cima à direita: para onde olha (rotação Z; modelos olham para -Y em 0°).
    const ImVec2 top{origin.x + side + (avail.x - side) * 0.5f, origin.y + height * 0.5f};
    const float ring = std::min((avail.x - side) * 0.35f, height * 0.3f);
    dl->AddCircle(top, ring, muted, 32, 1.0f);
    const float yawRad = glm::radians(yaw);
    const ImVec2 dir{std::sin(yawRad), std::cos(yawRad)}; // -Y do mundo = para baixo na tela
    dl->AddLine(top, {top.x + dir.x * ring, top.y + dir.y * ring}, accent, 2.5f);
    dl->AddCircleFilled(top, ring * 0.18f, accent);
    dl->AddText({top.x - ring, top.y + ring + ui::em(0.2f)}, muted, std::format("olha {:.0f}°", yaw).c_str());

    ImGui::Dummy({avail.x, height});
}

} // namespace

// ---------------------------------------------------------------------------
// Menus compartilhados
// ---------------------------------------------------------------------------
void gameplayCreateMenu(Editor& editor) {
    const bool editing = editor.isEditing();
    for (const gp::Preset preset : gp::kPresets) {
        if (preset == gp::Preset::PlayerStart || preset == gp::Preset::PlayerController) {
            ImGui::Separator();
        }
        if (ImGui::MenuItem(gp::presetLabel(preset), nullptr, false, editing)) {
            editor.createGameplay(preset);
        }
    }
    // Tipos registrados pelo jogo (além dos embutidos).
    const auto types = gp::actorTypeNames(editor.scene(), true);
    std::vector<std::string> custom;
    for (const std::string& type : types) {
        const bool builtin = std::any_of(gp::kPresets.begin(), gp::kPresets.end(),
                                         [&](gp::Preset p) { return type == gp::presetType(p); }) ||
                             type == "Controller";
        if (!builtin) {
            custom.push_back(type);
        }
    }
    if (!custom.empty() && ImGui::BeginMenu("Tipos do jogo")) {
        for (const std::string& type : custom) {
            if (ImGui::MenuItem(type.c_str(), nullptr, false, editing)) {
                editor.createActorOfType(type);
            }
        }
        ImGui::EndMenu();
    }
    if (!editing) {
        ImGui::TextDisabled("Pare o jogo (F5) para criar Actors.");
    }
}

void gameplayContextItems(Editor& editor, Entity entity) {
    if (!entity) {
        return;
    }
    Scene& scene = editor.scene();
    const bool actor = entity.has<ActorComponent>();
    const bool character = entity.has<CharacterControllerComponent>();
    if (!actor && !character) {
        return;
    }
    ImGui::Separator();
    if (actor && ImGui::MenuItem("Abrir no Editor de Actor")) {
        editor.openGameplayWindow(gp::Window::ActorEditor);
    }
    if (character && ImGui::MenuItem("Abrir no Editor de Character")) {
        editor.openGameplayWindow(gp::Window::CharacterEditor);
    }
    if (character && entity.has<PawnComponent>() && ImGui::MenuItem("Abrir no Editor de PlayerCharacter")) {
        editor.openGameplayWindow(gp::Window::PlayerCharacterEditor);
    }
    if (entity.has<ControllerComponent>() && ImGui::MenuItem("Abrir em Controllers")) {
        editor.openGameplayWindow(gp::Window::ControllerEditor);
    }
    if (entity.has<PlayerStartComponent>() && ImGui::MenuItem("Abrir em Jogo (GameMode)")) {
        editor.openGameplayWindow(gp::Window::GameMode);
    }
    (void)scene;
}

// ---------------------------------------------------------------------------
// GameplayWindows
// ---------------------------------------------------------------------------
void GameplayWindows::windowMenuItems() {
    for (const gp::WindowInfo& info : gp::windows()) {
        ImGui::MenuItem(info.menu, nullptr, &open_[static_cast<std::size_t>(info.id)]);
        ImGui::SetItemTooltip("%s", info.tooltip);
    }
}

void GameplayWindows::syncSettings(Editor& editor) {
    EditorSettings& settings = editor.settings();
    if (!loaded_) {
        loaded_ = true;
        for (const gp::WindowInfo& info : gp::windows()) {
            const bool wasOpen = std::find(settings.gameplayWindows.begin(), settings.gameplayWindows.end(),
                                           info.title) != settings.gameplayWindows.end();
            open_[static_cast<std::size_t>(info.id)] = wasOpen;
        }
        savedOpen_ = open_;
    }
    if (open_ != savedOpen_) {
        savedOpen_ = open_;
        settings.gameplayWindows.clear();
        for (const gp::WindowInfo& info : gp::windows()) {
            if (open_[static_cast<std::size_t>(info.id)]) {
                settings.gameplayWindows.emplace_back(info.title);
            }
        }
        editor.saveSettings();
    }
}

void GameplayWindows::draw(Editor& editor, const Input& input) {
    syncSettings(editor);
    // Cena trocada (nova, aberta): nada da anterior continua valendo.
    if (generation_ != editor.sceneGeneration()) {
        generation_ = editor.sceneGeneration();
        State fresh;
        fresh.search = std::move(state_->search);
        fresh.derived = state_->derived;
        *state_ = std::move(fresh);
    }
    std::vector<gp::Window> focus;
    for (const Editor::GameplayWindowRequest& request : editor.takeGameplayWindowRequests()) {
        const auto index = static_cast<std::size_t>(request.window);
        open_[index] = true;
        if (request.section >= 0) {
            requestedTab_[index] = request.section;
        }
        focus.push_back(request.window);
    }

    const auto run = [&](gp::Window window, auto&& body) {
        const auto index = static_cast<std::size_t>(window);
        if (!open_[index]) {
            return;
        }
        ImGui::SetNextWindowSize({ui::em(26.0f), ui::em(30.0f)}, ImGuiCond_FirstUseEver);
        // Primeira vez (layout salvo de antes destas janelas existirem): vira aba ao lado da
        // hierarquia, do ambiente ou do inspetor em vez de flutuar. Depois, o lugar escolhido fica no layout salvo.
        if (!ImGui::FindWindowByName(title(window)) && !ImGui::FindWindowSettingsByID(ImHashStr(title(window)))) {
            const char* neighbor = window == gp::Window::ActorManager ? window::kHierarchy
                                   : window == gp::Window::GameMode   ? window::kEnvironment
                                                                      : window::kInspector;
            const ImGuiWindow* next = ImGui::FindWindowByName(neighbor);
            if (!next || next->DockId == 0) {
                next = ImGui::FindWindowByName(window::kInspector);
            }
            if (next && next->DockId != 0) {
                ImGui::SetNextWindowDockID(next->DockId, ImGuiCond_FirstUseEver);
            }
        }
        if (ImGui::Begin(title(window), &open_[index])) {
            ImGui::PushID(static_cast<int>(index));
            body();
            ImGui::PopID();
        }
        ImGui::End();
    };
    run(gp::Window::ActorManager, [&] { drawActorManager(editor); });
    run(gp::Window::ActorEditor, [&] { drawActorEditor(editor); });
    run(gp::Window::CharacterEditor, [&] { drawCharacterEditor(editor); });
    run(gp::Window::PlayerCharacterEditor, [&] { drawPlayerEditor(editor, input); });
    run(gp::Window::ControllerEditor, [&] { drawControllerEditor(editor, input); });
    run(gp::Window::GameMode, [&] { drawGameMode(editor); });

    for (const gp::Window window : focus) {
        ImGui::SetWindowFocus(title(window));
    }
}

// ---------------------------------------------------------------------------
// A. Actors
// ---------------------------------------------------------------------------
void GameplayWindows::drawActorManager(Editor& editor) {
    State& s = *state_;
    Scene& scene = editor.scene();

    // Barra: busca, filtro de tipo e criar
    const float createWidth = ImGui::CalcTextSize("+ Criar").x + ImGui::GetStyle().FramePadding.x * 2.0f;
    const float typeWidth = ui::em(7.0f);
    ImGui::SetNextItemWidth(std::max(ui::em(5.0f), ImGui::GetContentRegionAvail().x - createWidth - typeWidth -
                                                       ImGui::GetStyle().ItemSpacing.x * 2.0f));
    ImGui::InputTextWithHint("##busca", "Buscar por nome ou tipo...", &s.search);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(typeWidth);
    if (!s.typeFilter.empty() && !scene.actorTypes().contains(s.typeFilter)) {
        s.typeFilter.clear(); // tipo sumiu (outra cena, outro projeto)
    }
    if (ImGui::BeginCombo("##tipo", s.typeFilter.empty() ? "Todos os tipos" : s.typeFilter.c_str())) {
        if (ImGui::Selectable("Todos os tipos", s.typeFilter.empty())) {
            s.typeFilter.clear();
        }
        for (const std::string& type : gp::actorTypeNames(scene)) {
            if (ImGui::Selectable(type.c_str(), type == s.typeFilter)) {
                s.typeFilter = type;
            }
        }
        ImGui::Separator();
        ImGui::Checkbox("Incluir derivados", &s.derived);
        ImGui::SetItemTooltip("Character também mostra PlayerCharacter e os tipos do jogo que derivam dele.");
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("+ Criar")) {
        ImGui::OpenPopup("criar");
    }
    if (ImGui::BeginPopup("criar")) {
        gameplayCreateMenu(editor);
        ImGui::EndPopup();
    }
    statusBanner(editor);

    const auto rows = gp::listActors(scene, {.text = s.search, .type = s.typeFilter, .derived = s.derived});
    const std::size_t total = gp::listActors(scene).size();
    if (total == 0) {
        emptyState("Nenhum Actor nesta cena.",
                   "Actors são objetos com tipo (classe): personagens, controladores, inícios do jogador...");
        createButton(editor, gp::Preset::PlayerCharacter);
        createButton(editor, gp::Preset::PlayerStart, true);
        createButton(editor, gp::Preset::Actor, true);
        return;
    }
    if (rows.empty()) {
        emptyState("Nenhum Actor com esse filtro.");
        if (ImGui::Button("Limpar filtro")) {
            s.search.clear();
            s.typeFilter.clear();
        }
        return;
    }

    UUID openId = UUID::null();
    gp::Window openWindow = gp::Window::ActorEditor;
    UUID duplicateId = UUID::null();
    UUID deleteId = UUID::null();
    UUID startRename = UUID::null();
    const UUID selected = editor.selected() ? editor.selected().id() : UUID::null();
    const bool editing = editor.isEditing();

    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable |
                                  ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp;
    const float tableHeight = ImGui::GetContentRegionAvail().y - ImGui::GetFrameHeightWithSpacing();
    if (ImGui::BeginTable("actors", 3, flags, {0.0f, std::max(tableHeight, ui::em(6.0f))})) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Nome", ImGuiTableColumnFlags_WidthStretch, 1.3f);
        ImGui::TableSetupColumn("Tipo", ImGuiTableColumnFlags_WidthStretch, 0.8f);
        ImGui::TableSetupColumn("Estado", ImGuiTableColumnFlags_WidthStretch, 1.4f);
        ImGui::TableHeadersRow();
        for (const gp::ActorRow& row : rows) {
            ImGui::PushID(static_cast<int>(row.id.value() & 0x7fffffff));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (s.renaming == row.id) {
                ImGui::SetNextItemWidth(-FLT_MIN);
                if (s.renameFocus) {
                    ImGui::SetKeyboardFocusHere();
                    s.renameFocus = false;
                }
                const bool done = ImGui::InputText("##renomear", &s.renameBuffer, ImGuiInputTextFlags_EnterReturnsTrue |
                                                                                    ImGuiInputTextFlags_AutoSelectAll);
                if (done || ImGui::IsItemDeactivated()) {
                    Entity e = scene.findById(row.id);
                    if (e && !s.renameBuffer.empty() && s.renameBuffer != e.name() &&
                        !ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                        const std::string name = s.renameBuffer;
                        editor.execute("Renomear " + e.name(), [e, name]() mutable { e.name() = name; });
                    }
                    s.renaming = UUID::null();
                }
            } else {
                dot(categoryColor(row.category));
                ImGui::SameLine();
                const std::string label = row.parent.empty() ? row.name : row.name + "  «" + row.parent + "»";
                if (ImGui::Selectable(label.c_str(), row.id == selected,
                                      ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick |
                                          ImGuiSelectableFlags_AllowOverlap)) {
                    if (Entity e = scene.findById(row.id)) {
                        editor.select(e);
                    }
                    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                        openId = row.id;
                        openWindow = gp::bestWindowFor(scene, row.handle);
                    }
                }
                if (ImGui::BeginPopupContextItem("menu")) {
                    if (Entity e = scene.findById(row.id)) {
                        editor.select(e);
                    }
                    const gp::Window best = gp::bestWindowFor(scene, row.handle);
                    const std::string open = std::string("Abrir em ") + gp::windowInfo(best).title;
                    if (ImGui::MenuItem(open.c_str())) {
                        openId = row.id;
                        openWindow = best;
                    }
                    if (best != gp::Window::ActorEditor && ImGui::MenuItem("Abrir no Editor de Actor")) {
                        openId = row.id;
                        openWindow = gp::Window::ActorEditor;
                    }
                    if (ImGui::MenuItem("Focar na cena", "F")) {
                        showInScene(editor, scene.findById(row.id));
                    }
                    ImGui::Separator();
                    if (ImGui::MenuItem("Renomear", "F2")) {
                        startRename = row.id;
                    }
                    if (ImGui::MenuItem("Duplicar", "Ctrl+D", false, editing)) {
                        duplicateId = row.id;
                    }
                    if (ImGui::MenuItem("Excluir", "Del", false, editing)) {
                        deleteId = row.id;
                    }
                    ImGui::EndPopup();
                }
            }
            ImGui::TableNextColumn();
            if (row.registered) {
                ImGui::TextUnformatted(row.type.c_str());
            } else {
                ImGui::TextColored(theme::kWarning, "%s ?", row.type.c_str());
                ImGui::SetItemTooltip("Tipo não registrado neste executável: o Actor roda sem comportamento.");
            }
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%s", row.status.c_str());
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) && !ImGui::GetIO().WantTextInput && !selected.isNull()) {
        if (ImGui::IsKeyPressed(ImGuiKey_F2)) {
            startRename = selected;
        }
    }
    ImGui::TextDisabled("%zu de %zu Actors", rows.size(), total);

    // Ações depois da tabela (mudam a cena que ela percorria).
    if (!startRename.isNull()) {
        if (Entity e = scene.findById(startRename)) {
            s.renaming = startRename;
            s.renameBuffer = e.name();
            s.renameFocus = true;
        }
    }
    if (!openId.isNull()) {
        if (Entity e = scene.findById(openId)) {
            editor.select(e);
            editor.openGameplayWindow(openWindow);
        }
    }
    if (!duplicateId.isNull()) {
        if (Entity e = scene.findById(duplicateId)) {
            editor.select(e);
            editor.duplicateSelected();
        }
    }
    if (!deleteId.isNull()) {
        if (Entity e = scene.findById(deleteId)) {
            editor.select(e);
            editor.deleteSelected();
        }
    }
}

// ---------------------------------------------------------------------------
// B. Editor de Actor
// ---------------------------------------------------------------------------
void GameplayWindows::drawActorEditor(Editor& editor) {
    State& s = *state_;
    Scene& scene = editor.scene();
    Entity entity = resolveTarget(editor, s.actor, isActor);
    if (!entity) {
        Entity selected = editor.selected();
        if (selected) {
            emptyState("A entidade selecionada não é um Actor.",
                       "Actors têm um tipo (classe) com comportamento no jogo. Transformar acrescenta o "
                       "componente Actor (tipo \"Actor\"); dá para trocar o tipo depois.");
            ImGui::BeginDisabled(!editor.isEditing());
            const std::string label = "Transformar \"" + selected.name() + "\" em Actor";
            if (ImGui::Button(label.c_str())) {
                editor.execute("Transformar em Actor", [&] { selected.add<ActorComponent>(); });
            }
            ImGui::EndDisabled();
        } else {
            emptyState("Nenhum Actor selecionado.", "Selecione um Actor na hierarquia, na cena ou na janela Actors.");
        }
        pickList(editor, "Actors da cena", isActor);
        return;
    }
    targetHeader(editor, s.actor, entity);
    int& tab = requestedTab_[static_cast<std::size_t>(gp::Window::ActorEditor)];
    if (!ImGui::BeginTabBar("abas")) {
        return;
    }
    const ActorTypeRegistry& types = scene.actorTypes();
    auto& actor = entity.get<ActorComponent>();

    if (beginTab("Geral", 0, tab)) {
        // Tipo e ticks: o mesmo editor do inspetor.
        inspector::drawComponent(editor, entity, ActorComponent::kKey);
        ImGui::SeparatorText("Tipo");
        if (const ActorType* type = types.find(actor.type)) {
            std::string chain = type->name;
            for (const ActorType* parent = types.find(type->parent); parent; parent = types.find(parent->parent)) {
                chain += " » " + parent->name;
            }
            ImGui::TextDisabled("Herança: %s", chain.c_str());
            const bool behavior = types.createBehavior(actor.type) != nullptr;
            ImGui::TextDisabled("Comportamento em C++: %s", behavior ? "sim" : "não (só componentes e script)");
        }
        ImGui::SeparatorText("Estado");
        ImGui::TextWrapped("%s", gp::actorStatus(scene, entity.handle()).c_str());

        ImGui::SeparatorText("Diferente do padrão do tipo");
        const auto& changes = cachedChanges(editor, s, entity);
        if (changes.empty()) {
            ImGui::TextDisabled("Nada: igual ao que o tipo monta (posição e nome não contam).");
        } else {
            for (const std::string& change : changes) {
                dot(theme::kAccent);
                ImGui::SameLine();
                ImGui::TextUnformatted(describeChange(change).c_str());
            }
            const auto required = editor.typeDefaults().requiredComponents(types, actor.type);
            std::vector<std::string> missing;
            for (const std::string& key : required) {
                if (!gp::hasComponent(entity, key)) {
                    missing.push_back(key);
                }
            }
            if (!missing.empty()) {
                ImGui::BeginDisabled(!editor.isEditing());
                if (ImGui::Button("Repor componentes do tipo que faltam")) {
                    editor.execute("Repor componentes", [&] {
                        for (const std::string& key : missing) {
                            gp::addComponent(entity, key);
                        }
                    });
                }
                ImGui::EndDisabled();
            }
        }
        ImGui::EndTabItem();
    }

    if (beginTab("Componentes", 1, tab)) {
        const gp::ComponentNode tree = gp::componentTree(scene, entity, editor.typeDefaults());
        if (s.detailEntity.isNull() || !scene.findById(s.detailEntity) ||
            !gp::hasComponent(scene.findById(s.detailEntity), s.detailKey)) {
            s.detailEntity = UUID::null();
            s.detailKey.clear();
        }
        std::function<void(const gp::ComponentNode&)> drawNode = [&](const gp::ComponentNode& node) {
            ImGui::PushID(static_cast<int>(node.id.value() & 0x7fffffff));
            const bool open = ImGui::TreeNodeEx("##no", ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth,
                                                "%s", node.name.c_str());
            if (ImGui::IsItemClicked() && node.id != entity.id()) {
                if (Entity child = scene.findById(node.id)) {
                    editor.select(child);
                }
            }
            if (node.id != entity.id()) {
                ImGui::SetItemTooltip("Filho: clique para selecionar");
            }
            if (open) {
                for (const gp::ComponentInfo& info : node.components) {
                    const bool chosen = s.detailEntity == node.id && s.detailKey == info.key;
                    const std::string label = info.required ? info.label + "  (do tipo)" : info.label;
                    if (ImGui::Selectable(label.c_str(), chosen)) {
                        s.detailEntity = node.id;
                        s.detailKey = info.key;
                    }
                    if (info.required) {
                        ImGui::SetItemTooltip("Montado pelo tipo %s: não pode ser removido aqui.", actor.type.c_str());
                    }
                }
                for (const gp::ComponentNode& child : node.children) {
                    drawNode(child);
                }
                ImGui::TreePop();
            }
            ImGui::PopID();
        };
        const float listHeight = std::max(ui::em(8.0f), ImGui::GetContentRegionAvail().y * 0.4f);
        if (ImGui::BeginChild("arvore", {0.0f, listHeight}, ImGuiChildFlags_Borders | ImGuiChildFlags_ResizeY)) {
            drawNode(tree);
        }
        ImGui::EndChild();

        // Adicionar / remover
        const bool editing = editor.isEditing();
        ImGui::BeginDisabled(!editing);
        if (ImGui::Button("Adicionar componente")) {
            s.addFilter.clear();
            ImGui::OpenPopup("adicionar");
        }
        ImGui::EndDisabled();
        if (ImGui::BeginPopup("adicionar")) {
            ImGui::SetNextItemWidth(ui::em(12.0f));
            if (ImGui::IsWindowAppearing()) {
                ImGui::SetKeyboardFocusHere();
            }
            ImGui::InputTextWithHint("##filtro", "Filtrar...", &s.addFilter);
            bool any = false;
            for (const gp::ComponentInfo& info : gp::allComponents()) {
                if (gp::hasComponent(entity, info.key) || !text::containsFolded(info.label, s.addFilter)) {
                    continue;
                }
                any = true;
                if (ImGui::MenuItem(info.label.c_str())) {
                    const std::string key = info.key;
                    editor.execute("Adicionar " + info.label, [&] { gp::addComponent(entity, key); });
                    s.detailEntity = entity.id();
                    s.detailKey = key;
                }
            }
            if (!any) {
                ImGui::TextDisabled("Nada para adicionar");
            }
            ImGui::EndPopup();
        }
        Entity detail = scene.findById(s.detailEntity);
        bool required = false;
        if (detail) {
            const std::function<bool(const gp::ComponentNode&)> find = [&](const gp::ComponentNode& node) {
                if (node.id == s.detailEntity) {
                    for (const gp::ComponentInfo& info : node.components) {
                        if (info.key == s.detailKey) {
                            required = info.required;
                            return true;
                        }
                    }
                }
                return std::any_of(node.children.begin(), node.children.end(), find);
            };
            find(tree);
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(!editing || !detail || required || s.detailKey == TransformComponent::kKey);
        if (ImGui::Button("Remover")) {
            const std::string key = s.detailKey;
            const std::string label = componentLabel(key);
            editor.execute("Remover " + label, [&] { gp::removeComponent(detail, key); });
            s.detailEntity = UUID::null();
            s.detailKey.clear();
            detail = {};
        }
        ImGui::EndDisabled();
        if (required) {
            ImGui::SetItemTooltip("Exigido pelo tipo: troque o tipo do Actor para tirar.");
        }

        // Detalhe do componente escolhido: o editor completo, com desfazer.
        if (detail) {
            ImGui::SeparatorText((componentLabel(s.detailKey) + (detail != entity ? " - " + detail.name() : "")).c_str());
            inspector::drawComponent(editor, detail, s.detailKey);
        } else {
            ImGui::Spacing();
            ImGui::TextDisabled("Escolha um componente na árvore para configurar.");
        }
        ImGui::EndTabItem();
    }

    if (beginTab("Eventos", 2, tab)) {
        const auto* script = entity.tryGet<ScriptComponent>();
        const std::string& source = script ? scriptSource(editor, s.script, script->path) : std::string();
        const auto events = gp::availableEvents(scene, entity, source);
        hint("Só os eventos que o runtime chama para este objeto (pelos componentes que ele tem).");
        if (!script) {
            ImGui::TextDisabled("Sem script: os eventos Lua só valem depois de anexar um (aba Script).");
        }
        if (ImGui::BeginTable("eventos", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
                                                ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Evento", ImGuiTableColumnFlags_WidthStretch, 1.0f);
            ImGui::TableSetupColumn("Quando", ImGuiTableColumnFlags_WidthStretch, 1.6f);
            ImGui::TableSetupColumn("Feito", ImGuiTableColumnFlags_WidthFixed, ui::em(3.0f));
            ImGui::TableHeadersRow();
            bool cppHeading = false;
            for (const gp::EventInfo& event : events) {
                if (!event.lua && !cppHeading) {
                    cppHeading = true;
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextDisabled("C++ (tipo %s)", actor.type.c_str());
                }
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::Text("%s%s", event.name.c_str(), event.args.c_str());
                ImGui::TableNextColumn();
                ImGui::TextWrapped("%s", event.description.c_str());
                ImGui::TableNextColumn();
                if (!event.lua) {
                    ImGui::TextDisabled("C++");
                } else if (event.implemented) {
                    ImGui::TextColored(theme::kSuccess, "sim");
                } else {
                    ImGui::TextDisabled("-");
                }
            }
            ImGui::EndTable();
        }
        if (script && !script->path.empty()) {
            if (ImGui::Button("Abrir o script")) {
                editor.openCode(editor.projectRoot() / script->path);
            }
        }
        ImGui::EndTabItem();
    }

    if (beginTab("Script", 3, tab)) {
        if (entity.has<ScriptComponent>()) {
            inspector::drawComponent(editor, entity, ScriptComponent::kKey);
            const auto& script = entity.get<ScriptComponent>();
            if (!script.path.empty()) {
                const ScriptInfo& info = editor.scriptInfo(script.path);
                if (!info.error.empty()) {
                    warning("Erro no script: " + info.error);
                }
                if (ImGui::Button("Abrir no editor de código")) {
                    editor.openCode(editor.projectRoot() / script.path);
                }
            }
        } else {
            hint("Sem script. Um script Lua recebe os eventos da aba Eventos e pode mexer no Actor "
                 "(self.entity, pawn:command(), controller:moveTo...).");
            ImGui::BeginDisabled(!editor.isEditing());
            if (s.newScriptName.empty()) {
                s.newScriptName = entity.name();
            }
            ImGui::SetNextItemWidth(ui::em(12.0f));
            ImGui::InputText("##novo", &s.newScriptName);
            ImGui::SameLine();
            if (ImGui::Button("Criar e anexar") && !s.newScriptName.empty()) {
                const std::string path = editor.createScript(s.newScriptName);
                if (!path.empty()) {
                    editor.attachScript(entity, path);
                    editor.openCode(editor.projectRoot() / path);
                    s.newScriptName.clear();
                }
            }
            if (ImGui::Button("Anexar um script existente...")) {
                editor.execute("Adicionar Script", [&] { entity.add<ScriptComponent>(); });
            }
            ImGui::SetItemTooltip("Acrescenta o componente Script; escolha o arquivo na lista que aparece.");
            ImGui::EndDisabled();
        }
        ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
}

// ---------------------------------------------------------------------------
// C. Editor de Character
// ---------------------------------------------------------------------------
void GameplayWindows::drawCharacterEditor(Editor& editor) {
    State& s = *state_;
    Entity entity = resolveTarget(editor, s.character, isCharacter);
    if (!entity) {
        emptyState("Nenhum personagem selecionado.",
                   "Selecione um Character (algo com o componente Personagem) ou crie um.");
        createButton(editor, gp::Preset::Character);
        createButton(editor, gp::Preset::PlayerCharacter, true);
        pickList(editor, "Personagens da cena", isCharacter);
        return;
    }
    targetHeader(editor, s.character, entity);
    if (!entity.has<PawnComponent>()) {
        warning("Personagem antigo (sem Pawn): anda sozinho com \"Jogador\" ligado e não usa Controllers. "
                "A janela Jogo (GameMode) oferece converter.");
    }
    int& tab = requestedTab_[static_cast<std::size_t>(gp::Window::CharacterEditor)];
    if (ImGui::BeginTabBar("abas")) {
        if (beginTab("Movimento", 0, tab)) {
            movementSection(editor, entity);
            ImGui::EndTabItem();
        }
        if (beginTab("Colisão", 1, tab)) {
            collisionSection(editor, entity);
            ImGui::EndTabItem();
        }
        if (beginTab("Malha e animação", 2, tab)) {
            meshSection(editor, entity);
            ImGui::EndTabItem();
        }
        if (beginTab("Câmera", 3, tab)) {
            cameraSection(editor, entity);
            ImGui::EndTabItem();
        }
        if (beginTab("Sons", 4, tab)) {
            audioSection(editor, entity);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
}

// ---------------------------------------------------------------------------
// D. Editor de PlayerCharacter
// ---------------------------------------------------------------------------
namespace {

bool isPlayablePawn(const Entity& e) { return e.has<PawnComponent>() && e.has<CharacterControllerComponent>(); }

// O jogador da cena: o Pawn com posse automática do jogador (ou, no jogo, o possuído).
Entity scenePlayer(Editor& editor) {
    Scene& scene = editor.scene();
    if (const GameWorld* world = scene.world()) {
        if (const Pawn pawn = world->playerPawn()) {
            return pawn.entity();
        }
    }
    for (auto [handle, pawn] : scene.registry().view<PawnComponent>().each()) {
        Entity e = scene.wrap(handle);
        if (pawn.autoPossess == AutoPossess::Player && e.has<CharacterControllerComponent>()) {
            return e;
        }
    }
    return {};
}

// Ações do jogador: a do controlador e as teclas reais; editar teclas fica nos Controles.
void actionsTable(Editor& editor, ControllerActions& actions, const InputMap& map) {
    struct Row {
        const char* label;
        std::string* value;
    };
    const Row rows[] = {{"Direita", &actions.right}, {"Esquerda", &actions.left}, {"Frente", &actions.forward},
                        {"Trás", &actions.back},     {"Pular", &actions.jump},    {"Correr", &actions.sprint},
                        {"Interagir", &actions.interact}};
    if (ui::beginProperties("acoes")) {
        for (const Row& row : rows) {
            inspector::actionProperty(editor, row.label, *row.value);
            ui::propertyRow("");
            const std::string keys = bindingsOf(map, *row.value);
            if (map.find(*row.value)) {
                ImGui::TextDisabled("%s", keys.c_str());
            } else {
                ImGui::TextColored(theme::kWarning, "%s", keys.c_str());
            }
        }
        ui::endProperties();
    }
}

} // namespace

void GameplayWindows::drawPlayerEditor(Editor& editor, const Input& input) {
    (void)input;
    State& s = *state_;
    Scene& scene = editor.scene();
    Entity entity = resolveTarget(editor, s.player, isPlayablePawn);
    if (!entity) {
        entity = scenePlayer(editor);
    }
    if (!entity) {
        emptyState("Nenhum personagem do jogador.",
                   "Selecione um Character com Pawn, ou crie o Personagem do jogador: ele já vem com "
                   "cápsula, movimento, Pawn e posse automática do jogador.");
        createButton(editor, gp::Preset::PlayerCharacter);
        pickList(editor, "Pawns com personagem", isPlayablePawn);
        return;
    }
    targetHeader(editor, s.player, entity);
    auto& pawn = entity.get<PawnComponent>();
    const bool isPlayer = pawn.autoPossess == AutoPossess::Player;
    const Entity placed = gp::placedControllerFor(scene, entity.id());
    int& tab = requestedTab_[static_cast<std::size_t>(gp::Window::PlayerCharacterEditor)];
    if (!ImGui::BeginTabBar("abas")) {
        return;
    }

    if (beginTab("Jogador", 0, tab)) {
        ImGui::SeparatorText("Posse");
        if (ui::beginProperties("posse")) {
            ui::propertyRow("Posse automática", "Jogador: o controlador do jogador possui este Pawn quando o jogo "
                                                "começa. IA: ganha um controlador de IA.");
            ImGui::PushID("auto");
            if (ImGui::BeginCombo("##v", autoPossessLabel(pawn.autoPossess))) {
                for (const AutoPossess option : {AutoPossess::Disabled, AutoPossess::Player, AutoPossess::AI}) {
                    if (ImGui::Selectable(autoPossessLabel(option), option == pawn.autoPossess) &&
                        option != pawn.autoPossess) {
                        editor.execute("Ajustar Pawn", [&pawn, option] { pawn.autoPossess = option; });
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::PopID();
            ui::propertyRow("Aceita", "Que tipo de controlador pode possuir este Pawn.");
            ImGui::PushID("aceita");
            if (ImGui::BeginCombo("##v", pawnControllersLabel(pawn.accept))) {
                for (const PawnControllers option : {PawnControllers::Any, PawnControllers::Player, PawnControllers::AI}) {
                    if (ImGui::Selectable(pawnControllersLabel(option), option == pawn.accept) && option != pawn.accept) {
                        editor.execute("Ajustar Pawn", [&pawn, option] { pawn.accept = option; });
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::PopID();
            readOnlyRow("Controlador na cena", placed ? placed.name() : std::string("(o GameMode cria um)"),
                        "PlayerController colocado na cena e configurado para assumir este Pawn.");
            ui::endProperties();
        }
        if (pawn.accept == PawnControllers::AI) {
            warning("Este Pawn só aceita IA: o jogador não consegue possuí-lo.");
        }
        ImGui::BeginDisabled(!editor.isEditing());
        if (!isPlayer || (!placed && !scene.registry().view<ControllerComponent>().empty())) {
            if (ImGui::Button("Tornar o jogador desta cena")) {
                std::vector<std::string> changes;
                editor.execute("Tornar jogador", [&] { changes = gp::makeScenePlayer(scene, entity); });
                if (!changes.empty()) {
                    std::string text = "Jogador da cena: " + entity.name();
                    for (const std::string& c : changes) {
                        text += "\n• " + c;
                    }
                    editor.notify(text);
                }
            }
            ImGui::SetItemTooltip("Posse automática do jogador aqui e desligada nos outros; um PlayerController "
                                  "colocado passa a apontar para este personagem.");
        } else {
            ImGui::TextColored(theme::kSuccess, "É o jogador desta cena.");
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Controlador...")) {
            if (placed) {
                editor.select(placed);
            }
            editor.openGameplayWindow(gp::Window::ControllerEditor);
        }

        ImGui::SeparatorText("Pawn padrão do GameMode");
        GameModeSettings& mode = scene.gameMode();
        const auto& type = entity.get<ActorComponent>().type;
        const bool isDefault = mode.defaultPawnPrefab.empty() && mode.defaultPawn == type;
        ImGui::TextDisabled("Quando a cena não tem jogador, o GameMode cria: %s",
                            mode.defaultPawnPrefab.empty() ? mode.defaultPawn.c_str() : mode.defaultPawnPrefab.c_str());
        ImGui::BeginDisabled(!editor.isEditing());
        ImGui::BeginDisabled(isDefault || !scene.actorTypes().derivesFrom(type, "Pawn"));
        if (ImGui::Button(("Usar o tipo " + type + " como Pawn padrão").c_str())) {
            editor.execute("Ajustar GameMode", [&mode, type] {
                mode.defaultPawn = type;
                mode.defaultPawnPrefab.clear();
            });
        }
        ImGui::EndDisabled();
        if (const Entity root = SceneSerializer::prefabRoot(scene, entity); root == entity) {
            const std::string path = entity.get<PrefabLinkComponent>().path;
            ImGui::BeginDisabled(mode.defaultPawnPrefab == path);
            if (ImGui::Button("Usar o prefab deste personagem como Pawn padrão")) {
                editor.execute("Ajustar GameMode", [&mode, path] { mode.defaultPawnPrefab = path; });
            }
            ImGui::EndDisabled();
            ImGui::SetItemTooltip("%s", path.c_str());
        } else {
            hint("Para o GameMode criar uma cópia exata deste personagem (com corpo, script e ajustes), salve-o "
                 "como prefab (Editar > Salvar como prefab) e volte aqui.");
        }
        ImGui::EndDisabled();
        if (ImGui::SmallButton("Abrir Jogo (GameMode)")) {
            editor.openGameplayWindow(gp::Window::GameMode);
        }

        // Estado no jogo
        if (const auto* state = entity.tryGet<PawnStateComponent>()) {
            ImGui::SeparatorText("Agora (jogo, temporário)");
            ImGui::Text("Controlado por: %s", nameOf(scene, state->controller, "(ninguém)").c_str());
            ImGui::TextDisabled("Possuído %u vez(es)", state->possessions);
            const PawnCommand& command = state->command;
            ImGui::TextDisabled("Comando: mover (%.2f, %.2f)%s%s%s", command.move.x, command.move.y,
                                command.jumpHeld ? " · pulo" : "", command.sprint ? " · correndo" : "",
                                command.interactHeld ? " · interagir" : "");
        }
        ImGui::EndTabItem();
    }

    if (beginTab("Controles", 1, tab)) {
        const InputMap& map = editor.inputMap();
        Entity controller = placed;
        if (!controller) {
            // O primeiro PlayerController da cena manda no jogador se nenhum foi configurado.
            for (const gp::ControllerRow& row : gp::listControllers(scene)) {
                if (row.kind == ControllerKind::Player && row.configuredPawn.isNull()) {
                    controller = scene.findById(row.id);
                    break;
                }
            }
        }
        if (controller) {
            ImGui::Text("Ações lidas por \"%s\":", controller.name().c_str());
            actionsTable(editor, controller.get<ControllerComponent>().actions, map);
        } else {
            hint("Nenhum PlayerController na cena: o GameMode cria um com as ações padrão abaixo. Para trocar "
                 "quais ações o jogador usa, crie um controlador.");
            ControllerActions defaults;
            if (ui::beginProperties("padrao")) {
                const std::pair<const char*, std::string*> rows[] = {
                    {"Direita", &defaults.right}, {"Esquerda", &defaults.left}, {"Frente", &defaults.forward},
                    {"Trás", &defaults.back},     {"Pular", &defaults.jump},    {"Correr", &defaults.sprint},
                    {"Interagir", &defaults.interact}};
                for (const auto& [label, value] : rows) {
                    ui::propertyRow(label);
                    const std::string text = *value + " - " + bindingsOf(map, *value);
                    if (map.find(*value)) {
                        ImGui::TextUnformatted(text.c_str());
                    } else {
                        ImGui::TextColored(theme::kWarning, "%s", text.c_str());
                    }
                }
                ui::endProperties();
            }
            ImGui::BeginDisabled(!editor.isEditing());
            if (ImGui::Button("Criar controlador do jogador para este personagem")) {
                const UUID id = entity.id();
                Entity created = editor.createGameplay(gp::Preset::PlayerController, false);
                if (created) {
                    editor.execute("Controlador assume personagem",
                                   [created, id]() mutable { created.get<ControllerComponent>().pawn = id; });
                    editor.select(entity);
                }
            }
            ImGui::EndDisabled();
        }
        ImGui::Spacing();
        hint("As teclas e botões de cada ação são do projeto inteiro e se editam na janela Controles do jogo "
             "(capturar tecla, gamepad, criar ações). Não há ação de câmera: a câmera segue o personagem sozinha.");
        if (ImGui::Button("Abrir Controles do jogo")) {
            controlsRequested_ = true;
        }
        ImGui::EndTabItem();
    }

    if (beginTab("Movimento", 2, tab)) {
        movementSection(editor, entity);
        ImGui::EndTabItem();
    }

    if (beginTab("Câmera", 3, tab)) {
        if (placed) {
            auto& c = placed.get<ControllerComponent>();
            if (ui::beginProperties("segue")) {
                ui::checkboxProperty(editor, "Câmera segue ao possuir", c.followCamera, "Ajustar controlador",
                                     "No jogo, a câmera principal passa a seguir o Pawn que este controlador possuir.");
                ui::endProperties();
            }
        }
        cameraSection(editor, entity);
        ImGui::EndTabItem();
    }

    if (beginTab("Personagem", 4, tab)) {
        hint("Colisão, malha, animação e sons ficam no Editor de Character (o mesmo objeto, sem trocar a seleção).");
        const auto link = [&](const char* label, int section) {
            if (ImGui::Button(label, {ImGui::GetContentRegionAvail().x, 0.0f})) {
                s.character.pinned = entity.id();
                editor.openGameplayWindow(gp::Window::CharacterEditor, section);
            }
        };
        link("Colisão (cápsula, camadas, ver colisores)", 1);
        link("Malha e animação", 2);
        link("Câmera", 3);
        link("Sons", 4);
        link("Movimento", 0);
        ImGui::TextDisabled("O Editor de Character fica fixado neste personagem (clique em \"Fixado\" para soltar).");
        ImGui::EndTabItem();
    }

    if (beginTab("Interação", 5, tab)) {
        hint("A engine não tem um componente de interação (\"usar\", pegar, conversar). O que existe é a ação "
             "\"Interagir\" do controlador: o jogo entrega o botão ao Pawn e o script decide o que fazer.");
        if (placed) {
            const auto& actions = placed.get<ControllerComponent>().actions;
            ImGui::Text("Ação: %s - %s", actions.interact.c_str(), bindingsOf(editor.inputMap(), actions.interact).c_str());
        }
        ImGui::TextDisabled("No script do personagem:");
        ImGui::TextUnformatted("  local cmd = self.pawn:command()\n  if cmd and cmd.interact then ... end");
        ImGui::TextDisabled("Para algo próximo, combine com um Gatilho (onTriggerEnter / onTriggerExit).");
        ImGui::EndTabItem();
    }

    if (beginTab("Prévia", 6, tab)) {
        hint("Esquema com as medidas reais (não é uma vista 3D). O personagem de verdade aparece na aba Cena.");
        movementSchematic(entity);
        if (ImGui::Button("Mostrar na cena")) {
            showInScene(editor, entity);
        }
        ImGui::SameLine();
        bool colliders = editor.tools().showColliders;
        if (ImGui::Checkbox("Colisores", &colliders)) {
            editor.tools().showColliders = colliders;
            editor.settings().showColliders = colliders;
            editor.saveSettings();
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(!editor.isEditing());
        if (ImGui::Button("Jogar (F5)")) {
            editor.play();
            ImGui::SetWindowFocus(kViewportTitle);
        }
        ImGui::EndDisabled();
        ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
}

// ---------------------------------------------------------------------------
// E. Controllers
// ---------------------------------------------------------------------------
void GameplayWindows::drawControllerEditor(Editor& editor, const Input& input) {
    (void)input;
    State& s = *state_;
    Scene& scene = editor.scene();
    const auto rows = gp::listControllers(scene);
    if (Entity selected = editor.selected(); selected && selected.has<ControllerComponent>()) {
        s.controller = selected.id();
    }
    Entity entity = scene.findById(s.controller);
    if (entity && !entity.has<ControllerComponent>()) {
        entity = {};
    }
    if (!entity && !rows.empty()) {
        entity = scene.findById(rows.front().id);
        s.controller = rows.front().id;
    }
    windowStatus(editor);

    // Lista
    if (ImGui::BeginChild("lista", {0.0f, std::min(ui::em(1.6f) * static_cast<float>(rows.size() + 1) + ui::em(1.0f),
                                                   ui::em(10.0f))},
                          ImGuiChildFlags_Borders | ImGuiChildFlags_ResizeY)) {
        if (rows.empty()) {
            ImGui::TextDisabled("Nenhum controlador colocado na cena.");
        }
        for (const gp::ControllerRow& row : rows) {
            ImGui::PushID(static_cast<int>(row.id.value() & 0x7fffffff));
            const bool player = row.kind == ControllerKind::Player;
            ImGui::TextColored(player ? ImVec4{0.55f, 0.75f, 1.0f, 1.0f} : ImVec4{1.0f, 0.65f, 0.3f, 1.0f}, "%s",
                               player ? "Jogador" : "IA");
            ImGui::SameLine(ui::em(4.0f));
            std::string label = row.name;
            if (editor.isEditing()) {
                label += "  » " + nameOf(scene, row.configuredPawn, "(automático)");
            } else {
                label += "  possui " + nameOf(scene, row.runtimePawn, "(nada)");
            }
            if (ImGui::Selectable(label.c_str(), row.id == s.controller)) {
                s.controller = row.id;
                if (Entity e = scene.findById(row.id)) {
                    editor.select(e);
                }
            }
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
    createButton(editor, gp::Preset::PlayerController);
    createButton(editor, gp::Preset::AIController, true);
    if (!entity) {
        hint("Sem controlador colocado, o GameMode cria o do jogador no início e cada Pawn com posse automática "
             "de IA ganha o seu.");
        return;
    }
    auto& c = entity.get<ControllerComponent>();
    const auto accepted = gp::possessablePawns(scene, c.kind);

    ImGui::SeparatorText(("Configuração salva - " + entity.name()).c_str());
    if (ui::beginProperties("config")) {
        ui::propertyRow("Tipo", "Jogador lê os controles do projeto; IA recebe comandos do código.");
        ImGui::PushID("tipo");
        if (ImGui::BeginCombo("##v", controllerKindLabel(c.kind))) {
            for (const ControllerKind kind : {ControllerKind::Player, ControllerKind::AI}) {
                if (ImGui::Selectable(controllerKindLabel(kind), kind == c.kind) && kind != c.kind) {
                    editor.execute("Ajustar controlador", [&c, kind] { c.kind = kind; });
                }
            }
            ImGui::EndCombo();
        }
        ImGui::PopID();

        // Possuir no início: só Pawns que aceitam este tipo de controlador.
        ui::propertyRow("Possuir no início", "Pawn assumido quando o jogo começa. Automático: o GameMode escolhe "
                                             "(jogador) ou fica sem (IA). Só aparecem os Pawns que aceitam este tipo.");
        ImGui::PushID("pawn");
        if (ImGui::BeginCombo("##v", nameOf(scene, c.pawn, "(automático)").c_str())) {
            if (ImGui::Selectable("(automático)", c.pawn.isNull()) && !c.pawn.isNull()) {
                editor.execute("Mudar Pawn do controlador", [&c] { c.pawn = UUID::null(); });
            }
            for (const UUID id : accepted) {
                ImGui::PushID(static_cast<int>(id.value() & 0x7fffffff));
                // Outro controlador já configurado com ele: avisa (o segundo fica sem no início).
                std::string label = nameOf(scene, id, "?");
                for (const gp::ControllerRow& other : rows) {
                    if (other.id != entity.id() && other.configuredPawn == id) {
                        label += "  (já é de " + other.name + ")";
                    }
                }
                if (ImGui::Selectable(label.c_str(), id == c.pawn) && id != c.pawn) {
                    editor.execute("Mudar Pawn do controlador", [&c, id] { c.pawn = id; });
                }
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        ImGui::PopID();
        if (c.kind == ControllerKind::Player) {
            ui::checkboxProperty(editor, "Câmera segue", c.followCamera, "Ajustar controlador",
                                 "A câmera principal passa a seguir o Pawn possuído.");
        }
        ui::endProperties();
    }
    if (!c.pawn.isNull()) {
        const Entity target = scene.findById(c.pawn);
        if (!target) {
            warning("O Pawn configurado não existe mais. A janela Jogo (GameMode) corrige isso.");
        } else if (std::find(accepted.begin(), accepted.end(), c.pawn) == accepted.end()) {
            warning("\"" + target.name() + "\" não aceita este tipo de controlador: a posse vai falhar.");
        }
        if (target && ImGui::SmallButton("Abrir o Pawn")) {
            editor.select(target);
            editor.openGameplayWindow(gp::bestWindowFor(scene, target.handle()));
        }
    }

    if (c.kind == ControllerKind::Player) {
        ImGui::SeparatorText("Ações do jogador");
        actionsTable(editor, c.actions, editor.inputMap());
        if (ImGui::SmallButton("Teclas: abrir Controles do jogo")) {
            controlsRequested_ = true;
        }
    } else {
        ImGui::SeparatorText("IA");
        hint("O controlador de IA não tem configurações salvas: quem manda é o código (script ou comportamento "
             "C++) com controller:moveTo(x, y), setMove, jump e stop. Sem navegação: moveTo anda em linha reta.");
    }

    // Estado do jogo (temporário)
    ImGui::SeparatorText("Agora no jogo (temporário: some ao parar)");
    GameWorld* world = scene.world();
    if (!world || editor.isEditing()) {
        ImGui::TextDisabled("Rode o jogo (F5) para ver e trocar a posse.");
        return;
    }
    const Controller controller = Controller::from(Actor::of(scene, entity));
    const Pawn current = controller.pawn();
    ImGui::Text("Possui: %s", current ? current.name().c_str() : "(nada)");
    if (current) {
        ImGui::SameLine();
        if (ImGui::SmallButton("Soltar")) {
            controller.unpossess();
            s.possessError.clear();
        }
        ImGui::SetItemTooltip("unpossess(): o Pawn fica sem dono até outro controlador possuí-lo.");
    }
    ImGui::SetNextItemWidth(ui::em(12.0f));
    if (ImGui::BeginCombo("##possuir", nameOf(scene, s.possessChoice, "Escolher Pawn...").c_str())) {
        for (const UUID id : accepted) {
            ImGui::PushID(static_cast<int>(id.value() & 0x7fffffff));
            if (ImGui::Selectable(nameOf(scene, id, "?").c_str(), id == s.possessChoice)) {
                s.possessChoice = id;
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    const Pawn choice = Pawn::from(Actor::of(scene, s.possessChoice));
    ImGui::BeginDisabled(!choice);
    if (ImGui::Button("Possuir agora")) {
        s.possessError.clear();
        if (!controller.possess(choice, &s.possessError) && s.possessError.empty()) {
            s.possessError = "não foi possível possuir";
        }
    }
    ImGui::EndDisabled();
    if (!s.possessError.empty()) {
        warning(s.possessError);
    }
    if (c.kind == ControllerKind::AI) {
        if (const auto* state = entity.tryGet<ControllerStateComponent>()) {
            ImGui::TextDisabled("Movimento: %s", moveStatusLabel(state->moveStatus));
            if (state->hasMoveTarget) {
                ImGui::TextDisabled("Destino: (%.1f, %.1f) · aceita a %.2f m", state->moveTarget.x, state->moveTarget.y,
                                    state->acceptRadius);
            }
            ImGui::TextDisabled("Comando: mover (%.2f, %.2f)%s", state->aiCommand.move.x, state->aiCommand.move.y,
                                state->aiCommand.sprint ? " correndo" : "");
            if (const AIController ai = AIController::from(Actor::of(scene, entity)); ai && ImGui::SmallButton("Parar")) {
                ai.stop();
            }
        }
    }
}

// ---------------------------------------------------------------------------
// F. Jogo (GameMode e Início do jogador)
// ---------------------------------------------------------------------------
void GameplayWindows::drawGameMode(Editor& editor) {
    State& s = *state_;
    Scene& scene = editor.scene();
    GameModeSettings& mode = scene.gameMode();
    windowStatus(editor);
    int& tab = requestedTab_[static_cast<std::size_t>(gp::Window::GameMode)];
    if (!ImGui::BeginTabBar("abas")) {
        return;
    }

    if (beginTab("Regras", 0, tab)) {
        if (ui::beginProperties("gamemode")) {
            ui::propertyRow("Criar o jogador", "Automático: usa o Pawn do jogador que já está na cena; se não houver, "
                                               "cria o Pawn padrão no Início do jogador. Sempre no início: cria um "
                                               "novo mesmo que haja um. Nunca: a cena cuida disso (scripts).");
            ImGui::PushID("politica");
            if (ImGui::BeginCombo("##v", playerSpawnPolicyLabel(mode.policy))) {
                for (const PlayerSpawnPolicy policy :
                     {PlayerSpawnPolicy::Auto, PlayerSpawnPolicy::AtPlayerStart, PlayerSpawnPolicy::Disabled}) {
                    if (ImGui::Selectable(playerSpawnPolicyLabel(policy), policy == mode.policy) && policy != mode.policy) {
                        editor.execute("Ajustar GameMode", [&mode, policy] { mode.policy = policy; });
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::PopID();
            actorTypeCombo(editor, "Pawn padrão", mode.defaultPawn, "Pawn", "Ajustar GameMode",
                           "Tipo de Actor criado para o jogador.");
            ui::propertyRow("Prefab do Pawn", "Opcional: um prefab do projeto no lugar do tipo acima.");
            ImGui::PushID("prefab");
            ImGui::SetNextItemWidth(-FLT_MIN);
            const std::string preview = mode.defaultPawnPrefab.empty() ? "(usar o tipo)" : mode.defaultPawnPrefab;
            if (ImGui::BeginCombo("##v", preview.c_str())) {
                if (ImGui::Selectable("(usar o tipo)", mode.defaultPawnPrefab.empty()) && !mode.defaultPawnPrefab.empty()) {
                    editor.execute("Ajustar GameMode", [&mode] { mode.defaultPawnPrefab.clear(); });
                }
                namespace fs = std::filesystem;
                std::error_code ec;
                const fs::path folder = editor.projectRoot() / "prefabs";
                if (fs::is_directory(folder, ec)) {
                    for (fs::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
                        if (it->path().extension() != ".izprefab") {
                            continue;
                        }
                        const std::string rel = fs::relative(it->path(), editor.projectRoot(), ec).generic_string();
                        if (ImGui::Selectable(rel.c_str(), rel == mode.defaultPawnPrefab) && rel != mode.defaultPawnPrefab) {
                            editor.execute("Ajustar GameMode", [&mode, rel] { mode.defaultPawnPrefab = rel; });
                        }
                    }
                }
                ImGui::EndCombo();
            }
            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(ui::kAssetPayload)) {
                    const std::string path(static_cast<const char*>(payload->Data), static_cast<std::size_t>(payload->DataSize));
                    const std::string clean = path.c_str();
                    if (clean.ends_with(".izprefab")) {
                        editor.execute("Ajustar GameMode", [&mode, clean] { mode.defaultPawnPrefab = clean; });
                    }
                }
                ImGui::EndDragDropTarget();
            }
            ImGui::PopID();
            actorTypeCombo(editor, "Controlador", mode.playerController, "PlayerController", "Ajustar GameMode",
                           "Tipo do controlador do jogador criado quando a cena não tem um.");
            ui::propertyRow("Marca do início", "Vazio: o primeiro Início do jogador ativo. Com marca: só o que tiver a mesma.");
            ImGui::PushID("marca");
            if (ImGui::BeginCombo("##v", mode.startTag.empty() ? "(qualquer)" : mode.startTag.c_str())) {
                if (ImGui::Selectable("(qualquer)", mode.startTag.empty()) && !mode.startTag.empty()) {
                    editor.execute("Ajustar GameMode", [&mode] { mode.startTag.clear(); });
                }
                std::vector<std::string> tags;
                for (const gp::StartRow& row : gp::listPlayerStarts(scene)) {
                    if (!row.tag.empty() && std::find(tags.begin(), tags.end(), row.tag) == tags.end()) {
                        tags.push_back(row.tag);
                    }
                }
                for (const std::string& tag : tags) {
                    if (ImGui::Selectable(tag.c_str(), tag == mode.startTag) && tag != mode.startTag) {
                        editor.execute("Ajustar GameMode", [&mode, tag] { mode.startTag = tag; });
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::PopID();
            ui::endProperties();
        }

        ImGui::SeparatorText("Como o jogo começa");
        const char* rule = "";
        switch (mode.policy) {
        case PlayerSpawnPolicy::Auto:
            rule = "1. Se a cena tem um Pawn com posse automática do jogador, ele é usado.\n"
                   "2. Senão, o Pawn padrão nasce no Início do jogador escolhido (ou no centro, sem início).\n"
                   "3. O controlador do jogador colocado na cena possui o Pawn; sem um, o GameMode cria.";
            break;
        case PlayerSpawnPolicy::AtPlayerStart:
            rule = "1. Sempre cria o Pawn padrão no Início do jogador escolhido.\n"
                   "2. Pawns do jogador colocados na cena ficam sem controlador.\n"
                   "3. O controlador do jogador possui o Pawn criado.";
            break;
        case PlayerSpawnPolicy::Disabled:
            rule = "O GameMode não cria nem possui nada: scripts cuidam do jogador (spawnActor, possess).";
            break;
        }
        hint(rule);
        if (ImGui::Button("Simular o início")) {
            s.preview = gp::previewGameStart(scene, scene.fileLoader());
        }
        ImGui::SetItemTooltip("Roda o GameMode de verdade numa cópia da cena (sem scripts) e mostra o resultado. "
                              "A cena editada não muda.");
        if (s.preview) {
            const gp::StartPreview& p = *s.preview;
            if (!p.ok) {
                warning("Simulação falhou: " + p.error);
            } else if (p.pawn.isNull()) {
                ImGui::TextDisabled("Resultado: nenhum jogador.");
            } else {
                ImGui::Text("Jogador: %s (%s)%s", p.pawnName.c_str(), p.pawnType.c_str(),
                            p.pawnCreated ? ", criado pelo GameMode" : ", já está na cena");
                ImGui::TextDisabled("Em (%.2f, %.2f, %.2f), olhando %.0f°", p.position.x, p.position.y, p.position.z,
                                    p.yaw);
                if (!p.start.isNull()) {
                    ImGui::TextDisabled("Início usado: %s", nameOf(scene, p.start, "?").c_str());
                }
                ImGui::TextDisabled("Controlador: %s%s", p.controllerName.c_str(),
                                    p.controllerCreated ? " (criado)" : " (da cena)");
                if (!p.pawnCreated) {
                    if (ImGui::SmallButton("Selecionar o jogador")) {
                        editor.select(scene.findById(p.pawn));
                    }
                }
            }
        }
        ImGui::EndTabItem();
    }

    if (beginTab("Inícios do jogador", 1, tab)) {
        const auto starts = gp::listPlayerStarts(scene);
        if (starts.empty()) {
            emptyState("Nenhum Início do jogador.",
                       "Sem início, o Pawn padrão nasce no centro do mundo (0, 0, 0).");
        }
        const UUID selected = editor.selected() ? editor.selected().id() : UUID::null();
        if (!starts.empty() &&
            ImGui::BeginTable("inicios", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
                                                ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Nome", ImGuiTableColumnFlags_WidthStretch, 1.2f);
            ImGui::TableSetupColumn("Ativo", ImGuiTableColumnFlags_WidthFixed, ui::em(2.6f));
            ImGui::TableSetupColumn("Marca", ImGuiTableColumnFlags_WidthStretch, 0.8f);
            ImGui::TableSetupColumn("Posição", ImGuiTableColumnFlags_WidthStretch, 1.0f);
            ImGui::TableHeadersRow();
            for (const gp::StartRow& row : starts) {
                Entity e = scene.findById(row.id);
                if (!e) {
                    continue;
                }
                ImGui::PushID(static_cast<int>(row.id.value() & 0x7fffffff));
                auto& start = e.get<PlayerStartComponent>();
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                if (row.chosen) {
                    dot(theme::kSuccess);
                    ImGui::SetItemTooltip("O GameMode usa este");
                    ImGui::SameLine();
                }
                if (ImGui::Selectable(row.name.c_str(), row.id == selected, ImGuiSelectableFlags_AllowDoubleClick)) {
                    editor.select(e);
                    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                        showInScene(editor, e);
                    }
                }
                ImGui::TableNextColumn();
                bool enabled = start.enabled;
                if (ImGui::Checkbox("##ativo", &enabled)) {
                    editor.execute("Ajustar início do jogador", [&start, enabled] { start.enabled = enabled; });
                }
                ImGui::TableNextColumn();
                ImGui::SetNextItemWidth(-FLT_MIN);
                const bool tagChanged = ImGui::InputText("##marca", &start.tag);
                editor.trackItem("Ajustar início do jogador", tagChanged);
                ImGui::TableNextColumn();
                ImGui::TextDisabled("%.1f, %.1f, %.1f · %.0f°", row.position.x, row.position.y, row.position.z, row.yaw);
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        createButton(editor, gp::Preset::PlayerStart);
        ImGui::SameLine();
        ImGui::TextDisabled("(no centro da vista)");
        hint("O jogador nasce com os pés no início e virado para a rotação Z dele. Arraste na cena para mover.");
        ImGui::EndTabItem();
    }

    const auto issues = gp::validateGameMode(scene, [&](const std::string& path) {
        std::error_code ec;
        return std::filesystem::exists(editor.projectRoot() / path, ec);
    });
    std::size_t problems = 0;
    for (const gp::Issue& issue : issues) {
        problems += issue.severity != gp::Severity::Info ? 1 : 0;
    }
    const std::string checkLabel = problems ? std::format("Verificação ({})###verif", problems) : "Verificação###verif";
    if (beginTab(checkLabel.c_str(), 2, tab)) {
        if (issues.empty()) {
            ImGui::TextColored(theme::kSuccess, "Tudo certo: o jogo começa sem surpresas.");
        }
        std::optional<gp::Issue> apply;
        for (std::size_t i = 0; i < issues.size(); ++i) {
            const gp::Issue& issue = issues[i];
            ImGui::PushID(static_cast<int>(i));
            const ImVec4 color = issue.severity == gp::Severity::Error     ? theme::kError
                                 : issue.severity == gp::Severity::Warning ? theme::kWarning
                                                                           : theme::kTextMuted;
            const char* tag = issue.severity == gp::Severity::Error     ? "Erro"
                              : issue.severity == gp::Severity::Warning ? "Aviso"
                                                                        : "Nota";
            ImGui::TextColored(color, "%s", tag);
            ImGui::SameLine(ui::em(3.4f));
            ImGui::TextWrapped("%s", issue.message.c_str());
            ImGui::Indent(ui::em(3.4f));
            if (issue.fix != gp::Fix::None) {
                ImGui::BeginDisabled(!editor.isEditing());
                if (ImGui::SmallButton(issue.fixLabel.c_str())) {
                    apply = issue;
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
            }
            if (!issue.entity.isNull()) {
                if (Entity e = scene.findById(issue.entity); e && ImGui::SmallButton("Selecionar")) {
                    editor.select(e);
                }
            }
            ImGui::Unindent(ui::em(3.4f));
            ImGui::Spacing();
            ImGui::PopID();
        }
        if (apply) {
            bool changed = false;
            editor.execute(apply->fixLabel, [&] { changed = gp::applyFix(scene, *apply, editor.spawnPoint()); });
            if (!changed) {
                editor.notify("Nada mudou: a cena já estava assim.");
            }
            s.preview.reset();
        }
        ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
}

} // namespace izi::editor
