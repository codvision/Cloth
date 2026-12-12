#pragma once

#include "izi/core/UUID.h"
#include "izi/scene/AnimationGraph.h"
#include "izi/scene/CameraData.h"
#include "izi/scene/Entity.h"
#include "izi/gameplay/GameMode.h"
#include "izi/physics/PhysicsWorld.h"
#include "izi/scene/Environment.h"
#include "izi/scene/PlayerInput.h"
#include "izi/script/ScriptRuntime.h"

#include <entt/entity/registry.hpp>
#include <glm/mat4x4.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace izi {

class ActorTypeRegistry;
class GameWorld;
class Scene;

// Identidade de uma carga da cena, para os handles de Actor (izi/gameplay/Actor.h). O objeto
// fica com a Scene a vida toda; a geração muda quando o conteúdo é trocado (carregar,
// clear()). Quando a Scene é destruída, os weak_ptr que apontam para cá expiram.
struct SceneLifetime {
    Scene* scene = nullptr;
    std::uint64_t generation = 1;
};

// Som avulso pedido pelo jogo (scripts); o SceneAudio toca e esvazia a fila.
struct SoundRequest {
    std::string clip;
    glm::vec3 position{0.0f};
    float volume = 1.0f;
};

// Uma cena: entidades (ECS), ambiente e simulação.
//
// Ciclo de simulação, por quadro:
//   update(dt, input)       -> intenções (passo variável)
//   fixedUpdate(dt) x N     -> física e jogo (passo fixo)
//   lateUpdate(dt, alpha)   -> interpolação e câmeras
class Scene {
public:
    Scene();
    ~Scene();

    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;

    // ---- Entidades -------------------------------------------------------
    Entity createEntity(std::string name = "Entidade", UUID id = UUID());
    // Destrói também os filhos. Durante o jogo, os Actors recebem endPlay(Destroyed) antes
    // e perdem a posse (Pawn <-> Controller).
    void destroyEntity(Entity entity);
    Entity duplicateEntity(Entity source); // duplica com os filhos (novos UUIDs)

    Entity findById(UUID id);
    Entity findByName(std::string_view name);
    entt::entity handleOf(UUID id) const;
    Entity wrap(entt::entity handle) { return {handle, &registry_}; }

    // ---- Hierarquia (pai/filho) -----------------------------------------
    // Muda o pai (`parent` vazio = vira raiz). Com keepWorldTransform, o objeto não se mexe
    // na tela. Falha (false) se criar um ciclo ou se o filho for um personagem.
    bool setParent(Entity child, Entity parent, bool keepWorldTransform = true);
    entt::entity parentOf(entt::entity handle) const; // entt::null se for raiz
    std::vector<entt::entity> childrenOf(entt::entity handle) const; // na ordem da cena
    bool isAncestor(entt::entity ancestor, entt::entity handle) const;
    // Coloca `handle` (e seus filhos) logo antes/depois de `anchor` na ordem da cena.
    void moveInOrder(entt::entity handle, entt::entity anchor, bool after);
    // Conserta pais vindos de arquivo: pai inexistente ou ciclo (A filho de B filho de A)
    // viram raiz. Devolve as entidades que perderam o pai.
    std::vector<entt::entity> repairHierarchy();

    // Entidades na ordem da hierarquia (determinística, usada ao salvar).
    const std::vector<entt::entity>& entities() const { return order_; }
    std::size_t entityCount() const { return order_.size(); }

    void clear();

    // ---- Configuração ----------------------------------------------------
    std::string& name() { return name_; }
    const std::string& name() const { return name_; }
    Environment& environment() { return environment_; }
    const Environment& environment() const { return environment_; }
    PhysicsSettings& physicsSettings() { return physicsSettings_; }
    const PhysicsSettings& physicsSettings() const { return physicsSettings_; }
    GameModeSettings& gameMode() { return gameMode_; }
    const GameModeSettings& gameMode() const { return gameMode_; }
    // Tipos de Actor conhecidos (embutidos + os que o jogo registrar). É do host, como o
    // leitor de scripts: continua o mesmo ao carregar outra cena.
    ActorTypeRegistry& actorTypes() { return *actorTypes_; }
    const ActorTypeRegistry& actorTypes() const { return *actorTypes_; }
    // Para os handles de Actor: muda de geração quando o conteúdo é trocado.
    std::weak_ptr<const SceneLifetime> lifetime() const { return lifetime_; }
    std::uint64_t generation() const { return lifetime_->generation; }

    // ---- Simulação -------------------------------------------------------
    bool isPlaying() const { return playing_; }
    // Mundo de física: existe só durante o jogo (nullptr ao editar).
    PhysicsWorld* physics() { return physics_.get(); }
    const PhysicsWorld* physics() const { return physics_.get(); }
    // Scripts: o host (editor, player) diz de onde lê-los antes do beginPlay().
    void setScriptLoader(ScriptLoader loader);
    // Duração dos clipes (para tempo de saída e eventos de animação que dão a volta).
    void setClipDurations(ClipDurationLookup lookup) { clipDurations_ = std::move(lookup); }
    float clipDuration(const std::string& mesh, const std::string& clip) const {
        return clipDurations_ ? clipDurations_(mesh, clip) : -1.0f;
    }
    ScriptRuntime* scripts() { return scripts_.get(); }
    // Gameplay (Actors, Controllers, GameMode): existe só durante o jogo, como a física.
    GameWorld* world() { return world_.get(); }
    const GameWorld* world() const { return world_.get(); }
    // O leitor de arquivos do projeto (o mesmo dos scripts): prefabs criados no jogo.
    const ScriptLoader& fileLoader() const { return scriptLoader_; }
    void requestSound(SoundRequest request);
    std::vector<SoundRequest> takeSoundRequests();
    void beginPlay();
    void endPlay();
    void update(float dt, const PlayerInput& input);
    void fixedUpdate(float dt);
    void lateUpdate(float dt, float alpha);

    // Câmera principal da cena. Fora do modo de jogo, mostra uma prévia
    // do enquadramento inicial.
    std::optional<CameraData> activeCamera() const;
    // Ângulo horizontal da tomada atual da câmera principal (graus em Z, 0 = +Y): a
    // entrada do jogador é relativa a ele (CameraRig::controlYaw). nullopt sem câmera.
    std::optional<float> cameraYaw() const;
    // Ponto que a câmera principal acompanha (o ouvinte do áudio). nullopt sem câmera.
    std::optional<glm::vec3> cameraFocus() const;

    // Matriz/posição para desenhar (já interpoladas durante o jogo e com os pais aplicados).
    // Com interpolated = false: o estado da simulação no último passo fixo (física).
    glm::mat4 localMatrix(entt::entity handle, bool interpolated = true) const;
    glm::mat4 worldMatrix(entt::entity handle, bool interpolated = true) const;
    glm::vec3 worldPosition(entt::entity handle) const;

    entt::registry& registry() { return registry_; }
    const entt::registry& registry() const { return registry_; }

    // Troca todo o conteúdo com outra cena (permite carregar de forma atômica).
    void swap(Scene& other) noexcept;

private:
    friend class GameWorld;

    void collectSubtree(entt::entity handle, std::vector<entt::entity>& out) const;
    void prepareRuntimeState();
    void newGeneration();

    entt::registry registry_;
    std::vector<entt::entity> order_;
    std::unordered_map<UUID, entt::entity> index_;
    std::string name_ = "Sem título";
    Environment environment_;
    PhysicsSettings physicsSettings_;
    GameModeSettings gameMode_;
    std::shared_ptr<SceneLifetime> lifetime_;
    std::unique_ptr<ActorTypeRegistry> actorTypes_; // do host: não muda ao carregar outra cena
    std::unique_ptr<PhysicsWorld> physics_;
    std::unique_ptr<GameWorld> world_;
    std::unique_ptr<ScriptRuntime> scripts_;
    ScriptLoader scriptLoader_; // do host: não muda ao carregar outra cena
    ClipDurationLookup clipDurations_; // do host também
    std::vector<SoundRequest> soundRequests_;
    bool playing_ = false;
};

} // namespace izi
