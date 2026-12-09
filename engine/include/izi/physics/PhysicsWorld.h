#pragma once

#include <entt/entity/entity.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/vec3.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace izi {

class Scene;
struct CharacterControllerComponent;
struct CharacterStateComponent;

// Configuração da física de uma cena (salva no arquivo).
struct PhysicsSettings {
    glm::vec3 gravity{0.0f, 0.0f, -20.0f}; // m/s², Z para cima (os personagens usam a própria gravidade)
    int subSteps = 1;                      // passos de colisão por passo fixo: mais = mais estável, mais custo
};

// Cápsula do personagem, já com a escala aplicada. `offset` vai da origem da entidade
// (os pés, normalmente) até o centro da cápsula.
struct CharacterCapsule {
    float radius = 0.3f;
    float height = 1.7f; // total, com as pontas
    glm::vec3 offset{0.0f, 0.0f, 0.85f};
};

// Mundo de física 3D (Jolt). Existe só durante o jogo: a Scene o cria em beginPlay() e o
// destrói em endPlay(). A Jolt não aparece neste cabeçalho.
//
// A cada passo fixo:
//   sync()   cria, atualiza ou remove corpos conforme os componentes (inclusive edições
//            feitas no inspetor durante o jogo);
//   moveCharacter() move cada personagem (CharacterVirtual da Jolt): desliza em paredes,
//            sobe rampas e degraus, gruda no chão ao descer, empurra objetos e é levado
//            por plataformas;
//   step()   avança a simulação, devolve as poses dos corpos dinâmicos às entidades e
//            lê as juntas (ângulo, força; quebra as que passaram do limite).
// As juntas (JointComponent) são montadas no sync(), depois dos corpos.
class PhysicsWorld {
public:
    explicit PhysicsWorld(const PhysicsSettings& settings);
    ~PhysicsWorld();

    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;

    void sync(Scene& scene, float dt);
    void step(Scene& scene, float dt);

    // Move o personagem `e` a partir de `position` (origem da entidade) com a velocidade
    // própria do estado. Atualiza posição, velocidade, chão e contadores de pouso.
    void moveCharacter(entt::entity e, const CharacterControllerComponent& controller,
                       CharacterStateComponent& state, glm::vec3& position, const CharacterCapsule& capsule,
                       bool jumped, float dt);
    // Teletransporte (renascer): sem arrastar nada no caminho.
    void teleportCharacter(entt::entity e, const glm::vec3& position);

    struct RayHit {
        entt::entity entity = entt::null;
        glm::vec3 point{0.0f};
        glm::vec3 normal{0.0f};
        float fraction = 1.0f;
    };
    // Primeiro colisor no caminho de `from` a `to` (ignora personagens).
    std::optional<RayHit> raycast(const glm::vec3& from, const glm::vec3& to) const;
    // Esfera de raio `radius` lançada de `from` a `to`, só contra o cenário parado (corpos
    // estáticos). Fração do caminho até o primeiro toque. Uma esfera que já começa dentro
    // de algo não conta (fração 0 é descartada). Usado pela câmera para não entrar em paredes.
    // `accept` (opcional) escolhe quais entidades contam.
    std::optional<float> sphereCastStatic(const glm::vec3& from, const glm::vec3& to, float radius,
                                          const std::function<bool(entt::entity)>& accept = {}) const;

    // Corpos dinâmicos (usados pelos scripts). Sem corpo dinâmico na entidade: nada muda e
    // velocity() devolve nullopt. Corpos criados neste passo só existem após o sync().
    std::optional<glm::vec3> velocity(entt::entity e) const;
    bool setVelocity(entt::entity e, const glm::vec3& velocity);
    bool applyImpulse(entt::entity e, const glm::vec3& impulse); // N·s, no centro de massa

    // Pares de entidades encostadas depois do último step() (cada par uma vez, o menor
    // handle primeiro): corpos entre si e personagens com o que tocaram. Corpos parados
    // ("dormindo") continuam encostados.
    const std::vector<std::pair<entt::entity, entt::entity>>& touching() const;

    // Personagens e corpos que se movem (dinâmicos e cinemáticos) que cruzam a caixa.
    // `halfExtents` é metade do tamanho; a caixa gira com `rotation`. Sem repetições.
    std::vector<entt::entity> overlapBox(const glm::vec3& center, const glm::quat& rotation,
                                         const glm::vec3& halfExtents) const;

    std::size_t bodyCount() const;
    std::size_t jointCount() const; // juntas montadas agora (sem as quebradas)
    void setGravity(const glm::vec3& gravity);
    glm::vec3 gravity() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace izi
