#pragma once

#include <entt/entity/entity.hpp>
#include <glm/vec2.hpp>

#include <cstddef>
#include <memory>
#include <optional>

namespace izi {

class Scene;
struct CharacterControllerComponent;
struct CharacterStateComponent;

// Configuração da física de uma cena (salva no arquivo).
struct PhysicsSettings {
    glm::vec2 gravity{0.0f, -20.0f}; // m/s² (os personagens usam a própria gravidade)
    int subSteps = 4;                // mais = pilhas de caixas mais estáveis, mais custo
};

// Mundo de física 2D (Box2D) do plano de jogo. Existe só durante o jogo: a Scene o cria
// em beginPlay() e o destrói em endPlay(). O Box2D não aparece neste cabeçalho.
//
// A cada passo fixo:
//   sync()   cria, atualiza ou remove corpos conforme os componentes (inclusive edições
//            feitas no inspetor durante o jogo);
//   moveCharacter() move cada personagem com o "mover" do Box2D: desliza em paredes,
//            sobe rampas, gruda no chão ao descer e empurra objetos;
//   step()   avança a simulação e devolve as posições dos corpos dinâmicos às entidades.
class PhysicsWorld {
public:
    explicit PhysicsWorld(const PhysicsSettings& settings);
    ~PhysicsWorld();

    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;

    void sync(Scene& scene, float dt);
    void step(Scene& scene, float dt);

    // Move o personagem `e` (posição = centro do colisor) com a velocidade do estado.
    // Atualiza posição, velocidade, chão e contadores de pouso.
    void moveCharacter(Scene& scene, entt::entity e, const CharacterControllerComponent& controller,
                       CharacterStateComponent& state, glm::vec2& center, glm::vec2 halfSize,
                       bool jumped, float dt);
    // Teletransporte (renascer): sem arrastar nada no caminho.
    void teleportCharacter(entt::entity e, glm::vec2 center);

    struct RayHit {
        entt::entity entity = entt::null;
        glm::vec2 point{0.0f};
        glm::vec2 normal{0.0f};
        float fraction = 1.0f;
    };
    // Primeiro colisor no caminho de `from` a `to` (ignora personagens).
    std::optional<RayHit> raycast(glm::vec2 from, glm::vec2 to) const;

    // Corpos dinâmicos (usados pelos scripts). Sem corpo dinâmico na entidade: nada muda e
    // velocity() devolve nullopt. Corpos criados neste passo só existem após o sync().
    std::optional<glm::vec2> velocity(entt::entity e) const;
    bool setVelocity(entt::entity e, glm::vec2 velocity);
    bool applyImpulse(entt::entity e, glm::vec2 impulse); // N·s, no centro de massa

    std::size_t bodyCount() const;
    void setGravity(glm::vec2 gravity);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace izi
