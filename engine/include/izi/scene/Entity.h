#pragma once

#include "izi/scene/Components.h"

#include <entt/entity/registry.hpp>

#include <string>
#include <utility>

namespace izi {

// Referência leve para uma entidade da cena. Pode ser copiada à vontade;
// fica inválida se a entidade for destruída ou a cena recarregada.
class Entity {
public:
    Entity() = default;
    Entity(entt::entity handle, entt::registry* registry) : handle_(handle), registry_(registry) {}

    template <class T, class... Args>
    T& add(Args&&... args) {
        return registry_->emplace_or_replace<T>(handle_, std::forward<Args>(args)...);
    }
    template <class T>
    T& get() const {
        return registry_->get<T>(handle_);
    }
    template <class T>
    T* tryGet() const {
        return registry_->try_get<T>(handle_);
    }
    template <class T>
    bool has() const {
        return registry_->all_of<T>(handle_);
    }
    template <class T>
    void remove() {
        registry_->remove<T>(handle_);
    }

    UUID id() const { return get<IdComponent>().id; }
    std::string& name() const { return get<NameComponent>().name; }

    bool valid() const { return registry_ && registry_->valid(handle_); }
    explicit operator bool() const { return valid(); }

    entt::entity handle() const { return handle_; }

    bool operator==(const Entity& other) const = default;

private:
    entt::entity handle_ = entt::null;
    entt::registry* registry_ = nullptr;
};

} // namespace izi
