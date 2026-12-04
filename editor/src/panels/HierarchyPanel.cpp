#include "panels/Panels.h"

#include "Editor.h"
#include "Theme.h"
#include "Widgets.h"

#include <imgui_stdlib.h>

#include <algorithm>
#include <cctype>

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

bool containsIgnoreCase(const std::string& text, const std::string& query) {
    if (query.empty()) {
        return true;
    }
    auto lower = [](std::string s) {
        std::transform(s.begin(), s.end(), s.begin(),
                       [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
        return s;
    };
    return lower(text).find(lower(query)) != std::string::npos;
}

void createMenuItems(Editor& editor) {
    for (EntityPreset preset : kAllPresets) {
        if (ImGui::MenuItem(presetLabel(preset))) {
            editor.createEntity(preset);
        }
    }
}

// Ícone pequeno que diz o "tipo" da entidade.
void entityGlyph(Entity entity, ImVec2 center, float size) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (entity.has<SideCameraComponent>()) {
        ui::drawIcon(dl, ui::Icon::Camera, center, size, ui::color({0.55f, 0.75f, 1.0f, 1.0f}));
    } else if (entity.has<CharacterControllerComponent>()) {
        dl->AddCircleFilled({center.x, center.y - size * 0.2f}, size * 0.22f, ui::color(theme::kAccent));
        dl->AddRectFilled({center.x - size * 0.25f, center.y + size * 0.05f},
                          {center.x + size * 0.25f, center.y + size * 0.45f}, ui::color(theme::kAccent), 2.0f);
    } else if (const auto* mesh = entity.tryGet<MeshRendererComponent>()) {
        const ImU32 c = ui::color({mesh->color.r, mesh->color.g, mesh->color.b, 1.0f});
        if (mesh->mesh == "sphere") {
            dl->AddCircleFilled(center, size * 0.32f, c);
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

} // namespace

void HierarchyPanel::draw(Editor& editor, bool* open) {
    if (!ImGui::Begin(window::kHierarchy, open)) {
        ImGui::End();
        return;
    }
    Scene& scene = editor.scene();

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

    ImGui::BeginChild("##lista", {0, 0}, ImGuiChildFlags_None);
    Entity selected = editor.selected();
    Entity toDelete;
    Entity toDuplicate;

    for (DepthLayer layer : kAllDepthLayers) {
        std::vector<entt::entity> members;
        for (entt::entity handle : scene.entities()) {
            const auto* layerComponent = scene.registry().try_get<LayerComponent>(handle);
            const DepthLayer entityLayer = layerComponent ? layerComponent->layer : DepthLayer::Gameplay;
            if (entityLayer == layer &&
                containsIgnoreCase(scene.registry().get<NameComponent>(handle).name, filter_)) {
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
        ImGui::SameLine();
        ImGui::TextDisabled("%zu", members.size());

        if (expanded) {
            for (entt::entity handle : members) {
                Entity entity = scene.wrap(handle);
                ImGui::PushID(static_cast<int>(entt::to_integral(handle)));

                const float glyph = ImGui::GetFontSize();
                const ImVec2 rowStart = ImGui::GetCursorScreenPos();
                const bool isSelected = entity == selected;
                if (ImGui::Selectable("##linha", isSelected, ImGuiSelectableFlags_AllowDoubleClick)) {
                    editor.select(entity);
                    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                        editor.requestFocusOnSelection();
                    }
                }
                if (ImGui::BeginPopupContextItem("menu")) {
                    editor.select(entity);
                    if (ImGui::MenuItem("Focar na cena", "F")) {
                        editor.requestFocusOnSelection();
                    }
                    if (ImGui::MenuItem("Duplicar", "Ctrl+D")) {
                        toDuplicate = entity;
                    }
                    if (ImGui::MenuItem("Excluir", "Del")) {
                        toDelete = entity;
                    }
                    ImGui::EndPopup();
                }
                entityGlyph(entity, {rowStart.x + glyph * 0.6f, rowStart.y + ImGui::GetTextLineHeight() * 0.5f}, glyph);
                ImGui::SameLine(glyph * 1.4f + ImGui::GetStyle().IndentSpacing);
                ImGui::TextUnformatted(entity.name().c_str());
                ImGui::PopID();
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

    // Clique no vazio desmarca; botão direito no vazio abre o menu de criação.
    if (ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered()) {
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            editor.clearSelection();
        }
    }
    if (ImGui::BeginPopupContextWindow("criar-vazio", ImGuiPopupFlags_MouseButtonRight |
                                                          ImGuiPopupFlags_NoOpenOverItems)) {
        ImGui::SeparatorText("Criar");
        createMenuItems(editor);
        ImGui::EndPopup();
    }
    ImGui::EndChild();

    if (toDuplicate) {
        editor.select(toDuplicate);
        editor.duplicateSelected();
    }
    if (toDelete) {
        editor.select(toDelete);
        editor.deleteSelected();
    }
    ImGui::End();
}

} // namespace izi::editor
