#pragma once

// Modelo das janelas de gameplay do editor (Actor Manager, editores de Actor, Character,
// PlayerCharacter e Controller, GameMode/Player Start). Não desenha nada e não depende
// do ImGui nem da janela: só da cena e do gameplay framework do núcleo, para poder ser
// testado sem tela (tests/test_editor_gameplay.cpp). As janelas chamam estas funções
// dentro de Editor::execute (desfazer/refazer e "cena alterada").

#include <izi/core/UUID.h>
#include <izi/gameplay/Actor.h>
#include <izi/gameplay/ActorTypes.h>
#include <izi/scene/Components.h>
#include <izi/scene/Entity.h>
#include <izi/scene/Scene.h>

#include <glm/vec3.hpp>

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace izi::editor::gameplay {

// ---------------------------------------------------------------------------
// Janelas
// ---------------------------------------------------------------------------
enum class Window : int {
    ActorManager,
    ActorEditor,
    CharacterEditor,
    PlayerCharacterEditor,
    ControllerEditor,
    GameMode,
};
inline constexpr std::size_t kWindowCount = 6;

struct WindowInfo {
    Window id;
    const char* title;   // nome da janela no ImGui (único; também é a chave do layout salvo)
    const char* menu;    // item do menu Janela > Gameplay
    const char* tooltip;
};
const std::array<WindowInfo, kWindowCount>& windows();
const WindowInfo& windowInfo(Window window);

// ---------------------------------------------------------------------------
// Classificação e lista de Actors
// ---------------------------------------------------------------------------
enum class Category : std::uint8_t { Actor, Pawn, Character, PlayerCharacter, Controller, PlayerStart };
const char* categoryLabel(Category category);
// Pelo que a entidade tem (componentes) e pelo tipo registrado.
Category categoryOf(Scene& scene, entt::entity handle);
// A janela especializada que melhor edita esta entidade (Actor Editor se nenhuma outra).
Window bestWindowFor(Scene& scene, entt::entity handle);

struct ActorRow {
    UUID id = UUID::null();
    entt::entity handle = entt::null;
    std::string name;
    std::string type;       // ActorComponent::type
    bool registered = true; // o tipo existe no registro
    Category category = Category::Actor;
    std::string status;     // "no jogo, possuído por X", "jogador automático"...
    std::string parent;     // nome do pai (vazio = raiz)
};

struct ActorFilter {
    std::string text{};        // nome ou tipo (sem diferenciar acentos e maiúsculas)
    std::string type{};        // vazio = todos; senão, este tipo e os derivados
    bool derived = true;       // com `type`: inclui os tipos derivados
};

// Actors da cena (entidades com ActorComponent), na ordem da cena.
std::vector<ActorRow> listActors(Scene& scene, const ActorFilter& filter = {});
// Estado legível (edição: posse automática, controlador configurado; jogo: posse e ciclo).
std::string actorStatus(Scene& scene, entt::entity handle);
// Tipos que fazem sentido no filtro e no "Criar" (registrados, na ordem do registro).
std::vector<std::string> actorTypeNames(const Scene& scene, bool placeableOnly = false);

// ---------------------------------------------------------------------------
// Criação (menus Entidade > Gameplay, Actor Manager, GameMode)
// ---------------------------------------------------------------------------
enum class Preset : std::uint8_t {
    Actor,
    Pawn,
    Character,
    PlayerCharacter,
    NpcCharacter, // Character com IA automática
    PlayerStart,
    PlayerController,
    AIController,
};
inline constexpr std::array<Preset, 8> kPresets{Preset::Actor,           Preset::Pawn,         Preset::Character,
                                                Preset::PlayerCharacter, Preset::NpcCharacter, Preset::PlayerStart,
                                                Preset::PlayerController, Preset::AIController};
const char* presetLabel(Preset preset);
const char* presetType(Preset preset); // tipo de Actor usado
Window windowForPreset(Preset preset);

// Cria um Actor real na cena (com o corpo provisório dos personagens). Atômico: com erro,
// nada fica na cena e o motivo vai para `error`.
Actor createPreset(Scene& scene, Preset preset, const glm::vec3& position, std::string* error = nullptr);
// Um Actor de um tipo registrado qualquer (personagens ganham o corpo provisório).
Actor createOfType(Scene& scene, const std::string& type, const glm::vec3& position, std::string* error = nullptr);
// Nome livre a partir de `base` ("Personagem", "Personagem 2"...).
std::string uniqueName(Scene& scene, std::string_view base);

// ---------------------------------------------------------------------------
// Padrões do tipo e o que a instância mudou
// ---------------------------------------------------------------------------
// Monta cada tipo numa cena de rascunho (pelo registro da cena editada) para saber os
// componentes que ele exige e os valores padrão deles. Guarda o resultado por tipo.
class TypeDefaults {
public:
    TypeDefaults();
    ~TypeDefaults();
    TypeDefaults(const TypeDefaults&) = delete;
    TypeDefaults& operator=(const TypeDefaults&) = delete;

    // Entidade de rascunho com o tipo aplicado (vazia se o tipo não existe).
    Entity prototype(const ActorTypeRegistry& types, const std::string& type);
    // Chaves dos componentes que o tipo monta (não podem ser removidos pelo editor).
    std::vector<std::string> requiredComponents(const ActorTypeRegistry& types, const std::string& type);
    template <class T>
    std::optional<T> component(const ActorTypeRegistry& types, const std::string& type) {
        const Entity e = prototype(types, type);
        if (!e || !e.has<T>()) {
            return std::nullopt;
        }
        return e.get<T>();
    }
    // Componentes do protótipo como no arquivo de cena (JSON), para comparar.
    std::string prototypeComponents(const ActorTypeRegistry& types, const std::string& type);
    void clear(); // tipos novos ou trocados no registro

private:
    std::unique_ptr<Scene> scratch_;
    std::map<std::string, UUID, std::less<>> prototypes_;
};

// O que a entidade mudou em relação ao padrão do tipo dela: "characterController.runSpeed",
// "+script" (componente a mais), "-layer" (componente do tipo removido). Ignora nome,
// transformação e o próprio componente Actor.
std::vector<std::string> changedFromType(Scene& scene, Entity entity, TypeDefaults& defaults);

// ---------------------------------------------------------------------------
// Movimento do personagem (campos reais do CharacterControllerComponent)
// ---------------------------------------------------------------------------
struct FloatField {
    const char* key;   // nome no arquivo ("runSpeed")
    const char* label;
    const char* group; // "Velocidade", "Pulo e gravidade", "Chão e degraus", "Peso e giro"
    float CharacterControllerComponent::*member;
    float speed;
    float min;
    float max;
    const char* format;
    const char* tooltip;
};
std::span<const FloatField> movementFields();
// Os campos que diferem do padrão do tipo (ou do componente padrão, sem tipo).
std::vector<const FloatField*> changedMovementFields(const CharacterControllerComponent& value,
                                                     const CharacterControllerComponent& reference);

// ---------------------------------------------------------------------------
// Componentes do Actor (composição hierárquica)
// ---------------------------------------------------------------------------
struct ComponentInfo {
    std::string key;
    std::string label;
    bool required = false; // exigido pelo tipo: o editor não deixa remover
};
struct ComponentNode {
    UUID id = UUID::null();
    std::string name;
    std::vector<ComponentInfo> components; // os serializáveis presentes
    std::vector<ComponentNode> children;
};
ComponentNode componentTree(Scene& scene, Entity root, TypeDefaults& defaults);
// Todos os componentes que o editor sabe criar (chave e rótulo, na ordem do inspetor).
std::vector<ComponentInfo> allComponents();
bool hasComponent(const Entity& entity, std::string_view key);
bool addComponent(Entity& entity, std::string_view key);    // false se já tem ou não existe
bool removeComponent(Entity& entity, std::string_view key); // false se não tem

// ---------------------------------------------------------------------------
// Eventos que o runtime realmente chama
// ---------------------------------------------------------------------------
struct EventInfo {
    std::string name;
    std::string args;
    std::string description;
    bool lua = true;          // false = callback C++ do comportamento do tipo
    bool implemented = false; // o script da entidade (ou o tipo) implementa
};
// `scriptSource`: texto do script da entidade (vazio se não houver).
std::vector<EventInfo> availableEvents(Scene& scene, Entity entity, std::string_view scriptSource);
// O script Lua define a função (function X:nome( / X.nome = function / function X.nome().
bool scriptDefines(std::string_view source, std::string_view function);

// ---------------------------------------------------------------------------
// Personagem: partes associadas (malha, animação, sons, câmeras)
// ---------------------------------------------------------------------------
struct CharacterParts {
    Entity mesh;     // primeira com MeshRendererComponent (a própria ou um descendente)
    Entity animator; // primeira com AnimatorComponent
    Entity audio;    // CharacterAudioComponent (a própria ou um filho)
    std::vector<Entity> cameras; // câmeras que seguem este personagem
};
CharacterParts characterParts(Scene& scene, Entity character);
Entity primaryCamera(Scene& scene);

// ---------------------------------------------------------------------------
// Controllers
// ---------------------------------------------------------------------------
struct ControllerRow {
    UUID id = UUID::null();
    std::string name;
    ControllerKind kind = ControllerKind::Player;
    UUID configuredPawn = UUID::null(); // ControllerComponent::pawn (salvo)
    UUID runtimePawn = UUID::null();    // possuído agora (só no jogo)
};
std::vector<ControllerRow> listControllers(Scene& scene);
// Pawns que este tipo de controlador pode possuir (respeita PawnComponent::accept).
std::vector<UUID> possessablePawns(Scene& scene, ControllerKind kind);
// O controlador do jogador colocado na cena que assume este Pawn no início (configurado
// com ele), se houver.
Entity placedControllerFor(Scene& scene, UUID pawn);

// Faz deste Pawn o jogador da cena: posse automática do jogador nele e desligada nos
// outros; um PlayerController colocado passa a apontar para ele. Devolve o que mudou.
std::vector<std::string> makeScenePlayer(Scene& scene, Entity pawn);

// ---------------------------------------------------------------------------
// GameMode e PlayerStart
// ---------------------------------------------------------------------------
struct StartRow {
    UUID id = UUID::null();
    std::string name;
    std::string tag;
    bool enabled = true;
    bool chosen = false; // é o que o GameMode vai usar (ativo, marca certa, primeiro)
    glm::vec3 position{0.0f};
    float yaw = 0.0f;
};
std::vector<StartRow> listPlayerStarts(Scene& scene);

enum class Severity : std::uint8_t { Info, Warning, Error };
enum class Fix : std::uint8_t {
    None,
    CreatePlayerStart,
    UseBuiltinPawn,
    UseBuiltinController,
    ClearPrefab,
    ClearStartTag,
    EnableStarts,
    KeepFirstPlayer,
    ConvertLegacyPlayer,
    ClearControllerPawn,
};
struct Issue {
    Severity severity = Severity::Info;
    std::string message;
    Fix fix = Fix::None;
    std::string fixLabel;
    UUID entity = UUID::null(); // a entidade envolvida (para selecionar)
};
// `prefabExists`: diz se um caminho de prefab do projeto existe (vazio = não verifica).
std::vector<Issue> validateGameMode(Scene& scene, const std::function<bool(const std::string&)>& prefabExists = {});
// Aplica a correção sugerida (mudanças reais na cena). false se nada mudou.
bool applyFix(Scene& scene, const Issue& issue, const glm::vec3& spawnPoint);

// Roda o início do jogo de verdade (GameMode do runtime) numa cópia da cena, sem scripts,
// e conta o que aconteceu. Não muda a cena editada.
struct StartPreview {
    bool ok = false;
    std::string error;
    UUID pawn = UUID::null();        // na cena editada se já existia; senão, criado na cópia
    std::string pawnName;
    std::string pawnType;
    bool pawnCreated = false;        // o GameMode criaria um Pawn novo
    UUID controller = UUID::null();
    std::string controllerName;
    bool controllerCreated = false;
    glm::vec3 position{0.0f};
    float yaw = 0.0f;
    UUID start = UUID::null();       // o PlayerStart usado (nulo se nenhum)
    std::size_t entitiesCreated = 0;
};
StartPreview previewGameStart(const Scene& scene, const ScriptLoader& loader = {});

} // namespace izi::editor::gameplay
