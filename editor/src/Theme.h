#pragma once

#include <imgui.h>

namespace izi::editor::theme {

// Cor de destaque da IziEngine.
inline constexpr ImVec4 kAccent{0.98f, 0.56f, 0.22f, 1.0f};
inline constexpr ImVec4 kAccentSoft{0.98f, 0.56f, 0.22f, 0.35f};
inline constexpr ImVec4 kTextMuted{0.55f, 0.58f, 0.63f, 1.0f};
inline constexpr ImVec4 kSuccess{0.40f, 0.80f, 0.50f, 1.0f};
inline constexpr ImVec4 kWarning{0.98f, 0.78f, 0.30f, 1.0f};
inline constexpr ImVec4 kError{0.96f, 0.36f, 0.36f, 1.0f};
inline constexpr ImVec4 kPrefab{0.72f, 0.56f, 0.98f, 1.0f}; // prefabs e instâncias ligadas

// Cores dos eixos (padrão da indústria: X vermelho, Y verde, Z azul).
inline constexpr ImVec4 kAxisX{0.86f, 0.27f, 0.27f, 1.0f};
inline constexpr ImVec4 kAxisY{0.38f, 0.74f, 0.30f, 1.0f};
inline constexpr ImVec4 kAxisZ{0.27f, 0.52f, 0.92f, 1.0f};

void apply(ImGuiStyle& style);

} // namespace izi::editor::theme
