#pragma once

// Gameplay framework: Actor, Pawn, Character, PlayerCharacter e Controllers.
//
// Um Actor NÃO é uma segunda entidade: é um handle para uma entidade da Scene (EnTT). Ele
// guarda o UUID persistente, o handle do EnTT e uma "geração" da cena; fica inválido quando
// a entidade é destruída, quando a cena é limpa ou recarregada (outra geração) e quando o
// objeto Scene deixa de existir. Copiar um Actor é barato; guardá-lo entre quadros é seguro.
//
// Pawn, Character, PlayerCharacter, Controller, PlayerController e AIController são o mesmo
// handle com uma verificação de componentes e métodos a mais (composição, não herança de
// dados): Pawn = PawnComponent; Character = Pawn + CharacterControllerComponent; Controller =
// ControllerComponent. `X::from(actor)` devolve um handle vazio se a entidade não for um X.
//
// Detalhes e exemplos: docs/GAMEPLAY.md.

#include "izi/core/Assert.h"
#include "izi/core/UUID.h"
#include "izi/scene/Components.h"
#include "izi/scene/Entity.h"

#include <entt/entity/registry.hpp>
#include <glm/vec3.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace izi {

class Scene;
class GameWorld;
struct SceneLifetime;
class Controller;

// Onde e como criar um Actor.
struct SpawnParams {
    std::string name{};         // vazio = o nome do tipo
    glm::vec3 position{0.0f};   // local ao pai (no mundo, sem pai)
    glm::vec3 rotation{0.0f};   // graus
    glm::vec3 scale{1.0f};
    UUID parent = UUID::null(); // pai na hierarquia (nulo = raiz)
};

class Actor {
public:
    static constexpr std::string_view kTypeName = "Actor";

    Actor() = default;
    // Handles para uma entidade que já existe (vazio se ela não existir na cena).
    static Actor of(Scene& scene, entt::entity handle);
    static Actor of(Scene& scene, UUID id);
    static Actor of(Scene& scene, const Entity& entity);
    static Actor from(const Actor& actor) { return actor; } // como Pawn::from etc. (templates)

    // ---- Validade ---------------------------------------------------------
    // A entidade existe, na mesma cena e na mesma carga dela.
    bool valid() const;
    explicit operator bool() const { return valid(); }
    // GameWorld::destroy() foi pedido e ainda não aconteceu (os callbacks já pulam este Actor).
    bool pendingDestroy() const;
    // beginPlay já foi chamado (só Actors com ActorComponent têm ciclo de vida).
    bool hasBegunPlay() const;

    // ---- Identidade -------------------------------------------------------
    UUID id() const { return id_; } // continua legível depois de inválido (para mensagens)
    entt::entity handle() const;    // entt::null se inválido
    Entity entity() const;          // vazia se inválido
    Scene* scene() const;           // nullptr se a cena sumiu ou foi recarregada
    GameWorld* world() const;           // nullptr fora do jogo

    // Tipo registrado (ActorComponent::type); "Actor" para entidades sem ActorComponent.
    std::string typeName() const;
    // É deste tipo ou de um derivado? Os tipos embutidos olham os componentes ("Pawn",
    // "Character", "Controller"...); os outros seguem a cadeia de pais do registro.
    bool isA(std::string_view type) const;

    std::string name() const;
    void setName(std::string name) const;

    // ---- Transformação ----------------------------------------------------
    // Local ao pai (igual ao inspetor). Mover um personagem por aqui o teleporta.
    glm::vec3 position() const;
    void setPosition(const glm::vec3& position) const;
    glm::vec3 rotation() const; // graus
    void setRotation(const glm::vec3& degrees) const;
    glm::vec3 scale() const;
    void setScale(const glm::vec3& scale) const;
    glm::vec3 worldPosition() const;
    TransformComponent* transform() const; // nullptr se inválido

    // ---- Componentes (o registry da cena; não há outro) ------------------
    template <class T, class... Args>
    T& add(Args&&... args) const {
        entt::registry* r = registryOrNull();
        IZI_ASSERT(r, "Actor inválido");
        return r->emplace_or_replace<T>(handle_, std::forward<Args>(args)...);
    }
    template <class T>
    T& get() const {
        entt::registry* r = registryOrNull();
        IZI_ASSERT(r && r->all_of<T>(handle_), "Actor inválido ou sem o componente");
        return r->get<T>(handle_);
    }
    template <class T>
    T* tryGet() const {
        entt::registry* r = registryOrNull();
        return r ? r->try_get<T>(handle_) : nullptr;
    }
    template <class T>
    bool has() const {
        entt::registry* r = registryOrNull();
        return r && r->all_of<T>(handle_);
    }
    template <class T>
    bool remove() const {
        entt::registry* r = registryOrNull();
        return r && r->remove<T>(handle_) > 0;
    }

    // ---- Hierarquia (a da Scene) -----------------------------------------
    Actor parent() const;
    std::vector<Actor> children() const;
    // Falha (false) em ciclos e para personagens (a física deles é no espaço do mundo).
    bool attachTo(const Actor& parent, bool keepWorldTransform = true) const;
    bool detach(bool keepWorldTransform = true) const;

    // Mesma entidade da mesma carga da mesma cena.
    bool operator==(const Actor& other) const;

protected:
    entt::registry* registryOrNull() const;

private:
    friend class GameWorld;

    std::weak_ptr<const SceneLifetime> lifetime_;
    std::uint64_t generation_ = 0;
    entt::entity handle_ = entt::null;
    UUID id_ = UUID::null();
};

// ---------------------------------------------------------------------------
// Pawn: pode ser possuído por um Controller.
// ---------------------------------------------------------------------------
class Pawn : public Actor {
public:
    static constexpr std::string_view kTypeName = "Pawn";

    Pawn() = default;
    static Pawn from(const Actor& actor); // vazio se não tiver PawnComponent

    bool valid() const { return Actor::valid() && has<PawnComponent>(); }
    explicit operator bool() const { return valid(); }

    Controller controller() const; // vazio sem dono (ou fora do jogo)
    bool possessed() const;
    PawnCommand command() const; // comando deste quadro (zerado sem dono)

protected:
    explicit Pawn(const Actor& actor) : Actor(actor) {}
};

// ---------------------------------------------------------------------------
// Character: Pawn com o personagem físico (CharacterVirtual da Jolt, via PhysicsWorld).
// ---------------------------------------------------------------------------
class Character : public Pawn {
public:
    static constexpr std::string_view kTypeName = "Character";

    Character() = default;
    static Character from(const Actor& actor); // Pawn + CharacterControllerComponent

    bool valid() const { return Pawn::valid() && has<CharacterControllerComponent>(); }
    explicit operator bool() const { return valid(); }

    // Ajustes de movimento (velocidades, pulo, gravidade, rampa, degrau...).
    CharacterControllerComponent& movement() const { return get<CharacterControllerComponent>(); }
    // Estado de execução: nullptr fora do jogo.
    const CharacterStateComponent* state() const { return tryGet<CharacterStateComponent>(); }

    glm::vec3 velocity() const; // própria, sem a do chão (zero fora do jogo)
    bool grounded() const;
    MovementMode mode() const;
    glm::vec2 desiredDirection() const;
    // Impulso para cima (trampolim, explosão): vale como um pulo que não é cortado.
    void launch(float upSpeed) const;
    // Raio e altura da cápsula (com a escala); sem CapsuleColliderComponent, a padrão.
    float capsuleRadius() const;
    float capsuleHeight() const;

protected:
    explicit Character(const Actor& actor) : Pawn(actor) {}
};

// PlayerCharacter: Character feito para o jogador (possuir automático: jogador), ou
// qualquer Character que um controlador de jogador possua agora.
class PlayerCharacter : public Character {
public:
    static constexpr std::string_view kTypeName = "PlayerCharacter";

    PlayerCharacter() = default;
    static PlayerCharacter from(const Actor& actor);

    bool valid() const;
    explicit operator bool() const { return valid(); }

private:
    explicit PlayerCharacter(const Actor& actor) : Character(actor) {}
};

// ---------------------------------------------------------------------------
// Controllers
// ---------------------------------------------------------------------------
class Controller : public Actor {
public:
    static constexpr std::string_view kTypeName = "Controller";

    Controller() = default;
    static Controller from(const Actor& actor); // vazio se não tiver ControllerComponent

    bool valid() const { return Actor::valid() && has<ControllerComponent>(); }
    explicit operator bool() const { return valid(); }

    ControllerKind kind() const;
    Pawn pawn() const; // Pawn possuído agora (vazio sem nenhum ou fora do jogo)
    // Possui `pawn` (solta o anterior). Falha fora do jogo, se o Pawn já tiver outro dono ou
    // não aceitar este tipo de controlador; `why` diz o motivo.
    bool possess(const Pawn& pawn, std::string* why = nullptr) const;
    void unpossess() const;

protected:
    explicit Controller(const Actor& actor) : Actor(actor) {}
};

class PlayerController : public Controller {
public:
    static constexpr std::string_view kTypeName = "PlayerController";

    PlayerController() = default;
    static PlayerController from(const Actor& actor);

    bool valid() const { return Controller::valid() && kind() == ControllerKind::Player; }
    explicit operator bool() const { return valid(); }

    ControllerActions& actions() const { return get<ControllerComponent>().actions; }

private:
    explicit PlayerController(const Actor& actor) : Controller(actor) {}
};

// Controlador de IA: comandos dados pelo código. Sem navegação: moveTo anda em linha reta.
class AIController : public Controller {
public:
    static constexpr std::string_view kTypeName = "AIController";

    AIController() = default;
    static AIController from(const Actor& actor);

    bool valid() const { return Controller::valid() && kind() == ControllerKind::AI; }
    explicit operator bool() const { return valid(); }

    // Direção no mundo (X/Y, -1..1); continua até mudar ou stop(). Cancela o moveTo.
    void setMove(const glm::vec2& direction) const;
    void setSprint(bool sprint) const;
    void jump() const; // um pulo (o Pawn precisa estar no chão)
    // Anda em linha reta até `target` (XY) e para a `acceptRadius` metros dele.
    void moveTo(const glm::vec3& target, float acceptRadius = 0.5f) const;
    void stop() const;
    MoveStatus moveStatus() const;

private:
    explicit AIController(const Actor& actor) : Controller(actor) {}
    ControllerStateComponent* aiState() const;
};

} // namespace izi
