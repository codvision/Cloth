#include "Editor.h"
#include "PlatformShell.h"

#include <izi/app/Application.h>
#include <izi/asset/ModelLoader.h>
#include <izi/asset/Project.h>
#include <izi/asset/ProjectFiles.h>
#include <izi/core/Text.h>
#include <izi/gameplay/Actor.h>
#include <izi/gameplay/ActorTypes.h>
#include <izi/scene/AssetReferences.h>
#include <izi/audio/AudioDevice.h>
#include <izi/platform/Window.h>
#include <izi/render/RenderDevice.h>
#include <izi/scene/SceneSerializer.h>
#include <izi/scene/SceneTemplates.h>

#include <SDL3/SDL.h>
#include <imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <set>
#include <cctype>
#include <chrono>
#include <format>
#include <mutex>
#include <vector>

namespace izi::editor {

// Resultados dos diálogos de arquivo do sistema, que podem chegar de outra thread.
struct Editor::DialogMailbox {
    struct Result {
        DialogKind kind = DialogKind::OpenScene;
        bool failed = false;
        std::string error;
        std::optional<std::string> path;
    };
    std::mutex mutex;
    std::vector<Result> results;
};

namespace {

constexpr SDL_DialogFileFilter kSceneFilter{"Cena da IziEngine", "izscene"};
constexpr SDL_DialogFileFilter kImportFilters[] = {
    {"Modelos e sons", "glb;gltf;wav;ogg"},
    {"Modelo glTF 2.0", "glb;gltf"},
    {"Som (WAV, Ogg Vorbis)", "wav;ogg"},
};

// Callback dos diálogos do SDL. userdata é um shared_ptr alocado para a chamada:
// se o editor fechar antes da resposta, a caixa de correio continua válida.
template <Editor::DialogKind Kind>
void SDLCALL onDialogResult(void* userdata, const char* const* files, int /*filter*/) {
    using Mailbox = std::shared_ptr<Editor::DialogMailbox>;
    const std::unique_ptr<Mailbox> mailbox(static_cast<Mailbox*>(userdata));

    Editor::DialogMailbox::Result result;
    result.kind = Kind;
    result.failed = files == nullptr;
    if (result.failed) {
        result.error = SDL_GetError();
    } else if (files[0]) {
        result.path = files[0];
    }
    std::lock_guard lock((*mailbox)->mutex);
    if (Kind == Editor::DialogKind::ImportFiles && !result.failed) {
        // Vários arquivos: uma resposta para cada um.
        for (int i = 0; files[i]; ++i) {
            Editor::DialogMailbox::Result each = result;
            each.path = files[i];
            (*mailbox)->results.push_back(std::move(each));
        }
        return;
    }
    (*mailbox)->results.push_back(std::move(result));
}

} // namespace

const char* presetLabel(EntityPreset preset) {
    switch (preset) {
    case EntityPreset::Empty:                return "Entidade vazia";
    case EntityPreset::Cube:                 return "Cubo";
    case EntityPreset::Sphere:               return "Esfera";
    case EntityPreset::Cylinder:             return "Cilindro";
    case EntityPreset::Lamp:                 return "Lâmpada";
    case EntityPreset::Spotlight:            return "Holofote";
    case EntityPreset::Sound:                return "Som";
    case EntityPreset::PhysicsCrate:         return "Caixa física";
    case EntityPreset::PhysicsBall:          return "Bola física";
    case EntityPreset::Ramp:                 return "Rampa";
    case EntityPreset::Platform:             return "Plataforma";
    case EntityPreset::Character:            return "Personagem";
    case EntityPreset::Camera:               return "Câmera";
    case EntityPreset::CameraZone:           return "Zona de câmera";
    case EntityPreset::Trigger:              return "Gatilho";
    case EntityPreset::LightProbes:          return "Luz indireta (GI)";
    case EntityPreset::ReverbZone:           return "Zona de reverberação";
    case EntityPreset::Bridge:               return "Ponte de tábuas";
    case EntityPreset::Rope:                 return "Corda com peso";
    case EntityPreset::Lever:                return "Alavanca";
    case EntityPreset::Backdrop:             return "Cenário de fundo";
    case EntityPreset::ForegroundSilhouette: return "Silhueta de primeiro plano";
    case EntityPreset::ActorEmpty:           return "Actor";
    case EntityPreset::PlayerCharacter:      return "Personagem do jogador";
    case EntityPreset::NpcCharacter:         return "Personagem com IA";
    case EntityPreset::PlayerStart:          return "Início do jogador";
    case EntityPreset::PlayerController:     return "Controlador do jogador";
    case EntityPreset::AIController:         return "Controlador de IA";
    }
    return "?";
}

Editor::Editor(Application& app)
    : app_(app), mailbox_(std::make_shared<DialogMailbox>()),
      logSink_(std::make_shared<log::MemorySink>()) {
    log::addSink(logSink_);
    buildDemoScene(scene_);

    settings_ = EditorSettings::load();
    tools_.snap = settings_.snap;
    tools_.showGrid = settings_.showGrid;
    tools_.showColliders = settings_.showColliders;
    tools_.snapMove = settings_.snapMove;
    tools_.snapRotate = settings_.snapRotate;
    tools_.snapScale = settings_.snapScale;

    AssetManager& assetManager = app_.renderDevice().assets();
    sceneAudio_ = std::make_unique<SceneAudio>(
        app_.audio().mixer(), [&assetManager](const std::string& path) { return assetManager.audioClip(path); },
        [&assetManager](const std::string& path, bool loop) {
            return AudioStream::open(assetManager.root() / std::filesystem::path(path), loop);
        });
    applyVolume();
}

Editor::~Editor() {
    stopPreview();
    sceneAudio_.reset();
    saveSettings();
    log::removeSink(logSink_);
}

void Editor::saveSettings() {
    settings_.snap = tools_.snap;
    settings_.showGrid = tools_.showGrid;
    settings_.showColliders = tools_.showColliders;
    settings_.snapMove = tools_.snapMove;
    settings_.snapRotate = tools_.snapRotate;
    settings_.snapScale = tools_.snapScale;
    settings_.save();
}

// ---------------------------------------------------------------------------
// Quadro
// ---------------------------------------------------------------------------
void Editor::beginFrame() {
    processDialogResults();
    finishExport();
    for (const std::string& name : assets().checkForChanges()) {
        notify("Modelo atualizado: " + name);
    }

    // O instantâneo "antes" só é refeito quando a cena mudou: custo zero quando nada muda.
    if (isEditing() && snapshotVersion_ != version_) {
        frameSnapshot_ = currentState();
        snapshotVersion_ = version_;
    }

    const double now = ImGui::GetTime();
    if (isEditing() && now >= prefabCheckAt_) {
        prefabCheckAt_ = now + 1.0; // arquivos de prefab alterados fora (ou instâncias coladas)
        syncPrefabs();
    }
    while (!toasts_.empty() && now - toasts_.front().createdAt > 3.5) {
        toasts_.pop_front();
    }
    updateWindowTitle();
}

void Editor::updateWindowTitle() {
    std::string title = "IziEngine — " + displayName() + (dirty_ ? " •" : "");
    if (mode_ != Mode::Edit) {
        title += mode_ == Mode::Play ? "  [executando]" : "  [pausado]";
    }
    if (title != windowTitle_) {
        windowTitle_ = title;
        app_.window().setTitle(title);
    }
}

// ---------------------------------------------------------------------------
// Seleção
// ---------------------------------------------------------------------------
Entity Editor::selected() {
    return selection_.isNull() ? Entity{} : scene_.findById(selection_);
}

void Editor::select(Entity entity) {
    selection_ = entity.valid() ? entity.id() : UUID::null();
}

// ---------------------------------------------------------------------------
// Desfazer
// ---------------------------------------------------------------------------
std::string Editor::currentState() const {
    return SceneSerializer::toString(scene_);
}

void Editor::pushUndo(const std::string& label, std::string before, bool mergeable) {
    undo_.push({label, std::move(before), selection_}, mergeable);
}

void Editor::markDirty() {
    ++version_;
    if (isEditing()) {
        dirty_ = true;
    }
}

void Editor::trackItem(const char* undoLabel, bool changed) {
    if (ImGui::IsItemActivated()) {
        beginContinuousEdit();
    }
    if (changed) {
        markDirty();
    }
    if (ImGui::IsItemDeactivatedAfterEdit() || (changed && !ImGui::IsItemActive())) {
        endContinuousEdit(undoLabel);
    } else if (ImGui::IsItemDeactivated()) {
        editPending_ = false;
    }
}

void Editor::beginContinuousEdit() {
    if (!editPending_) {
        editPending_ = true;
        pendingBefore_ = frameSnapshot_;
    }
}

void Editor::endContinuousEdit(const char* undoLabel) {
    if (isEditing()) {
        pushUndo(undoLabel, editPending_ ? std::move(pendingBefore_) : frameSnapshot_, true);
    }
    editPending_ = false;
}

void Editor::restore(const std::string& state, UUID selection) {
    std::string error;
    if (!SceneSerializer::fromString(scene_, state, &error)) {
        log::error("Falha ao restaurar a cena: {}", error);
        return;
    }
    selection_ = scene_.findById(selection) ? selection : UUID::null();
    markDirty();
}

void Editor::undo() {
    if (!canUndo()) {
        return;
    }
    const std::string label = undo_.undoLabel();
    UndoStack::Entry entry = undo_.undo({{}, currentState(), selection_});
    restore(entry.state, entry.selection);
    notify("Desfeito: " + label);
}

void Editor::redo() {
    if (!canRedo()) {
        return;
    }
    const std::string label = undo_.redoLabel();
    UndoStack::Entry entry = undo_.redo({{}, currentState(), selection_});
    restore(entry.state, entry.selection);
    notify("Refeito: " + label);
}

// ---------------------------------------------------------------------------
// Entidades
// ---------------------------------------------------------------------------
Entity Editor::buildPreset(EntityPreset preset) {
    // Z para cima: os objetos nascem no chão (z = 0), sob o centro da vista.
    const glm::vec3 ground{spawnPoint_.x, spawnPoint_.y, 0.0f};

    Entity e = scene_.createEntity(presetLabel(preset));
    auto& transform = e.get<TransformComponent>();
    transform.position = ground;

    auto mesh = [&](const char* name, glm::vec4 color) -> MeshRendererComponent& {
        MeshRendererComponent renderer;
        renderer.mesh = name;
        renderer.color = color;
        return e.add<MeshRendererComponent>(renderer);
    };
    auto layer = [&](DepthLayer l) { e.add<LayerComponent>(LayerComponent{l}); };
    auto firstCharacter = [&] {
        for (auto [handle, controller] : scene_.registry().view<CharacterControllerComponent>().each()) {
            return scene_.registry().get<IdComponent>(handle).id;
        }
        return UUID::null();
    };

    // Monta o Actor de um tipo registrado (os mesmos componentes do spawn no jogo).
    auto actorType = [&](const char* type) {
        std::string error;
        if (!scene_.actorTypes().apply(type, Actor::of(scene_, e), error)) {
            log::error("Não foi possível montar o Actor \"{}\": {}", type, error);
        }
    };
    // Corpo provisório (caixa vermelha) como filho: troque por um modelo animado.
    auto characterBody = [&](glm::vec4 color) {
        Entity body = scene_.createEntity("Corpo");
        auto& bodyTransform = body.get<TransformComponent>();
        bodyTransform.position = ground + glm::vec3(0.0f, 0.0f, 0.85f);
        bodyTransform.scale = {0.6f, 0.45f, 1.7f};
        MeshRendererComponent renderer;
        renderer.color = color;
        body.add<MeshRendererComponent>(renderer);
        body.add<LayerComponent>(LayerComponent{DepthLayer::Gameplay});
        scene_.setParent(body, e);
    };

    switch (preset) {
    case EntityPreset::Empty:
        break;
    case EntityPreset::ActorEmpty:
        actorType("Actor");
        break;
    case EntityPreset::PlayerCharacter:
        actorType("PlayerCharacter");
        characterBody({0.75f, 0.12f, 0.08f, 1.0f});
        break;
    case EntityPreset::NpcCharacter:
        actorType("Character");
        e.get<PawnComponent>().autoPossess = AutoPossess::AI; // ganha um AIController no jogo
        characterBody({0.15f, 0.35f, 0.75f, 1.0f});
        break;
    case EntityPreset::PlayerStart:
        actorType("PlayerStart");
        break;
    case EntityPreset::PlayerController:
        actorType("PlayerController");
        break;
    case EntityPreset::AIController:
        actorType("AIController");
        break;
    case EntityPreset::Cube:
        layer(DepthLayer::Gameplay);
        transform.position.z = 0.5f;
        mesh("cube", {0.70f, 0.68f, 0.64f, 1.0f});
        e.add<BoxColliderComponent>();
        break;
    case EntityPreset::Sphere:
        layer(DepthLayer::Gameplay);
        transform.position.z = 0.5f;
        mesh("sphere", {0.70f, 0.68f, 0.64f, 1.0f});
        e.add<SphereColliderComponent>();
        break;
    case EntityPreset::Cylinder:
        layer(DepthLayer::Gameplay);
        transform.position.z = 0.5f;
        mesh("cylinder", {0.70f, 0.68f, 0.64f, 1.0f});
        e.add<CapsuleColliderComponent>(CapsuleColliderComponent{0.5f, 1.0f, glm::vec3(0.0f), 0.6f, 0.0f});
        break;
    case EntityPreset::Lamp: {
        layer(DepthLayer::Gameplay);
        transform.position.z = 3.0f;
        transform.scale = glm::vec3(0.45f);
        auto& renderer = mesh("sphere", {1.0f, 0.85f, 0.6f, 1.0f});
        renderer.emissive = {1.0f, 0.72f, 0.4f};
        renderer.emissiveIntensity = 8.0f;
        renderer.castShadows = false;
        e.add<PointLightComponent>();
        break;
    }
    case EntityPreset::Spotlight: {
        // Cúpula pequena e emissiva no alto, apontando para baixo (-Z local).
        layer(DepthLayer::Gameplay);
        transform.position.z = 4.0f;
        transform.scale = {0.5f, 0.5f, 0.2f};
        auto& renderer = mesh("cylinder", {0.18f, 0.18f, 0.2f, 1.0f});
        renderer.metallic = 0.8f;
        renderer.roughness = 0.35f;
        renderer.emissive = {1.0f, 0.86f, 0.66f};
        renderer.emissiveIntensity = 3.0f;
        renderer.castShadows = false;
        e.add<SpotLightComponent>();
        break;
    }
    case EntityPreset::PhysicsCrate: {
        layer(DepthLayer::Gameplay);
        auto& renderer = mesh("cube", {0.42f, 0.27f, 0.15f, 1.0f});
        renderer.roughness = 0.7f;
        e.add<BoxColliderComponent>();
        RigidBodyComponent body;
        body.mass = 25.0f;
        e.add<RigidBodyComponent>(body);
        transform.position.z = 1.5f; // cai no lugar
        break;
    }
    case EntityPreset::PhysicsBall: {
        layer(DepthLayer::Gameplay);
        transform.scale = glm::vec3(0.8f);
        auto& renderer = mesh("sphere", {0.80f, 0.22f, 0.12f, 1.0f});
        renderer.roughness = 0.4f;
        SphereColliderComponent sphere;
        sphere.restitution = 0.5f;
        e.add<SphereColliderComponent>(sphere);
        RigidBodyComponent body;
        body.mass = 4.0f;
        e.add<RigidBodyComponent>(body);
        transform.position.z = 2.0f;
        break;
    }
    case EntityPreset::Ramp:
        // Sobe para +X (gire em Z para apontar para outro lado).
        layer(DepthLayer::Gameplay);
        transform.scale = {6.0f, 2.5f, 0.4f};
        transform.rotation.y = -20.0f;
        transform.position.z = 0.8f;
        mesh("cube", {0.45f, 0.43f, 0.40f, 1.0f}).roughness = 0.85f;
        e.add<BoxColliderComponent>();
        break;
    case EntityPreset::Sound: {
        layer(DepthLayer::Gameplay);
        transform.position.z = 1.0f;
        AudioSourceComponent source;
        const auto& files = assets().audioFiles();
        if (!files.empty()) {
            source.clip = files.front();
        }
        e.add<AudioSourceComponent>(source);
        break;
    }
    case EntityPreset::Platform:
        layer(DepthLayer::Gameplay);
        transform.scale = {4.0f, 2.5f, 0.5f};
        transform.position.z = 2.0f;
        mesh("cube", {0.45f, 0.43f, 0.40f, 1.0f});
        e.add<BoxColliderComponent>();
        break;
    case EntityPreset::Character: {
        // Raiz nos pés com a cápsula; o corpo é um filho (troque por um modelo animado).
        layer(DepthLayer::Gameplay);
        CapsuleColliderComponent capsule;
        capsule.offset = {0.0f, 0.0f, 0.85f};
        e.add<CapsuleColliderComponent>(capsule);
        e.add<CharacterControllerComponent>();
        Entity body = scene_.createEntity("Corpo");
        auto& bodyTransform = body.get<TransformComponent>();
        bodyTransform.position = ground + glm::vec3(0.0f, 0.0f, 0.85f);
        bodyTransform.scale = {0.6f, 0.45f, 1.7f};
        MeshRendererComponent renderer;
        renderer.color = {0.75f, 0.12f, 0.08f, 1.0f};
        body.add<MeshRendererComponent>(renderer);
        body.add<LayerComponent>(LayerComponent{DepthLayer::Gameplay});
        scene_.setParent(body, e);
        break;
    }
    case EntityPreset::Camera: {
        CameraComponent camera;
        camera.target = firstCharacter();
        e.add<CameraComponent>(camera);
        break;
    }
    case EntityPreset::CameraZone: {
        CameraZoneComponent zone;
        zone.framing.distance = 6.0f;
        zone.framing.pitch = 18.0f;
        e.add<CameraZoneComponent>(zone);
        transform.position.z = zone.size.z * 0.5f - 1.0f;
        break;
    }
    case EntityPreset::Trigger: {
        TriggerComponent trigger;
        trigger.size = {2.0f, 3.0f, 3.0f};
        e.add<TriggerComponent>(trigger);
        transform.position.z = trigger.size.z * 0.5f;
        break;
    }
    case EntityPreset::ReverbZone: {
        ReverbZoneComponent zone;
        e.add<ReverbZoneComponent>(zone);
        transform.position.z = zone.size.z * 0.5f - 1.0f;
        break;
    }
    case EntityPreset::LightProbes: {
        // Caixa de sondas cobrindo a área de jogo em volta do ponto (chão um pouco abaixo).
        LightProbeVolumeComponent volume;
        e.add<LightProbeVolumeComponent>(volume);
        transform.position.z = volume.size.z * 0.5f - 1.0f;
        break;
    }
    case EntityPreset::Bridge: {
        // Tábuas presas umas nas outras por dobradiças (eixo Y: balançam no plano da tela),
        // entre dois pilares. A ponta direita é uma entidade filha com a segunda junta.
        constexpr int kPlanks = 8;
        constexpr float kGap = 0.95f; // tábua de 0,95 m a cada 1 m
        const float height = 3.0f;
        const float left = -static_cast<float>(kPlanks) * 0.5f;
        auto part = [&](const char* name, glm::vec3 position, glm::vec3 scale, glm::vec4 color) {
            Entity child = scene_.createEntity(name);
            auto& t = child.get<TransformComponent>();
            t.position = ground + position;
            t.scale = scale;
            MeshRendererComponent renderer;
            renderer.mesh = "cube";
            renderer.color = color;
            renderer.roughness = 0.8f;
            child.add<MeshRendererComponent>(renderer);
            child.add<LayerComponent>(LayerComponent{DepthLayer::Gameplay});
            child.add<BoxColliderComponent>();
            scene_.setParent(child, e);
            return child;
        };
        const glm::vec4 stone{0.45f, 0.43f, 0.40f, 1.0f};
        part("Pilar esquerdo", {left - 0.6f, 0.0f, height * 0.5f}, {1.2f, 2.5f, height}, stone);
        part("Pilar direito", {-left + 0.6f, 0.0f, height * 0.5f}, {1.2f, 2.5f, height}, stone);
        Entity previous;
        for (int i = 0; i < kPlanks; ++i) {
            Entity plank = part("Tábua", {left + 0.5f + static_cast<float>(i), 0.0f, height - 0.08f},
                                {kGap, 2.0f, 0.15f}, {0.48f, 0.32f, 0.18f, 1.0f});
            RigidBodyComponent body;
            body.mass = 8.0f;
            body.lockDepth = true;
            plank.add<RigidBodyComponent>(body);
            JointComponent hinge;
            hinge.anchor = {-0.5f / kGap, 0.0f, 0.0f}; // ponta esquerda (a escala multiplica)
            if (previous) {
                hinge.connectedTo = previous.id();
            }
            plank.add<JointComponent>(hinge);
            previous = plank;
        }
        Entity end = scene_.createEntity("Ponta direita");
        scene_.setParent(end, previous, false);
        end.get<TransformComponent>().position = {0.5f / kGap, 0.0f, 0.0f};
        end.add<JointComponent>();
        break;
    }
    case EntityPreset::Rope: {
        // Gomos curtos presos por bolas, com um peso na ponta: empurre para balançar.
        constexpr int kSegments = 10;
        constexpr float kLength = 0.35f;
        const float top = 6.0f;
        Entity previous;
        for (int i = 0; i <= kSegments; ++i) {
            const bool weight = i == kSegments;
            Entity piece = scene_.createEntity(weight ? "Peso" : "Gomo");
            auto& t = piece.get<TransformComponent>();
            MeshRendererComponent renderer;
            RigidBodyComponent body;
            body.lockDepth = true;
            JointComponent ball;
            ball.type = JointType::Point;
            ball.anchor = {0.0f, 0.0f, 0.5f}; // topo (a escala multiplica)
            if (weight) {
                t.scale = glm::vec3(0.6f);
                t.position = ground + glm::vec3(0.0f, 0.0f, top - kLength * kSegments - 0.3f);
                renderer.mesh = "sphere";
                renderer.color = {0.25f, 0.25f, 0.28f, 1.0f};
                renderer.metallic = 0.8f;
                piece.add<SphereColliderComponent>();
                body.mass = 15.0f;
            } else {
                t.scale = {0.1f, 0.1f, kLength * 0.95f};
                t.position = ground + glm::vec3(0.0f, 0.0f, top - kLength * (static_cast<float>(i) + 0.5f));
                renderer.mesh = "cube";
                renderer.color = {0.62f, 0.50f, 0.30f, 1.0f};
                piece.add<BoxColliderComponent>();
                body.mass = 0.5f;
                ball.anchor = {0.0f, 0.0f, 0.5f / 0.95f};
            }
            renderer.roughness = 0.85f;
            piece.add<MeshRendererComponent>(renderer);
            piece.add<LayerComponent>(LayerComponent{DepthLayer::Gameplay});
            piece.add<RigidBodyComponent>(body);
            if (previous) {
                ball.connectedTo = previous.id();
            }
            piece.add<JointComponent>(ball);
            scene_.setParent(piece, e);
            previous = piece;
        }
        break;
    }
    case EntityPreset::Lever: {
        // Base parada e cabo que gira na base (até 40° para cada lado). O atrito segura o
        // cabo onde o jogador deixou; um script lê e:jointAngle() para abrir portas.
        Entity base = scene_.createEntity("Base");
        base.get<TransformComponent>().position = ground + glm::vec3(0.0f, 0.0f, 0.15f);
        base.get<TransformComponent>().scale = {0.9f, 0.9f, 0.3f};
        MeshRendererComponent stone;
        stone.mesh = "cube";
        stone.color = {0.35f, 0.34f, 0.33f, 1.0f};
        base.add<MeshRendererComponent>(stone);
        base.add<LayerComponent>(LayerComponent{DepthLayer::Gameplay});
        base.add<BoxColliderComponent>();
        scene_.setParent(base, e);

        Entity handle = scene_.createEntity("Cabo");
        handle.get<TransformComponent>().position = ground + glm::vec3(0.0f, 0.0f, 0.3f + 0.6f);
        handle.get<TransformComponent>().scale = {0.15f, 0.15f, 1.2f};
        MeshRendererComponent wood;
        wood.mesh = "cube";
        wood.color = {0.70f, 0.22f, 0.12f, 1.0f};
        handle.add<MeshRendererComponent>(wood);
        handle.add<LayerComponent>(LayerComponent{DepthLayer::Gameplay});
        handle.add<BoxColliderComponent>();
        RigidBodyComponent body;
        body.mass = 6.0f;
        body.lockDepth = true;
        handle.add<RigidBodyComponent>(body);
        JointComponent hinge;
        hinge.anchor = {0.0f, 0.0f, -0.5f};
        hinge.limitAngle = true;
        hinge.minAngle = -40.0f;
        hinge.maxAngle = 40.0f;
        hinge.friction = 40.0f;
        hinge.connectedTo = base.id(); // presa na base: os dois não batem um no outro
        handle.add<JointComponent>(hinge);
        scene_.setParent(handle, e);
        break;
    }
    case EntityPreset::Backdrop:
        layer(DepthLayer::Background);
        transform.position.y += 15.0f;
        transform.scale = {4.0f, 4.0f, 10.0f};
        transform.position.z = 5.0f;
        mesh("cube", {0.42f, 0.43f, 0.46f, 1.0f});
        break;
    case EntityPreset::ForegroundSilhouette:
        layer(DepthLayer::Foreground);
        transform.position.y -= 6.0f;
        transform.scale = {0.9f, 0.9f, 12.0f};
        transform.position.z = 4.0f;
        mesh("cube", {0.05f, 0.05f, 0.06f, 1.0f});
        break;
    }
    return e;
}

Entity Editor::createEntity(EntityPreset preset) {
    Entity created;
    execute(std::format("Criar {}", presetLabel(preset)), [&] { created = buildPreset(preset); });
    select(created);
    return created;
}

void Editor::duplicateSelected() {
    Entity source = selected();
    if (!source) {
        return;
    }
    Entity copy;
    execute("Duplicar", [&] {
        copy = scene_.duplicateEntity(source);
        copy.get<TransformComponent>().position.x += 1.0f; // desloca para a cópia aparecer
    });
    select(copy);
}

void Editor::deleteSelected() {
    Entity target = selected();
    if (!target) {
        return;
    }
    const std::string name = target.name();
    execute("Excluir " + name, [&] { scene_.destroyEntity(target); });
    clearSelection();
}

// ---------------------------------------------------------------------------
// Hierarquia
// ---------------------------------------------------------------------------
bool Editor::moveEntity(Entity entity, Entity target, Placement placement) {
    if (!entity || !target || entity == target) {
        return false;
    }
    Entity newParent = placement == Placement::Inside
                           ? target
                           : scene_.wrap(scene_.parentOf(target.handle()));
    if (newParent && (newParent == entity || scene_.isAncestor(entity.handle(), newParent.handle()))) {
        notify("Uma entidade não pode ficar dentro dela mesma.", true);
        return false;
    }
    if (newParent && entity.has<CharacterControllerComponent>()) {
        notify("Personagens não podem ter pai: a física deles roda no espaço do mundo.", true);
        return false;
    }
    const std::string label = newParent ? "Mudar pai de " + entity.name() : "Mover " + entity.name();
    execute(label, [&] {
        scene_.setParent(entity, newParent);
        if (placement != Placement::Inside) {
            scene_.moveInOrder(entity.handle(), target.handle(), placement == Placement::After);
            if (!newParent) {
                // Na raiz, a entidade passa a morar na camada de onde foi solta.
                const auto* layer = target.tryGet<LayerComponent>();
                entity.add<LayerComponent>(
                    LayerComponent{layer ? layer->layer : DepthLayer::Gameplay});
            }
        }
    });
    return true;
}

void Editor::moveToLayer(Entity entity, DepthLayer layer) {
    if (!entity) {
        return;
    }
    execute("Mover " + entity.name(), [&] {
        scene_.setParent(entity, {});
        entity.add<LayerComponent>(LayerComponent{layer});
    });
}

// ---------------------------------------------------------------------------
// Área de transferência e prefabs
// ---------------------------------------------------------------------------
void Editor::copySelected() {
    Entity source = selected();
    if (!source) {
        return;
    }
    const entt::entity roots[] = {source.handle()};
    const std::string text = SceneSerializer::entitiesToString(scene_, roots);
    if (!SDL_SetClipboardText(text.c_str())) {
        notify(std::string("Falha ao copiar: ") + SDL_GetError(), true);
        return;
    }
    notify("Copiado: " + source.name());
}

void Editor::cutSelected() {
    if (!selected()) {
        return;
    }
    copySelected();
    deleteSelected();
}

void Editor::paste() {
    char* raw = SDL_GetClipboardText();
    const std::string text = raw ? raw : "";
    SDL_free(raw);
    if (text.find(SceneSerializer::kPrefabFormatName) == std::string::npos) {
        return; // a área de transferência não tem entidades
    }
    std::vector<Entity> created;
    std::string error;
    execute("Colar", [&] {
        created = SceneSerializer::instantiate(scene_, text, &error);
        for (Entity e : created) {
            e.get<TransformComponent>().position.x += 1.0f;
        }
    });
    if (created.empty()) {
        notify("Não foi possível colar: " + error, true);
        return;
    }
    select(created.front());
}

namespace {
std::string safeFileName(std::string name) {
    for (char& c : name) {
        if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' ||
            c == '>' || c == '|') {
            c = '_';
        }
    }
    return name.empty() ? std::string("prefab") : name;
}
} // namespace

void Editor::savePrefab(Entity root) {
    if (!root) {
        return;
    }
    namespace fs = std::filesystem;
    const fs::path folder = projectRoot() / "prefabs";
    std::error_code ec;
    fs::create_directories(folder, ec);
    const fs::path path =
        folder / fs::path(reinterpret_cast<const char8_t*>(safeFileName(root.name()).c_str()))
                     .concat(SceneSerializer::kPrefabExtension);
    const std::string relative = project::relativeAssetPath(projectRoot(), path);
    std::string text;
    execute("Salvar como prefab", [&] { text = SceneSerializer::makePrefab(scene_, root, relative); });
    std::string error;
    if (!SceneSerializer::saveText(text, path, &error)) {
        notify("Falha ao salvar o prefab: " + error, true);
        return;
    }
    const int updated = propagatePrefab(relative, text, root);
    notify("Prefab salvo: " + relative +
           (updated > 0 ? " (" + std::to_string(updated) + " outra(s) instância(s) atualizada(s))" : ""));
}

void Editor::applyPrefab(Entity entity) {
    Entity root = SceneSerializer::prefabRoot(scene_, entity);
    if (!root) {
        return;
    }
    const std::string relative = root.get<PrefabLinkComponent>().path;
    std::string text;
    execute("Aplicar ao prefab", [&] { text = SceneSerializer::makePrefab(scene_, root, relative); });
    std::string error;
    if (!SceneSerializer::saveText(text, projectRoot() / text::toPath(relative), &error)) {
        notify("Falha ao gravar o prefab: " + error, true);
        return;
    }
    const int updated = propagatePrefab(relative, text, root);
    notify("Prefab atualizado: " + relative +
           (updated > 0 ? " (" + std::to_string(updated) + " outra(s) instância(s) acompanharam)" : ""));
}

void Editor::revertPrefab(Entity entity) {
    Entity root = SceneSerializer::prefabRoot(scene_, entity);
    if (!root) {
        return;
    }
    const std::string relative = root.get<PrefabLinkComponent>().path;
    const auto file = readPrefab(relative);
    if (!file) {
        notify("O arquivo do prefab não existe mais: " + relative, true);
        return;
    }
    std::string error;
    execute("Reverter ao prefab", [&] { SceneSerializer::revertPrefab(scene_, root, file->text, &error); });
    if (!error.empty()) {
        notify("Não foi possível reverter: " + error, true);
    }
}

void Editor::unlinkPrefab(Entity entity) {
    Entity root = SceneSerializer::prefabRoot(scene_, entity);
    if (root) {
        execute("Desligar do prefab", [&] { SceneSerializer::unlinkPrefab(scene_, root); });
    }
}

std::optional<std::vector<std::string>> Editor::prefabChanges(Entity root) {
    if (!root || !root.has<PrefabLinkComponent>()) {
        return std::vector<std::string>{};
    }
    if (prefabChanges_.root == root.id() && prefabChanges_.version == version_) {
        return prefabChanges_.changes;
    }
    prefabChanges_.root = root.id();
    prefabChanges_.version = version_;
    const auto cached = prefabCache_.find(root.get<PrefabLinkComponent>().path);
    if (cached == prefabCache_.end()) {
        prefabChanges_.changes = std::nullopt;
        return std::nullopt;
    }
    SceneSerializer::recordPrefabOverrides(scene_, root, cached->second.text);
    std::vector<std::string> changes;
    std::vector<entt::entity> pending{root.handle()};
    entt::registry& registry = scene_.registry();
    while (!pending.empty()) {
        const entt::entity handle = pending.back();
        pending.pop_back();
        const auto* link = registry.try_get<PrefabLinkComponent>(handle);
        if (!link || (handle != root.handle() && link->isRoot())) {
            continue; // não ligado, ou outra instância aninhada
        }
        const std::string& name = registry.get<NameComponent>(handle).name;
        for (const std::string& item : link->overrides) {
            if (item.starts_with("-#")) {
                changes.push_back("filho apagado");
            } else if (item.starts_with('+')) {
                changes.push_back(name + ": + " + item.substr(1));
            } else if (item.starts_with('-')) {
                changes.push_back(name + ": - " + item.substr(1));
            } else if (item == "name") {
                changes.push_back(name + ": nome");
            } else {
                changes.push_back(name + ": " + item);
            }
        }
        for (entt::entity child : scene_.childrenOf(handle)) {
            if (!registry.all_of<PrefabLinkComponent>(child)) {
                changes.push_back(name + ": + filho " + registry.get<NameComponent>(child).name);
            }
            pending.push_back(child);
        }
    }
    prefabChanges_.changes = changes;
    return changes;
}

std::optional<Editor::CachedPrefab> Editor::readPrefab(const std::string& path) {
    const std::filesystem::path file = projectRoot() / text::toPath(path);
    std::error_code ec;
    CachedPrefab cached;
    cached.time = std::filesystem::last_write_time(file, ec);
    if (ec) {
        return std::nullopt;
    }
    auto text = SceneSerializer::loadText(file);
    if (!text) {
        return std::nullopt;
    }
    cached.text = std::move(*text);
    return cached;
}

int Editor::propagatePrefab(const std::string& path, const std::string& text, Entity except) {
    const auto old = prefabCache_.find(path);
    int updated = 0;
    for (Entity root : SceneSerializer::prefabInstances(scene_, path)) {
        if (root == except) {
            continue;
        }
        if (old != prefabCache_.end()) {
            SceneSerializer::recordPrefabOverrides(scene_, root, old->second.text);
        }
        std::string error;
        if (SceneSerializer::syncPrefab(scene_, root, text, &error)) {
            ++updated;
        } else if (!error.empty()) {
            log::warn("Prefab '{}' em '{}': {}", path, root.name(), error);
        }
    }
    CachedPrefab& cached = prefabCache_[path];
    cached.text = text;
    std::error_code ec;
    cached.time = std::filesystem::last_write_time(projectRoot() / text::toPath(path), ec);
    if (updated > 0) {
        ++version_;
        dirty_ = true;
    }
    return updated;
}

int Editor::syncPrefabs() {
    std::set<std::string> paths;
    for (Entity root : SceneSerializer::prefabInstances(scene_)) {
        paths.insert(root.get<PrefabLinkComponent>().path);
    }
    int updated = 0;
    for (const std::string& path : paths) {
        const auto cached = prefabCache_.find(path);
        if (cached != prefabCache_.end()) {
            std::error_code ec;
            const auto time = std::filesystem::last_write_time(projectRoot() / text::toPath(path), ec);
            if (ec || time == cached->second.time) {
                continue; // não mudou (ou sumiu: as instâncias ficam como estão)
            }
        }
        const auto file = readPrefab(path);
        if (!file) {
            continue;
        }
        if (cached != prefabCache_.end() && cached->second.text == file->text) {
            cached->second.time = file->time;
            continue;
        }
        int changed = 0;
        if (cached == prefabCache_.end()) {
            // Primeira vez: as instâncias guardam as próprias alterações; o resto vem do arquivo.
            for (Entity root : SceneSerializer::prefabInstances(scene_, path)) {
                changed += SceneSerializer::syncPrefab(scene_, root, file->text) ? 1 : 0;
            }
            prefabCache_[path] = *file;
            if (changed > 0) {
                ++version_;
                dirty_ = true;
            }
        } else {
            execute("Atualizar prefab", [&] { changed = propagatePrefab(path, file->text); });
            if (changed > 0) {
                notify("Prefab alterado no disco: " + path + " (" + std::to_string(changed) + " instância(s))");
            }
        }
        updated += changed;
    }
    return updated;
}

void Editor::recordPrefabOverrides() {
    for (Entity root : SceneSerializer::prefabInstances(scene_)) {
        const auto cached = prefabCache_.find(root.get<PrefabLinkComponent>().path);
        if (cached != prefabCache_.end()) {
            SceneSerializer::recordPrefabOverrides(scene_, root, cached->second.text);
        }
    }
}

Entity Editor::instantiatePrefab(const std::string& prefabPath, const PlaceFn& place) {
    std::string error;
    const auto text = SceneSerializer::loadText(projectRoot() / std::filesystem::path(
                                                                    reinterpret_cast<const char8_t*>(prefabPath.c_str())),
                                                &error);
    if (!text) {
        notify("Falha ao abrir o prefab: " + error, true);
        return {};
    }
    std::vector<Entity> created;
    execute("Instanciar " + std::filesystem::path(prefabPath).stem().string(), [&] {
        created = SceneSerializer::instantiatePrefab(scene_, *text, prefabPath, &error);
        if (place && !created.empty()) {
            const glm::vec3 saved = created.front().get<TransformComponent>().position;
            const glm::vec3 offset = place(saved) - saved;
            for (Entity e : created) {
                e.get<TransformComponent>().position += offset;
            }
        }
    });
    if (created.empty()) {
        notify("Prefab inválido: " + error, true);
        return {};
    }
    if (!prefabCache_.contains(prefabPath)) {
        if (auto file = readPrefab(prefabPath)) {
            prefabCache_[prefabPath] = std::move(*file);
        }
    }
    select(created.front());
    return created.front();
}

// ---------------------------------------------------------------------------
// Arquivos
// ---------------------------------------------------------------------------
std::string Editor::displayName() const {
    return scenePath_.empty() ? scene_.name() + " (não salva)" : scenePath_.filename().string();
}

void Editor::resetScene(bool demo) {
    if (!isEditing()) {
        stop();
    }
    if (demo) {
        buildDemoScene(scene_);
    } else {
        buildStarterScene(scene_);
    }
    scenePath_.clear();
    undo_.clear();
    selection_ = UUID::null();
    ++version_;
    ++sceneGeneration_;
    dirty_ = false;
    notify(demo ? "Cena de demonstração criada" : "Nova cena criada");
}

void Editor::newScene(bool demo) {
    if (dirty_) {
        pending_ = demo ? PendingAction::NewDemo : PendingAction::NewScene;
        return;
    }
    resetScene(demo);
}

void Editor::openScene() {
    if (dirty_) {
        pending_ = PendingAction::Open;
        return;
    }
    showFileDialog(DialogKind::OpenScene);
}

void Editor::openScenePath(const std::filesystem::path& path) {
    if (dirty_) {
        pendingPath_ = path;
        pending_ = PendingAction::OpenPath;
        return;
    }
    loadFrom(path);
}

bool Editor::saveScene() {
    if (!isEditing()) {
        notify("Pare a execução (F5) antes de salvar", true);
        return false;
    }
    if (scenePath_.empty()) {
        saveSceneAs();
        return false;
    }
    return saveTo(scenePath_);
}

void Editor::saveSceneAs() {
    if (!isEditing()) {
        notify("Pare a execução (F5) antes de salvar", true);
        return;
    }
    showFileDialog(DialogKind::SaveScene);
}

void Editor::requestQuit() {
    if (dirty_ || !unsavedCode().empty()) {
        pending_ = PendingAction::Quit;
        return;
    }
    app_.quit();
}

void Editor::resolvePending(PendingChoice choice) {
    const PendingAction action = std::exchange(pending_, PendingAction::None);
    if (choice == PendingChoice::Cancel) {
        return;
    }
    if (choice == PendingChoice::Save) {
        if (action == PendingAction::Quit && saveAllCodeHook_ && !saveAllCodeHook_()) {
            return; // um script não pôde ser gravado: o aviso já apareceu
        }
        if ((dirty_ || action != PendingAction::Quit) && !saveScene()) {
            return; // sem caminho ainda: o diálogo "Salvar como" foi aberto
        }
    }
    perform(action);
}

void Editor::perform(PendingAction action) {
    switch (action) {
    case PendingAction::None:     break;
    case PendingAction::NewScene: resetScene(false); break;
    case PendingAction::NewDemo:  resetScene(true); break;
    case PendingAction::Open:     showFileDialog(DialogKind::OpenScene); break;
    case PendingAction::OpenPath: loadFrom(pendingPath_); break;
    case PendingAction::Quit:     app_.quit(); break;
    }
}

bool Editor::saveTo(std::filesystem::path path) {
    if (path.extension() != SceneSerializer::kFileExtension) {
        path += SceneSerializer::kFileExtension;
    }
    if (scene_.name() == "Nova cena" || scene_.name() == "Sem título") {
        scene_.name() = path.stem().string();
    }
    recordPrefabOverrides(); // o que cada instância de prefab mudou vai junto no arquivo
    std::string error;
    if (!SceneSerializer::save(scene_, path, &error)) {
        notify(error, true);
        return false;
    }
    scenePath_ = path;
    dirty_ = false;
    setProjectRoot(project::findRoot(path));
    settings_.addRecentScene(path);
    saveSettings();
    notify("Cena salva: " + path.filename().string());
    return true;
}

bool Editor::loadFrom(const std::filesystem::path& path) {
    if (!isEditing()) {
        stop();
    }
    std::string error;
    if (!SceneSerializer::load(scene_, path, &error)) {
        notify(error, true);
        return false;
    }
    setProjectRoot(project::findRoot(path));
    scenePath_ = path;
    undo_.clear();
    selection_ = UUID::null();
    ++version_;
    ++sceneGeneration_;
    dirty_ = false;
    prefabCache_.clear();
    const int updated = syncPrefabs(); // prefabs que mudaram com a cena fechada
    settings_.addRecentScene(path);
    saveSettings();
    notify("Cena aberta: " + path.filename().string() +
           (updated > 0 ? " (" + std::to_string(updated) + " instância(s) de prefab atualizada(s))" : ""));
    return true;
}

void Editor::showFileDialog(DialogKind kind) {
    std::filesystem::path location = projectRoot();
    if (kind == DialogKind::OpenScene || kind == DialogKind::SaveScene) {
        if (!scenePath_.empty()) {
            location = scenePath_.parent_path();
        } else if (std::filesystem::is_directory(location / "cenas")) {
            location /= "cenas";
        }
    }
    if (kind == DialogKind::SaveScene) {
        location /= (scene_.name().empty() ? std::string("cena") : scene_.name()) +
                    SceneSerializer::kFileExtension;
    }
    auto* request = new std::shared_ptr<DialogMailbox>(mailbox_);
    const std::string where = location.string();
    SDL_Window* window = app_.window().handle();
    switch (kind) {
    case DialogKind::OpenScene:
        SDL_ShowOpenFileDialog(onDialogResult<DialogKind::OpenScene>, request, window,
                               &kSceneFilter, 1, where.c_str(), false);
        break;
    case DialogKind::SaveScene:
        SDL_ShowSaveFileDialog(onDialogResult<DialogKind::SaveScene>, request, window,
                               &kSceneFilter, 1, where.c_str());
        break;
    case DialogKind::OpenProject:
        SDL_ShowOpenFolderDialog(onDialogResult<DialogKind::OpenProject>, request, window,
                                 where.c_str(), false);
        break;
    case DialogKind::NewProject:
        SDL_ShowOpenFolderDialog(onDialogResult<DialogKind::NewProject>, request, window,
                                 where.c_str(), false);
        break;
    case DialogKind::ImportModel:
        SDL_ShowOpenFileDialog(onDialogResult<DialogKind::ImportModel>, request, window,
                               kImportFilters, static_cast<int>(std::size(kImportFilters)), nullptr, false);
        break;
    case DialogKind::ImportFiles:
        SDL_ShowOpenFileDialog(onDialogResult<DialogKind::ImportFiles>, request, window, nullptr, 0, nullptr, true);
        break;
    case DialogKind::ExportFolder:
        SDL_ShowOpenFolderDialog(onDialogResult<DialogKind::ExportFolder>, request, window,
                                 exportDraft_.output.empty() ? where.c_str() : exportDraft_.output.c_str(),
                                 false);
        break;
    }
}

void Editor::processDialogResults() {
    std::vector<DialogMailbox::Result> results;
    {
        std::lock_guard lock(mailbox_->mutex);
        results.swap(mailbox_->results);
    }
    for (auto& result : results) {
        if (result.failed && result.kind == DialogKind::ExportFolder) {
            // A janela de exportação já tem o campo de texto: basta avisar.
            log::warn("Diálogo de pastas do sistema indisponível: {}", result.error);
            notify("Digite o caminho da pasta de destino no campo", true);
        } else if (result.failed) {
            // Sem diálogo nativo (ex.: falta o xdg-desktop-portal): usa a caixa do editor.
            log::warn("Diálogo de arquivos do sistema indisponível: {}", result.error);
            pathPrompt_.open = true;
            pathPrompt_.kind = result.kind;
            switch (result.kind) {
            case DialogKind::OpenScene:
            case DialogKind::SaveScene:
                if (!scenePath_.empty()) {
                    pathPrompt_.path = scenePath_.string();
                } else {
                    std::filesystem::path folder = projectRoot();
                    if (std::filesystem::is_directory(folder / "cenas")) {
                        folder /= "cenas";
                    }
                    const std::string name = scene_.name().empty() ? "cena" : scene_.name();
                    pathPrompt_.path =
                        (folder / (name + SceneSerializer::kFileExtension)).string();
                }
                break;
            case DialogKind::OpenProject:
            case DialogKind::NewProject:  pathPrompt_.path = projectRoot().string(); break;
            case DialogKind::ImportModel:
            case DialogKind::ImportFiles: pathPrompt_.path.clear(); break;
            case DialogKind::ExportFolder: break;
            }
        } else if (result.path) {
            handleDialogPath(result.kind, *result.path);
        }
    }
}

void Editor::submitPathPrompt() {
    pathPrompt_.open = false;
    if (!pathPrompt_.path.empty()) {
        handleDialogPath(pathPrompt_.kind, pathPrompt_.path);
    }
}

void Editor::handleDialogPath(DialogKind kind, const std::filesystem::path& path) {
    switch (kind) {
    case DialogKind::OpenScene:   loadFrom(path); break;
    case DialogKind::SaveScene:   saveTo(path); break;
    case DialogKind::OpenProject: setProjectRoot(path); break;
    case DialogKind::NewProject:  createProject(path); break;
    case DialogKind::ImportModel: importModelFrom(path); break;
    case DialogKind::ImportFiles: importFiles({path}, importTarget_.empty() ? projectRoot() : importTarget_); break;
    case DialogKind::ExportFolder: exportDraft_.output = path.string(); break;
    }
}

// ---------------------------------------------------------------------------
// Projeto e assets
// ---------------------------------------------------------------------------
AssetManager& Editor::assets() {
    return app_.renderDevice().assets();
}

const InputMap& Editor::inputMap() {
    const std::filesystem::path& root = projectRoot();
    if (root != inputMapRoot_) {
        inputMapRoot_ = root;
        const auto info = project::open(root);
        inputMap_ = info ? info->input : InputMap::defaults();
    }
    return inputMap_;
}

void Editor::setInputMap(InputMap map) {
    inputMap(); // garante que o projeto atual foi lido
    std::string error;
    if (!project::saveInputMap(projectRoot(), map, &error)) {
        notify("Não foi possível salvar os controles: " + error, true);
        return;
    }
    inputMap_ = std::move(map);
}

const std::filesystem::path& Editor::projectRoot() {
    if (assets().root().empty()) {
        setProjectRoot(std::filesystem::current_path());
    }
    return assets().root();
}

void Editor::setProjectRoot(const std::filesystem::path& root) {
    std::error_code ec;
    if (!std::filesystem::is_directory(root, ec)) {
        notify("Pasta não encontrada: " + root.string(), true);
        return;
    }
    assets().setRoot(root);
    ++version_; // modelos podem ter mudado de significado: redesenha e atualiza listas
    if (std::filesystem::exists(root / project::kProjectFileName, ec)) {
        settings_.addRecentProject(root);
    }
}

void Editor::chooseProjectFolder() {
    showFileDialog(DialogKind::OpenProject);
}

void Editor::chooseNewProjectFolder() {
    showFileDialog(DialogKind::NewProject);
}

void Editor::createProject(const std::filesystem::path& root) {
    std::string error;
    const std::string name = root.filename().string();
    if (!project::create(root, name.empty() ? "Projeto" : name, &error)) {
        notify(error, true);
        return;
    }
    setProjectRoot(root);
    notify("Projeto criado em " + root.string());
}

void Editor::importModel() {
    showFileDialog(DialogKind::ImportModel);
}

void Editor::importAudioFrom(const std::filesystem::path& source) {
    namespace fs = std::filesystem;
    std::string error;
    if (!loadAudio(source, &error)) {
        notify("Som inválido: " + error, true);
        return;
    }
    const fs::path folder = projectRoot() / "sons";
    std::error_code ec;
    fs::create_directories(folder, ec);
    const fs::path destination = folder / source.filename();
    fs::copy_file(source, destination, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        notify("Falha ao copiar o som: " + ec.message(), true);
        return;
    }
    assets().refresh();
    const std::string relative = project::relativeAssetPath(projectRoot(), destination);
    notify("Som importado: " + relative);
    createSoundEntity(relative, spawnPoint_);
}

// ---------------------------------------------------------------------------
// Scripts
// ---------------------------------------------------------------------------
const ScriptInfo& Editor::scriptInfo(const std::string& path) {
    namespace fs = std::filesystem;
    const fs::path file = projectRoot() / fs::path(reinterpret_cast<const char8_t*>(path.c_str()));
    std::error_code ec;
    const fs::file_time_type time = fs::last_write_time(file, ec);
    CachedScript& cached = scriptCache_[path];
    if (cached.time == time && (cached.time != fs::file_time_type{} || !cached.info.error.empty())) {
        return cached.info;
    }
    cached.time = time;
    if (ec) {
        cached.info = {};
        cached.info.error = "Arquivo não encontrado: " + path;
        return cached.info;
    }
    std::string error;
    const auto text = SceneSerializer::loadText(file, &error);
    cached.info = text ? inspectScript(*text, path) : ScriptInfo{{}, error};
    return cached.info;
}

std::string Editor::createScript(const std::string& baseName, bool trigger) {
    const std::filesystem::path file = createScriptIn(projectRoot() / "scripts", baseName, trigger);
    if (file.empty()) {
        return {};
    }
    const std::string relative = project::relativeAssetPath(projectRoot(), file);
    notify("Script criado: " + relative);
    return relative;
}

std::filesystem::path Editor::createScriptIn(const std::filesystem::path& folder, const std::string& baseName,
                                             bool trigger) {
    namespace fs = std::filesystem;
    // Nome de classe Lua válido a partir do nome da entidade: "Porta 2" -> "Porta2".
    std::string className;
    for (const char c : baseName) {
        const auto u = static_cast<unsigned char>(c);
        if (std::isalnum(u) || c == '_' || u >= 0x80) {
            className += c;
        }
    }
    // Letras acentuadas não valem em nomes Lua: o arquivo mantém o nome, a classe não.
    std::string luaName;
    for (const char c : className) {
        if (static_cast<unsigned char>(c) < 0x80) {
            luaName += c;
        }
    }
    if (luaName.empty() || std::isdigit(static_cast<unsigned char>(luaName.front()))) {
        luaName = "Script" + luaName;
    }
    if (className.empty()) {
        className = "script";
    }
    std::error_code ec;
    fs::create_directories(folder, ec);
    const fs::path file = project::uniquePath(folder, className, ".lua");
    std::string error;
    if (!SceneSerializer::saveText(scriptTemplate(luaName, trigger), file, &error)) {
        log::error("Não foi possível criar o script: {}", error);
        return {};
    }
    assets().refresh();
    return file;
}

void Editor::attachScript(Entity entity, const std::string& path) {
    if (!entity) {
        return;
    }
    const std::string name = std::filesystem::path(path).stem().string();
    execute("Anexar script " + name, [&] {
        auto* current = entity.tryGet<ScriptComponent>();
        if (current) {
            if (current->path != path) {
                current->path = path;
                current->properties.clear();
            }
        } else {
            ScriptComponent component;
            component.path = path;
            entity.add<ScriptComponent>(component);
        }
    });
    select(entity);
    notify("Script " + name + " em " + entity.name());
}

void Editor::openCode(const std::filesystem::path& path, int line) {
    if (!settings_.internalCodeEditor) {
        openInSystem(path);
        return;
    }
    codeRequests_.push_back({path, line});
}

std::optional<Editor::CodeRequest> Editor::takeCodeRequest() {
    if (codeRequests_.empty()) {
        return std::nullopt;
    }
    CodeRequest request = std::move(codeRequests_.front());
    codeRequests_.pop_front();
    return request;
}

void Editor::setCodeHooks(std::function<std::vector<std::string>()> unsaved, std::function<bool()> saveAll) {
    unsavedCodeHook_ = std::move(unsaved);
    saveAllCodeHook_ = std::move(saveAll);
}

std::vector<std::string> Editor::unsavedCode() const {
    return unsavedCodeHook_ ? unsavedCodeHook_() : std::vector<std::string>{};
}

void Editor::openInSystem(const std::filesystem::path& path) {
    // URL de arquivo com "/": file:///home/... no Linux, file:///C:/... no Windows.
    const std::string generic = std::filesystem::absolute(path).generic_string();
    std::string url = generic.starts_with('/') ? "file://" : "file:///";
    for (const char c : generic) {
        if (c == ' ') {
            url += "%20";
        } else {
            url += c;
        }
    }
    if (!SDL_OpenURL(url.c_str())) {
        log::warn("Não foi possível abrir {}: {}", generic, SDL_GetError());
    }
}

Entity Editor::createSoundEntity(const std::string& clipPath, const glm::vec3& position) {
    Entity created;
    const std::string name = std::filesystem::path(clipPath).stem().string();
    execute("Criar som " + name, [&] {
        created = scene_.createEntity(name);
        created.get<TransformComponent>().position = position;
        created.add<LayerComponent>(LayerComponent{DepthLayer::Gameplay});
        AudioSourceComponent audio;
        audio.clip = clipPath;
        created.add<AudioSourceComponent>(audio);
    });
    select(created);
    return created;
}

void Editor::importModelFrom(const std::filesystem::path& source) {
    namespace fs = std::filesystem;
    if (isAudioFile(source)) {
        importAudioFrom(source);
        return;
    }
    std::string error;
    if (!loadModel(source, &error)) {
        notify("Modelo inválido: " + error, true);
        return;
    }
    const fs::path folder = projectRoot() / "modelos";
    std::error_code ec;
    fs::create_directories(folder, ec);

    // .glb é autocontido; .gltf leva junto os arquivos da mesma pasta (buffers e texturas).
    fs::path destination = folder / source.filename();
    if (source.extension() == ".gltf") {
        destination = folder / source.stem() / source.filename();
        fs::create_directories(destination.parent_path(), ec);
        for (const auto& entry : fs::directory_iterator(source.parent_path(), ec)) {
            if (entry.is_regular_file(ec) && entry.path() != source) {
                fs::copy_file(entry.path(), destination.parent_path() / entry.path().filename(),
                              fs::copy_options::overwrite_existing, ec);
            }
        }
    }
    fs::copy_file(source, destination, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        notify("Falha ao copiar o modelo: " + ec.message(), true);
        return;
    }
    assets().refresh();
    const std::string relative = project::relativeAssetPath(projectRoot(), destination);
    notify("Modelo importado: " + relative);
    createModelEntity(relative, spawnPoint_);
}

Entity Editor::createModelEntity(const std::string& modelPath, const glm::vec3& position) {
    Entity created;
    const std::string name = std::filesystem::path(modelPath).stem().string();
    execute("Criar " + name, [&] {
        created = scene_.createEntity(name);
        created.get<TransformComponent>().position = position;
        created.add<LayerComponent>(LayerComponent{DepthLayer::Gameplay});
        MeshRendererComponent renderer;
        renderer.mesh = modelPath;
        // Valores neutros: o material do arquivo aparece como foi feito.
        renderer.metallic = 1.0f;
        renderer.roughness = 1.0f;
        created.add<MeshRendererComponent>(renderer);
    });
    select(created);
    return created;
}

// ---------------------------------------------------------------------------
// Execução
// ---------------------------------------------------------------------------
void Editor::play() {
    if (mode_ == Mode::Paused) {
        mode_ = Mode::Play;
        return;
    }
    if (mode_ == Mode::Play) {
        return;
    }
    editPending_ = false;
    playSnapshot_ = currentState();
    scene_.setScriptLoader(fileScriptLoader(projectRoot()));
    scene_.setClipDurations(assets().clipDurations());
    scene_.beginPlay();
    mode_ = Mode::Play;
    notify("Executando — F5 para parar");
}

void Editor::togglePause() {
    if (mode_ == Mode::Play) {
        mode_ = Mode::Paused;
    } else if (mode_ == Mode::Paused) {
        mode_ = Mode::Play;
    }
}

void Editor::stop() {
    if (mode_ == Mode::Edit) {
        return;
    }
    mode_ = Mode::Edit;
    std::string error;
    if (!SceneSerializer::fromString(scene_, playSnapshot_, &error)) {
        log::error("Falha ao restaurar a cena após a execução: {}", error);
    }
    playSnapshot_.clear();
    if (!scene_.findById(selection_)) {
        selection_ = UUID::null();
    }
    ++version_;
}

void Editor::updateAudio(float dt) {
    Mixer& mixer = app_.audio().mixer();
    mixer.setPaused(mode_ == Mode::Paused);
    sceneAudio_->update(scene_, dt);
    if (previewVoice_ && !mixer.isPlaying(previewVoice_)) {
        previewVoice_ = 0;
        previewPath_.clear();
    }
}

void Editor::previewAudio(const std::string& path) {
    stopPreview();
    auto clip = assets().audioClip(path);
    if (!clip) {
        const std::string* error = assets().loadError(path);
        notify("Não foi possível tocar " + path + (error ? ": " + *error : std::string()), true);
        return;
    }
    if (settings_.muted) {
        notify("O som do editor está desligado (botão de som na barra)");
    }
    VoiceParams params;
    params.bus = AudioBus::Effects;
    previewVoice_ = app_.audio().mixer().play(std::move(clip), params);
    previewPath_ = previewVoice_ ? path : std::string();
}

void Editor::stopPreview() {
    if (previewVoice_) {
        app_.audio().mixer().stop(previewVoice_);
    }
    previewVoice_ = 0;
    previewPath_.clear();
}

bool Editor::isPreviewing(const std::string& path) const {
    return previewVoice_ != 0 && previewPath_ == path;
}

void Editor::applyVolume() {
    app_.audio().mixer().setMasterVolume(settings_.muted ? 0.0f : settings_.volume);
}

void Editor::stepFrame() {
    if (mode_ == Mode::Edit) {
        play();
    }
    mode_ = Mode::Paused;
    stepRequested_ = true;
}

// ---------------------------------------------------------------------------
void Editor::notify(std::string text, bool error) {
    if (error) {
        log::error("{}", text);
    } else {
        log::info("{}", text);
    }
    toasts_.push_back({std::move(text), ImGui::GetTime(), error});
    while (toasts_.size() > 4) {
        toasts_.pop_front();
    }
}

// ---------------------------------------------------------------------------
// Exportar o jogo
// ---------------------------------------------------------------------------
namespace {

// O executável é de uma plataforma só: cada uma lembra a própria pasta de destino.
#ifdef _WIN32
constexpr const char* kPlatformSuffix = "windows";
constexpr const char* kOutputKey = "outputWindows";
#else
constexpr const char* kPlatformSuffix = "linux";
constexpr const char* kOutputKey = "outputLinux";
#endif

std::filesystem::path utf8Path(const std::string& text) {
    return std::filesystem::path(reinterpret_cast<const char8_t*>(text.c_str()));
}

std::string utf8String(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return {text.begin(), text.end()};
}

// Cenas do projeto (relativas), sem pastas ocultas, builds e exportações.
std::vector<std::string> projectScenes(const std::filesystem::path& root) {
    namespace fs = std::filesystem;
    std::vector<std::string> scenes;
    std::error_code walk;
    for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, walk);
         !walk && it != fs::recursive_directory_iterator(); it.increment(walk)) {
        std::error_code local;
        const std::string name = it->path().filename().string();
        if (it->is_directory(local)) {
            if (project::isIgnoredFolder(name)) {
                it.disable_recursion_pending();
            }
        } else if (it->path().extension() == SceneSerializer::kFileExtension) {
            scenes.push_back(project::relativeAssetPath(root, it->path()));
        }
    }
    std::sort(scenes.begin(), scenes.end());
    return scenes;
}

} // namespace

std::filesystem::path Editor::playerExecutablePath() {
    const char* base = SDL_GetBasePath();
#ifdef _WIN32
    constexpr const char* kName = "iziengine-player.exe";
#else
    constexpr const char* kName = "iziengine-player";
#endif
    return utf8Path(std::string(base ? base : "") + kName);
}

std::filesystem::path Editor::shaderDirectory() {
    const char* base = SDL_GetBasePath();
    return utf8Path(std::string(base ? base : "") + "shaders");
}

void Editor::prepareExport() {
    namespace fs = std::filesystem;
    const fs::path& root = projectRoot();
    ExportDraft draft;
    draft.scenes = projectScenes(root);
    const auto info = project::open(root);
    draft.manifest.name = info && !info->name.empty() ? info->name : root.filename().string();

    // O que foi usado da última vez fica no arquivo do projeto.
    bool remembered = false;
    if (const auto text = SceneSerializer::loadText(root / project::kProjectFileName)) {
        const nlohmann::json j = nlohmann::json::parse(*text, nullptr, false);
        if (j.is_object() && j.contains("export") && j["export"].is_object()) {
            const nlohmann::json& saved = j["export"];
            if (auto manifest = parseGameManifest(saved.dump())) {
                draft.manifest = *manifest;
                remembered = true;
            }
            if (saved.contains(kOutputKey) && saved[kOutputKey].is_string()) {
                const fs::path output = utf8Path(saved[kOutputKey].get<std::string>());
                draft.output = utf8String(output.is_absolute() ? output : root / output);
            }
        }
    }
    // Cena inicial: a lembrada, se ainda existir; senão a aberta; senão a primeira do projeto.
    const auto known = [&](const std::string& scene) {
        return std::find(draft.scenes.begin(), draft.scenes.end(), scene) != draft.scenes.end();
    };
    if (!remembered || !known(draft.manifest.startScene)) {
        const std::string current = scenePath_.empty() ? std::string{} : project::relativeAssetPath(root, scenePath_);
        draft.manifest.startScene = known(current) ? current
                                    : draft.scenes.empty() ? std::string{} : draft.scenes.front();
    }
    if (draft.output.empty()) {
        draft.output = utf8String(root / "exportar" /
                                  utf8Path(executableName(draft.manifest.name) + "-" + kPlatformSuffix));
    }
    draft.report = exportDraft_.report; // o resultado anterior continua visível
    exportDraft_ = std::move(draft);
}

void Editor::chooseExportFolder() {
    showFileDialog(DialogKind::ExportFolder);
}

void Editor::startExport() {
    namespace fs = std::filesystem;
    if (isExporting()) {
        return;
    }
    if (!isEditing()) {
        notify("Pare a execução (F5) antes de exportar", true);
        return;
    }
    // O jogo usa os arquivos do disco: a cena aberta precisa estar salva.
    if (dirty_ && !scenePath_.empty() && !saveTo(scenePath_)) {
        return;
    }
    const fs::path& root = projectRoot();

    // Lembra as escolhas no arquivo do projeto (caminho relativo quando estiver dentro dele).
    if (fs::exists(root / project::kProjectFileName)) {
        nlohmann::json j = nlohmann::json::object();
        if (const auto text = SceneSerializer::loadText(root / project::kProjectFileName)) {
            j = nlohmann::json::parse(*text, nullptr, false);
        }
        if (j.is_object()) {
            nlohmann::json saved = nlohmann::json::parse(toString(exportDraft_.manifest));
            saved.erase("format");
            saved.erase("version");
            const std::string relative = project::relativeAssetPath(root, utf8Path(exportDraft_.output));
            saved[kOutputKey] = relative.empty() ? exportDraft_.output : relative;
            j["export"] = std::move(saved);
            std::string error;
            if (!SceneSerializer::saveText(j.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) + "\n", root / project::kProjectFileName, &error)) {
                log::warn("Não foi possível lembrar as opções de exportação: {}", error);
            }
        }
    }

    PackageOptions options;
    options.projectRoot = root;
    options.playerExecutable = playerExecutablePath();
    options.shaderDir = shaderDirectory();
    options.resourceDir = shaderDirectory().parent_path() / "resources"; // fonte do menu de pausa
    options.output = utf8Path(exportDraft_.output);
    options.manifest = exportDraft_.manifest;
    exportDraft_.report.reset();
    log::info("Exportando '{}' para {}...", options.manifest.name, exportDraft_.output);
    exportTask_ = std::async(std::launch::async, [options] { return packageGame(options); });
}

void Editor::finishExport() {
    if (!exportTask_.valid() ||
        exportTask_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        return;
    }
    PackageReport report = exportTask_.get();
    if (report.ok) {
        for (const std::string& warning : report.warnings) {
            log::warn("Exportação: {}", warning);
        }
        log::info("Jogo exportado: {} arquivos, {:.1f} MB em {}", report.files,
                  static_cast<double>(report.bytes) / (1024.0 * 1024.0), exportDraft_.output);
        notify(report.warnings.empty() ? "Jogo exportado" : "Jogo exportado, com avisos", !report.warnings.empty());
    } else {
        log::error("Exportação falhou: {}", report.error);
        notify("A exportação falhou", true);
    }
    exportDraft_.report = std::move(report);
}

// ---------------------------------------------------------------------------
// Arquivos e pastas do projeto
// ---------------------------------------------------------------------------
bool Editor::refuseWhilePlaying() {
    if (isEditing()) {
        return false;
    }
    notify("Pare o jogo (F5) para reorganizar os arquivos", true);
    return true;
}

void Editor::followRenamedAsset(const std::filesystem::path& from, const std::filesystem::path& to) {
    namespace fs = std::filesystem;
    const fs::path& root = projectRoot();
    const std::string oldPath = project::relativeAssetPath(root, from);
    const std::string newPath = project::relativeAssetPath(root, to);
    if (oldPath.empty() || newPath.empty() || oldPath == newPath) {
        return;
    }
    assetMoves_.push_back({from, to}); // abas do editor de código
    // 1. Arquivos do projeto (cenas, prefabs, projeto.izproject).
    const project::ReferenceReport report = project::updateReferences(root, oldPath, newPath);
    for (const std::string& error : report.errors) {
        log::error("Ao atualizar referências: {}", error);
    }
    // 2. A cena aberta (o arquivo dela já foi atualizado acima: não fica "alterada").
    const int inScene = remapAssetReferences(scene_, oldPath, newPath);
    // 3. Histórico de desfazer e os estados guardados: desfazer não traz o nome velho de volta.
    auto remapState = [&](std::string& state) {
        if (auto updated = project::remapJsonText(state, oldPath, newPath)) {
            state = std::move(*updated);
        }
    };
    undo_.forEachState(remapState);
    remapState(frameSnapshot_);
    remapState(pendingBefore_);
    // 4. A própria cena aberta pode ter sido renomeada ou movida.
    if (!scenePath_.empty()) {
        const std::string current = project::relativeAssetPath(root, scenePath_);
        if (auto moved = project::remapPath(current, oldPath, newPath)) {
            scenePath_ = root / text::toPath(*moved);
            settings_.addRecentScene(scenePath_);
            updateWindowTitle();
        }
    }
    // 5. Prefabs das instâncias: o texto guardado é a base das alterações de cada cópia,
    // então recebe o mesmo remapeamento (senão o caminho novo pareceria uma alteração).
    std::unordered_map<std::string, CachedPrefab> prefabs;
    for (auto& [path, cached] : prefabCache_) {
        remapState(cached.text);
        const std::string key = project::remapPath(path, oldPath, newPath).value_or(path);
        std::error_code ec;
        cached.time = fs::last_write_time(root / text::toPath(key), ec);
        prefabs[key] = std::move(cached);
    }
    prefabCache_ = std::move(prefabs);
    scriptCache_.clear();
    if (previewPath_ == oldPath) {
        stopPreview();
    }
    assets().refresh();
    if (report.references + inScene > 0) {
        log::info("'{}' -> '{}': {} referência(s) atualizada(s) em {} arquivo(s){}", oldPath, newPath,
                  report.references, report.files, inScene > 0 ? " e na cena aberta" : "");
    }
    if (!report.scripts.empty()) {
        std::string list;
        for (const std::string& script : report.scripts) {
            list += (list.empty() ? "" : ", ") + script;
        }
        notify("Scripts citam o caminho antigo '" + oldPath + "': " + list, true);
    }
}

std::optional<std::filesystem::path> Editor::renameAsset(const std::filesystem::path& path,
                                                         const std::string& newName) {
    if (refuseWhilePlaying()) {
        return std::nullopt;
    }
    const project::FileResult result = project::rename(path, newName);
    if (!result.ok) {
        notify("Não foi possível renomear: " + result.error, true);
        return std::nullopt;
    }
    followRenamedAsset(path, result.path);
    return result.path;
}

std::vector<std::filesystem::path> Editor::moveAssets(const std::vector<std::filesystem::path>& paths,
                                                      const std::filesystem::path& folder) {
    std::vector<std::filesystem::path> moved;
    if (refuseWhilePlaying()) {
        return moved;
    }
    for (const auto& path : paths) {
        const project::FileResult result = project::move(path, folder);
        if (!result.ok) {
            notify("Não foi possível mover " + text::fromPath(path.filename()) + ": " + result.error, true);
            continue;
        }
        if (result.path != path) {
            followRenamedAsset(path, result.path);
            moved.push_back(result.path);
        }
    }
    if (!moved.empty()) {
        const std::string target = project::relativeAssetPath(projectRoot(), folder);
        notify(std::format("{} item(ns) movido(s) para {}", moved.size(), target.empty() ? "a raiz" : target));
    }
    return moved;
}

std::optional<std::filesystem::path> Editor::duplicateAsset(const std::filesystem::path& path) {
    const project::FileResult result = project::duplicate(path);
    if (!result.ok) {
        notify("Não foi possível duplicar: " + result.error, true);
        return std::nullopt;
    }
    assets().refresh();
    return result.path;
}

void Editor::trashAssets(const std::vector<std::filesystem::path>& paths) {
    if (refuseWhilePlaying()) {
        return;
    }
    namespace fs = std::filesystem;
    int count = 0;
    for (const auto& path : paths) {
        const std::string relative = project::relativeAssetPath(projectRoot(), path);
        const bool openScene = !scenePath_.empty() && project::remapPath(project::relativeAssetPath(projectRoot(), scenePath_),
                                                                         relative, relative);
        if (previewPath_ == relative) {
            stopPreview();
        }
        const project::FileResult result = project::moveToTrash(path, projectRoot());
        if (!result.ok) {
            notify(result.error, true);
            continue;
        }
        ++count;
        if (openScene) {
            // O arquivo sumiu, a cena continua aberta: só falta um lugar para salvar.
            scenePath_.clear();
            markDirty();
            notify("A cena aberta foi para a Lixeira. Use Salvar como para mantê-la.", true);
        }
    }
    assets().refresh();
    if (count > 0) {
#ifdef _WIN32
        notify(std::format("{} item(ns) na Lixeira", count));
#else
        notify(std::format("{} item(ns) na lixeira do projeto (.lixeira)", count));
#endif
    }
}

std::optional<std::filesystem::path> Editor::createAssetFolder(const std::filesystem::path& parent) {
    const std::filesystem::path path = project::uniquePath(parent, "Nova pasta");
    const project::FileResult result = project::createFolder(parent, text::fromPath(path.filename()));
    if (!result.ok) {
        notify("Não foi possível criar a pasta: " + result.error, true);
        return std::nullopt;
    }
    return result.path;
}

std::optional<std::filesystem::path> Editor::createSceneFile(const std::filesystem::path& folder) {
    Scene starter;
    buildStarterScene(starter);
    const std::filesystem::path path = project::uniquePath(folder, "Nova cena", SceneSerializer::kFileExtension);
    starter.name() = text::fromPath(path.stem());
    std::string error;
    if (!SceneSerializer::save(starter, path, &error)) {
        notify("Não foi possível criar a cena: " + error, true);
        return std::nullopt;
    }
    return path;
}

std::optional<std::filesystem::path> Editor::createScriptFile(const std::filesystem::path& folder) {
    const std::filesystem::path file = createScriptIn(folder, "NovoScript");
    if (file.empty()) {
        notify("Não foi possível criar o script", true);
        return std::nullopt;
    }
    return file;
}

std::vector<std::filesystem::path> Editor::importFiles(const std::vector<std::filesystem::path>& sources,
                                                       const std::filesystem::path& folder) {
    std::vector<std::filesystem::path> imported;
    for (const auto& source : sources) {
        const project::FileResult result = project::copyInto(source, folder);
        if (!result.ok) {
            notify("Não foi possível importar: " + result.error, true);
            continue;
        }
        imported.push_back(result.path);
    }
    if (!imported.empty()) {
        assets().refresh();
        const std::string target = project::relativeAssetPath(projectRoot(), folder);
        notify(imported.size() == 1
                   ? "Importado: " + project::relativeAssetPath(projectRoot(), imported.front())
                   : std::format("{} itens importados em {}", imported.size(), target.empty() ? "a raiz" : target));
    }
    return imported;
}

void Editor::importFilesDialog(const std::filesystem::path& folder) {
    importTarget_ = folder;
    showFileDialog(DialogKind::ImportFiles);
}

void Editor::revealInSystem(const std::filesystem::path& path) {
    if (revealInExplorer(path)) {
        return;
    }
    std::error_code error;
    openInSystem(std::filesystem::is_directory(path, error) ? path : path.parent_path());
}

std::vector<Editor::Drop> Editor::takeDropsInside(float minX, float minY, float maxX, float maxY) {
    std::vector<Drop> inside;
    auto keep = std::stable_partition(drops_.begin(), drops_.end(), [&](const Drop& drop) {
        return !(drop.x >= minX && drop.x < maxX && drop.y >= minY && drop.y < maxY);
    });
    std::move(keep, drops_.end(), std::back_inserter(inside));
    drops_.erase(keep, drops_.end());
    return inside;
}

void Editor::processDrops() {
    if (drops_.empty()) {
        return;
    }
    // Soltos fora do painel Assets e da cena: cada tipo para a sua pasta.
    std::vector<Drop> drops = std::move(drops_);
    drops_.clear();
    for (const Drop& drop : drops) {
        const std::filesystem::path folder = projectRoot() / text::toPath(project::defaultFolderFor(drop.path));
        importFiles({drop.path}, folder);
    }
}

} // namespace izi::editor
