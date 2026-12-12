#include "panels/Panels.h"

#include "Editor.h"
#include "Theme.h"
#include "Widgets.h"

#include <izi/gameplay/ActorTypes.h>
#include <izi/render/AssetManager.h>
#include <izi/render/ColorGrading.h>
#include <izi/render/EnvironmentMap.h>
#include <izi/audio/AudioEnvironment.h>
#include <izi/render/SceneRenderer.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace izi::editor {

namespace {

// Panorama do céu: lista as imagens do projeto e aceita arrastar do painel Assets.
void skyImageProperty(Editor& editor, SceneRenderer& renderer, std::string& value) {
    constexpr const char* kUndo = "Trocar céu";
    ui::propertyRow("Imagem", "Panorama equirretangular (2:1) do projeto. Prefira .hdr: o sol e o céu "
                              "claro iluminam mais que as sombras, como na vida real. Vazio = céu procedural.");
    ImGui::PushID("ceu");
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::BeginCombo("##imagem", value.empty() ? "(céu procedural)" : value.c_str(), ImGuiComboFlags_HeightLarge)) {
        if (ImGui::Selectable("(céu procedural)", value.empty()) && !value.empty()) {
            editor.execute(kUndo, [&] { value.clear(); });
        }
        const auto& images = editor.assets().imageFiles();
        if (images.empty()) {
            ImGui::TextDisabled("Nenhuma imagem .hdr/.png/.jpg no projeto");
        }
        for (const std::string& name : images) {
            if (ImGui::Selectable(name.c_str(), name == value) && name != value) {
                editor.execute(kUndo, [&] { value = name; });
            }
        }
        ImGui::EndCombo();
    }
    if (ImGui::BeginDragDropTarget()) {
        // Imagens e LUTs saem do painel Assets como arquivo comum (não vão para a cena).
        for (const char* type : {ui::kFilePayload, ui::kAssetPayload}) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(type)) {
                const std::string path(static_cast<const char*>(payload->Data));
                if (ibl::isPanoramaFile(path) && path != value) {
                    editor.execute(kUndo, [&] { value = path; });
                }
            }
        }
        ImGui::EndDragDropTarget();
    }
    if (!value.empty() && !renderer.skyImageError().empty()) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextColored(theme::kError, "Não abriu: %s", renderer.skyImageError().c_str());
        ImGui::PopTextWrapPos();
    } else if (renderer.environmentBaking()) {
        ImGui::TextDisabled("calculando a luz do céu...");
    }
    ImGui::PopID();
}

// LUT 3D (.cube) do projeto: lista, aceita arrastar do Assets e mostra erro de leitura.
void lutProperty(Editor& editor, SceneRenderer& renderer, std::string& value) {
    constexpr const char* kUndo = "Trocar LUT";
    ui::propertyRow("LUT", "Tabela de cores 3D (.cube), exportada do DaVinci Resolve, Photoshop, "
                           "Affinity e afins. Aplicada por último, sobre a imagem final.");
    ImGui::PushID("lut");
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::BeginCombo("##lut", value.empty() ? "(nenhuma)" : value.c_str(), ImGuiComboFlags_HeightLarge)) {
        if (ImGui::Selectable("(nenhuma)", value.empty()) && !value.empty()) {
            editor.execute(kUndo, [&] { value.clear(); });
        }
        const auto& luts = editor.assets().lutFiles();
        if (luts.empty()) {
            ImGui::TextDisabled("Nenhum .cube no projeto");
        }
        for (const std::string& name : luts) {
            if (ImGui::Selectable(name.c_str(), name == value) && name != value) {
                editor.execute(kUndo, [&] { value = name; });
            }
        }
        ImGui::EndCombo();
    }
    if (ImGui::BeginDragDropTarget()) {
        // Imagens e LUTs saem do painel Assets como arquivo comum (não vão para a cena).
        for (const char* type : {ui::kFilePayload, ui::kAssetPayload}) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(type)) {
                const std::string path(static_cast<const char*>(payload->Data));
                if (grading::isLutFile(path) && path != value) {
                    editor.execute(kUndo, [&] { value = path; });
                }
            }
        }
        ImGui::EndDragDropTarget();
    }
    if (!value.empty() && !renderer.colorLutError().empty()) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextColored(theme::kError, "Não abriu: %s", renderer.colorLutError().c_str());
        ImGui::PopTextWrapPos();
    }
    ImGui::PopID();
}

// Pontos de partida para a correção de cor (só os números; a LUT fica como está).
struct GradingPreset {
    const char* name;
    ColorGrading grading;
};

std::vector<GradingPreset> gradingPresets() {
    std::vector<GradingPreset> presets;
    presets.push_back({"Neutro", {}});
    ColorGrading warm;
    warm.temperature = 30.0f;
    warm.tint = 5.0f;
    warm.contrast = 1.05f;
    warm.saturation = 1.1f;
    warm.shadows = {0.95f, 0.92f, 1.0f};
    warm.highlights = {1.05f, 0.98f, 0.9f};
    presets.push_back({"Quente (entardecer)", warm});
    ColorGrading cold;
    cold.temperature = -35.0f;
    cold.contrast = 1.1f;
    cold.saturation = 0.8f;
    cold.shadows = {0.85f, 0.95f, 1.15f};
    cold.highlights = {0.95f, 1.0f, 1.05f};
    presets.push_back({"Frio (noite, caverna)", cold});
    ColorGrading faded;
    faded.contrast = 0.85f;
    faded.saturation = 0.7f;
    faded.shadows = {1.1f, 1.05f, 1.0f};
    faded.highlights = {1.0f, 0.97f, 0.9f};
    presets.push_back({"Desbotado (filme antigo)", faded});
    ColorGrading punchy;
    punchy.contrast = 1.25f;
    punchy.saturation = 1.2f;
    presets.push_back({"Contraste forte", punchy});
    ColorGrading noir;
    noir.contrast = 1.3f;
    noir.saturation = 0.0f;
    presets.push_back({"Preto e branco", noir});
    ColorGrading toxic;
    toxic.temperature = -10.0f;
    toxic.tint = -40.0f;
    toxic.saturation = 0.9f;
    toxic.shadows = {0.85f, 1.05f, 0.85f};
    presets.push_back({"Tóxico (esverdeado)", toxic});
    return presets;
}

void gradingSection(Editor& editor, SceneRenderer& renderer, ColorGrading& g) {
    constexpr const char* kUndo = "Ajustar cor";
    if (ui::beginProperties("cor")) {
        ui::propertyRow("Predefinição", "Troca todos os ajustes abaixo de uma vez (a LUT continua).");
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##predefinicao", "Escolher...")) {
            for (const GradingPreset& preset : gradingPresets()) {
                if (ImGui::Selectable(preset.name)) {
                    ColorGrading next = preset.grading;
                    next.lut = g.lut;
                    next.lutStrength = g.lutStrength;
                    if (!(next == g)) {
                        editor.execute("Predefinição de cor", [&g, next] { g = next; });
                    }
                }
            }
            ImGui::EndCombo();
        }
        ui::sliderProperty(editor, "Temperatura", g.temperature, -100.0f, 100.0f, kUndo, "%.0f",
                           "Negativo = frio (azulado); positivo = quente (alaranjado).");
        ui::sliderProperty(editor, "Matiz", g.tint, -100.0f, 100.0f, kUndo, "%.0f",
                           "Negativo = esverdeado; positivo = magenta.");
        ui::sliderProperty(editor, "Contraste", g.contrast, 0.0f, 2.0f, kUndo, "%.2f");
        ui::sliderProperty(editor, "Saturação", g.saturation, 0.0f, 2.0f, kUndo, "%.2f", "0 = preto e branco.");
        ui::colorProperty(editor, "Sombras", g.shadows, kUndo);
        ui::colorProperty(editor, "Meios-tons", g.midtones, kUndo);
        ui::colorProperty(editor, "Realces", g.highlights, kUndo);
        lutProperty(editor, renderer, g.lut);
        if (!g.lut.empty()) {
            ui::sliderProperty(editor, "Força da LUT", g.lutStrength, 0.0f, 1.0f, kUndo, "%.2f");
        }
        ui::endProperties();
    }
}

void depthOfFieldSection(Editor& editor, const SceneRenderer& renderer, DepthOfField& d) {
    constexpr const char* kUndo = "Ajustar profundidade de campo";
    if (!renderer.depthOfFieldSupported()) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextColored(theme::kError, "Esta GPU não tem RGBA16F renderizável: a profundidade de campo fica desligada.");
        ImGui::PopTextWrapPos();
    }
    if (ui::beginProperties("profundidade")) {
        ui::checkboxProperty(editor, "Ligada", d.enabled, kUndo,
                             "Desfoca o que está longe do foco, como uma lente de câmera.");
        ImGui::BeginDisabled(!d.enabled);
        bool automatic = d.focusDistance <= 0.0f;
        ui::propertyRow("Foco automático", "Foca no alvo da câmera (o jogador). Sem alvo, como no "
                                           "editor, foca onde o centro da tela cruza o plano de jogo.");
        if (ImGui::Checkbox("##auto", &automatic)) {
            const float next = automatic ? 0.0f : dof::kFallbackFocus;
            editor.execute(kUndo, [&d, next] { d.focusDistance = next; });
        }
        if (!automatic) {
            ui::floatProperty(editor, "Distância do foco", d.focusDistance, 0.05f, 0.1f, 500.0f, kUndo, "%.1f m");
        }
        ui::floatProperty(editor, "Faixa nítida", d.focusRange, 0.05f, 0.0f, 100.0f, kUndo, "%.1f m",
                          "Profundidade em volta do foco que fica totalmente nítida.");
        ui::sliderProperty(editor, "Desfoque à frente", d.nearBlur, 0.0f, dof::kMaxRadius, kUndo, "%.0f px",
                           "Raio máximo do desfoque entre a câmera e o foco (pixels numa tela de 1080 linhas).");
        ui::sliderProperty(editor, "Desfoque ao fundo", d.farBlur, 0.0f, dof::kMaxRadius, kUndo, "%.0f px",
                           "Raio máximo do desfoque atrás do foco; o céu recebe o máximo.");
        ui::endProperties();
        ImGui::TextDisabled("Quanto cada camada desfoca (0 = sempre nítida)");
        if (ui::beginProperties("camadas")) {
            for (DepthLayer layer : kAllDepthLayers) {
                ui::sliderProperty(editor, depthLayerLabel(layer), d.blurOf(layer), 0.0f, 3.0f, kUndo, "%.2f");
            }
            ui::endProperties();
        }
        ImGui::EndDisabled();
    }
}

void audioSection(Editor& editor, AudioEnvironment& a) {
    constexpr const char* kUndo = "Ajustar som da cena";
    if (ui::beginProperties("eco")) {
        ui::propertyRow("Eco fora das zonas", "Como soa a cena fora das zonas de reverberação.");
        if (ImGui::BeginCombo("##ecofora", "Escolher...")) {
            for (const ReverbPreset& preset : reverbPresets()) {
                if (ImGui::Selectable(preset.label, preset.settings == a.outdoor)) {
                    editor.execute(kUndo, [&] { a.outdoor = preset.settings; });
                }
            }
            ImGui::EndCombo();
        }
        ui::sliderProperty(editor, "Nível do eco", a.outdoor.wet, 0.0f, 1.0f, kUndo, "%.2f",
                           "0 = ao ar livre, sem eco. Para uma fase toda fechada (caverna), aumente aqui "
                           "em vez de criar uma zona.");
        ui::sliderProperty(editor, "Tamanho do lugar", a.outdoor.roomSize, 0.0f, 1.0f, kUndo, "%.2f");
        ui::endProperties();
    }
    ImGui::TextDisabled("Som de cada camada (volume, abafamento, eco)");
    if (ui::beginProperties("camadas_som")) {
        for (DepthLayer layer : kAllDepthLayers) {
            AudioLayerEffect& effect = a.layer(layer);
            ImGui::PushID(static_cast<int>(layer));
            ui::sliderProperty(editor, depthLayerLabel(layer), effect.volume, 0.0f, 2.0f, kUndo, "volume %.2f",
                               "Volume dos sons das entidades desta camada.");
            bool muffled = effect.lowpass > 0.0f;
            ui::propertyRow("  Abafado", "Corta os agudos: o que está longe, atrás de paredes ou no fundo soa assim.");
            if (ImGui::Checkbox("##abafado", &muffled)) {
                editor.execute(kUndo, [&effect, muffled] { effect.lowpass = muffled ? 3000.0f : 0.0f; });
            }
            if (effect.lowpass > 0.0f) {
                ui::floatProperty(editor, "  Corte", effect.lowpass, 10.0f, 100.0f, 20000.0f, kUndo, "%.0f Hz",
                                  "Abaixo de ~1000 Hz soa como através de uma parede.");
            }
            ui::sliderProperty(editor, "  Eco", effect.reverb, 0.0f, 1.0f, kUndo, "%.2f",
                               "Quanto do som vai para o eco do lugar.");
            ImGui::PopID();
        }
        ui::endProperties();
    }
}

} // namespace

// Combo com os tipos de Actor registrados que derivam de `base`.
void actorTypeProperty(Editor& editor, const char* label, std::string& value, const char* base, const char* tooltip) {
    ui::propertyRow(label, tooltip);
    ImGui::PushID(label);
    const ActorTypeRegistry& types = editor.scene().actorTypes();
    const std::string preview = types.derivesFrom(value, base) ? value : value + " (tipo inválido)";
    if (ImGui::BeginCombo("##v", preview.c_str())) {
        for (const std::string& name : types.names()) {
            if (!types.derivesFrom(name, base)) {
                continue;
            }
            if (ImGui::Selectable(name.c_str(), name == value) && name != value) {
                editor.execute("Ajustar GameMode", [&value, name] { value = name; });
            }
        }
        ImGui::EndCombo();
    }
    ImGui::PopID();
}

void gameModeSection(Editor& editor, GameModeSettings& mode) {
    if (!ui::beginProperties("gamemode")) {
        return;
    }
    ui::propertyRow("Criar o jogador",
                    "Automático: usa o Pawn do jogador que já está na cena; se não houver, cria o Pawn "
                    "padrão no Início do jogador. Sempre no início: cria um novo mesmo que haja um. "
                    "Nunca: a cena cuida disso (scripts).");
    if (ImGui::BeginCombo("##politica", playerSpawnPolicyLabel(mode.policy))) {
        for (PlayerSpawnPolicy policy :
             {PlayerSpawnPolicy::Auto, PlayerSpawnPolicy::AtPlayerStart, PlayerSpawnPolicy::Disabled}) {
            if (ImGui::Selectable(playerSpawnPolicyLabel(policy), policy == mode.policy) && policy != mode.policy) {
                editor.execute("Ajustar GameMode", [&mode, policy] { mode.policy = policy; });
            }
        }
        ImGui::EndCombo();
    }
    actorTypeProperty(editor, "Pawn padrão", mode.defaultPawn, "Pawn", "Tipo de Actor criado para o jogador.");
    ui::textProperty(editor, "Prefab do Pawn", mode.defaultPawnPrefab, "Ajustar GameMode");
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Opcional: um prefab do projeto (prefabs/heroi.izprefab) no lugar do tipo acima.");
    }
    actorTypeProperty(editor, "Controlador", mode.playerController, "PlayerController",
                      "Tipo do controlador do jogador criado quando a cena não tem um.");
    ui::textProperty(editor, "Marca do início", mode.startTag, "Ajustar GameMode");
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Vazio: o primeiro Início do jogador ativo. Com marca: só o que tiver a mesma.");
    }
    ui::endProperties();
}

void EnvironmentPanel::draw(Editor& editor, SceneRenderer& renderer, bool* open) {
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

    ImGui::SeparatorText("Céu (luz e reflexos)");
    if (ui::beginProperties("panorama")) {
        skyImageProperty(editor, renderer, env.skyImage);
        if (!env.skyImage.empty()) {
            ui::sliderProperty(editor, "Rotação", env.skyImageRotation, -180.0f, 180.0f, kUndo, "%.0f°",
                               "Gira o panorama em volta da cena. Combine o sol da foto com a direção do Sol.");
            ui::floatProperty(editor, "Brilho", env.skyImageIntensity, 0.01f, 0.0f, 20.0f, kUndo, "%.2f",
                              "Multiplica o panorama: o fundo e a luz que ele dá.");
            // Fotos HDR reais são bem mais claras que o céu procedural: iguala a luz de
            // cima à luz ambiente que a cena usava (cor e intensidade do céu, abaixo).
            const auto upLuminance = renderer.skyImageUpLuminance(env.skyImage);
            const float target = glm::dot(env.skyColor * env.skyIntensity, glm::vec3(0.2126f, 0.7152f, 0.0722f));
            ui::propertyRow("", "Ajusta o Brilho para o céu iluminar a cena tanto quanto a luz ambiente "
                                "de antes (Céu × Intens. do céu). Bom ponto de partida para fotos HDR.");
            ImGui::BeginDisabled(!upLuminance || *upLuminance <= 1e-4f || target <= 0.0f);
            if (ImGui::Button("Igualar à luz da cena", ImVec2(-FLT_MIN, 0.0f)) && upLuminance) {
                const float value = std::clamp(target / *upLuminance, 0.0f, 20.0f);
                editor.execute("Ajustar brilho do céu", [&env, value] { env.skyImageIntensity = value; });
            }
            ImGui::EndDisabled();
        }
        ui::sliderProperty(editor, "Reflexos", env.reflectionIntensity, 0.0f, 2.0f, kUndo, "%.2f",
                           "Força do céu refletido nos materiais (metais, superfícies lisas). "
                           "Abaixe em interiores, onde o céu não deveria aparecer.");
        ui::endProperties();
    }

    ImGui::SeparatorText("Luz ambiente");
    if (!env.skyImage.empty()) {
        ImGui::TextDisabled("Com imagem de céu, a luz ambiente vem dela.");
    }
    ImGui::BeginDisabled(!env.skyImage.empty());
    if (ui::beginProperties("ambiente")) {
        ui::colorProperty(editor, "Céu", env.skyColor, kUndo);
        ui::floatProperty(editor, "Intens. do céu", env.skyIntensity, 0.005f, 0.0f, 10.0f, kUndo, "%.3f");
        ui::colorProperty(editor, "Chão", env.groundColor, kUndo);
        ui::floatProperty(editor, "Intens. do chão", env.groundIntensity, 0.005f, 0.0f, 10.0f, kUndo, "%.3f");
        ui::endProperties();
    }
    ImGui::EndDisabled();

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
        ui::propertyRow("Antisserrilhado", "Temporal (TAA): acumula quadros; suaviza bordas, brilhos finos e "
                                           "sombras. FXAA: mais rápido, só bordas.");
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##antisserrilhado", antialiasingLabel(env.antialiasing))) {
            for (Antialiasing mode : {Antialiasing::Taa, Antialiasing::Fxaa, Antialiasing::None}) {
                if (ImGui::Selectable(antialiasingLabel(mode), mode == env.antialiasing) && mode != env.antialiasing) {
                    editor.execute(kUndo, [&env, mode] { env.antialiasing = mode; });
                }
            }
            ImGui::EndCombo();
        }
        if (env.antialiasing == Antialiasing::Taa && !renderer.temporalAASupported()) {
            ImGui::TextColored(theme::kError, "Esta GPU não suporta TAA: usando FXAA.");
        }
        ui::endProperties();
    }

    ImGui::SeparatorText("Cor (color grading)");
    gradingSection(editor, renderer, env.grading);

    ImGui::SeparatorText("Profundidade de campo");
    depthOfFieldSection(editor, renderer, env.depthOfField);

    ImGui::SeparatorText("Som");
    audioSection(editor, env.audio);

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

    ImGui::SeparatorText("Jogo (GameMode)");
    gameModeSection(editor, scene.gameMode());

    ImGui::Spacing();
    if (ImGui::Button("Restaurar padrões")) {
        editor.execute("Restaurar ambiente", [&] { env = Environment{}; });
    }
    ImGui::End();
}

} // namespace izi::editor
