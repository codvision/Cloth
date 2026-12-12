#pragma once

// Tipos de Actor ("classes") e comportamentos em C++.
//
// Um tipo tem um nome, um pai (herda a montagem e o comportamento dele), uma função que
// monta a entidade (acrescenta componentes) e, opcionalmente, uma fábrica de
// ActorBehavior: o código que recebe os callbacks do ciclo de vida durante o jogo.
//
//   registry.add({.name = "Porta", .parent = "Actor", .label = "Porta",
//                 .setup = [](const Actor& a, std::string&) { a.add<BoxColliderComponent>(); return true; },
//                 .behavior = [] { return std::make_unique<PortaBehavior>(); }});
//
// O nome do tipo vai para o arquivo de cena (ActorComponent::type): ao abrir a cena no
// jogo, cada Actor recebe o comportamento do seu tipo. Um tipo que o executável não
// registrou não perde dados: o Actor funciona, só sem comportamento (aviso no log).

#include "izi/gameplay/Actor.h"

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace izi {

enum class EndPlayReason : std::uint8_t {
    Destroyed, // destruído durante o jogo
    EndOfPlay, // o jogo acabou (parar no editor, trocar de cena, fechar)
};

// Código de um tipo de Actor. Uma instância por Actor, criada quando ele entra no jogo.
// Ordem garantida, cada um no máximo uma vez por vida do Actor:
//   onSpawn -> beginPlay -> (tick, fixedTick, lateTick)* -> endPlay
// Actors que já estavam na cena recebem todos os onSpawn antes do primeiro beginPlay.
// Nenhum callback roda depois do endPlay, nem para Actors com destruição pendente.
class ActorBehavior {
public:
    virtual ~ActorBehavior() = default;

    virtual void onSpawn(const Actor& self) { (void)self; }
    virtual void beginPlay(const Actor& self) { (void)self; }
    virtual void tick(const Actor& self, float dt) { (void)self, (void)dt; }      // a cada quadro
    virtual void fixedTick(const Actor& self, float dt) { (void)self, (void)dt; } // passo fixo (60 Hz)
    virtual void lateTick(const Actor& self, float dt) { (void)self, (void)dt; }  // depois da física
    virtual void endPlay(const Actor& self, EndPlayReason reason) { (void)self, (void)reason; }

    // Pawn: ganhou/perdeu um dono.
    virtual void onPossessed(const Actor& self, const Actor& controller) { (void)self, (void)controller; }
    virtual void onUnpossessed(const Actor& self, const Actor& controller) { (void)self, (void)controller; }
    // Controller: passou a possuir/soltou um Pawn.
    virtual void onPossess(const Actor& self, const Actor& pawn) { (void)self, (void)pawn; }
    virtual void onUnpossess(const Actor& self, const Actor& pawn) { (void)self, (void)pawn; }
};

struct ActorType {
    std::string name;   // único: "Porta"; vai para o arquivo
    std::string parent; // tipo base ("Actor", "Pawn", "Character"...); vazio só no "Actor"
    std::string label;  // nome mostrado no editor (vazio = o nome)
    // Acrescenta componentes. Roda depois da montagem do pai. false = falhou (escreva em
    // `error`): a entidade é apagada e o spawn devolve um Actor vazio.
    std::function<bool(const Actor& actor, std::string& error)> setup;
    // Comportamento (vazio = herda o do pai, se houver).
    std::function<std::unique_ptr<ActorBehavior>()> behavior;
    bool placeable = true; // aparece no menu "Criar" do editor
};

class ActorTypeRegistry {
public:
    // Com os tipos embutidos: Actor, Pawn, Character, PlayerCharacter, PlayerController,
    // AIController e PlayerStart.
    ActorTypeRegistry();

    // Registra (ou substitui, se o nome existir e não for embutido). Falha com nome vazio,
    // pai desconhecido ou ao tentar trocar um tipo embutido.
    bool add(ActorType type, std::string* error = nullptr);
    const ActorType* find(std::string_view name) const;
    bool contains(std::string_view name) const { return find(name) != nullptr; }
    // `type` é `base` ou deriva dele (pela cadeia de pais).
    bool derivesFrom(std::string_view type, std::string_view base) const;
    static bool isBuiltin(std::string_view name);
    // Nomes na ordem em que foram registrados.
    std::vector<std::string> names() const;

    // Monta o Actor: ActorComponent com o tipo + setup de cada tipo da cadeia, do mais
    // básico ao próprio. false = falhou (a entidade fica como estava, cabe a quem chamou apagar).
    bool apply(std::string_view type, const Actor& actor, std::string& error) const;
    // Comportamento do tipo (ou do ancestral mais próximo que tenha). nullptr = nenhum.
    std::unique_ptr<ActorBehavior> createBehavior(std::string_view type) const;

private:
    std::vector<ActorType> types_;
};

// Cria um Actor do tipo `type` na cena (no editor ou no jogo). Atômico: se o tipo não
// existir ou a montagem falhar, nada fica na cena e o Actor devolvido é vazio. Durante o
// jogo, prefira GameWorld::spawn (que também chama onSpawn/beginPlay).
Actor createActor(Scene& scene, std::string_view type, const SpawnParams& params = {}, std::string* error = nullptr);

} // namespace izi
