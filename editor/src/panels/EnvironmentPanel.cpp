#include "panels/Panels.h"

#include "Editor.h"
#include "Widgets.h"

namespace izi::editor {

void EnvironmentPanel::draw(Editor& editor, bool* open) {
    if (!ImGui::Begin(window::kEnvironment, open)) {
        ImGui::End();
        return;
    }
    Scene& scene = editor.scene();
    Environment& env = scene.environment();
    constexpr const char* kUndo = "Ajustar ambiente";

    if (ui::beginProperties("cena")) {
        ui::textProperty(editor, "Nome da cena", scene.name(), "Renomear cena");
        ui::floatProperty(editor, "Plano de jogo Z", scene.gameplayPlane().z, 0.05f, -100.0f, 100.0f, kUndo,
                          "%.2f m", "Profundidade onde o jogador e a colisão acontecem.");
        ui::endProperties();
    }

    ImGui::SeparatorText("Sol");
    if (ui::beginProperties("sol")) {
        ui::sliderProperty(editor, "Direção", env.sunAzimuthDegrees, -180.0f, 180.0f, kUndo, "%.0f°",
                           "0° = luz vinda da câmera; 90° = vinda da direita.");
        ui::sliderProperty(editor, "Altura", env.sunElevationDegrees, -10.0f, 90.0f, kUndo, "%.0f°");
        ui::colorProperty(editor, "Cor", env.sunColor, kUndo);
        ui::floatProperty(editor, "Intensidade", env.sunIntensity, 0.01f, 0.0f, 50.0f, kUndo);
        ui::endProperties();
    }

    ImGui::SeparatorText("Luz ambiente");
    if (ui::beginProperties("ambiente")) {
        ui::colorProperty(editor, "Céu", env.skyColor, kUndo);
        ui::floatProperty(editor, "Intens. do céu", env.skyIntensity, 0.005f, 0.0f, 10.0f, kUndo, "%.3f");
        ui::colorProperty(editor, "Chão", env.groundColor, kUndo);
        ui::floatProperty(editor, "Intens. do chão", env.groundIntensity, 0.005f, 0.0f, 10.0f, kUndo, "%.3f");
        ui::endProperties();
    }

    ImGui::SeparatorText("Névoa atmosférica");
    if (ui::beginProperties("nevoa")) {
        ui::colorProperty(editor, "Cor", env.fogColor, kUndo);
        ui::floatProperty(editor, "Densidade", env.fogDensity, 0.0005f, 0.0f, 1.0f, kUndo, "%.4f",
                          "Quanto maior, mais rápido o fundo some na névoa.");
        ui::floatProperty(editor, "Início", env.fogStart, 0.1f, 0.0f, 1000.0f, kUndo, "%.1f m",
                          "Distância da câmera onde a névoa começa.");
        ui::endProperties();
    }

    ImGui::SeparatorText("Câmera");
    if (ui::beginProperties("camera")) {
        ui::floatProperty(editor, "Exposição", env.exposure, 0.01f, 0.0f, 20.0f, kUndo);
        ui::endProperties();
    }

    ImGui::Spacing();
    if (ImGui::Button("Restaurar padrões")) {
        editor.execute("Restaurar ambiente", [&] { env = Environment{}; });
    }
    ImGui::End();
}

} // namespace izi::editor
