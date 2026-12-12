#include "panels/Panels.h"

#include "Editor.h"
#include "izi/core/Text.h"
#include "Theme.h"
#include "Widgets.h"

#include <imgui_stdlib.h>

#include <izi/audio/AudioClip.h>
#include <izi/scene/SceneSerializer.h>

#include <algorithm>
#include <cstring>
#include <unordered_map>
#include <unordered_set>

namespace izi::editor {

namespace {

ImVec4 layerColor(DepthLayer layer) {
    switch (layer) {
    case DepthLayer::Foreground: return {0.70f, 0.52f, 0.95f, 1.0f};
    case DepthLayer::Gameplay:   return theme::kAccent;
    case DepthLayer::Background: return {0.36f, 0.75f, 0.78f, 1.0f};
    case DepthLayer::Far:        return {0.50f, 0.58f, 0.75f, 1.0f};
    }
    return theme::kTextMuted;
}

void createMenuItems(Editor& editor) {
    for (EntityPreset preset : kAllPresets) {
        if (ImGui::MenuItem(presetLabel(preset))) {
            editor.createEntity(preset);
        }
    }
    ImGui::Separator();
    if (ImGui::BeginMenu("Gameplay")) {
        gameplayCreateMenu(editor);
        ImGui::EndMenu();
    }
}

// Ícone pequeno que diz o "tipo" da entidade.
void entityGlyph(Entity entity, ImVec2 center, float size) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (entity.has<CameraComponent>()) {
        ui::drawIcon(dl, ui::Icon::Camera, center, size, ui::color({0.55f, 0.75f, 1.0f, 1.0f}));
    } else if (entity.has<PlayerStartComponent>()) {
        // Bandeirinha verde: onde o jogador começa.
        const ImU32 green = ui::color({0.45f, 0.90f, 0.55f, 1.0f});
        const float r = size * 0.34f;
        dl->AddLine({center.x - r * 0.6f, center.y + r}, {center.x - r * 0.6f, center.y - r}, green, 1.6f);
        dl->AddTriangleFilled({center.x - r * 0.6f, center.y - r}, {center.x + r, center.y - r * 0.5f},
                              {center.x - r * 0.6f, center.y}, green);
    } else if (entity.has<ControllerComponent>()) {
        // Controle: retângulo com dois botões (azul = jogador, laranja = IA).
        const bool player = entity.get<ControllerComponent>().kind == ControllerKind::Player;
        const ImU32 tint = player ? ui::color({0.55f, 0.75f, 1.0f, 1.0f}) : ui::color({1.0f, 0.65f, 0.3f, 1.0f});
        const float r = size * 0.36f;
        dl->AddRect({center.x - r, center.y - r * 0.55f}, {center.x + r, center.y + r * 0.55f}, tint, 3.0f, 0, 1.5f);
        dl->AddCircleFilled({center.x - r * 0.45f, center.y}, size * 0.07f, tint);
        dl->AddCircleFilled({center.x + r * 0.45f, center.y}, size * 0.07f, tint);
    } else if (entity.has<CameraZoneComponent>()) {
        const float r = size * 0.34f;
        dl->AddRect({center.x - r, center.y - r * 0.75f}, {center.x + r, center.y + r * 0.75f},
                    ui::color({0.95f, 0.80f, 0.30f, 1.0f}), 2.0f, 0, 1.5f);
        ui::drawIcon(dl, ui::Icon::Camera, center, size * 0.5f, ui::color({0.95f, 0.80f, 0.30f, 1.0f}));
    } else if (entity.has<ReverbZoneComponent>()) {
        // Ondas saindo de um ponto: o eco do lugar.
        const ImU32 lilac = ui::color({0.72f, 0.55f, 1.0f, 1.0f});
        dl->AddCircleFilled({center.x - size * 0.22f, center.y}, size * 0.09f, lilac);
        for (int i = 1; i <= 2; ++i) {
            dl->PathArcTo({center.x - size * 0.22f, center.y}, size * 0.2f * static_cast<float>(i), -0.9f, 0.9f, 8);
            dl->PathStroke(lilac, 0, 1.4f);
        }
    } else if (entity.has<LightProbeVolumeComponent>()) {
        // Grade de pontos: as sondas de luz.
        const ImU32 yellow = ui::color({0.98f, 0.82f, 0.35f, 1.0f});
        const float step = size * 0.26f;
        for (int y = -1; y <= 1; ++y) {
            for (int x = -1; x <= 1; ++x) {
                dl->AddCircleFilled({center.x + static_cast<float>(x) * step, center.y + static_cast<float>(y) * step},
                                    size * 0.08f, yellow);
            }
        }
    } else if (entity.has<TriggerComponent>() && !entity.has<MeshRendererComponent>()) {
        // Caixa tracejada: área invisível que dispara eventos.
        const float r = size * 0.32f;
        const ImU32 green = ui::color({0.40f, 0.85f, 0.45f, 1.0f});
        const ImVec2 corners[4] = {{center.x - r, center.y - r}, {center.x + r, center.y - r},
                                   {center.x + r, center.y + r}, {center.x - r, center.y + r}};
        for (int i = 0; i < 4; ++i) {
            const ImVec2 a = corners[i];
            const ImVec2 b = corners[(i + 1) % 4];
            for (int dash = 0; dash < 3; ++dash) {
                const float t0 = static_cast<float>(dash) / 3.0f;
                const float t1 = t0 + 0.2f;
                dl->AddLine({a.x + (b.x - a.x) * t0, a.y + (b.y - a.y) * t0},
                            {a.x + (b.x - a.x) * t1, a.y + (b.y - a.y) * t1}, green, 1.5f);
            }
        }
        dl->AddCircleFilled(center, size * 0.1f, green);
    } else if (entity.has<CharacterControllerComponent>()) {
        dl->AddCircleFilled({center.x, center.y - size * 0.2f}, size * 0.22f, ui::color(theme::kAccent));
        dl->AddRectFilled({center.x - size * 0.25f, center.y + size * 0.05f},
                          {center.x + size * 0.25f, center.y + size * 0.45f}, ui::color(theme::kAccent), 2.0f);
    } else if (entity.has<AudioSourceComponent>() && !entity.has<MeshRendererComponent>()) {
        ui::drawIcon(dl, ui::Icon::Sound, center, size * 0.75f, ui::color({0.36f, 0.82f, 0.80f, 1.0f}));
    } else if (const auto* mesh = entity.tryGet<MeshRendererComponent>()) {
        const ImU32 c = ui::color({mesh->color.r, mesh->color.g, mesh->color.b, 1.0f});
        if (mesh->mesh == "sphere") {
            dl->AddCircleFilled(center, size * 0.32f, c);
        } else if (mesh->mesh.find('.') != std::string::npos) {
            // Modelo do projeto: losango.
            const float r = size * 0.36f;
            dl->AddQuadFilled({center.x, center.y - r}, {center.x + r, center.y},
                              {center.x, center.y + r}, {center.x - r, center.y}, c);
            dl->AddQuad({center.x, center.y - r}, {center.x + r, center.y}, {center.x, center.y + r},
                        {center.x - r, center.y}, ui::color({1, 1, 1, 0.35f}));
            return;
        } else {
            dl->AddRectFilled(center - ImVec2(size * 0.3f, size * 0.3f),
                              center + ImVec2(size * 0.3f, size * 0.3f), c, 2.0f);
        }
        dl->AddRect(center - ImVec2(size * 0.32f, size * 0.32f),
                    center + ImVec2(size * 0.32f, size * 0.32f), ui::color({1, 1, 1, 0.25f}), 2.0f);
    } else {
        dl->AddCircle(center, size * 0.28f, ImGui::GetColorU32(ImGuiCol_TextDisabled), 0, 1.5f);
    }
}

DepthLayer layerOf(const entt::registry& registry, entt::entity handle) {
    const auto* layer = registry.try_get<LayerComponent>(handle);
    return layer ? layer->layer : DepthLayer::Gameplay;
}

bool isPrefabPath(std::string_view path) {
    return path.ends_with(SceneSerializer::kPrefabExtension);
}

} // namespace

struct HierarchyPanel::Frame {
    Frame(Editor& e, Scene& s) : editor(e), scene(s), selected(e.selected()) {}

    Editor& editor;
    Scene& scene;
    Entity selected;
    std::unordered_map<entt::entity, std::vector<entt::entity>> children;
    std::unordered_set<entt::entity> reveal; // ancestrais da seleção a abrir neste quadro
    bool scrollToSelected = false;

    // Ações adiadas para depois do desenho (não mexer na cena no meio da lista).
    Entity toDelete;
    Entity toDuplicate;
    Entity toPrefab;
    Entity toApply;
    Entity toRevert;
    Entity toUnlink;
    Entity toUnparent;
    Entity emptyChildOf;
    bool copy = false;
    bool paste = false;
    UUID moving = UUID::null();
    Entity moveTarget;
    Editor::Placement placement = Editor::Placement::Inside;
};

void HierarchyPanel::drawRow(Frame& frame, entt::entity handle, bool hasChildren, bool& expanded) {
    Entity entity = frame.scene.wrap(handle);
    const float glyph = ImGui::GetFontSize();

    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_OpenOnArrow;
    if (!hasChildren) {
        flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
    } else {
        flags |= ImGuiTreeNodeFlags_DefaultOpen;
    }
    if (entity == frame.selected) {
        flags |= ImGuiTreeNodeFlags_Selected;
    }
    if (frame.reveal.contains(handle)) {
        ImGui::SetNextItemOpen(true);
    }
    expanded = ImGui::TreeNodeEx("##no", flags, "%s", "");
    const ImVec2 rowMin = ImGui::GetItemRectMin();
    const ImVec2 rowMax = ImGui::GetItemRectMax();
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen()) {
        frame.editor.select(entity);
        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            frame.editor.requestFocusOnSelection();
        }
    }
    if (frame.scrollToSelected && entity == frame.selected && !ImGui::IsItemVisible()) {
        ImGui::SetScrollHereY(0.4f);
    }

    // Arrastar para reorganizar.
    if (frame.editor.isEditing() && ImGui::BeginDragDropSource()) {
        const std::uint64_t id = entity.id().value();
        ImGui::SetDragDropPayload(ui::kEntityPayload, &id, sizeof(id));
        ImGui::Text("%s", entity.name().c_str());
        ImGui::TextDisabled("Solte numa entidade para virar filho");
        ImGui::EndDragDropSource();
    }
    if (ImGui::BeginDragDropTarget()) {
        constexpr ImGuiDragDropFlags kPeek =
            ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect;
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(ui::kEntityPayload, kPeek)) {
            std::uint64_t raw = 0;
            std::memcpy(&raw, payload->Data, sizeof(raw));
            const float t = (ImGui::GetMousePos().y - rowMin.y) / std::max(rowMax.y - rowMin.y, 1.0f);
            const Editor::Placement placement = t < 0.25f   ? Editor::Placement::Before
                                                : t > 0.75f ? Editor::Placement::After
                                                            : Editor::Placement::Inside;
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImU32 accent = ui::color(theme::kAccent);
            if (placement == Editor::Placement::Inside) {
                dl->AddRect(rowMin, rowMax, accent, 3.0f, 0, 2.0f);
            } else {
                const float y = placement == Editor::Placement::Before ? rowMin.y : rowMax.y;
                const float x = rowMin.x + ImGui::GetTreeNodeToLabelSpacing() * 0.5f;
                dl->AddLine({x, y}, {rowMax.x, y}, accent, 2.0f);
                dl->AddCircleFilled({x, y}, 3.5f, accent);
            }
            if (payload->IsDelivery()) {
                frame.moving = UUID(raw);
                frame.moveTarget = entity;
                frame.placement = placement;
            }
        }
        // Script vindo do painel Assets: anexa à entidade.
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(ui::kAssetPayload)) {
            const std::string path(static_cast<const char*>(payload->Data));
            if (path.ends_with(".lua") && frame.editor.isEditing()) {
                frame.editor.attachScript(entity, path);
            }
        }
        ImGui::EndDragDropTarget();
    }

    if (ImGui::BeginPopupContextItem("menu")) {
        frame.editor.select(entity);
        const bool editing = frame.editor.isEditing();
        if (ImGui::MenuItem("Focar na cena", "F")) {
            frame.editor.requestFocusOnSelection();
        }
        gameplayContextItems(frame.editor, entity); // "Abrir no Editor de ..." (Actors)
        ImGui::Separator();
        if (ImGui::MenuItem("Copiar", "Ctrl+C")) {
            frame.copy = true;
        }
        if (ImGui::MenuItem("Colar", "Ctrl+V", false, editing)) {
            frame.paste = true;
        }
        if (ImGui::MenuItem("Duplicar", "Ctrl+D", false, editing)) {
            frame.toDuplicate = entity;
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Criar filho vazio", nullptr, false,
                            editing && !entity.has<CharacterControllerComponent>())) {
            frame.emptyChildOf = entity;
        }
        if (ImGui::MenuItem("Tirar do pai", nullptr, false,
                            editing && frame.scene.parentOf(handle) != entt::null)) {
            frame.toUnparent = entity;
        }
        if (SceneSerializer::prefabRoot(frame.scene, entity)) {
            if (ImGui::BeginMenu("Prefab")) {
                if (ImGui::MenuItem("Aplicar ao prefab", nullptr, false, editing)) {
                    frame.toApply = entity;
                }
                if (ImGui::MenuItem("Reverter ao prefab", nullptr, false, editing)) {
                    frame.toRevert = entity;
                }
                if (ImGui::MenuItem("Desligar do prefab", nullptr, false, editing)) {
                    frame.toUnlink = entity;
                }
                ImGui::EndMenu();
            }
        }
        if (ImGui::MenuItem("Salvar como prefab")) {
            frame.toPrefab = entity;
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Excluir", "Del", false, editing)) {
            frame.toDelete = entity;
        }
        ImGui::EndPopup();
    }

    // Ícone + nome desenhados por cima da linha (o nó da árvore continua recebendo o clique).
    const float labelX = rowMin.x + ImGui::GetTreeNodeToLabelSpacing();
    const float centerY = (rowMin.y + rowMax.y) * 0.5f;
    entityGlyph(entity, {labelX + glyph * 0.45f, centerY}, glyph);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddText({labelX + glyph * 1.2f, centerY - ImGui::GetTextLineHeight() * 0.5f},
                entity.has<PrefabLinkComponent>() ? ImGui::GetColorU32(theme::kPrefab)
                                                  : ImGui::GetColorU32(ImGuiCol_Text),
                entity.name().c_str());
    if (hasChildren && !expanded) {
        const std::string count = std::to_string(frame.children[handle].size());
        const ImVec2 size = ImGui::CalcTextSize(count.c_str());
        dl->AddText({rowMax.x - size.x - ImGui::GetStyle().FramePadding.x,
                     centerY - size.y * 0.5f},
                    ImGui::GetColorU32(ImGuiCol_TextDisabled), count.c_str());
    }
}

void HierarchyPanel::drawNode(Frame& frame, entt::entity handle) {
    ImGui::PushID(static_cast<int>(entt::to_integral(handle)));
    const auto it = frame.children.find(handle);
    const bool hasChildren = it != frame.children.end() && !it->second.empty();
    bool expanded = false;
    drawRow(frame, handle, hasChildren, expanded);
    if (hasChildren && expanded) {
        for (entt::entity child : it->second) {
            drawNode(frame, child);
        }
        ImGui::TreePop();
    }
    ImGui::PopID();
}

void HierarchyPanel::draw(Editor& editor, bool* open) {
    if (!ImGui::Begin(window::kHierarchy, open)) {
        ImGui::End();
        return;
    }
    Scene& scene = editor.scene();
    entt::registry& registry = scene.registry();

    // ---- Barra: busca + criar
    const float buttonWidth = ImGui::GetFrameHeight() * 1.25f;
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - buttonWidth -
                            ImGui::GetStyle().ItemSpacing.x);
    ImGui::InputTextWithHint("##busca", "Buscar entidades...", &filter_);
    ImGui::SameLine();
    if (ui::iconButton("##criar", ui::Icon::Plus, false, "Criar entidade")) {
        ImGui::OpenPopup("criar");
    }
    if (ImGui::BeginPopup("criar")) {
        ImGui::SeparatorText("Criar");
        createMenuItems(editor);
        ImGui::EndPopup();
    }

    Frame frame(editor, scene);
    for (entt::entity handle : scene.entities()) {
        const entt::entity parent = scene.parentOf(handle);
        if (parent != entt::null) {
            frame.children[parent].push_back(handle);
        }
    }
    // Seleção nova (ex.: clique na cena): abre os pais para ela aparecer na lista.
    if (frame.selected && frame.selected.id() != revealed_) {
        revealed_ = frame.selected.id();
        frame.scrollToSelected = true;
        for (entt::entity p = scene.parentOf(frame.selected.handle()); p != entt::null;
             p = scene.parentOf(p)) {
            frame.reveal.insert(p);
        }
    }

    ImGui::BeginChild("##lista", {0, 0}, ImGuiChildFlags_None);
    const bool searching = !filter_.empty();

    for (DepthLayer layer : kAllDepthLayers) {
        // Na árvore: raízes da camada. Na busca: todas as entidades que combinam, sem árvore.
        std::vector<entt::entity> members;
        for (entt::entity handle : scene.entities()) {
            if (layerOf(registry, handle) != layer) {
                continue;
            }
            if (searching ? text::containsFolded(registry.get<NameComponent>(handle).name, filter_)
                          : scene.parentOf(handle) == entt::null) {
                members.push_back(handle);
            }
        }
        if (members.empty()) {
            continue;
        }

        ImGui::PushID(static_cast<int>(layer));
        ImGui::PushStyleColor(ImGuiCol_Text, layerColor(layer));
        const bool expanded = ImGui::TreeNodeEx(
            "##camada", ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth,
            "%s", depthLayerLabel(layer));
        ImGui::PopStyleColor();
        // Soltar no cabeçalho: vira raiz nesta camada.
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(ui::kEntityPayload)) {
                std::uint64_t raw = 0;
                std::memcpy(&raw, payload->Data, sizeof(raw));
                if (Entity moved = scene.findById(UUID(raw))) {
                    editor.moveToLayer(moved, layer);
                }
            }
            ImGui::EndDragDropTarget();
        }
        ImGui::SameLine();
        ImGui::TextDisabled("%zu", members.size());

        if (expanded) {
            for (entt::entity handle : members) {
                if (searching) {
                    ImGui::PushID(static_cast<int>(entt::to_integral(handle)));
                    bool unused = false;
                    drawRow(frame, handle, false, unused);
                    ImGui::PopID();
                } else {
                    drawNode(frame, handle);
                }
            }
            ImGui::TreePop();
        }
        ImGui::PopID();
    }

    if (scene.entityCount() == 0) {
        ImGui::Spacing();
        ImGui::TextDisabled("A cena está vazia.");
        ImGui::TextDisabled("Clique com o botão direito para criar.");
    }

    // Área vazia no fim da lista: soltar aqui tira a entidade do pai; aceita prefabs e
    // modelos vindos do painel Assets.
    const ImVec2 rest = ImGui::GetContentRegionAvail();
    ImGui::Dummy({std::max(rest.x, 1.0f), std::max(rest.y, ImGui::GetFrameHeight() * 2.0f)});
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(ui::kEntityPayload)) {
            std::uint64_t raw = 0;
            std::memcpy(&raw, payload->Data, sizeof(raw));
            if (Entity moved = scene.findById(UUID(raw)); moved && scene.parentOf(moved.handle()) != entt::null) {
                editor.execute("Tirar do pai", [&] { scene.setParent(moved, {}); });
            }
        }
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(ui::kAssetPayload)) {
            const std::string path(static_cast<const char*>(payload->Data));
            if (isPrefabPath(path)) {
                editor.instantiatePrefabAt(path, editor.spawnPoint());
            } else if (isAudioFile(path)) {
                editor.createSoundEntity(path, editor.spawnPoint());
            } else if (path.ends_with(".lua")) {
                editor.notify("Solte o script sobre uma entidade");
            } else {
                editor.createModelEntity(path, editor.spawnPoint());
            }
        }
        ImGui::EndDragDropTarget();
    }

    // Clique no vazio desmarca; botão direito no vazio abre o menu de criação.
    if (ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered() &&
        ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        editor.clearSelection();
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        editor.clearSelection();
    }
    if (ImGui::BeginPopupContextWindow("criar-vazio", ImGuiPopupFlags_MouseButtonRight |
                                                          ImGuiPopupFlags_NoOpenOverItems)) {
        ImGui::SeparatorText("Criar");
        createMenuItems(editor);
        if (ImGui::MenuItem("Colar", "Ctrl+V", false, editor.isEditing())) {
            frame.paste = true;
        }
        ImGui::EndPopup();
    }
    ImGui::EndChild();

    // ---- Ações adiadas
    if (!frame.moving.isNull()) {
        if (Entity moved = scene.findById(frame.moving)) {
            editor.moveEntity(moved, frame.moveTarget, frame.placement);
        }
    }
    if (frame.copy) {
        editor.copySelected();
    }
    if (frame.paste) {
        editor.paste();
    }
    if (frame.toPrefab) {
        editor.savePrefab(frame.toPrefab);
    }
    if (frame.toApply) {
        editor.applyPrefab(frame.toApply);
    }
    if (frame.toRevert) {
        editor.revertPrefab(frame.toRevert);
    }
    if (frame.toUnlink) {
        editor.unlinkPrefab(frame.toUnlink);
    }
    if (frame.toUnparent) {
        editor.execute("Tirar do pai", [&] { scene.setParent(frame.toUnparent, {}); });
    }
    if (frame.emptyChildOf) {
        Entity parent = frame.emptyChildOf;
        Entity child;
        editor.execute("Criar filho", [&] {
            child = scene.createEntity("Filho");
            child.add<LayerComponent>(LayerComponent{layerOf(registry, parent.handle())});
            child.get<TransformComponent>().position = scene.worldPosition(parent.handle());
            scene.setParent(child, parent);
        });
        editor.select(child);
    }
    if (frame.toDuplicate) {
        editor.select(frame.toDuplicate);
        editor.duplicateSelected();
    }
    if (frame.toDelete) {
        editor.select(frame.toDelete);
        editor.deleteSelected();
    }
    ImGui::End();
}

} // namespace izi::editor
