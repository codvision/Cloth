#pragma once

// GameWorld: o gameplay da cena durante o jogo (Actors, Controllers, GameMode). A Scene cria um
// em beginPlay() e o apaga em endPlay(), como o mundo de física; fora do jogo,
// Scene::world() é nullptr. Ele não guarda entidades: tudo está no registry da cena, e o
// GameWorld só guarda os comportamentos em C++ e as filas de cada quadro.
//
// Onde entra no laço do jogo (Scene):
//   update(dt, input):  novos Actors -> Controllers (entrada -> comando do Pawn) -> tick
//                       -> destruições pendentes -> personagens leem os comandos -> animação
//   fixedUpdate(dt):    scripts -> novos Actors -> fixedTick -> destruições -> física
//   lateUpdate(dt):     interpolação -> lateTick -> destruições -> câmeras
//
// Spawn e destruição durante os callbacks são seguros: um Actor criado num tick recebe
// onSpawn e beginPlay na hora, mas só começa a receber ticks no quadro seguinte; um
// destroy() pedido num callback marca o Actor (os próximos callbacks o pulam) e ele some
// no fim da etapa, na ordem dos pedidos.

#include "izi/gameplay/Actor.h"
#include "izi/gameplay/ActorTypes.h"
#include "izi/gameplay/GameMode.h"
#include "izi/scene/PlayerInput.h"

#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace izi {

class Scene;

// Troca de dono de um Pawn (os scripts recebem onPossessed/onUnpossessed no Pawn e
// onPossess/onUnpossess no Controller).
struct PossessionEvent {
    UUID pawn = UUID::null();
    UUID controller = UUID::null();
    bool possessed = false; // false = soltou
};

class GameWorld {
public:
    explicit GameWorld(Scene& scene);
    ~GameWorld();

    GameWorld(const GameWorld&) = delete;
    GameWorld& operator=(const GameWorld&) = delete;

    Scene& scene() const { return *scene_; }
    const ActorTypeRegistry& types() const;

    // ---- Criar e destruir --------------------------------------------------
    // Cria um Actor do tipo registrado `type`, chama onSpawn e beginPlay. Atômico: com
    // tipo desconhecido ou montagem que falha, nada fica na cena (Actor vazio + `error`).
    Actor spawn(std::string_view type, const SpawnParams& params = {}, std::string* error = nullptr);
    template <class T>
    T spawn(const SpawnParams& params = {}, std::string* error = nullptr) {
        return T::from(spawn(T::kTypeName, params, error));
    }
    // Instancia um prefab do projeto (lido pelo leitor de arquivos da cena) como Actor. A
    // raiz vira o Actor (ganha ActorComponent se não tiver); devolve vazio se falhar.
    Actor spawnPrefab(const std::string& path, const SpawnParams& params = {}, std::string* error = nullptr);
    // Destrói o Actor e os filhos (endPlay(Destroyed) antes). Dentro de um callback ou de
    // uma etapa da cena, fica pendente até o fim da etapa; fora, acontece na hora.
    void destroy(const Actor& actor);

    // ---- Posse -------------------------------------------------------------
    bool possess(const Controller& controller, const Pawn& pawn, std::string* why = nullptr);
    void unpossess(const Controller& controller);

    // ---- Jogador -----------------------------------------------------------
    PlayerController playerController() const; // o primeiro controlador de jogador
    Pawn playerPawn() const;                    // o Pawn que ele possui
    bool gameModeStarted() const { return gameModeStarted_; }

    // ---- Consultas ---------------------------------------------------------
    ActorBehavior* behavior(const Actor& actor) const;
    template <class B>
    B* behaviorAs(const Actor& actor) const {
        return dynamic_cast<B*>(behavior(actor));
    }
    std::size_t behaviorCount() const { return behaviors_.size(); }
    // Eventos de posse ainda não entregues aos scripts (o ScriptRuntime esvazia).
    std::vector<PossessionEvent> takePossessionEvents();

    // ---- Usados pela Scene (não chame de fora) -----------------------------
    void beginPlay();
    void update(float dt, const PlayerInput& input);
    void fixedUpdate(float dt);
    void lateUpdate(float dt);
    void endPlay();
    void entitiesDestroying(std::span<const entt::entity> handles);
    void entitiesDestroyed();
    void rebind(Scene& scene) { scene_ = &scene; }

private:
    enum class Callback { Tick, FixedTick, LateTick };

    struct Phase; // conta etapas aninhadas (destruições ficam pendentes dentro delas)

    void discoverActors();
    void enter(entt::entity handle, std::vector<UUID>* pendingBegin);
    void callBeginPlay(UUID id);
    void runCallbacks(Callback callback, float dt);
    void flushDestroyQueue();
    void validateLinks();
    void updateControllers(float dt, const PlayerInput& input);
    void startGameMode();
    void possessPlacedControllers();
    void autoPossess(const Pawn& pawn);
    void unlink(const Controller& controller, const Pawn& pawn);
    void followWithCamera(const Pawn& pawn, const Pawn& previous);
    Pawn spawnDefaultPawn(const SpawnParams& params);
    Actor wrap(entt::entity handle) const;
    Actor wrap(UUID id) const;

    Scene* scene_;
    std::unordered_map<UUID, std::unique_ptr<ActorBehavior>> behaviors_;
    std::vector<UUID> order_; // Actors com comportamento, na ordem em que entraram no jogo
    std::vector<std::unique_ptr<ActorBehavior>> graveyard_; // apagados no meio de um callback
    std::vector<UUID> destroyQueue_;
    std::vector<PossessionEvent> possessionEvents_;
    int depth_ = 0;          // etapas/callbacks em andamento
    bool starting_ = false;  // dentro do beginPlay: beginPlay dos novos fica para o fim
    std::vector<UUID> pendingBegin_;
    bool gameModeStarted_ = false;
    bool ending_ = false;
    bool flushing_ = false;
};

} // namespace izi
