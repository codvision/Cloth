#include "izi/scene/Scene.h"
#include "izi/core/Profiler.h"

#include "izi/core/Log.h"
#include "izi/gameplay/ActorTypes.h"
#include "izi/gameplay/GameWorld.h"
#include "izi/scene/Systems.h"
#include "izi/script/ScriptRuntime.h"

#include <glm/common.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <utility>

namespace izi {

namespace {

template <class... T>
void copyComponents(entt::registry& registry, entt::entity from, entt::entity to, TypeList<T...>) {
    (
        [&] {
            if (const T* component = registry.try_get<T>(from)) {
                T copy = *component; // copia antes: emplace pode realocar o pool
                registry.emplace_or_replace<T>(to, std::move(copy));
            }
        }(),
        ...);
}

} // namespace

Scene::Scene()
    : lifetime_(std::make_shared<SceneLifetime>(SceneLifetime{this, 1})),
      actorTypes_(std::make_unique<ActorTypeRegistry>()) {}

Scene::~Scene() {
    world_.reset(); // antes do resto: o GameWorld não chama callbacks ao ser apagado assim
}

void Scene::newGeneration() {
    ++lifetime_->generation;
}

Entity Scene::createEntity(std::string name, UUID id) {
    if (id.isNull() || index_.contains(id)) {
        if (!id.isNull()) {
            log::warn("UUID {} repetido na cena; um novo foi gerado", id.toString());
        }
        id = UUID();
    }
    const entt::entity handle = registry_.create();
    registry_.emplace<IdComponent>(handle, id);
    registry_.emplace<NameComponent>(handle, std::move(name));
    registry_.emplace<TransformComponent>(handle);
    order_.push_back(handle);
    index_.emplace(id, handle);
    return {handle, &registry_};
}

void Scene::destroyEntity(Entity entity) {
    if (!entity.valid()) {
        return;
    }
    std::vector<entt::entity> subtree;
    collectSubtree(entity.handle(), subtree);
    if (world_) {
        world_->entitiesDestroying(subtree); // endPlay e posse, com tudo ainda de pé
    }
    for (entt::entity handle : subtree) {
        if (!registry_.valid(handle)) {
            continue; // um endPlay já apagou esta
        }
        index_.erase(registry_.get<IdComponent>(handle).id);
        std::erase(order_, handle);
        registry_.destroy(handle);
    }
    if (world_) {
        world_->entitiesDestroyed();
    }
}

Entity Scene::duplicateEntity(Entity source) {
    if (!source.valid()) {
        return {};
    }
    std::vector<entt::entity> subtree;
    collectSubtree(source.handle(), subtree);

    // Cria as cópias e mapeia UUIDs antigos -> novos (para refazer pais e referências internas).
    std::unordered_map<UUID, UUID> remap;
    std::vector<entt::entity> copies;
    for (entt::entity original : subtree) {
        std::string name = registry_.get<NameComponent>(original).name;
        if (original == source.handle()) {
            name += " (cópia)";
        }
        Entity copy = createEntity(std::move(name));
        copyComponents(registry_, original, copy.handle(), SerializableComponents{});
        if (const auto* link = registry_.try_get<PrefabLinkComponent>(original)) {
            registry_.emplace<PrefabLinkComponent>(copy.handle(), *link); // a cópia também é instância
        }
        remap[registry_.get<IdComponent>(original).id] = copy.id();
        copies.push_back(copy.handle());
    }
    for (std::size_t i = 0; i < subtree.size(); ++i) {
        if (const auto* parent = registry_.try_get<ParentComponent>(subtree[i])) {
            const auto it = remap.find(parent->parent);
            // A raiz da cópia fica com o mesmo pai da original.
            registry_.emplace_or_replace<ParentComponent>(
                copies[i], ParentComponent{it != remap.end() ? it->second : parent->parent});
        }
        if (auto* camera = registry_.try_get<CameraComponent>(copies[i])) {
            if (const auto it = remap.find(camera->target); it != remap.end()) {
                camera->target = it->second;
            }
        }
        // Junta presa a algo copiado junto: a cópia prende na cópia.
        if (auto* joint = registry_.try_get<JointComponent>(copies[i])) {
            if (const auto it = remap.find(joint->connectedTo); it != remap.end()) {
                joint->connectedTo = it->second;
            }
        }
        if (auto* controller = registry_.try_get<ControllerComponent>(copies[i])) {
            if (const auto it = remap.find(controller->pawn); it != remap.end()) {
                controller->pawn = it->second;
            }
        }
    }

    // Coloca as cópias logo depois da subárvore original.
    order_.resize(order_.size() - copies.size());
    auto last = std::find(order_.begin(), order_.end(), subtree.back());
    for (entt::entity handle : subtree) {
        last = std::max(last, std::find(order_.begin(), order_.end(), handle));
    }
    order_.insert(last == order_.end() ? order_.end() : last + 1, copies.begin(), copies.end());
    return wrap(copies.front());
}

void Scene::collectSubtree(entt::entity handle, std::vector<entt::entity>& out) const {
    out.push_back(handle);
    for (entt::entity child : childrenOf(handle)) {
        collectSubtree(child, out);
    }
}

entt::entity Scene::parentOf(entt::entity handle) const {
    const auto* parent = registry_.try_get<ParentComponent>(handle);
    return parent ? handleOf(parent->parent) : entt::null;
}

std::vector<entt::entity> Scene::childrenOf(entt::entity handle) const {
    std::vector<entt::entity> children;
    const UUID id = registry_.get<IdComponent>(handle).id;
    for (entt::entity candidate : order_) {
        const auto* parent = registry_.try_get<ParentComponent>(candidate);
        if (parent && parent->parent == id && candidate != handle) {
            children.push_back(candidate);
        }
    }
    return children;
}

bool Scene::isAncestor(entt::entity ancestor, entt::entity handle) const {
    int guard = 0;
    for (entt::entity p = parentOf(handle); p != entt::null && guard < 256; p = parentOf(p), ++guard) {
        if (p == ancestor) {
            return true;
        }
    }
    return false;
}

bool Scene::setParent(Entity child, Entity parent, bool keepWorldTransform) {
    if (!child.valid()) {
        return false;
    }
    const entt::entity c = child.handle();
    const entt::entity p = parent.valid() ? parent.handle() : entt::null;
    if (p == c || (p != entt::null && isAncestor(c, p))) {
        return false; // ciclo
    }
    if (p != entt::null && registry_.all_of<CharacterControllerComponent>(c)) {
        return false; // a física do personagem trabalha no espaço do mundo
    }
    if (parentOf(c) == p) {
        return true;
    }

    const glm::mat4 world = worldMatrix(c);
    if (p == entt::null) {
        registry_.remove<ParentComponent>(c);
    } else {
        registry_.emplace_or_replace<ParentComponent>(c, ParentComponent{registry_.get<IdComponent>(p).id});
    }
    if (keepWorldTransform) {
        const glm::mat4 parentWorld = p == entt::null ? glm::mat4(1.0f) : worldMatrix(p);
        registry_.get<TransformComponent>(c).setFromMatrix(glm::inverse(parentWorld) * world);
    }
    // Filhos aparecem depois do pai na ordem da cena (salvar/carregar fica estável).
    if (p != entt::null) {
        std::vector<entt::entity> siblings = childrenOf(p);
        std::erase(siblings, c);
        moveInOrder(c, siblings.empty() ? p : siblings.back(), true);
    }
    return true;
}

std::vector<entt::entity> Scene::repairHierarchy() {
    std::vector<entt::entity> detached;
    for (entt::entity handle : order_) {
        if (!registry_.all_of<ParentComponent>(handle)) {
            continue;
        }
        // Sobe pelos pais: voltar a si mesmo é ciclo. Quem só está acima de um ciclo
        // fica como está; o ciclo é quebrado quando chegar a vez de um dos seus membros.
        bool broken = parentOf(handle) == entt::null;
        std::size_t steps = 0;
        for (entt::entity p = parentOf(handle); !broken && p != entt::null && steps <= order_.size();
             p = parentOf(p), ++steps) {
            broken = p == handle;
        }
        if (broken) {
            registry_.remove<ParentComponent>(handle);
            detached.push_back(handle);
        }
    }
    return detached;
}

void Scene::moveInOrder(entt::entity handle, entt::entity anchor, bool after) {
    if (handle == anchor || isAncestor(handle, anchor)) {
        return;
    }
    std::vector<entt::entity> moving;
    collectSubtree(handle, moving);
    for (entt::entity e : moving) {
        std::erase(order_, e);
    }
    auto it = std::find(order_.begin(), order_.end(), anchor);
    if (it == order_.end()) {
        order_.insert(order_.end(), moving.begin(), moving.end());
        return;
    }
    if (after) {
        // Depois da subárvore inteira da âncora.
        std::vector<entt::entity> anchorTree;
        collectSubtree(anchor, anchorTree);
        for (entt::entity e : anchorTree) {
            it = std::max(it, std::find(order_.begin(), order_.end(), e));
        }
        ++it;
    }
    order_.insert(it, moving.begin(), moving.end());
}

entt::entity Scene::handleOf(UUID id) const {
    const auto it = index_.find(id);
    return it == index_.end() ? entt::null : it->second;
}

Entity Scene::findById(UUID id) {
    const entt::entity handle = handleOf(id);
    return handle == entt::null ? Entity{} : Entity{handle, &registry_};
}

Entity Scene::findByName(std::string_view name) {
    for (entt::entity handle : order_) {
        if (registry_.get<NameComponent>(handle).name == name) {
            return {handle, &registry_};
        }
    }
    return {};
}

void Scene::clear() {
    world_.reset();
    newGeneration();
    registry_.clear();
    order_.clear();
    index_.clear();
    name_ = "Sem título";
    environment_ = {};
    physicsSettings_ = {};
    gameMode_ = {};
    scripts_.reset();
    physics_.reset();
    soundRequests_.clear();
    playing_ = false;
}

void Scene::beginPlay() {
    if (playing_) {
        return;
    }
    playing_ = true;
    soundRequests_.clear();
    prepareRuntimeState();

    physics_ = std::make_unique<PhysicsWorld>(physicsSettings_);
    physics_->sync(*this, 0.0f);

    if (scriptLoader_) {
        scripts_ = std::make_unique<ScriptRuntime>(scriptLoader_);
    } else if (!registry_.view<ScriptComponent>().empty()) {
        log::warn("A cena tem scripts, mas nenhum projeto para lê-los: eles não vão rodar");
    }

    // Actors: onSpawn de todos, GameMode (jogador e posses), beginPlay de todos.
    world_ = std::make_unique<GameWorld>(*this);
    world_->beginPlay();
    prepareRuntimeState(); // Pawns criados pelo GameMode
}

// Estado de execução das entidades que ainda não têm (no início do jogo e para as
// criadas durante o jogo, por scripts ou prefabs).
void Scene::prepareRuntimeState() {
    for (auto [e, transform, controller] :
         registry_.view<TransformComponent, CharacterControllerComponent>(entt::exclude<CharacterStateComponent>)
             .each()) {
        CharacterStateComponent state;
        state.spawn = transform.position;
        state.yaw = transform.rotation.z;
        registry_.emplace<CharacterStateComponent>(e, state);
        InterpolationComponent interpolation;
        interpolation.previous = interpolation.render = transform.position;
        interpolation.rotation = true;
        interpolation.previousRotation = interpolation.renderRotation = glm::quat(glm::radians(transform.rotation));
        registry_.emplace_or_replace<InterpolationComponent>(e, interpolation);
    }

    for (auto e : registry_.view<AnimatorComponent>(entt::exclude<AnimatorStateComponent>)) {
        registry_.emplace<AnimatorStateComponent>(e);
    }

    for (auto e : registry_.view<TriggerComponent>(entt::exclude<TriggerStateComponent>)) {
        registry_.emplace<TriggerStateComponent>(e);
    }

    for (auto e : registry_.view<AudioSourceComponent>(entt::exclude<AudioSourceStateComponent>)) {
        registry_.emplace<AudioSourceStateComponent>(e);
    }
    for (auto e : registry_.view<CharacterAudioComponent>(entt::exclude<CharacterAudioStateComponent>)) {
        registry_.emplace<CharacterAudioStateComponent>(e);
    }

    for (auto e : registry_.view<PawnComponent>(entt::exclude<PawnStateComponent>)) {
        registry_.emplace<PawnStateComponent>(e);
    }
    for (auto e : registry_.view<ControllerComponent>(entt::exclude<ControllerStateComponent>)) {
        registry_.emplace<ControllerStateComponent>(e);
    }

    for (auto [e, camera] : registry_.view<CameraComponent>(entt::exclude<CameraStateComponent>).each()) {
        CameraStateComponent state;
        const CameraTarget target = systems::cameraTarget(*this, handleOf(camera.target));
        state.zone = handleOf(camera.target) != entt::null ? systems::findCameraZone(*this, target.position) : entt::null;
        state.rig.reset(systems::cameraShot(*this, camera, state.zone), camera.follow, target);
        registry_.emplace<CameraStateComponent>(e, state);
    }
}

void Scene::setScriptLoader(ScriptLoader loader) {
    scriptLoader_ = std::move(loader);
}

void Scene::requestSound(SoundRequest request) {
    if (playing_ && !request.clip.empty()) {
        soundRequests_.push_back(std::move(request));
    }
}

std::vector<SoundRequest> Scene::takeSoundRequests() {
    return std::exchange(soundRequests_, {});
}

void Scene::endPlay() {
    if (world_) {
        world_->endPlay(); // endPlay(EndOfPlay) dos Actors, com a física e os scripts ainda vivos
        world_.reset();
    }
    if (scripts_) {
        scripts_->shutdown(*this);
        scripts_.reset();
    }
    soundRequests_.clear();
    playing_ = false;
    physics_.reset();
    registry_.clear<CharacterStateComponent, InterpolationComponent, CameraStateComponent,
                    AnimatorStateComponent, AudioSourceStateComponent, CharacterAudioStateComponent,
                    TriggerStateComponent, JointStateComponent, ActorStateComponent, PendingDestroyComponent,
                    PawnStateComponent, ControllerStateComponent>();
}

void Scene::update(float dt, const PlayerInput& input) {
    if (playing_) {
        if (scripts_) {
            scripts_->setInput(input);
        }
        if (world_) {
            IZI_PROFILE("Actors e controladores");
            world_->update(dt, input); // Controllers escrevem os comandos dos Pawns; tick
        }
        {
            IZI_PROFILE("Personagens (entrada)");
            systems::updateCharacterInput(*this, dt, input);
        }
        IZI_PROFILE("Animação");
        systems::updateAnimators(*this, dt);
    }
}

void Scene::fixedUpdate(float dt) {
    if (!playing_) {
        return;
    }
    for (auto [e, transform, interpolation] :
         registry_.view<TransformComponent, InterpolationComponent>().each()) {
        interpolation.previous = transform.position;
        if (interpolation.rotation) {
            interpolation.previousRotation = glm::quat(glm::radians(transform.rotation));
        }
    }
    if (scripts_) {
        IZI_PROFILE("Scripts");
        scripts_->update(*this, dt); // antes da física: o que o script mexe já vale neste passo
        prepareRuntimeState();
    }
    if (world_) {
        IZI_PROFILE("Actors (passo fixo)");
        world_->fixedUpdate(dt); // novos Actors (criados por scripts) e fixedTick
        prepareRuntimeState();
    }
    {
        IZI_PROFILE("Física: sincronizar");
        physics_->sync(*this, dt);
    }
    {
        IZI_PROFILE("Personagens");
        systems::stepCharacters(*this, dt);
    }
    {
        IZI_PROFILE("Física: passo");
        physics_->step(*this, dt);
    }
    IZI_PROFILE("Gatilhos");
    systems::updateTriggers(*this); // os scripts recebem onEnter/onExit no próximo passo
}

void Scene::lateUpdate(float dt, float alpha) {
    if (!playing_) {
        return;
    }
    for (auto [e, transform, interpolation] :
         registry_.view<TransformComponent, InterpolationComponent>().each()) {
        interpolation.render = glm::mix(interpolation.previous, transform.position, alpha);
        if (interpolation.rotation) {
            interpolation.renderRotation =
                glm::slerp(interpolation.previousRotation, glm::quat(glm::radians(transform.rotation)), alpha);
        }
    }
    if (world_) {
        IZI_PROFILE("Actors (depois da física)");
        world_->lateUpdate(dt);
    }
    IZI_PROFILE("Câmeras");
    systems::updateCameras(*this, dt);
}

namespace {
entt::entity primaryCamera(const entt::registry& registry, const std::vector<entt::entity>& order) {
    for (entt::entity handle : order) { // segue a ordem da cena: resultado determinístico
        const auto* camera = registry.try_get<CameraComponent>(handle);
        if (camera && camera->primary) {
            return handle;
        }
    }
    return entt::null;
}
} // namespace

std::optional<CameraData> Scene::activeCamera() const {
    const entt::entity chosen = primaryCamera(registry_, order_);
    if (chosen == entt::null) {
        return std::nullopt;
    }
    if (const auto* state = registry_.try_get<CameraStateComponent>(chosen)) {
        CameraData data = state->rig.data();
        const auto& camera = registry_.get<CameraComponent>(chosen);
        data.hasSubject = state->hasSubject;
        data.subject = state->subject;
        data.subjectHeight = std::max(camera.framing.aimHeight * 1.7f, 0.5f);
        data.fadeOccluders = camera.follow.fadeOccluders;
        return data;
    }
    // Prévia (editor): a tomada em que o jogo começaria.
    const auto& camera = registry_.get<CameraComponent>(chosen);
    const entt::entity target = handleOf(camera.target);
    const CameraTarget focus = systems::cameraTarget(*this, target);
    const entt::entity zone = target != entt::null ? systems::findCameraZone(*this, focus.position) : entt::null;
    CameraFollow follow = camera.follow;
    follow.handheld = 0.0f;
    CameraRig preview;
    preview.reset(systems::cameraShot(*this, camera, zone), follow, focus);
    return preview.data();
}

std::optional<float> Scene::cameraYaw() const {
    const entt::entity chosen = primaryCamera(registry_, order_);
    if (chosen == entt::null) {
        return std::nullopt;
    }
    if (const auto* state = registry_.try_get<CameraStateComponent>(chosen)) {
        return state->rig.controlYaw();
    }
    return registry_.get<CameraComponent>(chosen).framing.yaw;
}

std::optional<glm::vec3> Scene::cameraFocus() const {
    const entt::entity chosen = primaryCamera(registry_, order_);
    if (chosen == entt::null) {
        return std::nullopt;
    }
    if (const auto* state = registry_.try_get<CameraStateComponent>(chosen)) {
        return state->rig.focus();
    }
    const entt::entity target = handleOf(registry_.get<CameraComponent>(chosen).target);
    if (target == entt::null) {
        return std::nullopt;
    }
    return worldPosition(target);
}

glm::mat4 Scene::localMatrix(entt::entity handle, bool interpolated) const {
    TransformComponent transform = registry_.get<TransformComponent>(handle);
    if (const auto* interpolation = registry_.try_get<InterpolationComponent>(handle); interpolation && interpolated) {
        transform.position = interpolation->render;
        if (interpolation->rotation) {
            return glm::translate(glm::mat4(1.0f), transform.position) * glm::mat4_cast(interpolation->renderRotation) *
                   glm::scale(glm::mat4(1.0f), transform.scale);
        }
    }
    return transform.matrix();
}

glm::mat4 Scene::worldMatrix(entt::entity handle, bool interpolated) const {
    glm::mat4 world = localMatrix(handle, interpolated);
    int guard = 0; // protege contra arquivos com ciclo de pais
    for (entt::entity p = parentOf(handle); p != entt::null && guard < 256; p = parentOf(p), ++guard) {
        world = localMatrix(p, interpolated) * world;
    }
    return world;
}

glm::vec3 Scene::worldPosition(entt::entity handle) const {
    return glm::vec3(worldMatrix(handle)[3]);
}

void Scene::swap(Scene& other) noexcept {
    using std::swap;
    swap(registry_, other.registry_);
    swap(order_, other.order_);
    swap(index_, other.index_);
    swap(name_, other.name_);
    swap(environment_, other.environment_);
    swap(physicsSettings_, other.physicsSettings_);
    swap(gameMode_, other.gameMode_);
    swap(physics_, other.physics_);
    swap(world_, other.world_);
    swap(scripts_, other.scripts_);
    swap(soundRequests_, other.soundRequests_);
    swap(playing_, other.playing_);
    // O conteúdo mudou de dono: handles de Actor das duas cargas deixam de valer.
    newGeneration();
    other.newGeneration();
    if (world_) {
        world_->rebind(*this);
    }
    if (other.world_) {
        other.world_->rebind(other);
    }
}

} // namespace izi
