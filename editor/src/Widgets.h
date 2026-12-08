#pragma once

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <imgui.h>

#include <string>

namespace izi::editor {
class Editor;
}

// Widgets do editor. Os "*Property" já registram desfazer/refazer: quem escreve
// um painel novo não precisa pensar nisso.
namespace izi::editor::ui {

// Tipo do payload de arrastar-e-soltar de assets (texto: caminho relativo ao projeto).
inline constexpr const char* kAssetPayload = "IZI_ASSET";
// Pasta do projeto arrastada no painel Assets (caminho relativo). Só pastas a aceitam.
inline constexpr const char* kFolderPayload = "IZI_FOLDER";
// Outro arquivo do projeto (cena, imagem...) arrastado no painel Assets: só pastas o aceitam
// (e a cena, que abre arquivos .izscene).
inline constexpr const char* kFilePayload = "IZI_FILE";
// Payload de entidade arrastada na hierarquia (UUID de 64 bits).
inline constexpr const char* kEntityPayload = "IZI_ENTITY";

enum class Icon { Play, Pause, Stop, Step, Select, Move, Rotate, Scale, Snap, Plane, Camera, Plus, Grid, Sound, Muted, Collider, Code };

float em(float value); // tamanho relativo à fonte (escala com o DPI)
ImU32 color(const ImVec4& value, float alphaScale = 1.0f);

void drawIcon(ImDrawList* drawList, Icon icon, ImVec2 center, float size, ImU32 color);
bool iconButton(const char* id, Icon icon, bool selected, const char* tooltip, bool enabled = true);
void helpMarker(const char* text);

// ---- Tabela de propriedades (rótulo | valor)
bool beginProperties(const char* id);
void endProperties();
void propertyRow(const char* label, const char* tooltip = nullptr);

bool vec3Property(Editor& editor, const char* label, glm::vec3& value, float speed,
                  const char* undoLabel, const char* format = "%.2f");
bool vec2Property(Editor& editor, const char* label, glm::vec2& value, float speed,
                  const char* undoLabel, const char* format = "%.2f");
bool floatProperty(Editor& editor, const char* label, float& value, float speed, float min,
                   float max, const char* undoLabel, const char* format = "%.2f",
                   const char* tooltip = nullptr);
bool sliderProperty(Editor& editor, const char* label, float& value, float min, float max,
                    const char* undoLabel, const char* format = "%.2f",
                    const char* tooltip = nullptr);
bool colorProperty(Editor& editor, const char* label, glm::vec3& value, const char* undoLabel);
bool colorProperty(Editor& editor, const char* label, glm::vec4& value, const char* undoLabel);
bool checkboxProperty(Editor& editor, const char* label, bool& value, const char* undoLabel,
                      const char* tooltip = nullptr);
bool textProperty(Editor& editor, const char* label, std::string& value, const char* undoLabel);

} // namespace izi::editor::ui
