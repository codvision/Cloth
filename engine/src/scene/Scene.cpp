#include "izi/scene/Scene.h"

#include "izi/core/Log.h"
#include "izi/scene/Systems.h"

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
    const entt::entity handle = entity.handle();
    index_.erase(registry_.get<IdComponent>(handle).id);
    std::erase(order_, handle);
    registry_.destroy(handle);
}

Entity Scene::duplicateEntity(Entity source) {
    if (!source.valid()) {
        return {};
    }
    Entity copy = createEntity(source.name() + " (cópia)");
    copyComponents(registry_, source.handle(), copy.handle(), SerializableComponents{});

    // Coloca a cópia logo depois da original na hierarquia.
    order_.pop_back();
    const auto it = std::find(order_.begin(), order_.end(), source.handle());
    order_.insert(it == order_.end() ? order_.end() : it + 1, copy.handle());
    return copy;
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
    playing_ = false;
}

void Scene::beginPlay() {
    if (playing_) {
        return;
    }
    playing_ = true;

    for (auto [e, transform, controller] :
         registry_.view<TransformComponent, CharacterControllerComponent>().each()) {
        transform.position = plane_.project(transform.position);
        CharacterStateComponent state;
        state.spawn = transform.position;
        registry_.emplace_or_replace<CharacterStateComponent>(e, state);
        registry_.emplace_or_replace<InterpolationComponent>(
            e, InterpolationComponent{transform.position, transform.position});
    }

    for (auto [e, camera] : registry_.view<SideCameraComponent>().each()) {
        SideCamera sideCamera(camera.settings, plane_.z);
        const entt::entity target = handleOf(camera.target);
        sideCamera.snapTo(target != entt::null ? worldPosition(target) : glm::vec3(0.0f));
        registry_.emplace_or_replace<SideCameraStateComponent>(e, sideCamera);
    }
}

void Scene::endPlay() {
    playing_ = false;
    registry_.clear<CharacterStateComponent, InterpolationComponent, SideCameraStateComponent>();
}

void Scene::update(float dt, const PlayerInput& input) {
    if (playing_) {
        systems::updateCharacterInput(*this, dt, input);
    }
}

void Scene::fixedUpdate(float dt) {
    if (!playing_) {
        return;
    }
    for (auto [e, transform, interpolation] :
         registry_.view<TransformComponent, InterpolationComponent>().each()) {
        interpolation.previous = transform.position;
    }
    systems::stepCharacters(*this, dt);
}

void Scene::lateUpdate(float dt, float alpha) {
    if (!playing_) {
        return;
    }
    for (auto [e, transform, interpolation] :
         registry_.view<TransformComponent, InterpolationComponent>().each()) {
        interpolation.render = glm::mix(interpolation.previous, transform.position, alpha);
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

glm::mat4 Scene::worldMatrix(entt::entity handle) const {
    TransformComponent transform = registry_.get<TransformComponent>(handle);
    if (const auto* interpolation = registry_.try_get<InterpolationComponent>(handle)) {
        transform.position = interpolation->render;
    }
    return transform.matrix();
}

glm::vec3 Scene::worldPosition(entt::entity handle) const {
    if (const auto* interpolation = registry_.try_get<InterpolationComponent>(handle)) {
        return interpolation->render;
    }
    return registry_.get<TransformComponent>(handle).position;
}

void Scene::swap(Scene& other) noexcept {
    using std::swap;
    swap(registry_, other.registry_);
    swap(order_, other.order_);
    swap(index_, other.index_);
    swap(name_, other.name_);
    swap(environment_, other.environment_);
    swap(plane_, other.plane_);
    swap(playing_, other.playing_);
}

} // namespace izi
