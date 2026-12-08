#include "panels/Panels.h"

#include "Editor.h"
#include "Widgets.h"

#include <cmath>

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

    ImGui::SeparatorText("Sombras");
    if (ui::beginProperties("sombras")) {
        ui::checkboxProperty(editor, "Ligadas", env.shadows, kUndo);
        ui::floatProperty(editor, "Distância", env.shadowDistance, 0.5f, 5.0f, 300.0f, kUndo,
                          "%.0f m",
                          "Até onde, a partir da câmera, há sombras. Menor = sombras mais nítidas.");
        ui::sliderProperty(editor, "Suavidade", env.shadowSoftness, 0.0f, 4.0f, kUndo, "%.2f",
                           "Quanto a borda da sombra é desfocada.");
        ui::checkboxProperty(editor, "Das luzes", env.localShadows, kUndo,
                             "Sombras das luzes pontuais e spots que pedem sombra (no inspetor de cada luz).");
        ui::endProperties();
    }

    ImGui::SeparatorText("Céu e névoa");
    if (ui::beginProperties("nevoa")) {
        ui::colorProperty(editor, "Céu (alto)", env.skyZenithColor, kUndo);
        ui::colorProperty(editor, "Horizonte", env.fogColor, kUndo);
        ui::floatProperty(editor, "Densidade", env.fogDensity, 0.0005f, 0.0f, 1.0f, kUndo, "%.4f",
                          "Quanto maior, mais rápido o fundo some na névoa.");
        ui::floatProperty(editor, "Início", env.fogStart, 0.1f, 0.0f, 1000.0f, kUndo, "%.1f m",
                          "Distância da câmera onde a névoa começa.");
        ui::sliderProperty(editor, "Brilho do sol", env.fogSunScatter, 0.0f, 3.0f, kUndo, "%.2f",
                           "Quanto a névoa clareia na direção do sol.");
        ui::endProperties();
    }

    ImGui::SeparatorText("Névoa volumétrica");
    if (ui::beginProperties("volumetrica")) {
        ui::checkboxProperty(editor, "Ligada", env.volumetricFog, kUndo,
                             "A luz do sol e das lâmpadas aparece no ar, e as sombras formam feixes.");
        ImGui::BeginDisabled(!env.volumetricFog);
        ui::floatProperty(editor, "Densidade", env.volumetricDensity, 0.001f, 0.0f, 2.0f, kUndo, "%.3f",
                          "Quanto de névoa há embaixo. Mais densa = feixes mais fortes e fundo mais escondido.");
        ui::floatProperty(editor, "Altura da base", env.volumetricBaseHeight, 0.05f, -100.0f, 100.0f, kUndo,
                          "%.1f m", "Abaixo desta altura a névoa tem a densidade cheia.");
        ui::floatProperty(editor, "Rareia com a altura", env.volumetricHeightFalloff, 0.005f, 0.0f, 5.0f, kUndo,
                          "%.2f", "0 = igual em toda altura; maior = névoa rasteira, junto ao chão.");
        ui::sliderProperty(editor, "Brilho contra a luz", env.volumetricAnisotropy, -0.2f, 0.9f, kUndo, "%.2f",
                           "Quanto a névoa brilha olhando na direção da luz. Alto = feixes marcados.");
        ui::floatProperty(editor, "Intensidade", env.volumetricIntensity, 0.01f, 0.0f, 20.0f, kUndo, "%.2f",
                          "Multiplica a luz espalhada sem mudar quanto a névoa esconde.");
        ui::floatProperty(editor, "Distância", env.volumetricDistance, 0.5f, 5.0f, 300.0f, kUndo, "%.0f m",
                          "Até onde a névoa é calculada. Menor = mais detalhe perto da câmera.");
        ImGui::EndDisabled();
        ui::endProperties();
    }

    ImGui::SeparatorText("Câmera e pós-processamento");
    if (ui::beginProperties("camera")) {
        ui::floatProperty(editor, "Exposição", env.exposure, 0.01f, 0.0f, 20.0f, kUndo);
        ui::sliderProperty(editor, "Bloom", env.bloomIntensity, 0.0f, 0.5f, kUndo, "%.3f",
                           "Brilho que se espalha em volta de luzes fortes.");
        ui::sliderProperty(editor, "Vinheta", env.vignette, 0.0f, 1.0f, kUndo, "%.2f",
                           "Escurece as bordas da imagem.");
        ui::checkboxProperty(editor, "Antisserrilhado", env.antialiasing, kUndo,
                             "FXAA: suaviza bordas serrilhadas.");
        ui::endProperties();
    }

    ImGui::SeparatorText("Física");
    if (ui::beginProperties("fisica")) {
        PhysicsSettings& physics = scene.physicsSettings();
        if (ui::floatProperty(editor, "Gravidade (Z)", physics.gravity.z, 0.1f, -200.0f, 200.0f, kUndo, "%.1f m/s²",
                              "Para corpos físicos (caixas, bolas). Personagens usam a gravidade "
                              "do componente Personagem.")) {
            if (PhysicsWorld* world = scene.physics()) {
                world->setGravity(physics.gravity);
            }
        }
        float steps = static_cast<float>(physics.subSteps);
        if (ui::floatProperty(editor, "Subpassos", steps, 0.05f, 1.0f, 8.0f, kUndo, "%.0f",
                              "Passos de colisão por quadro: objetos muito rápidos colidem melhor, com mais custo.")) {
            physics.subSteps = static_cast<int>(std::lround(steps));
        }
        ui::endProperties();
    }

    ImGui::Spacing();
    if (ImGui::Button("Restaurar padrões")) {
        editor.execute("Restaurar ambiente", [&] { env = Environment{}; });
    }
    ImGui::End();
}

} // namespace izi::editor
