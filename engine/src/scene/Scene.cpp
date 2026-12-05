#include "izi/scene/Scene.h"

#include "izi/core/Log.h"
#include "izi/scene/Systems.h"
#include "izi/script/ScriptRuntime.h"

#include <glm/common.hpp>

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

Scene::Scene() = default;
Scene::~Scene() = default;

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
    for (entt::entity handle : subtree) {
        index_.erase(registry_.get<IdComponent>(handle).id);
        std::erase(order_, handle);
        registry_.destroy(handle);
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
        if (auto* camera = registry_.try_get<SideCameraComponent>(copies[i])) {
            if (const auto it = remap.find(camera->target); it != remap.end()) {
                camera->target = it->second;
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
    registry_.clear();
    order_.clear();
    index_.clear();
    name_ = "Sem título";
    environment_ = {};
    plane_ = {};
    physicsSettings_ = {};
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
}

// Estado de execução das entidades que ainda não têm (no início do jogo e para as
// criadas durante o jogo, por scripts ou prefabs).
void Scene::prepareRuntimeState() {
    for (auto [e, transform, controller] :
         registry_.view<TransformComponent, CharacterControllerComponent>(entt::exclude<CharacterStateComponent>)
             .each()) {
        transform.position = plane_.project(transform.position);
        CharacterStateComponent state;
        state.spawn = transform.position;
        registry_.emplace<CharacterStateComponent>(e, state);
        registry_.emplace_or_replace<InterpolationComponent>(
            e, InterpolationComponent{transform.position, transform.position});
    }

    for (auto [e, transform, animator] :
         registry_.view<TransformComponent, AnimatorComponent>(entt::exclude<AnimatorStateComponent>).each()) {
        AnimatorStateComponent state;
        state.yaw = transform.rotation.y;
        registry_.emplace<AnimatorStateComponent>(e, state);
    }

    for (auto e : registry_.view<AudioSourceComponent>(entt::exclude<AudioSourceStateComponent>)) {
        registry_.emplace<AudioSourceStateComponent>(e);
    }
    for (auto e : registry_.view<CharacterAudioComponent>(entt::exclude<CharacterAudioStateComponent>)) {
        registry_.emplace<CharacterAudioStateComponent>(e);
    }

    for (auto [e, camera] : registry_.view<SideCameraComponent>(entt::exclude<SideCameraStateComponent>).each()) {
        SideCamera sideCamera(camera.settings, plane_.z);
        const entt::entity target = handleOf(camera.target);
        sideCamera.snapTo(target != entt::null ? worldPosition(target) : glm::vec3(0.0f));
        registry_.emplace<SideCameraStateComponent>(e, sideCamera);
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
    if (scripts_) {
        scripts_->shutdown(*this);
        scripts_.reset();
    }
    soundRequests_.clear();
    playing_ = false;
    physics_.reset();
    registry_.clear<CharacterStateComponent, InterpolationComponent, SideCameraStateComponent,
                    AnimatorStateComponent, AudioSourceStateComponent, CharacterAudioStateComponent>();
}

void Scene::update(float dt, const PlayerInput& input) {
    if (playing_) {
        if (scripts_) {
            scripts_->setInput(input);
        }
        systems::updateCharacterInput(*this, dt, input);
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
        interpolation.previousAngle = transform.rotation.z;
    }
    if (scripts_) {
        scripts_->update(*this, dt); // antes da física: o que o script mexe já vale neste passo
        prepareRuntimeState();
    }
    physics_->sync(*this, dt);
    systems::stepCharacters(*this, dt);
    physics_->step(*this, dt);
}

void Scene::lateUpdate(float dt, float alpha) {
    if (!playing_) {
        return;
    }
    for (auto [e, transform, interpolation] :
         registry_.view<TransformComponent, InterpolationComponent>().each()) {
        interpolation.render = glm::mix(interpolation.previous, transform.position, alpha);
        interpolation.renderAngle = glm::mix(interpolation.previousAngle, transform.rotation.z, alpha);
    }
    systems::updateSideCameras(*this, dt);
}

std::optional<CameraData> Scene::activeCamera() const {
    entt::entity chosen = entt::null;
    for (entt::entity handle : order_) { // segue a ordem da cena: resultado determinístico
        const auto* camera = registry_.try_get<SideCameraComponent>(handle);
        if (camera && camera->primary) {
            chosen = handle;
            break;
        }
    }
    if (chosen == entt::null) {
        return std::nullopt;
    }
    if (const auto* state = registry_.try_get<SideCameraStateComponent>(chosen)) {
        return state->camera.data();
    }
    const auto& camera = registry_.get<SideCameraComponent>(chosen);
    SideCamera preview(camera.settings, plane_.z);
    const entt::entity target = handleOf(camera.target);
    preview.snapTo(target != entt::null ? worldPosition(target) : glm::vec3(0.0f));
    return preview.data();
}

glm::mat4 Scene::localMatrix(entt::entity handle, bool interpolated) const {
    TransformComponent transform = registry_.get<TransformComponent>(handle);
    if (const auto* interpolation = registry_.try_get<InterpolationComponent>(handle); interpolation && interpolated) {
        transform.position = interpolation->render;
        if (interpolation->rotation) {
            transform.rotation.z = interpolation->renderAngle;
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
    swap(plane_, other.plane_);
    swap(physicsSettings_, other.physicsSettings_);
    swap(physics_, other.physics_);
    swap(scripts_, other.scripts_);
    swap(soundRequests_, other.soundRequests_);
    swap(playing_, other.playing_);
}

} // namespace izi
