#include "panels/Panels.h"

#include "Editor.h"
#include "Theme.h"
#include "Widgets.h"

#include <izi/gameplay/ActorTypes.h>
#include <izi/gameplay/GameWorld.h>
#include <izi/scene/SceneSerializer.h>
#include <izi/asset/ModelLoader.h>
#include <izi/audio/AudioClip.h>
#include <izi/audio/AudioEnvironment.h>
#include <izi/audio/AudioStream.h>
#include <izi/render/AssetManager.h>
#include <izi/render/LightProbes.h>
#include <izi/render/SceneRenderer.h>
#include <izi/script/ScriptRuntime.h>
#include <izi/script/LuaSyntax.h>
#include <izi/core/Text.h>

#include <imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <format>
#include <optional>
#include <unordered_map>
#include <vector>
#include <type_traits>

namespace izi::editor {

namespace {

// ---------------------------------------------------------------------------
// Um drawComponent por componente. Para um componente novo, adicione aqui.
// ---------------------------------------------------------------------------
struct DrawContext {
    Editor& editor;
    Entity entity;
};

// Troca a malha mantendo o material coerente: modelos do projeto usam valores neutros
// (o material do arquivo aparece como foi feito); primitivas voltam a um material comum.
void setMesh(Editor& editor, MeshRendererComponent& c, const std::string& name) {
    if (name == c.mesh) {
        return;
    }
    editor.execute("Trocar malha", [&] {
        const bool wasBuiltin = AssetManager::isBuiltin(c.mesh);
        const bool isBuiltin = AssetManager::isBuiltin(name);
        if (wasBuiltin && !isBuiltin) {
            c.color = glm::vec4(1.0f);
            c.metallic = 1.0f;
            c.roughness = 1.0f;
        } else if (!wasBuiltin && isBuiltin) {
            c.metallic = 0.0f;
            c.roughness = 0.7f;
        }
        c.mesh = name;
    });
}

void drawComponent(DrawContext& ctx, TransformComponent& c) {
    Editor& ed = ctx.editor;
    if (ui::beginProperties("props")) {
        ui::vec3Property(ed, "Posição", c.position, 0.05f, "Mover");
        ui::vec3Property(ed, "Rotação", c.rotation, 0.5f, "Girar", "%.1f°");
        ui::vec3Property(ed, "Escala", c.scale, 0.02f, "Escalar");
        ui::endProperties();
    }
}

void drawComponent(DrawContext& ctx, LayerComponent& c) {
    if (ui::beginProperties("props")) {
        ui::propertyRow("Camada", "Organiza a cena (filtros e foco no editor). Não muda a colisão.");
        if (ImGui::BeginCombo("##camada", depthLayerLabel(c.layer))) {
            for (DepthLayer layer : kAllDepthLayers) {
                if (ImGui::Selectable(depthLayerLabel(layer), layer == c.layer) && layer != c.layer) {
                    ctx.editor.execute("Mudar camada", [&] { c.layer = layer; });
                }
            }
            ImGui::EndCombo();
        }
        ui::endProperties();
    }
}

void drawComponent(DrawContext& ctx, MeshRendererComponent& c) {
    if (ui::beginProperties("props")) {
        Editor& ed = ctx.editor;
        AssetManager& assets = ed.assets();
        ui::propertyRow("Malha", "Primitiva ou modelo do projeto. Arraste um modelo do painel "
                                 "Assets para cá.");
        if (ImGui::BeginCombo("##malha", c.mesh.c_str(), ImGuiComboFlags_HeightLarge)) {
            ImGui::SeparatorText("Primitivas");
            for (const std::string& name : AssetManager::builtinNames()) {
                if (ImGui::Selectable(name.c_str(), name == c.mesh)) {
                    setMesh(ed, c, name);
                }
            }
            ImGui::SeparatorText("Modelos do projeto");
            if (assets.modelFiles().empty()) {
                ImGui::TextDisabled("Nenhum .glb/.gltf na pasta do projeto");
            }
            for (const std::string& name : assets.modelFiles()) {
                if (ImGui::Selectable(name.c_str(), name == c.mesh)) {
                    setMesh(ed, c, name);
                }
            }
            ImGui::EndCombo();
        }
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(ui::kAssetPayload)) {
                const std::string path(static_cast<const char*>(payload->Data));
                if (isModelFile(path)) {
                    setMesh(ed, c, path);
                }
            }
            ImGui::EndDragDropTarget();
        }
        if (const std::string* error = assets.loadError(c.mesh)) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(1);
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextColored(theme::kError, "Não carregou: %s", error->c_str());
            ImGui::PopTextWrapPos();
        } else if (const GpuModel* model = assets.model(c.mesh); model && !AssetManager::isBuiltin(c.mesh)) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(1);
            ImGui::TextDisabled("%zu triângulos, %zu materiais", model->triangles,
                                model->materials.size() - 1);
        }
        ui::endProperties();
    }

    ImGui::SeparatorText("Material");
    if (!AssetManager::isBuiltin(c.mesh)) {
        ImGui::TextDisabled("Os valores abaixo multiplicam os do arquivo.");
    }
    if (ui::beginProperties("material")) {
        Editor& ed = ctx.editor;
        ui::propertyRow("Predefinição", "Aplica valores prontos. Depois é só ajustar.");
        struct Preset {
            const char* label;
            glm::vec3 color;
            float metallic, roughness;
        };
        static constexpr Preset kPresets[] = {
            {"Pedra", {0.45f, 0.43f, 0.40f}, 0.0f, 0.85f},
            {"Concreto", {0.52f, 0.52f, 0.50f}, 0.0f, 0.95f},
            {"Madeira", {0.42f, 0.27f, 0.15f}, 0.0f, 0.7f},
            {"Plástico", {0.70f, 0.70f, 0.72f}, 0.0f, 0.35f},
            {"Metal polido", {0.91f, 0.92f, 0.92f}, 1.0f, 0.15f},
            {"Metal escovado", {0.80f, 0.80f, 0.80f}, 1.0f, 0.45f},
            {"Ouro", {1.0f, 0.76f, 0.33f}, 1.0f, 0.25f},
            {"Cobre", {0.95f, 0.64f, 0.54f}, 1.0f, 0.3f},
            {"Ferrugem", {0.42f, 0.2f, 0.1f}, 0.3f, 0.9f},
        };
        if (ImGui::BeginCombo("##preset", "Escolher...")) {
            for (const Preset& preset : kPresets) {
                if (ImGui::Selectable(preset.label)) {
                    ed.execute("Aplicar material", [&] {
                        c.color = glm::vec4(preset.color, c.color.a);
                        c.metallic = preset.metallic;
                        c.roughness = preset.roughness;
                    });
                }
            }
            ImGui::EndCombo();
        }
        ui::colorProperty(ed, "Cor base", c.color, "Mudar cor");
        ui::sliderProperty(ed, "Metálico", c.metallic, 0.0f, 1.0f, "Ajustar material", "%.2f",
                           "0 = não metal (pedra, madeira, plástico); 1 = metal.");
        ui::sliderProperty(ed, "Rugosidade", c.roughness, 0.0f, 1.0f, "Ajustar material", "%.2f",
                           "0 = espelhado; 1 = fosco.");
        ui::colorProperty(ed, "Emissão", c.emissive, "Ajustar material");
        ui::floatProperty(ed, "Intens. emissão", c.emissiveIntensity, 0.05f, 0.0f, 100.0f,
                          "Ajustar material", "%.2f",
                          "Luz própria do objeto (lâmpadas, telas). Valores altos geram brilho.");
        ui::checkboxProperty(ed, "Projeta sombra", c.castShadows, "Ajustar material");
        ui::checkboxProperty(ed, "Visível", c.visible, "Mostrar/ocultar");
        ui::endProperties();
    }
}

void drawComponent(DrawContext& ctx, PointLightComponent& c) {
    Editor& ed = ctx.editor;
    if (ui::beginProperties("props")) {
        ui::colorProperty(ed, "Cor", c.color, "Ajustar luz");
        ui::floatProperty(ed, "Intensidade", c.intensity, 0.05f, 0.0f, 1000.0f, "Ajustar luz",
                          "%.2f", "Brilho a 1 m de distância (1 = sol de intensidade 1).");
        ui::floatProperty(ed, "Alcance", c.range, 0.05f, 0.1f, 100.0f, "Ajustar luz", "%.2f m",
                          "Até onde a luz chega. Menor = mais barato e mais localizado.");
        ui::checkboxProperty(ed, "Projeta sombra", c.castShadows, "Ajustar luz",
                             "Sombra em todas as direções: desenha a cena seis vezes. "
                             "Use em poucas luzes; alcance menor deixa a sombra mais nítida.");
        ui::endProperties();
    }
    ImGui::TextDisabled("Até %d luzes na tela por quadro; a névoa volumétrica usa as %d mais próximas.",
                        SceneRenderer::kMaxLights, SceneRenderer::kMaxPointLights);
}

void drawComponent(DrawContext& ctx, SpotLightComponent& c) {
    Editor& ed = ctx.editor;
    if (ui::beginProperties("props")) {
        ui::colorProperty(ed, "Cor", c.color, "Ajustar luz");
        ui::floatProperty(ed, "Intensidade", c.intensity, 0.05f, 0.0f, 1000.0f, "Ajustar luz",
                          "%.2f", "Brilho no centro do cone, a 1 m de distância.");
        ui::floatProperty(ed, "Alcance", c.range, 0.05f, 0.1f, 100.0f, "Ajustar luz", "%.2f m",
                          "Até onde a luz chega.");
        if (ui::floatProperty(ed, "Abertura", c.outerAngle, 0.2f, 1.0f, 89.0f, "Ajustar luz", "%.1f°",
                              "Metade da abertura do cone: a luz termina aqui.")) {
            c.innerAngle = std::min(c.innerAngle, c.outerAngle - 0.5f);
        }
        if (ui::floatProperty(ed, "Centro cheio", c.innerAngle, 0.2f, 0.0f, 88.5f, "Ajustar luz", "%.1f°",
                              "Até este ângulo a luz é cheia; daí até a abertura, ela some suavemente. "
                              "Perto da abertura = borda dura.")) {
            c.outerAngle = std::max(c.outerAngle, c.innerAngle + 0.5f);
        }
        clampSpotAngles(c.innerAngle, c.outerAngle);
        ui::checkboxProperty(ed, "Projeta sombra", c.castShadows, "Ajustar luz",
                             "Objetos dentro do cone fazem sombra. Cone mais fechado = sombra mais nítida.");
        ui::endProperties();
    }
    ImGui::TextDisabled("Aponta para baixo da entidade (-Z): gire em X ou Y para inclinar o cone.");
}

// Combo com os clipes do modelo da entidade (ou campo de texto, se não houver modelo).
void clipProperty(DrawContext& ctx, const char* label, std::string& value, const char* tooltip) {
    const GpuModel* model = nullptr;
    if (const auto* renderer = ctx.entity.tryGet<MeshRendererComponent>()) {
        model = ctx.editor.assets().model(renderer->mesh);
    }
    if (!model || model->animations.empty()) {
        ui::textProperty(ctx.editor, label, value, "Mudar clipe");
        return;
    }
    ui::propertyRow(label, tooltip);
    const int found = findClip(model->animations, value);
    const std::string preview =
        found >= 0 ? model->animations[static_cast<std::size_t>(found)].name : value + " (não existe)";
    ImGui::PushID(label);
    if (ImGui::BeginCombo("##clipe", preview.c_str())) {
        for (const AnimationClip& clip : model->animations) {
            const std::string text = std::format("{}  ({:.2f} s)", clip.name, clip.duration);
            if (ImGui::Selectable(text.c_str(), clip.name == value) && clip.name != value) {
                ctx.editor.execute("Mudar clipe", [&] { value = clip.name; });
            }
        }
        ImGui::EndCombo();
    }
    ImGui::PopID();
}

// Som do projeto: lista os .wav/.ogg, aceita arrastar do painel Assets e tem um botão
// para ouvir.
void audioClipProperty(DrawContext& ctx, const char* label, std::string& value, const char* tooltip = nullptr) {
    Editor& ed = ctx.editor;
    AssetManager& assets = ed.assets();
    ui::propertyRow(label, tooltip);
    ImGui::PushID(label);
    const float button = ImGui::GetFrameHeight() * 1.25f;
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - button - ImGui::GetStyle().ItemSpacing.x);
    if (ImGui::BeginCombo("##som", value.empty() ? "(nenhum)" : value.c_str(), ImGuiComboFlags_HeightLarge)) {
        if (ImGui::Selectable("(nenhum)", value.empty()) && !value.empty()) {
            ed.execute("Trocar som", [&] { value.clear(); });
        }
        if (assets.audioFiles().empty()) {
            ImGui::TextDisabled("Nenhum .wav/.ogg na pasta do projeto");
        }
        for (const std::string& name : assets.audioFiles()) {
            if (ImGui::Selectable(name.c_str(), name == value) && name != value) {
                ed.execute("Trocar som", [&] { value = name; });
            }
        }
        ImGui::EndCombo();
    }
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(ui::kAssetPayload)) {
            const std::string path(static_cast<const char*>(payload->Data));
            if (isAudioFile(path) && path != value) {
                ed.execute("Trocar som", [&] { value = path; });
            }
        }
        ImGui::EndDragDropTarget();
    }
    ImGui::SameLine();
    const bool previewing = ed.isPreviewing(value);
    if (ui::iconButton("##ouvir", previewing ? ui::Icon::Stop : ui::Icon::Play, previewing,
                       previewing ? "Parar" : "Ouvir", !value.empty())) {
        if (previewing) {
            ed.stopPreview();
        } else {
            ed.previewAudio(value);
        }
    }
    if (const std::string* error = value.empty() ? nullptr : assets.loadError(value)) {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(1);
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextColored(theme::kError, "Não carregou: %s", error->c_str());
        ImGui::PopTextWrapPos();
    }
    ImGui::PopID();
}

// Duração de um som sem decodificar (guardada por caminho e data do arquivo).
std::optional<float> cachedAudioDuration(Editor& ed, const std::string& clip) {
    static std::unordered_map<std::string, std::pair<std::string, std::optional<float>>> cache;
    const std::filesystem::path path = ed.projectRoot() / std::filesystem::path(clip);
    std::error_code ec;
    const auto time = std::filesystem::last_write_time(path, ec);
    const std::string key = ec ? std::string("?") : std::to_string(time.time_since_epoch().count());
    auto& entry = cache[clip];
    if (entry.first != key) {
        entry = {key, ec ? std::nullopt : audioDuration(path)};
    }
    return entry.second;
}

// Acima disso, o som toca do disco por padrão (decodificado inteiro ocuparia muita memória).
constexpr float kStreamAboveSeconds = 30.0f;

void drawComponent(DrawContext& ctx, AudioSourceComponent& c) {
    Editor& ed = ctx.editor;
    if (ui::beginProperties("props")) {
        const std::string before = c.clip;
        audioClipProperty(ctx, "Som", c.clip, "Arquivo .wav ou .ogg do projeto. Arraste do painel Assets.");
        if (c.clip != before && !c.clip.empty()) {
            const bool longClip = cachedAudioDuration(ed, c.clip).value_or(0.0f) > kStreamAboveSeconds;
            if (longClip != c.stream) {
                // Faz parte da troca do som: o mesmo Ctrl+Z desfaz as duas coisas.
                c.stream = longClip;
                ed.markDirty();
            }
        }
        if (!c.clip.empty()) {
            if (c.stream) { // não carrega o som inteiro só para mostrar a duração
                if (const auto seconds = cachedAudioDuration(ed, c.clip)) {
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(1);
                    ImGui::TextDisabled("%.1f s, tocado do disco", static_cast<double>(*seconds));
                }
            } else if (const auto clip = ed.assets().audioClip(c.clip)) {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(1);
                ImGui::TextDisabled("%.2f s, %s, %d Hz", static_cast<double>(clip->duration()),
                                    clip->channels == 2 ? "estéreo" : "mono", clip->sampleRate);
            }
        }
        ui::propertyRow("Grupo", "Grupo de volume: o jogo pode ter um volume para cada.");
        if (ImGui::BeginCombo("##grupo", audioBusLabel(c.bus))) {
            for (std::size_t i = 0; i < kAudioBusCount; ++i) {
                const auto bus = static_cast<AudioBus>(i);
                if (ImGui::Selectable(audioBusLabel(bus), bus == c.bus) && bus != c.bus) {
                    ed.execute("Mudar grupo de som", [&] { c.bus = bus; });
                }
            }
            ImGui::EndCombo();
        }
        ui::sliderProperty(ed, "Volume", c.volume, 0.0f, 2.0f, "Ajustar som");
        ui::floatProperty(ed, "Tom", c.pitch, 0.01f, 0.25f, 4.0f, "Ajustar som", "%.2f",
                          "1 = original; 2 = uma oitava acima e mais rápido.");
        ui::checkboxProperty(ed, "Repetir", c.loop, "Ajustar som");
        ui::checkboxProperty(ed, "Tocar ao iniciar", c.playOnStart, "Ajustar som");
        ui::checkboxProperty(ed, "Tocar do disco", c.stream, "Ajustar som",
                             "Lê o arquivo aos poucos enquanto toca, em vez de carregar tudo na memória. "
                             "Para músicas e ambientes longos (ligado sozinho acima de 30 s).");
        ui::checkboxProperty(ed, "Posicional", c.spatial, "Ajustar som",
                             "Volume cai com a distância até a câmera e o som vai para o lado "
                             "em que está. Desligado: música e ambiente que tocam igual em "
                             "toda a fase.");
        if (c.spatial) {
            ui::floatProperty(ed, "Distância cheia", c.minDistance, 0.1f, 0.0f, 500.0f, "Ajustar som",
                              "%.1f m", "Até esta distância, o volume é total.");
            ui::floatProperty(ed, "Alcance", c.maxDistance, 0.1f, 0.1f, 1000.0f, "Ajustar som", "%.1f m",
                              "Daqui em diante, silêncio. O círculo na cena mostra o alcance.");
        }
        ui::endProperties();
    }
}

void drawComponent(DrawContext& ctx, CharacterAudioComponent& c) {
    Editor& ed = ctx.editor;
    if (ui::beginProperties("props")) {
        audioClipProperty(ctx, "Pulo", c.jumpClip);
        audioClipProperty(ctx, "Pouso", c.landClip, "Mais alto quanto maior a queda.");
        audioClipProperty(ctx, "Passo", c.stepClip, "Toca a cada \"Distância do passo\" percorrida no chão.");
        ui::sliderProperty(ed, "Volume", c.volume, 0.0f, 2.0f, "Ajustar sons do personagem");
        ui::floatProperty(ed, "Distância do passo", c.stepDistance, 0.01f, 0.2f, 5.0f,
                          "Ajustar sons do personagem", "%.2f m");
        ui::sliderProperty(ed, "Variação de tom", c.pitchVariation, 0.0f, 0.3f, "Ajustar sons do personagem",
                           "%.2f", "Cada som sai um pouco mais grave ou agudo, para não repetir igual.");
        ui::endProperties();
    }
}

// Junta do pé para o IK: vazio = automático (mostra qual foi achada).
void jointProperty(DrawContext& ctx, const GpuModel* model, const char* label, std::string& value, bool left) {
    ui::propertyRow(label, "Junta do pé (ou da canela, se o modelo não tiver pé). Automático procura "
                           "pelo nome: foot/pé/canela com left/.L/esquerdo.");
    std::string preview = value.empty() ? "Automático" : value;
    if (value.empty() && model) {
        const LimbChain chain = findLegChain(model->skeleton, "", left);
        preview = chain.valid() ? "Automático (" + model->skeleton.joints[static_cast<std::size_t>(chain.lower)].name + ")"
                                : "Automático (não achou)";
    }
    ImGui::PushID(label);
    if (ImGui::BeginCombo("##junta", preview.c_str())) {
        if (ImGui::Selectable("Automático", value.empty())) {
            ctx.editor.execute("Mudar pé do IK", [&] { value.clear(); });
        }
        if (model) {
            for (const Joint& joint : model->skeleton.joints) {
                if (ImGui::Selectable(joint.name.c_str(), joint.name == value) && joint.name != value) {
                    const std::string name = joint.name;
                    ctx.editor.execute("Mudar pé do IK", [&] { value = name; });
                }
            }
        }
        ImGui::EndCombo();
    }
    ImGui::PopID();
}

void drawComponent(DrawContext& ctx, AnimatorComponent& c) {
    Editor& ed = ctx.editor;
    const MeshRendererComponent* renderer = ctx.entity.tryGet<MeshRendererComponent>();
    const GpuModel* model = renderer ? ed.assets().model(renderer->mesh) : nullptr;
    if (!model || model->skeleton.empty()) {
        ImGui::TextColored(theme::kWarning, "A malha desta entidade não tem esqueleto.");
        ImGui::TextDisabled("Use um modelo .glb/.gltf com skin e animações.");
    } else {
        ImGui::TextDisabled("%zu juntas, %zu clipes", model->skeleton.joints.size(), model->animations.size());
    }
    ImGui::SeparatorText("Máquina de estados");
    if (c.graph.enabled && !c.graph.states.empty()) {
        ImGui::TextColored(theme::kSuccess, "Ligada: %zu estados, %zu transições", c.graph.states.size(),
                           c.graph.transitions.size());
        if (const auto* state = ctx.entity.tryGet<AnimatorStateComponent>(); state && ed.scene().isPlaying()) {
            ImGui::TextDisabled("Agora: %s", state->node.c_str());
        }
    } else {
        ImGui::TextDisabled(c.graph.states.empty() ? "Não usada: o clipe vem das opções abaixo."
                                                   : "Desligada: o clipe vem das opções abaixo.");
    }
    if (ImGui::Button("Abrir janela Animação")) {
        ed.requestAnimationWindow();
    }
    ImGui::SetItemTooltip("Estados, transições, parâmetros e eventos (Janela → Animação).");
    const bool graphRules = c.graph.enabled && !c.graph.states.empty();
    if (graphRules) {
        ImGui::BeginDisabled();
    }
    ImGui::SeparatorText("Sem máquina de estados");
    if (ui::beginProperties("props")) {
        ui::checkboxProperty(ed, "Seguir personagem", c.followCharacter, "Ajustar animação",
                             "Escolhe parado/correr/pular/cair pelo personagem desta entidade "
                             "ou do pai.");
        if (c.followCharacter) {
            clipProperty(ctx, "Parado", c.idleClip, nullptr);
            clipProperty(ctx, "Correndo", c.runClip, "A velocidade do clipe acompanha a do personagem.");
            clipProperty(ctx, "Pulando", c.jumpClip, "Toca uma vez e segura a última pose.");
            clipProperty(ctx, "Caindo", c.fallClip, nullptr);
        } else {
            clipProperty(ctx, "Clipe", c.clip, "Mostrado também no editor (primeiro quadro).");
            ui::checkboxProperty(ed, "Repetir", c.loop, "Ajustar animação");
        }
        ui::endProperties();
    }
    if (graphRules) {
        ImGui::EndDisabled();
    }
    if (ui::beginProperties("geral")) {
        ui::floatProperty(ed, "Velocidade", c.speed, 0.01f, 0.0f, 10.0f, "Ajustar animação", "%.2f");
        ui::floatProperty(ed, "Transição", c.crossfade, 0.005f, 0.0f, 2.0f, "Ajustar animação", "%.2f s",
                          "Tempo de mistura ao trocar de clipe.");
        ui::endProperties();
    }
    ImGui::SeparatorText("IK de pés");
    if (ui::beginProperties("ik")) {
        ui::checkboxProperty(ed, "Pés no chão", c.footIK, "Ajustar animação",
                             "No chão, cada pé procura o chão embaixo dele e a perna dobra: degraus e rampas "
                             "sem pé flutuando ou entrando no piso. O corpo desce para o pé mais baixo.");
        if (c.footIK) {
            ui::floatProperty(ed, "Alcance", c.footIKMaxStep, 0.01f, 0.05f, 1.5f, "Ajustar animação", "%.2f m",
                              "Diferença de altura máxima que um pé acompanha.");
            jointProperty(ctx, model, "Pé esquerdo", c.leftFoot, true);
            jointProperty(ctx, model, "Pé direito", c.rightFoot, false);
        }
        ui::endProperties();
    }
}

// Atrito e quique: comuns aos colisores.
void surfaceProperties(Editor& ed, float& friction, float& restitution) {
    ui::sliderProperty(ed, "Atrito", friction, 0.0f, 1.5f, "Ajustar colisor", "%.2f",
                       "0 = gelo; 0,6 = madeira; acima de 1 = borracha.");
    ui::sliderProperty(ed, "Quique", restitution, 0.0f, 1.0f, "Ajustar colisor", "%.2f",
                       "0 = não quica; 1 = quica sem perder altura.");
}

void colliderHint(const Entity& entity) {
    if (!entity.has<RigidBodyComponent>() && !entity.has<CharacterControllerComponent>()) {
        ImGui::TextDisabled("Parte fixa do cenário. Adicione \"Corpo físico\" para cair e ser empurrado.");
    }
}

void drawComponent(DrawContext& ctx, BoxColliderComponent& c) {
    if (ui::beginProperties("props")) {
        ui::vec3Property(ctx.editor, "Tamanho", c.size, 0.01f, "Ajustar colisor");
        ui::vec3Property(ctx.editor, "Deslocamento", c.offset, 0.01f, "Ajustar colisor");
        surfaceProperties(ctx.editor, c.friction, c.restitution);
        ui::endProperties();
    }
    ImGui::TextDisabled("Em unidades locais: multiplicado pela escala e girado com a entidade.");
    colliderHint(ctx.entity);
}

void drawComponent(DrawContext& ctx, SphereColliderComponent& c) {
    if (ui::beginProperties("props")) {
        ui::floatProperty(ctx.editor, "Raio", c.radius, 0.005f, 0.01f, 100.0f, "Ajustar colisor", "%.3f");
        ui::vec3Property(ctx.editor, "Deslocamento", c.offset, 0.01f, "Ajustar colisor");
        surfaceProperties(ctx.editor, c.friction, c.restitution);
        ui::endProperties();
    }
    ImGui::TextDisabled("O raio é multiplicado pela maior escala.");
    colliderHint(ctx.entity);
}

void drawComponent(DrawContext& ctx, CapsuleColliderComponent& c) {
    if (ui::beginProperties("props")) {
        ui::floatProperty(ctx.editor, "Raio", c.radius, 0.005f, 0.01f, 100.0f, "Ajustar colisor", "%.3f");
        ui::floatProperty(ctx.editor, "Altura", c.height, 0.01f, 0.02f, 200.0f, "Ajustar colisor", "%.2f m",
                          "Altura total, com as pontas arredondadas.");
        ui::vec3Property(ctx.editor, "Deslocamento", c.offset, 0.01f, "Ajustar colisor");
        if (!ctx.entity.has<CharacterControllerComponent>()) {
            surfaceProperties(ctx.editor, c.friction, c.restitution);
        }
        ui::endProperties();
    }
    if (ctx.entity.has<CharacterControllerComponent>()) {
        ImGui::TextDisabled("Corpo do personagem. Deslocamento Z = metade da altura deixa a origem nos pés.");
    } else {
        ImGui::TextDisabled("Em pé (eixo Z). Postes, troncos, barris.");
        colliderHint(ctx.entity);
    }
}

void drawComponent(DrawContext& ctx, RigidBodyComponent& c) {
    Editor& ed = ctx.editor;
    const Entity& e = ctx.entity;
    if (!e.has<BoxColliderComponent>() && !e.has<SphereColliderComponent>() && !e.has<CapsuleColliderComponent>()) {
        ImGui::TextColored(theme::kWarning, "Sem colisor: adicione um colisor caixa, esfera ou cápsula.");
    }
    if (ui::beginProperties("props")) {
        ui::propertyRow("Tipo", "Dinâmico cai e é empurrado. Cinemático segue a transformação e "
                                "empurra os outros (plataformas móveis). Estático não se move.");
        if (ImGui::BeginCombo("##tipo", bodyTypeLabel(c.type))) {
            for (const BodyType type : {BodyType::Dynamic, BodyType::Kinematic, BodyType::Static}) {
                if (ImGui::Selectable(bodyTypeLabel(type), type == c.type) && type != c.type) {
                    ed.execute("Mudar tipo de corpo", [&] { c.type = type; });
                }
            }
            ImGui::EndCombo();
        }
        if (c.type == BodyType::Dynamic) {
            ui::floatProperty(ed, "Massa", c.mass, 0.1f, 0.01f, 100000.0f, "Ajustar corpo", "%.1f kg",
                              "O personagem tem 70 kg: objetos bem mais pesados quase não se movem.");
            ui::floatProperty(ed, "Escala da gravidade", c.gravityScale, 0.01f, -10.0f, 10.0f, "Ajustar corpo", "%.2f");
            ui::floatProperty(ed, "Amortecimento", c.linearDamping, 0.01f, 0.0f, 1.0f, "Ajustar corpo", "%.2f",
                              "Freio no movimento (como ar ou água).");
            ui::floatProperty(ed, "Amort. de giro", c.angularDamping, 0.01f, 0.0f, 1.0f, "Ajustar corpo", "%.2f");
            ui::checkboxProperty(ed, "Sem rotação", c.lockRotation, "Ajustar corpo",
                                 "Não gira: caixas que só deslizam quando empurradas.");
            ui::checkboxProperty(ed, "Travar profundidade", c.lockDepth, "Ajustar corpo",
                                 "Fica no plano X/Z: não anda em Y nem tomba para os lados. "
                                 "Para quebra-cabeças de vista lateral.");
            ui::checkboxProperty(ed, "Rápido (bala)", c.bullet, "Ajustar corpo",
                                 "Para objetos pequenos e rápidos não atravessarem paredes finas.");
        }
        ui::endProperties();
    }
}

void drawComponent(DrawContext& ctx, CharacterControllerComponent& c) {
    Editor& ed = ctx.editor;
    if (ctx.entity.has<PawnComponent>()) {
        ImGui::TextDisabled("Character: quem manda é o Controller que possui este Pawn.");
    } else if (ui::beginProperties("props")) {
        ui::checkboxProperty(ed, "Jogador", c.playerControlled, "Ajustar personagem",
                             "Recebe os comandos do teclado/controle (relativos à câmera). Para usar "
                             "Controllers e o GameMode, acrescente um Pawn.");
        ui::endProperties();
    }
    if (const auto* state = ctx.entity.tryGet<CharacterStateComponent>()) {
        ImGui::TextDisabled("Agora: %s, %.1f m/s%s", movementModeKey(state->mode),
                            glm::length(glm::vec2(state->velocity)), state->grounded ? ", no chão" : "");
    }
    if (!ctx.entity.has<CapsuleColliderComponent>()) {
        ImGui::TextDisabled("Sem \"Colisor cápsula\": usa uma de 0,3 x 1,7 m com a origem nos pés.");
    }
    ImGui::SeparatorText("Movimento");
    if (ui::beginProperties("movimento")) {
        ui::floatProperty(ed, "Velocidade", c.runSpeed, 0.05f, 0.0f, 50.0f, "Ajustar personagem", "%.2f m/s");
        ui::floatProperty(ed, "Correndo", c.sprintSpeed, 0.05f, 0.0f, 80.0f, "Ajustar personagem", "%.2f m/s",
                          "Velocidade com o comando de correr (ação \"correr\" do controlador do jogador).");
        ui::floatProperty(ed, "Acel. no chão", c.groundAcceleration, 0.5f, 0.0f, 500.0f, "Ajustar personagem", "%.1f");
        ui::floatProperty(ed, "Frenagem", c.groundDeceleration, 0.5f, 0.0f, 500.0f, "Ajustar personagem", "%.1f",
                          "Desaceleração no chão quando ninguém manda andar.");
        ui::floatProperty(ed, "Acel. no ar", c.airAcceleration, 0.5f, 0.0f, 500.0f, "Ajustar personagem", "%.1f");
        ui::floatProperty(ed, "Rampa máxima", c.maxSlope, 0.5f, 0.0f, 89.0f, "Ajustar personagem", "%.0f°",
                          "Rampas até esta inclinação são chão; mais íngremes são parede.");
        ui::floatProperty(ed, "Degrau", c.stepHeight, 0.01f, 0.0f, 2.0f, "Ajustar personagem", "%.2f m",
                          "Sobe degraus até esta altura sem pular.");
        ui::floatProperty(ed, "Massa", c.mass, 0.5f, 1.0f, 10000.0f, "Ajustar personagem", "%.0f kg",
                          "Força para empurrar objetos e peso sobre eles.");
        ui::checkboxProperty(ed, "Virar ao andar", c.faceMovement, "Ajustar personagem",
                             "Gira a entidade (em Z) para onde anda. Modelos olham para -Y na rotação 0.");
        if (c.faceMovement) {
            ui::floatProperty(ed, "Giro", c.turnSpeed, 5.0f, 10.0f, 5000.0f, "Ajustar personagem", "%.0f°/s");
        }
        ui::endProperties();
    }
    ImGui::SeparatorText("Pulo");
    if (ui::beginProperties("pulo")) {
        ui::floatProperty(ed, "Força", c.jumpSpeed, 0.05f, 0.0f, 100.0f, "Ajustar personagem", "%.2f m/s");
        ui::floatProperty(ed, "Gravidade", c.gravity, 0.1f, 0.0f, 200.0f, "Ajustar personagem", "%.1f m/s²");
        ui::floatProperty(ed, "Queda máxima", c.maxFallSpeed, 0.1f, 0.0f, 200.0f, "Ajustar personagem", "%.1f m/s");
        ui::floatProperty(ed, "Corte do pulo", c.jumpCutMultiplier, 0.02f, 1.0f, 10.0f, "Ajustar personagem", "x%.2f",
                          "Gravidade extra ao soltar o botão: pulos curtos com toques rápidos.");
        ui::floatProperty(ed, "Coyote time", c.coyoteTime, 0.005f, 0.0f, 1.0f, "Ajustar personagem", "%.3f s",
                          "Tempo em que ainda dá para pular depois de sair da borda.");
        ui::floatProperty(ed, "Buffer de pulo", c.jumpBufferTime, 0.005f, 0.0f, 1.0f, "Ajustar personagem", "%.3f s",
                          "Um pulo apertado pouco antes de tocar o chão ainda vale.");
        ui::floatProperty(ed, "Altura de morte", c.killZ, 0.1f, -1000.0f, 1000.0f, "Ajustar personagem", "%.1f m",
                          "Abaixo desta altura (Z) o personagem volta ao ponto inicial.");
        ui::endProperties();
    }
}

// ---- Gameplay framework ----------------------------------------------------
template <class E, std::size_t N>
void enumProperty(Editor& ed, const char* label, E& value, const E (&options)[N], const char* (*labelOf)(E),
                  const char* undo, const char* tooltip = nullptr) {
    ui::propertyRow(label, tooltip);
    ImGui::PushID(label);
    if (ImGui::BeginCombo("##v", labelOf(value))) {
        for (const E option : options) {
            if (ImGui::Selectable(labelOf(option), option == value) && option != value) {
                ed.execute(undo, [&] { value = option; });
            }
        }
        ImGui::EndCombo();
    }
    ImGui::PopID();
}

// Escolhe uma ação do mapa de controles do projeto (ou digita outro nome).
void actionProperty(Editor& ed, const char* label, std::string& value) {
    ui::propertyRow(label);
    ImGui::PushID(label);
    const InputMap& map = ed.inputMap();
    const InputAction* current = map.find(value);
    const std::string preview = current ? value : value + " (não existe no projeto)";
    if (ImGui::BeginCombo("##v", preview.c_str())) {
        for (const InputAction& action : map.actions) {
            const std::string text = std::format("{} ({})", action.name, action.label);
            if (ImGui::Selectable(text.c_str(), action.name == value) && action.name != value) {
                const std::string name = action.name;
                ed.execute("Mudar ação do controlador", [&] { value = name; });
            }
        }
        ImGui::EndCombo();
    }
    ImGui::PopID();
}

std::string entityLabel(Scene& scene, UUID id, const char* none) {
    const Entity e = scene.findById(id);
    return e ? e.name() : std::string(none);
}

void drawComponent(DrawContext& ctx, ActorComponent& c) {
    Editor& ed = ctx.editor;
    const ActorTypeRegistry& types = ed.scene().actorTypes();
    if (ui::beginProperties("props")) {
        ui::propertyRow("Tipo", "A \"classe\" do Actor: diz o comportamento em C++ que ele recebe no jogo. "
                                "Trocar aqui não acrescenta componentes (crie pelo menu Criar para isso).");
        const ActorType* type = types.find(c.type);
        const std::string preview = type ? type->label + " (" + c.type + ")" : c.type + " (não registrado)";
        if (ImGui::BeginCombo("##tipo", preview.c_str())) {
            for (const std::string& name : types.names()) {
                const ActorType* candidate = types.find(name);
                const std::string text = candidate->label + " (" + name + ")";
                if (ImGui::Selectable(text.c_str(), name == c.type) && name != c.type) {
                    ed.execute("Mudar tipo de Actor", [&] { c.type = name; });
                }
            }
            ImGui::EndCombo();
        }
        ui::checkboxProperty(ed, "Tick", c.tick, "Ajustar Actor", "tick(dt) a cada quadro.");
        ui::checkboxProperty(ed, "Tick fixo", c.fixedTick, "Ajustar Actor", "fixedTick(dt) a cada passo fixo (60 Hz).");
        ui::checkboxProperty(ed, "Tick tardio", c.lateTick, "Ajustar Actor", "lateTick(dt) depois da física.");
        ui::endProperties();
    }
    if (!types.find(c.type)) {
        ImGui::TextColored(theme::kWarning, "Tipo não registrado neste executável: roda sem comportamento.");
    }
    if (const auto* state = ctx.entity.tryGet<ActorStateComponent>()) {
        const GameWorld* world = ed.scene().world();
        const bool hasBehavior = world && world->behavior(Actor::of(ed.scene(), ctx.entity));
        ImGui::TextDisabled("Agora: %s%s", state->ended ? "terminou" : state->begun ? "em jogo" : "entrando",
                            hasBehavior ? ", com comportamento" : ", sem comportamento em C++");
    }
}

void drawComponent(DrawContext& ctx, PawnComponent& c) {
    Editor& ed = ctx.editor;
    if (ui::beginProperties("props")) {
        enumProperty(ed, "Possuir sozinho", c.autoPossess, {AutoPossess::Disabled, AutoPossess::Player, AutoPossess::AI},
                     autoPossessLabel, "Ajustar Pawn",
                     "Jogador: o controlador do jogador possui este Pawn no início (o GameMode cria um se "
                     "precisar). IA: ganha um controlador de IA próprio.");
        enumProperty(ed, "Aceita", c.accept, {PawnControllers::Any, PawnControllers::Player, PawnControllers::AI},
                     pawnControllersLabel, "Ajustar Pawn", "Que tipo de controlador pode possuir este Pawn.");
        ui::endProperties();
    }
    if (!ctx.entity.has<CharacterControllerComponent>()) {
        ImGui::TextDisabled("Sem \"Personagem\": recebe comandos, mas quem move é um script ou comportamento.");
    }
    if (const auto* state = ctx.entity.tryGet<PawnStateComponent>()) {
        ImGui::TextDisabled("Controlado por: %s", entityLabel(ed.scene(), state->controller, "(ninguém)").c_str());
    }
}

void drawComponent(DrawContext& ctx, ControllerComponent& c) {
    Editor& ed = ctx.editor;
    Scene& scene = ed.scene();
    if (ui::beginProperties("props")) {
        enumProperty(ed, "Tipo", c.kind, {ControllerKind::Player, ControllerKind::AI}, controllerKindLabel,
                     "Ajustar controlador", "Jogador lê os controles do projeto; IA recebe comandos do código.");
        ui::propertyRow("Possuir no início", "Pawn possuído quando o jogo começa. Vazio: o GameMode escolhe "
                                             "(jogador) ou fica sem (IA).");
        if (ImGui::BeginCombo("##pawn", entityLabel(scene, c.pawn, "(automático)").c_str())) {
            if (ImGui::Selectable("(automático)", c.pawn.isNull())) {
                ed.execute("Mudar Pawn do controlador", [&] { c.pawn = UUID::null(); });
            }
            for (const entt::entity handle : scene.entities()) {
                Entity candidate = scene.wrap(handle);
                if (!candidate.has<PawnComponent>()) {
                    continue;
                }
                ImGui::PushID(static_cast<int>(entt::to_integral(handle)));
                if (ImGui::Selectable(candidate.name().c_str(), candidate.id() == c.pawn)) {
                    const UUID id = candidate.id();
                    ed.execute("Mudar Pawn do controlador", [&] { c.pawn = id; });
                }
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        if (c.kind == ControllerKind::Player) {
            ui::checkboxProperty(ed, "Câmera segue", c.followCamera, "Ajustar controlador",
                                 "A câmera principal passa a seguir o Pawn possuído (se seguia o anterior, "
                                 "um início do jogador ou nada).");
        }
        ui::endProperties();
    }
    if (c.kind == ControllerKind::Player) {
        ImGui::SeparatorText("Ações (Janela > Controles do jogo)");
        if (ui::beginProperties("acoes")) {
            actionProperty(ed, "Direita", c.actions.right);
            actionProperty(ed, "Esquerda", c.actions.left);
            actionProperty(ed, "Frente", c.actions.forward);
            actionProperty(ed, "Trás", c.actions.back);
            actionProperty(ed, "Pular", c.actions.jump);
            actionProperty(ed, "Correr", c.actions.sprint);
            actionProperty(ed, "Interagir", c.actions.interact);
            ui::endProperties();
        }
    }
    if (const auto* state = ctx.entity.tryGet<ControllerStateComponent>()) {
        ImGui::TextDisabled("Possui: %s", entityLabel(scene, state->pawn, "(nada)").c_str());
    }
}

void drawComponent(DrawContext& ctx, PlayerStartComponent& c) {
    Editor& ed = ctx.editor;
    if (ui::beginProperties("props")) {
        ui::checkboxProperty(ed, "Ativo", c.enabled, "Ajustar início do jogador");
        ui::textProperty(ed, "Marca", c.tag, "Ajustar início do jogador");
        ImGui::SetItemTooltip("O GameMode da cena pode pedir um início com esta marca (vazio = qualquer).");
        ui::endProperties();
    }
    ImGui::TextDisabled("O Pawn padrão nasce com os pés aqui, virado para a rotação Z.");
}

// Enquadramento de uma tomada (câmera ou zona).
void framingProperties(Editor& ed, CameraFraming& f, bool follow, const char* undo) {
    if (follow) {
        ui::floatProperty(ed, "Distância", f.distance, 0.05f, 0.5f, 200.0f, undo, "%.2f m",
                          "Da câmera até o ponto mirado. Mais longe = personagem pequeno no cenário.");
    }
    ui::sliderProperty(ed, "Direção", f.yaw, -180.0f, 180.0f, undo, "%.0f°",
                       "0° = vista lateral (olhando para +Y). Gire para ângulos diagonais.");
    if (follow) {
        ui::sliderProperty(ed, "Inclinação", f.pitch, -60.0f, 85.0f, undo, "%.0f°",
                           "Positivo = olha de cima. Ângulos baixos dão escala e opressão.");
    }
    ui::sliderProperty(ed, "Campo de visão", f.fov, 10.0f, 100.0f, undo, "%.0f°",
                       "Menor = teleobjetiva (achata a profundidade); maior = grande angular.");
    ui::floatProperty(ed, "Mirar acima", f.aimHeight, 0.02f, -10.0f, 20.0f, undo, "%.2f m",
                      "Altura do ponto mirado acima dos pés do alvo.");
    if (follow) {
        ui::vec2Property(ed, "Composição", f.offset, 0.02f, undo);
        ImGui::SetItemTooltip("Desloca a câmera (m): X para a direita deixa o alvo à esquerda da tela.");
        ui::sliderProperty(ed, "Acompanhar fundo", f.depthFollow, 0.0f, 1.0f, undo, "%.2f",
                           "Quanto a câmera anda junto quando o alvo entra na cena. 0 = parada "
                           "(o personagem diminui ao se afastar); 1 = acompanha tudo.");
        ui::sliderProperty(ed, "Mira no alvo", f.aimInfluence, 0.0f, 1.0f, undo, "%.2f",
                           "Quanto a câmera gira para olhar o alvo. 0 = ângulo fixo.");
    }
    ui::floatProperty(ed, "Antecipação", f.lookAhead, 0.05f, 0.0f, 20.0f, undo, "%.2f m",
                      "Quanto a câmera se adianta para o lado em que o alvo corre.");
}

void drawComponent(DrawContext& ctx, CameraComponent& c) {
    Editor& ed = ctx.editor;
    Scene& scene = ed.scene();
    constexpr const char* kUndo = "Ajustar câmera";
    if (ui::beginProperties("props")) {
        ui::propertyRow("Alvo", "Entidade que a câmera segue.");
        Entity target = scene.findById(c.target);
        if (ImGui::BeginCombo("##alvo", target ? target.name().c_str() : "(nenhum)")) {
            if (ImGui::Selectable("(nenhum)", !target)) {
                ed.execute("Mudar alvo da câmera", [&] { c.target = UUID::null(); });
            }
            for (entt::entity handle : scene.entities()) {
                Entity candidate = scene.wrap(handle);
                if (candidate == ctx.entity) {
                    continue;
                }
                ImGui::PushID(static_cast<int>(entt::to_integral(handle)));
                if (ImGui::Selectable(candidate.name().c_str(), candidate == target)) {
                    const UUID id = candidate.id();
                    ed.execute("Mudar alvo da câmera", [&] { c.target = id; });
                }
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        ui::checkboxProperty(ed, "Principal", c.primary, kUndo, "A primeira câmera principal da cena é usada no jogo.");
        ui::endProperties();
    }
    ImGui::SeparatorText("Enquadramento");
    if (ui::beginProperties("enquadramento")) {
        framingProperties(ed, c.framing, true, kUndo);
        ui::endProperties();
    }
    ImGui::TextDisabled("Vale fora das zonas de câmera.");
    CameraFollow& f = c.follow;
    ImGui::SeparatorText("Seguimento");
    if (ui::beginProperties("seguimento")) {
        ui::vec2Property(ed, "Zona morta", f.deadZone, 0.02f, kUndo);
        ImGui::SetItemTooltip("Metros (lado, altura) em que o alvo anda sem a câmera mexer.");
        ui::floatProperty(ed, "Resposta lateral", f.lateralSharpness, 0.05f, 0.1f, 50.0f, kUndo, "%.2f",
                          "Maior = segue mais rígido.");
        ui::floatProperty(ed, "Resposta vertical", f.verticalSharpness, 0.05f, 0.1f, 50.0f, kUndo, "%.2f",
                          "No ar, a câmera só sobe se o alvo sair da zona morta: pulos não sacodem.");
        ui::floatProperty(ed, "Resposta fundo", f.depthSharpness, 0.05f, 0.1f, 50.0f, kUndo, "%.2f");
        ui::floatProperty(ed, "Resposta giro", f.rotationSharpness, 0.05f, 0.1f, 50.0f, kUndo, "%.2f");
        ui::floatProperty(ed, "Resp. antecipação", f.lookAheadSharpness, 0.05f, 0.1f, 50.0f, kUndo, "%.2f");
        ui::endProperties();
    }
    ImGui::SeparatorText("Lente");
    if (ui::beginProperties("lente")) {
        ui::sliderProperty(ed, "Câmera na mão", f.handheld, 0.0f, 3.0f, kUndo, "%.2f°",
                           "Balanço sutil, como alguém segurando a câmera. 0 = tripé.");
        ui::sliderProperty(ed, "Ritmo do balanço", f.handheldSpeed, 0.05f, 2.0f, kUndo, "%.2f Hz");
        ui::sliderProperty(ed, "Inclinação lateral", f.roll, -30.0f, 30.0f, kUndo, "%.1f°",
                           "Ângulo holandês: tensão e desconforto.");
        ui::floatProperty(ed, "Corte perto", f.nearZ, 0.01f, 0.01f, 10.0f, kUndo, "%.2f m");
        ui::floatProperty(ed, "Corte longe", f.farZ, 1.0f, 10.0f, 10000.0f, kUndo, "%.0f m");
        ui::endProperties();
    }
    ImGui::SeparatorText("Cenário no caminho");
    if (ui::beginProperties("cenario")) {
        ui::checkboxProperty(ed, "Não atravessar paredes", f.avoidWalls, kUndo,
                             "Com um colisor parado entre o alvo e a câmera, ela chega mais perto do alvo.");
        if (f.avoidWalls) {
            ui::floatProperty(ed, "Folga da parede", f.wallRadius, 0.01f, 0.05f, 2.0f, kUndo, "%.2f m");
        }
        ui::checkboxProperty(ed, "Esmaecer o que tapa", f.fadeOccluders, kUndo,
                             "Objetos entre a câmera e o alvo ficam vazados para o jogador continuar visível.");
        ui::endProperties();
    }
}

void drawComponent(DrawContext& ctx, CameraZoneComponent& c) {
    Editor& ed = ctx.editor;
    constexpr const char* kUndo = "Ajustar zona de câmera";
    if (ui::beginProperties("props")) {
        ui::vec3Property(ed, "Tamanho", c.size, 0.05f, kUndo);
        float priority = static_cast<float>(c.priority);
        if (ui::floatProperty(ed, "Prioridade", priority, 0.05f, -100.0f, 100.0f, kUndo, "%.0f",
                              "Com zonas sobrepostas, vale a de maior prioridade.")) {
            c.priority = static_cast<int>(std::lround(priority));
        }
        ui::floatProperty(ed, "Mistura", c.blendTime, 0.01f, 0.0f, 10.0f, kUndo, "%.2f s",
                          "Tempo da transição suave ao entrar (e ao sair) da zona. 0 = corte seco.");
        ui::propertyRow("Modo", "Seguir: acompanha o alvo. Fixa: parada num ponto, só gira. "
                                "Trilho: corre numa curva, como um carrinho de filmagem.");
        if (ImGui::BeginCombo("##modo", cameraModeLabel(c.mode))) {
            for (const CameraMode mode : {CameraMode::Follow, CameraMode::Fixed, CameraMode::Rail}) {
                if (ImGui::Selectable(cameraModeLabel(mode), mode == c.mode) && mode != c.mode) {
                    ed.execute("Mudar modo da zona", [&] { c.mode = mode; });
                }
            }
            ImGui::EndCombo();
        }
        ui::checkboxProperty(ed, "Só por script", c.scriptOnly, kUndo,
                         "A caixa não ativa a zona: ela só vale quando um script chama camera.shot(zona). "
                         "Bom para tomadas de cena (uma porta abrindo, um chefe chegando).");
        if (c.mode == CameraMode::Fixed) {
            ui::vec3Property(ed, "Posição da câmera", c.fixedPosition, 0.05f, kUndo);
        } else if (c.mode == CameraMode::Rail) {
            std::optional<std::size_t> remove;
            for (std::size_t i = 0; i < c.railPoints.size(); ++i) {
                ImGui::PushID(static_cast<int>(i));
                ui::vec3Property(ed, std::format("Ponto {}", i + 1).c_str(), c.railPoints[i], 0.05f, kUndo);
                if (c.railPoints.size() > 2 && ImGui::BeginPopupContextItem("ponto")) {
                    if (ImGui::MenuItem("Remover ponto")) {
                        remove = i;
                    }
                    ImGui::EndPopup();
                }
                ImGui::PopID();
            }
            if (remove) {
                ed.execute("Remover ponto do trilho", [&] {
                    c.railPoints.erase(c.railPoints.begin() + static_cast<std::ptrdiff_t>(*remove));
                });
            }
        }
        ui::endProperties();
    }
    if (c.mode == CameraMode::Rail) {
        if (ImGui::Button("+ Ponto no fim")) {
            ed.execute("Adicionar ponto ao trilho", [&] {
                // Continua na direção do último trecho (ou para a direita, com um ponto só).
                const glm::vec3 last = c.railPoints.empty() ? glm::vec3(0.0f, -8.0f, 2.5f) : c.railPoints.back();
                const glm::vec3 step = c.railPoints.size() >= 2 ? last - c.railPoints[c.railPoints.size() - 2]
                                                                : glm::vec3(4.0f, 0.0f, 0.0f);
                c.railPoints.push_back(last + step);
            });
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(c.railPoints.size() <= 2);
        if (ImGui::Button("Remover o último")) {
            ed.execute("Remover ponto do trilho", [&] { c.railPoints.pop_back(); });
        }
        ImGui::EndDisabled();
        ImGui::TextDisabled("A curva passa por todos os pontos. Arraste-os na cena (Shift: só na\n"
                            "horizontal); botão direito num ponto da lista para removê-lo.");
    } else if (c.mode == CameraMode::Fixed) {
        ImGui::TextDisabled("Ponto local à zona (gira com ela). Arraste-o na cena.");
    }
    ImGui::SeparatorText("Enquadramento");
    if (ui::beginProperties("enquadramento")) {
        framingProperties(ed, c.framing, c.mode == CameraMode::Follow, kUndo);
        ui::endProperties();
    }
}

void drawComponent(DrawContext& ctx, TriggerComponent& c) {
    Editor& ed = ctx.editor;
    constexpr const char* kUndo = "Ajustar gatilho";
    if (ui::beginProperties("props")) {
        ui::vec3Property(ed, "Tamanho", c.size, 0.05f, kUndo);
        ui::vec3Property(ed, "Deslocamento", c.offset, 0.05f, kUndo);
        ui::propertyRow("Dispara com", "Quem faz o gatilho disparar ao entrar na caixa.");
        if (ImGui::BeginCombo("##alvo", triggerTargetLabel(c.target))) {
            for (const TriggerTarget target :
                 {TriggerTarget::Player, TriggerTarget::Characters, TriggerTarget::Anything}) {
                if (ImGui::Selectable(triggerTargetLabel(target), target == c.target) && target != c.target) {
                    ed.execute("Mudar alvo do gatilho", [&] { c.target = target; });
                }
            }
            ImGui::EndCombo();
        }
        ui::checkboxProperty(ed, "Só uma vez", c.once, kUndo,
                             "Dispara só na primeira entrada: cenas, pontos de controle, armadilhas de um uso.");
        ui::endProperties();
    }
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextDisabled("Caixa invisível: não bloqueia nada. No script da entidade, onEnter(outro) e "
                        "onExit(outro). Quem entra recebe onTriggerEnter(gatilho).");
    if (!ctx.entity.has<ScriptComponent>()) {
        ImGui::TextColored(ImVec4(0.95f, 0.75f, 0.35f, 1.0f), "Adicione um Script para reagir ao gatilho.");
    }
    ImGui::PopTextWrapPos();
}

void drawComponent(DrawContext& ctx, ReverbZoneComponent& c) {
    Editor& ed = ctx.editor;
    constexpr const char* kUndo = "Ajustar zona de reverberação";
    if (ui::beginProperties("props")) {
        ui::vec3Property(ed, "Tamanho", c.size, 0.1f, kUndo);
        ui::propertyRow("Lugar", "Pontos de partida; ajuste os valores abaixo à vontade.");
        if (ImGui::BeginCombo("##lugar", "Escolher...")) {
            for (const ReverbPreset& preset : reverbPresets()) {
                if (ImGui::Selectable(preset.label, preset.settings == c.reverb)) {
                    ed.execute("Escolher lugar da reverberação", [&] { c.reverb = preset.settings; });
                }
            }
            ImGui::EndCombo();
        }
        ui::sliderProperty(ed, "Tamanho do lugar", c.reverb.roomSize, 0.0f, 1.0f, kUndo, "%.2f",
                           "Quanto maior, mais longa a cauda do eco.");
        ui::sliderProperty(ed, "Amortecimento", c.reverb.damping, 0.0f, 1.0f, kUndo, "%.2f",
                           "Paredes macias engolem os agudos (1); pedra e metal não (0).");
        ui::sliderProperty(ed, "Nível", c.reverb.wet, 0.0f, 1.0f, kUndo, "%.2f", "Quanto do eco se ouve.");
        ui::sliderProperty(ed, "Abertura", c.reverb.width, 0.0f, 1.0f, kUndo, "%.2f",
                           "Largura estéreo do eco.");
        ui::floatProperty(ed, "Transição", c.fade, 0.05f, 0.0f, 50.0f, kUndo, "%.1f m",
                          "Distância, a partir da borda, em que o eco passa de fora para dentro.");
        ui::endProperties();
    }
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextDisabled("Vale onde está quem a câmera segue. Zonas uma dentro da outra: a menor ganha. "
                        "Música não recebe eco.");
    ImGui::PopTextWrapPos();
}

// Grade gravada no .izgi (lida de novo só quando o arquivo muda): para avisar quando o
// volume mudou depois de assado.
const probes::ProbeGrid* bakedGrid(Editor& ed, const std::string& data) {
    static std::string cachedKey;
    static std::optional<probes::ProbeGrid> cached;
    if (data.empty()) {
        return nullptr;
    }
    const std::filesystem::path path = ed.projectRoot() / std::filesystem::path(data);
    std::error_code ec;
    const auto time = std::filesystem::last_write_time(path, ec);
    const std::string key = path.string() + "@" + (ec ? std::string("?") : std::to_string(time.time_since_epoch().count()));
    if (key != cachedKey) {
        cachedKey = key;
        cached = ec ? std::nullopt : probes::load(path);
    }
    return cached ? &*cached : nullptr;
}

void drawComponent(DrawContext& ctx, LightProbeVolumeComponent& c) {
    Editor& ed = ctx.editor;
    constexpr const char* kUndo = "Ajustar luz indireta";
    if (ui::beginProperties("props")) {
        ui::vec3Property(ed, "Tamanho", c.size, 0.1f, kUndo);
        ui::floatProperty(ed, "Espaçamento", c.spacing, 0.05f, probes::kMinSpacing, 16.0f, kUndo, "%.2f m",
                          "Distância entre as sondas. Menor = mais detalhe na luz (e mais tempo para assar).");
        ui::propertyRow("Rebatidas", "Quantas vezes a luz rebate nas superfícies. 2 já ilumina bem interiores.");
        ImGui::SetNextItemWidth(-1.0f);
        ed.trackItem(kUndo, ImGui::SliderInt("##rebatidas", &c.bounces, 1, 4));
        ui::sliderProperty(ed, "Intensidade", c.intensity, 0.0f, 4.0f, kUndo, "%.2f",
                           "Multiplica a luz indireta assada (ajuste sem assar de novo).");
        ui::sliderProperty(ed, "Oclusão dos reflexos", c.specularOcclusion, 0.0f, 1.0f, kUndo, "%.2f",
                           "Escurece os reflexos do céu onde chega pouca luz indireta (interiores, cantos).");
        ui::endProperties();
    }
    const glm::vec3 center = ed.scene().worldPosition(ctx.entity.handle());
    const probes::ProbeGrid grid = probes::gridFor(center, c.size, c.spacing);
    ImGui::TextDisabled("%zu sondas (%d x %d x %d)", grid.count(), grid.counts.x, grid.counts.y, grid.counts.z);

    Editor::GiBakeStatus& status = ed.giBakeStatus();
    const bool mine = status.running && status.volume == ctx.entity.id();
    if (mine) {
        ImGui::ProgressBar(status.progress, ImVec2(-1.0f, 0.0f),
                           std::format("Rebatida {} de {}  {:.0f}%", status.bounce, status.bounces,
                                       status.progress * 100.0f).c_str());
        if (ImGui::Button("Cancelar", ImVec2(-1.0f, 0.0f))) {
            ed.cancelGiBake();
        }
    } else {
        ImGui::BeginDisabled(status.running || !ed.isEditing());
        if (ImGui::Button(c.data.empty() ? "Assar luz indireta" : "Assar de novo", ImVec2(-1.0f, 0.0f))) {
            ed.requestGiBake(ctx.entity.id());
        }
        ImGui::EndDisabled();
    }

    ImGui::PushTextWrapPos(0.0f);
    if (c.data.empty()) {
        ImGui::TextDisabled("Ainda não assada: dentro da caixa vale a luz do céu, como fora dela.");
    } else {
        const probes::ProbeGrid* baked = bakedGrid(ed, c.data);
        if (!baked) {
            ImGui::TextColored(ImVec4(0.95f, 0.75f, 0.35f, 1.0f), "Arquivo %s não encontrado: asse de novo.",
                               c.data.c_str());
        } else {
            ImGui::TextDisabled("Arquivo: %s", c.data.c_str());
            const bool moved = baked->counts != grid.counts || std::abs(baked->spacing - grid.spacing) > 1e-4f ||
                               glm::length(baked->origin - grid.origin) > 1e-3f;
            if (moved) {
                ImGui::TextColored(ImVec4(0.95f, 0.75f, 0.35f, 1.0f),
                                   "O volume mudou depois de assado: asse de novo para a luz acompanhar.");
            }
        }
    }
    ImGui::TextDisabled("Assar desenha a cena em volta de cada sonda. Personagens e objetos que se movem "
                        "não entram, mas recebem a luz. Mudou paredes ou luzes? Asse de novo.");
    ImGui::PopTextWrapPos();
}

bool hasCollider(const Entity& e) {
    return e.has<BoxColliderComponent>() || e.has<SphereColliderComponent>() || e.has<CapsuleColliderComponent>();
}

void drawComponent(DrawContext& ctx, JointComponent& c) {
    Editor& ed = ctx.editor;
    Scene& scene = ed.scene();
    constexpr const char* kUndo = "Ajustar junta";
    // O corpo preso é o da entidade ou o do pai mais próximo com colisor.
    Entity owner = ctx.entity;
    while (owner && !hasCollider(owner)) {
        owner = scene.wrap(scene.parentOf(owner.handle()));
    }
    if (!owner) {
        ImGui::TextColored(theme::kWarning, "Sem corpo: adicione um colisor e um corpo dinâmico.");
    } else if (owner != ctx.entity) {
        ImGui::TextDisabled("Prende o corpo de \"%s\".", owner.name().c_str());
    }
    if (ui::beginProperties("props")) {
        ui::propertyRow("Tipo", "Dobradiça gira num eixo (portas, alavancas, tábuas). Bola gira para todo lado "
                                "(correntes, pêndulos). Corda segura a distância. Solda gruda os dois.");
        if (ImGui::BeginCombo("##tipo", jointTypeLabel(c.type))) {
            for (const JointType type : {JointType::Hinge, JointType::Point, JointType::Distance, JointType::Fixed}) {
                if (ImGui::Selectable(jointTypeLabel(type), type == c.type) && type != c.type) {
                    ed.execute("Mudar tipo de junta", [&] { c.type = type; });
                }
            }
            ImGui::EndCombo();
        }
        ui::propertyRow("Presa em", "O outro corpo. Nenhum = preso no mundo (no lugar onde está).");
        Entity connected = scene.findById(c.connectedTo);
        if (ImGui::BeginCombo("##presa", connected ? connected.name().c_str() : "(mundo)")) {
            if (ImGui::Selectable("(mundo)", !connected)) {
                ed.execute("Prender junta no mundo", [&] { c.connectedTo = UUID::null(); });
            }
            for (entt::entity handle : scene.entities()) {
                Entity candidate = scene.wrap(handle);
                if (candidate == ctx.entity || candidate == owner || !hasCollider(candidate)) {
                    continue;
                }
                ImGui::PushID(static_cast<int>(entt::to_integral(handle)));
                if (ImGui::Selectable(candidate.name().c_str(), candidate == connected)) {
                    const UUID id = candidate.id();
                    ed.execute("Prender junta", [&] { c.connectedTo = id; });
                }
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        ui::vec3Property(ed, "Âncora", c.anchor, 0.02f, kUndo);
        ImGui::SetItemTooltip("Ponto da junta, local à entidade (gira e cresce com ela).");
        if (c.type == JointType::Distance) {
            ui::vec3Property(ed, "Outra ponta", c.connectedAnchor, 0.02f, kUndo);
            ImGui::SetItemTooltip(connected ? "Ponto local ao outro corpo."
                                            : "Onde a corda está presa no mundo, a partir da âncora.");
            ui::floatProperty(ed, "Comprimento", c.maxDistance, 0.02f, 0.0f, 1000.0f, kUndo, "%.2f m",
                              "Até onde a corda estica. 0 = a distância entre as pontas no começo do jogo.");
            ui::floatProperty(ed, "Mínimo", c.minDistance, 0.02f, 0.0f, 1000.0f, kUndo, "%.2f m",
                              "Até onde as pontas se aproximam (0 = corda frouxa; igual ao comprimento = barra).");
            ui::floatProperty(ed, "Elástico", c.spring, 0.05f, 0.0f, 30.0f, kUndo, "%.2f Hz",
                              "0 = corda firme. Acima de 0 estica e volta (bungee), em oscilações por segundo.");
        }
        if (c.type == JointType::Hinge) {
            ui::vec3Property(ed, "Eixo", c.axis, 0.02f, kUndo);
            ImGui::SetItemTooltip("Eixo local de giro. Y (0, 1, 0) gira no plano da tela, visto de lado.");
            ui::checkboxProperty(ed, "Limitar ângulo", c.limitAngle, kUndo,
                                 "Gira só entre o mínimo e o máximo (alavancas, portas que batem no batente).");
            if (c.limitAngle) {
                ui::floatProperty(ed, "Ângulo mínimo", c.minAngle, 0.5f, -180.0f, 0.0f, kUndo, "%.0f°");
                ui::floatProperty(ed, "Ângulo máximo", c.maxAngle, 0.5f, 0.0f, 180.0f, kUndo, "%.0f°");
            }
            ui::floatProperty(ed, "Atrito", c.friction, 0.5f, 0.0f, 100000.0f, kUndo, "%.0f N·m",
                              "Força que segura a dobradiça parada: alavancas que ficam onde foram deixadas.");
            ui::floatProperty(ed, "Motor: força", c.motorTorque, 1.0f, 0.0f, 1000000.0f, kUndo, "%.0f N·m",
                              "0 = sem motor. Com força, gira sozinha (moinhos, engrenagens, pontes levadiças).");
            if (c.motorTorque > 0.0f) {
                ui::floatProperty(ed, "Motor: velocidade", c.motorSpeed, 1.0f, -3600.0f, 3600.0f, kUndo, "%.0f°/s",
                                  "Velocidade de giro. 0 com força = trava no lugar.");
            }
        }
        ui::floatProperty(ed, "Arrebenta com", c.breakForce, 10.0f, 0.0f, 10000000.0f, kUndo, "%.0f N",
                          "Força que quebra a junta (0 = nunca). Uma caixa de 20 kg pendurada puxa ~400 N.");
        ui::checkboxProperty(ed, "Batem entre si", c.collideConnected, kUndo,
                             "Os dois corpos presos colidem um com o outro. Desligado, tábuas vizinhas "
                             "podem se encostar na dobradiça sem tremer.");
        ui::endProperties();
    }
    if (const auto* state = ctx.entity.tryGet<JointStateComponent>(); state && scene.isPlaying()) {
        if (state->broken) {
            ImGui::TextColored(theme::kWarning, "Arrebentou.");
        } else if (!state->active) {
            ImGui::TextColored(theme::kWarning, "Inativa: precisa de um corpo dinâmico de um dos lados.");
        } else if (c.type == JointType::Hinge) {
            ImGui::TextDisabled("Ângulo %.0f°  ·  força %.0f N", state->angle, state->force);
        } else if (c.type == JointType::Distance) {
            ImGui::TextDisabled("Distância %.2f m  ·  força %.0f N", state->distance, state->force);
        } else {
            ImGui::TextDisabled("Força %.0f N", state->force);
        }
    }
}

// "velocidade_max" -> "Velocidade max"
std::string prettyName(const std::string& name) {
    std::string out = name;
    std::replace(out.begin(), out.end(), '_', ' ');
    if (!out.empty() && out.front() >= 'a' && out.front() <= 'z') {
        out.front() = static_cast<char>(out.front() - 'a' + 'A');
    }
    return out;
}

void scriptFileProperty(DrawContext& ctx, ScriptComponent& c) {
    Editor& ed = ctx.editor;
    AssetManager& assets = ed.assets();
    ui::propertyRow("Arquivo", "Script Lua do projeto (pasta scripts/). Arraste um .lua do painel Assets.");
    const float button = ImGui::GetFrameHeight() * 1.25f;
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - (button + spacing) * 2.0f);
    const auto change = [&](const std::string& path) {
        ed.execute("Trocar script", [&] {
            c.path = path;
            c.properties.clear();
        });
    };
    if (ImGui::BeginCombo("##script", c.path.empty() ? "(nenhum)" : c.path.c_str(), ImGuiComboFlags_HeightLarge)) {
        if (ImGui::Selectable("(nenhum)", c.path.empty()) && !c.path.empty()) {
            change({});
        }
        if (assets.scriptFiles().empty()) {
            ImGui::TextDisabled("Nenhum .lua no projeto: use o botão +");
        }
        for (const std::string& name : assets.scriptFiles()) {
            if (ImGui::Selectable(name.c_str(), name == c.path) && name != c.path) {
                change(name);
            }
        }
        ImGui::EndCombo();
    }
    if (!c.path.empty()) {
        ImGui::SetItemTooltip("%s", c.path.c_str());
    }
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(ui::kAssetPayload)) {
            const std::string path(static_cast<const char*>(payload->Data));
            if (path.ends_with(".lua") && path != c.path) {
                change(path);
            }
        }
        ImGui::EndDragDropTarget();
    }
    ImGui::SameLine();
    if (ui::iconButton("##novo", ui::Icon::Plus, false, "Criar um script novo para esta entidade")) {
        const std::string created = ed.createScript(ctx.entity.name(), ctx.entity.has<TriggerComponent>());
        if (!created.empty()) {
            change(created);
            ed.openCode(ed.projectRoot() / std::filesystem::path(reinterpret_cast<const char8_t*>(created.c_str())));
        }
    }
    ImGui::SameLine();
    if (ui::iconButton("##editar", ui::Icon::Code, false, "Editar o script (janela Código)", !c.path.empty())) {
        ed.openCode(ed.projectRoot() / std::filesystem::path(reinterpret_cast<const char8_t*>(c.path.c_str())));
    }
}

// Uma propriedade declarada no script: o valor da entidade ou o padrão do script.
void scriptValueProperty(DrawContext& ctx, ScriptComponent& c, const ScriptInfo::Property& property) {
    Editor& ed = ctx.editor;
    const auto it = c.properties.find(property.name);
    const bool overridden = it != c.properties.end() && it->second.index() == property.value.index();
    const ScriptValue current = overridden ? it->second : property.value;
    const std::string label = prettyName(property.name);

    ImGui::PushID(property.name.c_str());
    ui::propertyRow(label.c_str(), overridden ? "Ajustado nesta entidade" : "Valor padrão do script");
    const float button = ImGui::GetFrameHeight();
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - button - ImGui::GetStyle().ItemSpacing.x);
    if (overridden) {
        ImGui::PushStyleColor(ImGuiCol_Text, theme::kAccent);
    }
    bool changed = false;
    ScriptValue next = current;
    if (const double* number = std::get_if<double>(&current)) {
        if (property.integer) {
            int value = static_cast<int>(*number);
            changed = ImGui::DragInt("##v", &value, 0.1f);
            next = static_cast<double>(value);
        } else {
            float value = static_cast<float>(*number);
            changed = ImGui::DragFloat("##v", &value, 0.01f, 0.0f, 0.0f, "%.3g");
            next = static_cast<double>(value);
        }
    } else if (const bool* flag = std::get_if<bool>(&current)) {
        bool value = *flag;
        changed = ImGui::Checkbox("##v", &value);
        next = value;
    } else {
        std::string value = std::get<std::string>(current);
        changed = ImGui::InputText("##v", &value);
        next = value;
    }
    if (overridden) {
        ImGui::PopStyleColor();
    }
    ed.trackItem("Ajustar script", changed);
    if (changed) {
        c.properties[property.name] = next;
    }
    ImGui::SameLine();
    if (overridden) {
        if (ImGui::Button("x", {button, 0})) {
            ed.execute("Voltar ao padrão", [&] { c.properties.erase(property.name); });
        }
        ImGui::SetItemTooltip("Voltar ao valor do script");
    } else {
        ImGui::Dummy({button, 0});
    }
    ImGui::PopID();
}

void drawComponent(DrawContext& ctx, ScriptComponent& c) {
    Editor& ed = ctx.editor;
    if (ui::beginProperties("arquivo")) {
        scriptFileProperty(ctx, c);
        ui::endProperties();
    }
    if (c.path.empty()) {
        ImGui::TextDisabled("Escolha um script ou crie um novo com +.");
        return;
    }
    const ScriptInfo& info = ed.scriptInfo(c.path);
    if (!info.error.empty()) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextColored(theme::kError, "%s", info.error.c_str());
        ImGui::PopTextWrapPos();
        if (const auto location = code::findErrorLocation(info.error)) {
            if (ImGui::IsItemHovered()) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                ImGui::SetTooltip("Clique para abrir na linha %d", location->line);
            }
            if (ImGui::IsItemClicked()) {
                ed.openCode(ed.projectRoot() / text::toPath(location->path), location->line);
            }
        }
        return;
    }
    if (info.properties.empty()) {
        ImGui::TextDisabled("Sem propriedades. Declare-as em \"properties = { ... }\".");
    } else {
        ImGui::SeparatorText("Propriedades");
        if (ui::beginProperties("propriedades")) {
            for (const ScriptInfo::Property& property : info.properties) {
                scriptValueProperty(ctx, c, property);
            }
            ui::endProperties();
        }
    }
    // Ajustes de propriedades que o script não tem mais.
    std::vector<std::string> stale;
    for (const auto& [name, value] : c.properties) {
        const bool known = std::any_of(info.properties.begin(), info.properties.end(),
                                       [&](const ScriptInfo::Property& p) { return p.name == name; });
        if (!known) {
            stale.push_back(name);
        }
    }
    if (!stale.empty()) {
        ImGui::TextDisabled("%zu ajuste(s) de propriedades que o script não tem mais.", stale.size());
        ImGui::SameLine();
        if (ImGui::SmallButton("Limpar")) {
            ed.execute("Limpar ajustes do script", [&] {
                for (const std::string& name : stale) {
                    c.properties.erase(name);
                }
            });
        }
    }
    if (!ed.isEditing()) {
        ImGui::TextDisabled("Mudanças aqui valem na próxima execução.");
    }
}

// ---------------------------------------------------------------------------
template <class T>
void componentSection(DrawContext& ctx) {
    Entity entity = ctx.entity;
    if (!entity.has<T>()) {
        return;
    }
    constexpr bool removable = !std::is_same_v<T, TransformComponent>;

    ImGui::PushID(T::kKey);
    ImGui::Spacing();
    const bool open = ImGui::CollapsingHeader(T::kLabel, ImGuiTreeNodeFlags_DefaultOpen |
                                                             ImGuiTreeNodeFlags_AllowOverlap);
    bool remove = false;
    if constexpr (removable) {
        const float size = ImGui::GetFrameHeight();
        ImGui::SameLine(ImGui::GetContentRegionMax().x - size * 0.9f);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{0, 0, 0, 0});
        if (ImGui::Button("...", {size * 0.9f, 0})) {
            ImGui::OpenPopup("opcoes");
        }
        ImGui::PopStyleColor();
        ImGui::SetItemTooltip("Opções do componente");
        if (ImGui::BeginPopup("opcoes")) {
            remove = ImGui::MenuItem("Remover componente");
            ImGui::EndPopup();
        }
    }
    if (open) {
        ImGui::Indent(ImGui::GetStyle().IndentSpacing * 0.3f);
        drawComponent(ctx, entity.get<T>());
        ImGui::Unindent(ImGui::GetStyle().IndentSpacing * 0.3f);
    }
    ImGui::PopID();

    if (remove) {
        ctx.editor.execute(std::string("Remover ") + T::kLabel, [&] { entity.remove<T>(); });
    }
}

template <class... T>
void drawAllComponents(DrawContext& ctx, TypeList<T...>) {
    (componentSection<T>(ctx), ...);
}

template <class... T>
void addComponentMenu(Editor& editor, Entity entity, TypeList<T...>) {
    bool any = false;
    (
        [&] {
            if (!entity.has<T>()) {
                any = true;
                if (ImGui::MenuItem(T::kLabel)) {
                    editor.execute(std::string("Adicionar ") + T::kLabel, [&] { entity.add<T>(); });
                }
            }
        }(),
        ...);
    if (!any) {
        ImGui::TextDisabled("Todos os componentes já foram adicionados");
    }
}

} // namespace

// ---------------------------------------------------------------------------
// Partes do inspetor usadas pelas janelas de gameplay (os mesmos widgets, com desfazer)
// ---------------------------------------------------------------------------
namespace inspector {

namespace {
template <class... T>
bool drawByKey(DrawContext& ctx, std::string_view key, TypeList<T...>) {
    bool drawn = false;
    (
        [&] {
            if (!drawn && key == T::kKey && ctx.entity.has<T>()) {
                ImGui::PushID(T::kKey);
                izi::editor::drawComponent(ctx, ctx.entity.get<T>());
                ImGui::PopID();
                drawn = true;
            }
        }(),
        ...);
    return drawn;
}
} // namespace

bool drawComponent(Editor& editor, Entity entity, std::string_view key) {
    if (!entity) {
        return false;
    }
    DrawContext ctx{editor, entity};
    return drawByKey(ctx, key, SerializableComponents{});
}

void actionProperty(Editor& editor, const char* label, std::string& value) {
    izi::editor::actionProperty(editor, label, value);
}

void framingProperties(Editor& editor, CameraFraming& framing, bool follow, const char* undoLabel) {
    izi::editor::framingProperties(editor, framing, follow, undoLabel);
}

} // namespace inspector

namespace {

// Faixa de instância de prefab: de onde veio, o que mudou e os botões Aplicar/Reverter/Desligar.
void drawPrefabLink(Editor& editor, Entity entity) {
    Entity root = SceneSerializer::prefabRoot(editor.scene(), entity);
    if (!root) {
        return;
    }
    const std::string path = root.get<PrefabLinkComponent>().path;
    ImGui::Spacing();
    ImGui::TextColored(theme::kPrefab, "Prefab");
    ImGui::SameLine();
    ImGui::TextUnformatted(path.c_str());
    if (root != entity) {
        ImGui::SameLine();
        ImGui::TextDisabled("(parte de %s)", root.name().c_str());
    }
    const auto changes = editor.prefabChanges(root);
    const bool editing = editor.mode() == Mode::Edit;
    if (!changes) {
        ImGui::TextColored(theme::kWarning, "Arquivo do prefab não encontrado");
    } else if (changes->empty()) {
        ImGui::TextDisabled("Igual ao prefab (menos posição e rotação)");
    } else {
        ImGui::TextDisabled("%zu alteração(ões) só nesta cópia", changes->size());
        if (ImGui::BeginItemTooltip()) {
            const std::size_t shown = std::min<std::size_t>(changes->size(), 20);
            for (std::size_t i = 0; i < shown; ++i) {
                ImGui::BulletText("%s", (*changes)[i].c_str());
            }
            if (shown < changes->size()) {
                ImGui::TextDisabled("... e mais %zu", changes->size() - shown);
            }
            ImGui::EndTooltip();
        }
    }
    ImGui::BeginDisabled(!editing);
    if (ImGui::SmallButton("Aplicar")) {
        editor.applyPrefab(root);
    }
    ImGui::SetItemTooltip("Grava esta cópia no prefab: as outras cópias acompanham");
    ImGui::SameLine();
    ImGui::BeginDisabled(!changes || changes->empty());
    if (ImGui::SmallButton("Reverter")) {
        editor.revertPrefab(root);
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Desfaz o que esta cópia mudou (posição e rotação ficam)");
    ImGui::SameLine();
    if (ImGui::SmallButton("Desligar")) {
        editor.unlinkPrefab(root);
    }
    ImGui::SetItemTooltip("Vira entidades comuns: deixa de acompanhar o prefab");
    ImGui::EndDisabled();
}

} // namespace

void InspectorPanel::draw(Editor& editor, bool* open) {
    if (!ImGui::Begin(window::kInspector, open)) {
        ImGui::End();
        return;
    }

    Entity entity = editor.selected();
    if (!entity) {
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const char* line1 = "Nenhuma entidade selecionada";
        const char* line2 = "Clique em algo na cena ou na hierarquia.";
        ImGui::SetCursorPos({(avail.x - ImGui::CalcTextSize(line1).x) * 0.5f, avail.y * 0.4f});
        ImGui::TextDisabled("%s", line1);
        ImGui::SetCursorPosX((avail.x - ImGui::CalcTextSize(line2).x) * 0.5f);
        ImGui::TextDisabled("%s", line2);
        ImGui::End();
        return;
    }

    // ---- Cabeçalho: nome + id
    ImGui::SetNextItemWidth(-FLT_MIN);
    const bool renamed = ImGui::InputText("##nome", &entity.name());
    editor.trackItem("Renomear", renamed);
    ImGui::TextDisabled("ID %s", entity.id().toString().c_str());
    if (editor.mode() != Mode::Edit) {
        ImGui::SameLine();
        ImGui::TextColored(theme::kWarning, "  alterações serão descartadas ao parar");
    }
    drawPrefabLink(editor, entity);

    DrawContext ctx{editor, entity};
    drawAllComponents(ctx, SerializableComponents{});

    // ---- Adicionar componente
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    const float width = ui::em(12.0f);
    ImGui::SetCursorPosX((ImGui::GetContentRegionAvail().x - width) * 0.5f + ImGui::GetCursorPosX());
    if (ImGui::Button("Adicionar componente", {width, 0})) {
        ImGui::OpenPopup("adicionar");
    }
    if (ImGui::BeginPopup("adicionar")) {
        addComponentMenu(editor, entity, SerializableComponents{});
        ImGui::EndPopup();
    }
    ImGui::End();
}

} // namespace izi::editor
