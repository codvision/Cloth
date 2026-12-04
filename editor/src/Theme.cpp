#include "Theme.h"

namespace izi::editor::theme {

namespace {
constexpr ImVec4 rgb(int r, int g, int b, float a = 1.0f) {
    return {static_cast<float>(r) / 255.0f, static_cast<float>(g) / 255.0f,
            static_cast<float>(b) / 255.0f, a};
}
} // namespace

void apply(ImGuiStyle& style) {
    // ---- Forma
    style.WindowPadding = {10.0f, 10.0f};
    style.FramePadding = {8.0f, 5.0f};
    style.CellPadding = {6.0f, 4.0f};
    style.ItemSpacing = {8.0f, 6.0f};
    style.ItemInnerSpacing = {6.0f, 4.0f};
    style.IndentSpacing = 14.0f;
    style.ScrollbarSize = 12.0f;
    style.GrabMinSize = 10.0f;

    style.WindowBorderSize = 1.0f;
    style.ChildBorderSize = 1.0f;
    style.PopupBorderSize = 1.0f;
    style.FrameBorderSize = 0.0f;
    style.TabBorderSize = 0.0f;

    style.WindowRounding = 6.0f;
    style.ChildRounding = 6.0f;
    style.FrameRounding = 5.0f;
    style.PopupRounding = 6.0f;
    style.ScrollbarRounding = 8.0f;
    style.GrabRounding = 4.0f;
    style.TabRounding = 5.0f;

    style.WindowTitleAlign = {0.0f, 0.5f};
    style.WindowMenuButtonPosition = ImGuiDir_None;
    style.SeparatorTextBorderSize = 1.0f;
    style.DockingSeparatorSize = 2.0f;
    style.DockingNodeHasCloseButton = false; // cada aba já tem o próprio botão de fechar

    // ---- Cores: grafite escuro com destaque laranja
    const ImVec4 bg = rgb(27, 29, 34);
    const ImVec4 bgDark = rgb(20, 22, 26);
    const ImVec4 panel = rgb(34, 37, 43);
    const ImVec4 frame = rgb(42, 45, 52);
    const ImVec4 frameHover = rgb(51, 55, 63);
    const ImVec4 frameActive = rgb(59, 64, 73);
    const ImVec4 border = rgb(46, 49, 56);
    const ImVec4 accent = kAccent;

    ImVec4* c = style.Colors;
    c[ImGuiCol_Text] = rgb(230, 232, 235);
    c[ImGuiCol_TextDisabled] = rgb(124, 130, 140);
    c[ImGuiCol_WindowBg] = bg;
    c[ImGuiCol_ChildBg] = {0, 0, 0, 0};
    c[ImGuiCol_PopupBg] = panel;
    c[ImGuiCol_Border] = border;
    c[ImGuiCol_BorderShadow] = {0, 0, 0, 0};
    c[ImGuiCol_FrameBg] = frame;
    c[ImGuiCol_FrameBgHovered] = frameHover;
    c[ImGuiCol_FrameBgActive] = frameActive;
    c[ImGuiCol_TitleBg] = bgDark;
    c[ImGuiCol_TitleBgActive] = bgDark;
    c[ImGuiCol_TitleBgCollapsed] = bgDark;
    c[ImGuiCol_MenuBarBg] = bgDark;
    c[ImGuiCol_ScrollbarBg] = {0, 0, 0, 0};
    c[ImGuiCol_ScrollbarGrab] = frameHover;
    c[ImGuiCol_ScrollbarGrabHovered] = frameActive;
    c[ImGuiCol_ScrollbarGrabActive] = accent;
    c[ImGuiCol_CheckMark] = accent;
    c[ImGuiCol_SliderGrab] = accent;
    c[ImGuiCol_SliderGrabActive] = rgb(255, 150, 80);
    c[ImGuiCol_Button] = frame;
    c[ImGuiCol_ButtonHovered] = frameHover;
    c[ImGuiCol_ButtonActive] = frameActive;
    c[ImGuiCol_Header] = rgb(47, 51, 59);
    c[ImGuiCol_HeaderHovered] = rgb(58, 63, 72);
    c[ImGuiCol_HeaderActive] = {accent.x, accent.y, accent.z, 0.45f};
    c[ImGuiCol_Separator] = border;
    c[ImGuiCol_SeparatorHovered] = {accent.x, accent.y, accent.z, 0.6f};
    c[ImGuiCol_SeparatorActive] = accent;
    c[ImGuiCol_ResizeGrip] = {0, 0, 0, 0};
    c[ImGuiCol_ResizeGripHovered] = {accent.x, accent.y, accent.z, 0.6f};
    c[ImGuiCol_ResizeGripActive] = accent;
    c[ImGuiCol_InputTextCursor] = accent;
    c[ImGuiCol_Tab] = bgDark;
    c[ImGuiCol_TabHovered] = frameHover;
    c[ImGuiCol_TabSelected] = bg;
    c[ImGuiCol_TabSelectedOverline] = accent;
    c[ImGuiCol_TabDimmed] = bgDark;
    c[ImGuiCol_TabDimmedSelected] = bg;
    c[ImGuiCol_TabDimmedSelectedOverline] = border;
    c[ImGuiCol_DockingPreview] = {accent.x, accent.y, accent.z, 0.55f};
    c[ImGuiCol_DockingEmptyBg] = bgDark;
    c[ImGuiCol_PlotLines] = accent;
    c[ImGuiCol_PlotHistogram] = accent;
    c[ImGuiCol_TableHeaderBg] = panel;
    c[ImGuiCol_TableBorderStrong] = border;
    c[ImGuiCol_TableBorderLight] = border;
    c[ImGuiCol_TableRowBg] = {0, 0, 0, 0};
    c[ImGuiCol_TableRowBgAlt] = {1, 1, 1, 0.02f};
    c[ImGuiCol_TextLink] = accent;
    c[ImGuiCol_TextSelectedBg] = kAccentSoft;
    c[ImGuiCol_DragDropTarget] = accent;
    c[ImGuiCol_NavCursor] = accent;
    c[ImGuiCol_NavWindowingHighlight] = {1, 1, 1, 0.7f};
    c[ImGuiCol_NavWindowingDimBg] = {0, 0, 0, 0.5f};
    c[ImGuiCol_ModalWindowDimBg] = {0, 0, 0, 0.55f};
}

} // namespace izi::editor::theme
