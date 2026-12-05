#include "Widgets.h"

#include "Editor.h"
#include "Theme.h"

#include <imgui_stdlib.h>

#include <array>
#include <cfloat>
#include <cmath>
#include <numbers>

namespace izi::editor::ui {

float em(float value) {
    return value * ImGui::GetFontSize();
}

ImU32 color(const ImVec4& value, float alphaScale) {
    return ImGui::ColorConvertFloat4ToU32({value.x, value.y, value.z, value.w * alphaScale});
}

// ---------------------------------------------------------------------------
// Ícones vetoriais (nítidos em qualquer escala, sem depender de fonte de ícones)
// ---------------------------------------------------------------------------
void drawIcon(ImDrawList* dl, Icon icon, ImVec2 c, float size, ImU32 col) {
    const float s = size * 0.5f; // meio-tamanho
    const float t = std::max(1.5f, size * 0.11f); // espessura de linha
    auto arrowHead = [&](ImVec2 tip, ImVec2 dir) {
        const ImVec2 n{-dir.y, dir.x};
        const float a = s * 0.32f;
        dl->AddTriangleFilled(tip, tip - dir * a + n * a * 0.8f, tip - dir * a - n * a * 0.8f, col);
    };

    switch (icon) {
    case Icon::Play:
        dl->AddTriangleFilled({c.x - s * 0.55f, c.y - s * 0.7f}, {c.x + s * 0.75f, c.y},
                              {c.x - s * 0.55f, c.y + s * 0.7f}, col);
        break;
    case Icon::Pause:
        dl->AddRectFilled({c.x - s * 0.6f, c.y - s * 0.65f}, {c.x - s * 0.15f, c.y + s * 0.65f}, col, 1.5f);
        dl->AddRectFilled({c.x + s * 0.15f, c.y - s * 0.65f}, {c.x + s * 0.6f, c.y + s * 0.65f}, col, 1.5f);
        break;
    case Icon::Stop:
        dl->AddRectFilled({c.x - s * 0.6f, c.y - s * 0.6f}, {c.x + s * 0.6f, c.y + s * 0.6f}, col, 2.0f);
        break;
    case Icon::Step:
        dl->AddTriangleFilled({c.x - s * 0.7f, c.y - s * 0.65f}, {c.x + s * 0.3f, c.y},
                              {c.x - s * 0.7f, c.y + s * 0.65f}, col);
        dl->AddRectFilled({c.x + s * 0.35f, c.y - s * 0.65f}, {c.x + s * 0.7f, c.y + s * 0.65f}, col, 1.0f);
        break;
    case Icon::Select:
        dl->AddTriangleFilled({c.x - s * 0.5f, c.y - s * 0.85f}, {c.x - s * 0.5f, c.y + s * 0.45f},
                              {c.x + s * 0.45f, c.y + s * 0.1f}, col);
        dl->AddLine({c.x - s * 0.15f, c.y + s * 0.1f}, {c.x + s * 0.25f, c.y + s * 0.85f}, col, t * 1.3f);
        break;
    case Icon::Move:
        dl->AddLine({c.x - s * 0.8f, c.y}, {c.x + s * 0.8f, c.y}, col, t);
        dl->AddLine({c.x, c.y - s * 0.8f}, {c.x, c.y + s * 0.8f}, col, t);
        arrowHead({c.x + s * 0.95f, c.y}, {1, 0});
        arrowHead({c.x - s * 0.95f, c.y}, {-1, 0});
        arrowHead({c.x, c.y - s * 0.95f}, {0, -1});
        arrowHead({c.x, c.y + s * 0.95f}, {0, 1});
        break;
    case Icon::Rotate: {
        const float r = s * 0.7f;
        dl->PathArcTo(c, r, 0.3f, 2.0f * std::numbers::pi_v<float> - 0.5f, 20);
        dl->PathStroke(col, 0, t);
        const float a = -0.5f;
        const ImVec2 tip{c.x + std::cos(a) * r, c.y + std::sin(a) * r};
        arrowHead(tip + ImVec2(0, -s * 0.1f), {0.2f, -1.0f});
        break;
    }
    case Icon::Scale:
        dl->AddRect({c.x - s * 0.75f, c.y - s * 0.75f}, {c.x + s * 0.75f, c.y + s * 0.75f}, col, 1.5f, 0, t);
        dl->AddRectFilled({c.x - s * 0.75f, c.y + s * 0.05f}, {c.x - s * 0.05f, c.y + s * 0.75f}, col, 1.0f);
        dl->AddLine({c.x, c.y}, {c.x + s * 0.5f, c.y - s * 0.5f}, col, t);
        arrowHead({c.x + s * 0.6f, c.y - s * 0.6f}, {0.707f, -0.707f});
        break;
    case Icon::Snap:
        for (int y = -1; y <= 1; ++y) {
            for (int x = -1; x <= 1; ++x) {
                dl->AddCircleFilled({c.x + static_cast<float>(x) * s * 0.6f,
                                     c.y + static_cast<float>(y) * s * 0.6f},
                                    t * 0.9f, col);
            }
        }
        break;
    case Icon::Grid:
        for (int i = -1; i <= 1; ++i) {
            const float o = static_cast<float>(i) * s * 0.55f;
            dl->AddLine({c.x + o, c.y - s * 0.85f}, {c.x + o, c.y + s * 0.85f}, col, t * 0.8f);
            dl->AddLine({c.x - s * 0.85f, c.y + o}, {c.x + s * 0.85f, c.y + o}, col, t * 0.8f);
        }
        break;
    case Icon::Plane: {
        const ImVec2 pts[] = {{c.x - s * 0.9f, c.y + s * 0.5f}, {c.x - s * 0.3f, c.y - s * 0.5f},
                              {c.x + s * 0.9f, c.y - s * 0.5f}, {c.x + s * 0.3f, c.y + s * 0.5f}};
        dl->AddPolyline(pts, 4, col, ImDrawFlags_Closed, t);
        dl->AddCircleFilled(c, t * 1.3f, col);
        break;
    }
    case Icon::Camera:
        dl->AddRectFilled({c.x - s * 0.85f, c.y - s * 0.45f}, {c.x + s * 0.25f, c.y + s * 0.45f}, col, 2.0f);
        dl->AddTriangleFilled({c.x + s * 0.25f, c.y}, {c.x + s * 0.85f, c.y - s * 0.45f},
                              {c.x + s * 0.85f, c.y + s * 0.45f}, col);
        break;
    case Icon::Sound:
    case Icon::Muted: {
        // Alto-falante: corpo e cone; ondas (ligado) ou um X (mudo).
        dl->AddRectFilled({c.x - s * 0.85f, c.y - s * 0.28f}, {c.x - s * 0.45f, c.y + s * 0.28f}, col, 1.0f);
        dl->AddQuadFilled({c.x - s * 0.5f, c.y - s * 0.28f}, {c.x - s * 0.05f, c.y - s * 0.7f},
                          {c.x - s * 0.05f, c.y + s * 0.7f}, {c.x - s * 0.5f, c.y + s * 0.28f}, col);
        if (icon == Icon::Sound) {
            dl->PathArcTo({c.x - s * 0.1f, c.y}, s * 0.45f, -0.8f, 0.8f, 10);
            dl->PathStroke(col, 0, t);
            dl->PathArcTo({c.x - s * 0.1f, c.y}, s * 0.85f, -0.8f, 0.8f, 14);
            dl->PathStroke(col, 0, t);
        } else {
            dl->AddLine({c.x + s * 0.25f, c.y - s * 0.35f}, {c.x + s * 0.85f, c.y + s * 0.35f}, col, t);
            dl->AddLine({c.x + s * 0.25f, c.y + s * 0.35f}, {c.x + s * 0.85f, c.y - s * 0.35f}, col, t);
        }
        break;
    }
    case Icon::Collider: {
        // Caixa tracejada com um círculo: contorno de colisão.
        const float r = s * 0.8f;
        const ImVec2 corners[] = {{c.x - r, c.y - r}, {c.x + r, c.y - r}, {c.x + r, c.y + r}, {c.x - r, c.y + r}};
        for (int i = 0; i < 4; ++i) {
            const ImVec2 a = corners[i];
            const ImVec2 b = corners[(i + 1) % 4];
            const ImVec2 d{(b.x - a.x) / 4.0f, (b.y - a.y) / 4.0f};
            dl->AddLine(a, {a.x + d.x, a.y + d.y}, col, t);
            dl->AddLine({a.x + d.x * 3.0f, a.y + d.y * 3.0f}, b, col, t);
        }
        dl->AddCircle(c, s * 0.38f, col, 16, t);
        break;
    }
    case Icon::Code: {
        // "</>": código.
        dl->AddPolyline(std::array<ImVec2, 3>{ImVec2{c.x - s * 0.35f, c.y - s * 0.5f}, ImVec2{c.x - s * 0.85f, c.y},
                                              ImVec2{c.x - s * 0.35f, c.y + s * 0.5f}}.data(),
                        3, col, 0, t);
        dl->AddPolyline(std::array<ImVec2, 3>{ImVec2{c.x + s * 0.35f, c.y - s * 0.5f}, ImVec2{c.x + s * 0.85f, c.y},
                                              ImVec2{c.x + s * 0.35f, c.y + s * 0.5f}}.data(),
                        3, col, 0, t);
        dl->AddLine({c.x + s * 0.15f, c.y - s * 0.65f}, {c.x - s * 0.15f, c.y + s * 0.65f}, col, t);
        break;
    }
    case Icon::Plus:
        dl->AddLine({c.x - s * 0.6f, c.y}, {c.x + s * 0.6f, c.y}, col, t * 1.2f);
        dl->AddLine({c.x, c.y - s * 0.6f}, {c.x, c.y + s * 0.6f}, col, t * 1.2f);
        break;
    }
}

bool iconButton(const char* id, Icon icon, bool selected, const char* tooltip, bool enabled) {
    const float h = ImGui::GetFrameHeight();
    if (selected) {
        ImGui::PushStyleColor(ImGuiCol_Button, theme::kAccentSoft);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4{0.98f, 0.56f, 0.22f, 0.5f});
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4{0.98f, 0.56f, 0.22f, 0.65f});
    }
    ImGui::BeginDisabled(!enabled);
    const bool pressed = ImGui::Button(id, {h * 1.25f, h});
    ImGui::EndDisabled();
    if (selected) {
        ImGui::PopStyleColor(3);
    }
    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    const ImU32 iconColor = !enabled ? ImGui::GetColorU32(ImGuiCol_TextDisabled)
                            : selected ? color(theme::kAccent)
                                       : ImGui::GetColorU32(ImGuiCol_Text);
    drawIcon(ImGui::GetWindowDrawList(), icon, (min + max) * 0.5f, h * 0.55f, iconColor);
    if (tooltip) {
        ImGui::SetItemTooltip("%s", tooltip);
    }
    return pressed && enabled;
}

void helpMarker(const char* text) {
    ImGui::SameLine();
    ImGui::TextDisabled("(?)");
    ImGui::SetItemTooltip("%s", text);
}

// ---------------------------------------------------------------------------
// Propriedades
// ---------------------------------------------------------------------------
bool beginProperties(const char* id) {
    if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingStretchProp)) {
        return false;
    }
    ImGui::TableSetupColumn("rótulo", ImGuiTableColumnFlags_WidthFixed, em(7.5f));
    ImGui::TableSetupColumn("valor", ImGuiTableColumnFlags_WidthStretch);
    return true;
}

void endProperties() {
    ImGui::EndTable();
}

void propertyRow(const char* label, const char* tooltip) {
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    if (tooltip) {
        ImGui::SetItemTooltip("%s", tooltip);
    }
    ImGui::TableSetColumnIndex(1);
    ImGui::SetNextItemWidth(-FLT_MIN);
}

namespace {

bool axisDrags(Editor& editor, float* values, int count, float speed, const char* undoLabel,
               const char* format) {
    static constexpr ImVec4 axisColors[] = {theme::kAxisX, theme::kAxisY, theme::kAxisZ};
    static constexpr const char* axisNames[] = {"X", "Y", "Z"};

    const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;
    const float width =
        (ImGui::GetContentRegionAvail().x - spacing * static_cast<float>(count - 1)) /
        static_cast<float>(count);
    bool any = false;
    for (int i = 0; i < count; ++i) {
        ImGui::PushID(i);
        if (i > 0) {
            ImGui::SameLine(0.0f, spacing);
        }
        ImGui::SetNextItemWidth(width);
        const bool changed = ImGui::DragFloat("##v", &values[i], speed, 0.0f, 0.0f, format);
        editor.trackItem(undoLabel, changed);
        any |= changed;

        const ImVec2 min = ImGui::GetItemRectMin();
        const ImVec2 max = ImGui::GetItemRectMax();
        ImGui::GetWindowDrawList()->AddRectFilled(min, {min.x + em(0.22f), max.y},
                                                  color(axisColors[i]),
                                                  ImGui::GetStyle().FrameRounding,
                                                  ImDrawFlags_RoundCornersLeft);
        ImGui::SetItemTooltip("%s (arraste ou dê dois cliques para digitar)", axisNames[i]);
        ImGui::PopID();
    }
    return any;
}

} // namespace

bool vec3Property(Editor& editor, const char* label, glm::vec3& value, float speed,
                  const char* undoLabel, const char* format) {
    ImGui::PushID(label);
    propertyRow(label);
    const bool changed = axisDrags(editor, &value.x, 3, speed, undoLabel, format);
    ImGui::PopID();
    return changed;
}

bool vec2Property(Editor& editor, const char* label, glm::vec2& value, float speed,
                  const char* undoLabel, const char* format) {
    ImGui::PushID(label);
    propertyRow(label);
    const bool changed = axisDrags(editor, &value.x, 2, speed, undoLabel, format);
    ImGui::PopID();
    return changed;
}

bool floatProperty(Editor& editor, const char* label, float& value, float speed, float min,
                   float max, const char* undoLabel, const char* format, const char* tooltip) {
    ImGui::PushID(label);
    propertyRow(label, tooltip);
    const bool changed = ImGui::DragFloat("##v", &value, speed, min, max, format,
                                          ImGuiSliderFlags_AlwaysClamp);
    editor.trackItem(undoLabel, changed);
    ImGui::PopID();
    return changed;
}

bool sliderProperty(Editor& editor, const char* label, float& value, float min, float max,
                    const char* undoLabel, const char* format, const char* tooltip) {
    ImGui::PushID(label);
    propertyRow(label, tooltip);
    const bool changed = ImGui::SliderFloat("##v", &value, min, max, format);
    editor.trackItem(undoLabel, changed);
    ImGui::PopID();
    return changed;
}

bool colorProperty(Editor& editor, const char* label, glm::vec3& value, const char* undoLabel) {
    ImGui::PushID(label);
    propertyRow(label);
    const bool changed = ImGui::ColorEdit3("##v", &value.x, ImGuiColorEditFlags_Float);
    editor.trackItem(undoLabel, changed);
    ImGui::PopID();
    return changed;
}

bool colorProperty(Editor& editor, const char* label, glm::vec4& value, const char* undoLabel) {
    ImGui::PushID(label);
    propertyRow(label);
    const bool changed = ImGui::ColorEdit4("##v", &value.x,
                                           ImGuiColorEditFlags_Float |
                                               ImGuiColorEditFlags_AlphaPreviewHalf);
    editor.trackItem(undoLabel, changed);
    ImGui::PopID();
    return changed;
}

bool checkboxProperty(Editor& editor, const char* label, bool& value, const char* undoLabel,
                      const char* tooltip) {
    ImGui::PushID(label);
    propertyRow(label, tooltip);
    const bool changed = ImGui::Checkbox("##v", &value);
    editor.trackItem(undoLabel, changed);
    ImGui::PopID();
    return changed;
}

bool textProperty(Editor& editor, const char* label, std::string& value, const char* undoLabel) {
    ImGui::PushID(label);
    propertyRow(label);
    const bool changed = ImGui::InputText("##v", &value);
    editor.trackItem(undoLabel, changed);
    ImGui::PopID();
    return changed;
}

} // namespace izi::editor::ui
