#include "gameplay/GameplayModel.h"

#include <izi/core/Text.h>
#include <izi/gameplay/GameWorld.h>
#include <izi/scene/SceneSerializer.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <format>
#include <regex>
#include <set>

namespace izi::editor::gameplay {

using nlohmann::json;

// ---------------------------------------------------------------------------
// Janelas
// ---------------------------------------------------------------------------
const std::array<WindowInfo, kWindowCount>& windows() {
    static const std::array<WindowInfo, kWindowCount> list{{
        {Window::ActorManager, "Actors", "Gerenciador de Actors",
         "Todos os Actors da cena: buscar, filtrar por tipo, criar, renomear, duplicar e excluir"},
        {Window::ActorEditor, "Editor de Actor", "Editor de Actor",
         "Tipo, ticks, componentes, eventos e script do Actor selecionado"},
        {Window::CharacterEditor, "Editor de Character", "Editor de Character",
         "Movimento, colisão, malha e animação, câmera e sons de um personagem"},
        {Window::PlayerCharacterEditor, "Editor de PlayerCharacter", "Editor de PlayerCharacter",
         "O personagem do jogador: quem o controla, controles, movimento, câmera e prévia"},
        {Window::ControllerEditor, "Controllers", "Editor de Controllers",
         "Controladores do jogador e de IA: Pawn, ações e estado da IA"},
        {Window::GameMode, "Jogo (GameMode)", "GameMode e Início do jogador",
         "Como o jogo começa: Pawn e controlador padrão, Inícios do jogador e verificação"},
    }};
    return list;
}

const WindowInfo& windowInfo(Window window) {
    return windows()[static_cast<std::size_t>(window)];
}

// ---------------------------------------------------------------------------
// Classificação e lista
// ---------------------------------------------------------------------------
const char* categoryLabel(Category category) {
    switch (category) {
    case Category::Actor: return "Actor";
    case Category::Pawn: return "Pawn";
    case Category::Character: return "Character";
    case Category::PlayerCharacter: return "PlayerCharacter";
    case Category::Controller: return "Controller";
    case Category::PlayerStart: return "PlayerStart";
    }
    return "Actor";
}

Category categoryOf(Scene& scene, entt::entity handle) {
    const entt::registry& registry = scene.registry();
    if (!registry.valid(handle)) {
        return Category::Actor;
    }
    if (registry.all_of<ControllerComponent>(handle)) {
        return Category::Controller;
    }
    if (registry.all_of<PlayerStartComponent>(handle)) {
        return Category::PlayerStart;
    }
    const auto* pawn = registry.try_get<PawnComponent>(handle);
    if (!pawn) {
        return Category::Actor;
    }
    if (!registry.all_of<CharacterControllerComponent>(handle)) {
        return Category::Pawn;
    }
    const auto* actor = registry.try_get<ActorComponent>(handle);
    const bool playerType = actor && scene.actorTypes().derivesFrom(actor->type, "PlayerCharacter");
    return playerType || pawn->autoPossess == AutoPossess::Player ? Category::PlayerCharacter : Category::Character;
}

Window bestWindowFor(Scene& scene, entt::entity handle) {
    switch (categoryOf(scene, handle)) {
    case Category::PlayerCharacter: return Window::PlayerCharacterEditor;
    case Category::Character: return Window::CharacterEditor;
    case Category::Controller: return Window::ControllerEditor;
    case Category::PlayerStart: return Window::GameMode;
    default: return Window::ActorEditor;
    }
}

namespace {

std::string nameOf(Scene& scene, UUID id, const char* none = "(nenhum)") {
    if (id.isNull()) {
        return none;
    }
    const Entity e = scene.findById(id);
    return e ? e.name() : std::string("(sumiu)");
}

} // namespace

std::string actorStatus(Scene& scene, entt::entity handle) {
    entt::registry& registry = scene.registry();
    if (!registry.valid(handle)) {
        return {};
    }
    const auto* actor = registry.try_get<ActorComponent>(handle);
    std::string status;
    const auto add = [&](const std::string& part) {
        if (!part.empty()) {
            status += status.empty() ? part : ", " + part;
        }
    };
    if (actor && !scene.actorTypes().contains(actor->type)) {
        add("tipo não registrado");
    }
    const UUID id = registry.get<IdComponent>(handle).id;
    if (scene.world()) {
        if (registry.all_of<PendingDestroyComponent>(handle)) {
            add("destruição pendente");
        } else if (const auto* state = registry.try_get<ActorStateComponent>(handle); state && !state->begun) {
            add("esperando beginPlay");
        }
        if (const auto* pawn = registry.try_get<PawnStateComponent>(handle)) {
            add(pawn->controller.isNull() ? "sem dono" : "possuído por " + nameOf(scene, pawn->controller));
        }
        if (const auto* controller = registry.try_get<ControllerStateComponent>(handle)) {
            add(controller->pawn.isNull() ? "livre" : "possui " + nameOf(scene, controller->pawn));
            if (controller->hasMoveTarget) {
                add("andando até um ponto");
            }
        }
        if (const auto* character = registry.try_get<CharacterStateComponent>(handle)) {
            add(movementModeKey(character->mode));
        }
        return status.empty() ? "no jogo" : status;
    }
    if (const auto* pawn = registry.try_get<PawnComponent>(handle)) {
        if (pawn->autoPossess == AutoPossess::Player) {
            add("jogador automático");
        } else if (pawn->autoPossess == AutoPossess::AI) {
            add("IA automática");
        }
        if (const Entity controller = placedControllerFor(scene, id)) {
            add("controlado por " + controller.name() + " ao iniciar");
        }
    }
    if (const auto* controller = registry.try_get<ControllerComponent>(handle)) {
        add(controller->pawn.isNull() ? "sem Pawn inicial" : "assume " + nameOf(scene, controller->pawn) + " ao iniciar");
    }
    if (const auto* start = registry.try_get<PlayerStartComponent>(handle)) {
        add(start->enabled ? "ativo" : "desligado");
        if (!start->tag.empty()) {
            add("marca \"" + start->tag + "\"");
        }
    }
    return status;
}

std::vector<ActorRow> listActors(Scene& scene, const ActorFilter& filter) {
    std::vector<ActorRow> rows;
    entt::registry& registry = scene.registry();
    const ActorTypeRegistry& types = scene.actorTypes();
    for (const entt::entity handle : scene.entities()) {
        const auto* actor = registry.try_get<ActorComponent>(handle);
        if (!actor) {
            continue;
        }
        ActorRow row;
        row.handle = handle;
        row.id = registry.get<IdComponent>(handle).id;
        row.name = registry.get<NameComponent>(handle).name;
        row.type = actor->type;
        row.registered = types.contains(actor->type);
        if (!filter.type.empty()) {
            const bool match = filter.derived && row.registered ? types.derivesFrom(row.type, filter.type)
                                                                : row.type == filter.type;
            if (!match) {
                continue;
            }
        }
        if (!filter.text.empty() && !text::containsFolded(row.name, filter.text) &&
            !text::containsFolded(row.type, filter.text)) {
            continue;
        }
        row.category = categoryOf(scene, handle);
        row.status = actorStatus(scene, handle);
        if (const entt::entity parent = scene.parentOf(handle); parent != entt::null) {
            row.parent = registry.get<NameComponent>(parent).name;
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

std::vector<std::string> actorTypeNames(const Scene& scene, bool placeableOnly) {
    const ActorTypeRegistry& types = scene.actorTypes();
    std::vector<std::string> names;
    for (const std::string& name : types.names()) {
        const ActorType* type = types.find(name);
        if (!placeableOnly || (type && type->placeable)) {
            names.push_back(name);
        }
    }
    return names;
}

// ---------------------------------------------------------------------------
// Criação
// ---------------------------------------------------------------------------
const char* presetLabel(Preset preset) {
    switch (preset) {
    case Preset::Actor: return "Actor";
    case Preset::Pawn: return "Pawn";
    case Preset::Character: return "Character";
    case Preset::PlayerCharacter: return "Personagem do jogador";
    case Preset::NpcCharacter: return "Personagem com IA";
    case Preset::PlayerStart: return "Início do jogador";
    case Preset::PlayerController: return "Controlador do jogador";
    case Preset::AIController: return "Controlador de IA";
    }
    return "Actor";
}

const char* presetType(Preset preset) {
    switch (preset) {
    case Preset::Actor: return "Actor";
    case Preset::Pawn: return "Pawn";
    case Preset::Character: return "Character";
    case Preset::PlayerCharacter: return "PlayerCharacter";
    case Preset::NpcCharacter: return "Character";
    case Preset::PlayerStart: return "PlayerStart";
    case Preset::PlayerController: return "PlayerController";
    case Preset::AIController: return "AIController";
    }
    return "Actor";
}

Window windowForPreset(Preset preset) {
    switch (preset) {
    case Preset::PlayerCharacter: return Window::PlayerCharacterEditor;
    case Preset::Character:
    case Preset::NpcCharacter: return Window::CharacterEditor;
    case Preset::PlayerStart: return Window::GameMode;
    case Preset::PlayerController:
    case Preset::AIController: return Window::ControllerEditor;
    default: return Window::ActorEditor;
    }
}

std::string uniqueName(Scene& scene, std::string_view base) {
    std::string name(base);
    for (int n = 2; scene.findByName(name); ++n) {
        name = std::format("{} {}", base, n);
    }
    return name;
}

namespace {

// Corpo provisório (caixa colorida) como filho de um personagem: troque por um modelo.
void addCharacterBody(Scene& scene, const Actor& character, const glm::vec4& color) {
    const auto* capsule = character.tryGet<CapsuleColliderComponent>();
    const float height = capsule ? capsule->height : 1.7f;
    const float radius = capsule ? capsule->radius : 0.3f;
    Entity body = scene.createEntity("Corpo");
    auto& transform = body.get<TransformComponent>();
    transform.position = character.position() + glm::vec3(0.0f, 0.0f, height * 0.5f);
    transform.scale = {radius * 2.0f, radius * 1.5f, height};
    MeshRendererComponent renderer;
    renderer.color = color;
    body.add<MeshRendererComponent>(renderer);
    body.add<LayerComponent>(LayerComponent{DepthLayer::Gameplay});
    scene.setParent(body, character.entity()); // mantém a posição no mundo
}

} // namespace

Actor createOfType(Scene& scene, const std::string& type, const glm::vec3& position, std::string* error) {
    SpawnParams params;
    params.name = uniqueName(scene, type);
    params.position = position;
    Actor actor = createActor(scene, type, params, error);
    if (actor && Character::from(actor)) {
        const bool player = scene.actorTypes().derivesFrom(type, "PlayerCharacter");
        addCharacterBody(scene, actor, player ? glm::vec4(0.75f, 0.12f, 0.08f, 1.0f) : glm::vec4(0.15f, 0.35f, 0.75f, 1.0f));
    }
    return actor;
}

Actor createPreset(Scene& scene, Preset preset, const glm::vec3& position, std::string* error) {
    SpawnParams params;
    params.name = uniqueName(scene, presetLabel(preset));
    params.position = position;
    Actor actor = createActor(scene, presetType(preset), params, error);
    if (!actor) {
        return actor;
    }
    switch (preset) {
    case Preset::PlayerCharacter:
        addCharacterBody(scene, actor, {0.75f, 0.12f, 0.08f, 1.0f});
        break;
    case Preset::NpcCharacter:
        actor.get<PawnComponent>().autoPossess = AutoPossess::AI; // ganha um AIController no jogo
        addCharacterBody(scene, actor, {0.15f, 0.35f, 0.75f, 1.0f});
        break;
    case Preset::Character:
        addCharacterBody(scene, actor, {0.55f, 0.55f, 0.6f, 1.0f});
        break;
    default: break;
    }
    return actor;
}

// ---------------------------------------------------------------------------
// Padrões do tipo
// ---------------------------------------------------------------------------
TypeDefaults::TypeDefaults() : scratch_(std::make_unique<Scene>()) {}
TypeDefaults::~TypeDefaults() = default;

void TypeDefaults::clear() {
    scratch_ = std::make_unique<Scene>();
    prototypes_.clear();
}

Entity TypeDefaults::prototype(const ActorTypeRegistry& types, const std::string& type) {
    if (const auto it = prototypes_.find(type); it != prototypes_.end()) {
        return scratch_->findById(it->second);
    }
    if (!types.contains(type)) {
        return {};
    }
    Entity e = scratch_->createEntity(type);
    std::string error;
    if (!types.apply(type, Actor::of(*scratch_, e), error)) {
        scratch_->destroyEntity(e);
        prototypes_[type] = UUID::null();
        return {};
    }
    prototypes_[type] = e.id();
    return e;
}

namespace {

template <class... T>
void collectKeys(const Entity& e, std::vector<std::string>& keys, TypeList<T...>) {
    (
        [&] {
            if (e.has<T>()) {
                keys.emplace_back(T::kKey);
            }
        }(),
        ...);
}

template <class... T>
void collectInfos(std::vector<ComponentInfo>& out, TypeList<T...>) {
    (out.push_back({T::kKey, T::kLabel, false}), ...);
}

template <class... T>
bool hasByKey(const Entity& e, std::string_view key, TypeList<T...>) {
    bool found = false;
    ((found = found || (key == T::kKey && e.has<T>())), ...);
    return found;
}

template <class... T>
bool addByKey(Entity& e, std::string_view key, TypeList<T...>) {
    bool added = false;
    (
        [&] {
            if (!added && key == T::kKey && !e.has<T>()) {
                e.add<T>();
                added = true;
            }
        }(),
        ...);
    return added;
}

template <class... T>
bool removeByKey(Entity& e, std::string_view key, TypeList<T...>) {
    bool removed = false;
    (
        [&] {
            if constexpr (!std::is_same_v<T, TransformComponent>) {
                if (!removed && key == T::kKey && e.has<T>()) {
                    e.remove<T>();
                    removed = true;
                }
            }
        }(),
        ...);
    return removed;
}

// Componentes (do arquivo) só desta entidade, sem os filhos.
json componentsJson(Scene& scene, entt::entity handle) {
    const entt::entity roots[] = {handle};
    const json root = json::parse(SceneSerializer::entitiesToString(scene, roots), nullptr, false);
    const std::string id = scene.registry().get<IdComponent>(handle).id.toString();
    if (root.is_object() && root.contains("entities")) {
        for (const json& entity : root["entities"]) {
            if (entity.value("id", std::string()) == id && entity.contains("components")) {
                return entity["components"];
            }
        }
    }
    return json::object();
}

} // namespace

std::vector<std::string> TypeDefaults::requiredComponents(const ActorTypeRegistry& types, const std::string& type) {
    std::vector<std::string> keys;
    if (const Entity e = prototype(types, type)) {
        collectKeys(e, keys, SerializableComponents{});
    }
    return keys;
}

std::string TypeDefaults::prototypeComponents(const ActorTypeRegistry& types, const std::string& type) {
    const Entity e = prototype(types, type);
    return e ? componentsJson(*scratch_, e.handle()).dump() : std::string("{}");
}

std::vector<std::string> changedFromType(Scene& scene, Entity entity, TypeDefaults& defaults) {
    std::vector<std::string> changes;
    const auto* actor = entity ? entity.tryGet<ActorComponent>() : nullptr;
    if (!actor || !scene.actorTypes().contains(actor->type)) {
        return changes;
    }
    const json mine = componentsJson(scene, entity.handle());
    const json theirs = json::parse(defaults.prototypeComponents(scene.actorTypes(), actor->type), nullptr, false);
    if (!theirs.is_object()) {
        return changes;
    }
    static const std::set<std::string> kIgnored{"transform", "actor"};
    for (auto it = mine.begin(); it != mine.end(); ++it) {
        if (kIgnored.contains(it.key())) {
            continue;
        }
        if (!theirs.contains(it.key())) {
            changes.push_back("+" + it.key());
            continue;
        }
        const json& reference = theirs[it.key()];
        if (it->is_object() && reference.is_object()) {
            for (auto field = it->begin(); field != it->end(); ++field) {
                if (!reference.contains(field.key()) || reference[field.key()] != *field) {
                    changes.push_back(it.key() + "." + field.key());
                }
            }
        } else if (*it != reference) {
            changes.push_back(it.key());
        }
    }
    for (auto it = theirs.begin(); it != theirs.end(); ++it) {
        if (!kIgnored.contains(it.key()) && !mine.contains(it.key())) {
            changes.push_back("-" + it.key());
        }
    }
    return changes;
}

// ---------------------------------------------------------------------------
// Movimento
// ---------------------------------------------------------------------------
std::span<const FloatField> movementFields() {
    using C = CharacterControllerComponent;
    static const FloatField fields[] = {
        {"runSpeed", "Velocidade", "Velocidade", &C::runSpeed, 0.05f, 0.0f, 50.0f, "%.2f m/s",
         "Velocidade normal (não há uma velocidade de caminhada separada no runtime)."},
        {"sprintSpeed", "Correndo", "Velocidade", &C::sprintSpeed, 0.05f, 0.0f, 80.0f, "%.2f m/s",
         "Com o comando de correr (ação \"correr\" do controlador ou setSprint da IA)."},
        {"groundAcceleration", "Aceleração", "Velocidade", &C::groundAcceleration, 0.5f, 0.0f, 500.0f, "%.1f m/s²",
         "Ganho de velocidade no chão."},
        {"groundDeceleration", "Frenagem", "Velocidade", &C::groundDeceleration, 0.5f, 0.0f, 500.0f, "%.1f m/s²",
         "Desaceleração no chão quando ninguém manda andar."},
        {"airAcceleration", "Controle no ar", "Velocidade", &C::airAcceleration, 0.5f, 0.0f, 500.0f, "%.1f m/s²",
         "Quanto dá para mudar a direção no ar."},
        {"jumpSpeed", "Força do pulo", "Pulo e gravidade", &C::jumpSpeed, 0.05f, 0.0f, 100.0f, "%.2f m/s", nullptr},
        {"gravity", "Gravidade", "Pulo e gravidade", &C::gravity, 0.1f, 0.0f, 200.0f, "%.1f m/s²",
         "Própria do personagem (os corpos físicos usam a gravidade da cena)."},
        {"maxFallSpeed", "Queda máxima", "Pulo e gravidade", &C::maxFallSpeed, 0.1f, 0.0f, 200.0f, "%.1f m/s", nullptr},
        {"jumpCutMultiplier", "Corte do pulo", "Pulo e gravidade", &C::jumpCutMultiplier, 0.02f, 1.0f, 10.0f, "x%.2f",
         "Gravidade extra ao soltar o botão: pulos curtos com toques rápidos."},
        {"coyoteTime", "Coyote time", "Pulo e gravidade", &C::coyoteTime, 0.005f, 0.0f, 1.0f, "%.3f s",
         "Tempo em que ainda dá para pular depois de sair da borda."},
        {"jumpBufferTime", "Buffer de pulo", "Pulo e gravidade", &C::jumpBufferTime, 0.005f, 0.0f, 1.0f, "%.3f s",
         "Um pulo apertado pouco antes de tocar o chão ainda vale."},
        {"maxSlope", "Rampa máxima", "Chão e degraus", &C::maxSlope, 0.5f, 0.0f, 89.0f, "%.0f°",
         "Rampas até esta inclinação são chão; mais íngremes são parede."},
        {"stepHeight", "Degrau", "Chão e degraus", &C::stepHeight, 0.01f, 0.0f, 2.0f, "%.2f m",
         "Sobe degraus até esta altura sem pular."},
        {"killZ", "Altura de morte", "Chão e degraus", &C::killZ, 0.1f, -1000.0f, 1000.0f, "%.1f m",
         "Abaixo desta altura (Z) o personagem volta ao ponto inicial."},
        {"mass", "Massa", "Peso e giro", &C::mass, 0.5f, 1.0f, 10000.0f, "%.0f kg",
         "Força para empurrar objetos e peso sobre plataformas."},
        {"turnSpeed", "Giro", "Peso e giro", &C::turnSpeed, 5.0f, 10.0f, 5000.0f, "%.0f°/s",
         "Velocidade ao virar para onde anda (com \"Virar ao andar\")."},
    };
    return fields;
}

std::vector<const FloatField*> changedMovementFields(const CharacterControllerComponent& value,
                                                     const CharacterControllerComponent& reference) {
    std::vector<const FloatField*> changed;
    for (const FloatField& field : movementFields()) {
        if (value.*field.member != reference.*field.member) {
            changed.push_back(&field);
        }
    }
    return changed;
}

// ---------------------------------------------------------------------------
// Componentes
// ---------------------------------------------------------------------------
std::vector<ComponentInfo> allComponents() {
    std::vector<ComponentInfo> list;
    collectInfos(list, SerializableComponents{});
    return list;
}

bool hasComponent(const Entity& entity, std::string_view key) {
    return entity && hasByKey(entity, key, SerializableComponents{});
}

bool addComponent(Entity& entity, std::string_view key) {
    return entity && addByKey(entity, key, SerializableComponents{});
}

bool removeComponent(Entity& entity, std::string_view key) {
    return entity && removeByKey(entity, key, SerializableComponents{});
}

namespace {

void buildNode(Scene& scene, Entity entity, const std::vector<std::string>& required, bool root, ComponentNode& node) {
    node.id = entity.id();
    node.name = entity.name();
    for (const ComponentInfo& info : allComponents()) {
        if (hasComponent(entity, info.key)) {
            ComponentInfo copy = info;
            copy.required = info.key == TransformComponent::kKey ||
                            (root && std::find(required.begin(), required.end(), info.key) != required.end());
            node.components.push_back(std::move(copy));
        }
    }
    for (const entt::entity child : scene.childrenOf(entity.handle())) {
        ComponentNode childNode;
        buildNode(scene, scene.wrap(child), required, false, childNode);
        node.children.push_back(std::move(childNode));
    }
}

} // namespace

ComponentNode componentTree(Scene& scene, Entity root, TypeDefaults& defaults) {
    ComponentNode node;
    if (!root) {
        return node;
    }
    std::vector<std::string> required;
    if (const auto* actor = root.tryGet<ActorComponent>()) {
        required = defaults.requiredComponents(scene.actorTypes(), actor->type);
    }
    buildNode(scene, root, required, true, node);
    return node;
}

// ---------------------------------------------------------------------------
// Eventos
// ---------------------------------------------------------------------------
bool scriptDefines(std::string_view source, std::string_view function) {
    if (source.empty() || function.empty()) {
        return false;
    }
    const std::string name(function);
    const std::regex pattern("function\\s+[A-Za-z_][\\w\\.]*[:.]" + name + "\\s*\\(|[A-Za-z_]\\w*\\." + name +
                             "\\s*=\\s*function");
    return std::regex_search(source.begin(), source.end(), pattern);
}

std::vector<EventInfo> availableEvents(Scene& scene, Entity entity, std::string_view scriptSource) {
    std::vector<EventInfo> events;
    if (!entity) {
        return events;
    }
    const auto lua = [&](const char* name, const char* args, const char* description) {
        events.push_back({name, args, description, true, scriptDefines(scriptSource, name)});
    };
    lua("start", "()", "Uma vez, antes do primeiro update");
    lua("update", "(dt)", "A cada passo fixo (60 por segundo)");
    lua("onDestroy", "()", "A entidade vai ser excluída ou o jogo parou");
    const bool moves = entity.has<CharacterControllerComponent>() || entity.has<RigidBodyComponent>();
    const bool collides = moves || entity.has<BoxColliderComponent>() || entity.has<SphereColliderComponent>() ||
                          entity.has<CapsuleColliderComponent>();
    if (collides) {
        lua("onTouch", "(outro)", "Encostou em algo (chão, parede, caixa, personagem)");
        lua("onTouchEnd", "(outro)", "Deixou de encostar");
    }
    if (entity.has<TriggerComponent>()) {
        lua("onEnter", "(outro)", "Alguém entrou na caixa deste gatilho");
        lua("onExit", "(outro)", "Alguém saiu da caixa deste gatilho");
    }
    if (moves) {
        lua("onTriggerEnter", "(gatilho)", "Esta entidade entrou num gatilho");
        lua("onTriggerExit", "(gatilho)", "Esta entidade saiu de um gatilho");
    }
    if (entity.has<JointComponent>()) {
        lua("onJointBreak", "(outro)", "A junta desta entidade arrebentou");
    }
    if (characterParts(scene, entity).animator) {
        lua("onAnimationEvent", "(nome)", "O clipe passou por um evento marcado (passo, golpe)");
    }
    if (entity.has<PawnComponent>()) {
        lua("onPossessed", "(controlador)", "Este Pawn ganhou um dono");
        lua("onUnpossessed", "(controlador)", "Este Pawn perdeu o dono");
    }
    if (entity.has<ControllerComponent>()) {
        lua("onPossess", "(pawn)", "Este controlador assumiu um Pawn");
        lua("onUnpossess", "(pawn)", "Este controlador soltou o Pawn");
    }
    // Callbacks C++ (ActorBehavior): só se o tipo tem comportamento registrado.
    if (const auto* actor = entity.tryGet<ActorComponent>(); actor && scene.actorTypes().createBehavior(actor->type)) {
        const auto cpp = [&](const char* name, const char* args, const char* description) {
            events.push_back({name, args, description, false, true});
        };
        cpp("onSpawn", "(self)", "Entrou no jogo (todos os onSpawn antes do primeiro beginPlay)");
        cpp("beginPlay", "(self)", "Começou a jogar");
        cpp("tick", "(self, dt)", "A cada quadro");
        cpp("fixedTick", "(self, dt)", "A cada passo fixo, antes da física");
        cpp("lateTick", "(self, dt)", "Depois da física, antes das câmeras");
        cpp("endPlay", "(self, motivo)", "Destruído ou fim do jogo");
        if (entity.has<PawnComponent>()) {
            cpp("onPossessed", "(self, controlador)", "Ganhou um dono");
            cpp("onUnpossessed", "(self, controlador)", "Perdeu o dono");
        }
        if (entity.has<ControllerComponent>()) {
            cpp("onPossess", "(self, pawn)", "Assumiu um Pawn");
            cpp("onUnpossess", "(self, pawn)", "Soltou o Pawn");
        }
    }
    return events;
}

// ---------------------------------------------------------------------------
// Partes do personagem
// ---------------------------------------------------------------------------
namespace {

void findParts(Scene& scene, entt::entity handle, CharacterParts& parts, int depth) {
    const Entity e = scene.wrap(handle);
    if (!parts.mesh && e.has<MeshRendererComponent>()) {
        parts.mesh = e;
    }
    if (!parts.animator && e.has<AnimatorComponent>()) {
        parts.animator = e;
    }
    if (!parts.audio && depth <= 1 && e.has<CharacterAudioComponent>()) {
        parts.audio = e; // os sons valem na própria entidade ou num filho direto
    }
    for (const entt::entity child : scene.childrenOf(handle)) {
        findParts(scene, child, parts, depth + 1);
    }
}

} // namespace

CharacterParts characterParts(Scene& scene, Entity character) {
    CharacterParts parts;
    if (!character) {
        return parts;
    }
    findParts(scene, character.handle(), parts, 0);
    const UUID id = character.id();
    for (const entt::entity handle : scene.entities()) {
        const auto* camera = scene.registry().try_get<CameraComponent>(handle);
        if (camera && camera->target == id) {
            parts.cameras.push_back(scene.wrap(handle));
        }
    }
    return parts;
}

Entity primaryCamera(Scene& scene) {
    Entity first;
    for (const entt::entity handle : scene.entities()) {
        const auto* camera = scene.registry().try_get<CameraComponent>(handle);
        if (!camera) {
            continue;
        }
        if (camera->primary) {
            return scene.wrap(handle);
        }
        if (!first) {
            first = scene.wrap(handle);
        }
    }
    return first;
}

// ---------------------------------------------------------------------------
// Controllers
// ---------------------------------------------------------------------------
std::vector<ControllerRow> listControllers(Scene& scene) {
    std::vector<ControllerRow> rows;
    entt::registry& registry = scene.registry();
    for (const entt::entity handle : scene.entities()) {
        const auto* controller = registry.try_get<ControllerComponent>(handle);
        if (!controller) {
            continue;
        }
        ControllerRow row;
        row.id = registry.get<IdComponent>(handle).id;
        row.name = registry.get<NameComponent>(handle).name;
        row.kind = controller->kind;
        row.configuredPawn = controller->pawn;
        if (const auto* state = registry.try_get<ControllerStateComponent>(handle)) {
            row.runtimePawn = state->pawn;
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

std::vector<UUID> possessablePawns(Scene& scene, ControllerKind kind) {
    std::vector<UUID> pawns;
    entt::registry& registry = scene.registry();
    for (const entt::entity handle : scene.entities()) {
        const auto* pawn = registry.try_get<PawnComponent>(handle);
        if (!pawn) {
            continue;
        }
        const bool accepts = pawn->accept == PawnControllers::Any ||
                             (pawn->accept == PawnControllers::Player && kind == ControllerKind::Player) ||
                             (pawn->accept == PawnControllers::AI && kind == ControllerKind::AI);
        if (accepts) {
            pawns.push_back(registry.get<IdComponent>(handle).id);
        }
    }
    return pawns;
}

Entity placedControllerFor(Scene& scene, UUID pawn) {
    if (pawn.isNull()) {
        return {};
    }
    for (const entt::entity handle : scene.entities()) {
        const auto* controller = scene.registry().try_get<ControllerComponent>(handle);
        if (controller && controller->pawn == pawn) {
            return scene.wrap(handle);
        }
    }
    return {};
}

std::vector<std::string> makeScenePlayer(Scene& scene, Entity pawnEntity) {
    std::vector<std::string> changes;
    if (!pawnEntity || !pawnEntity.has<PawnComponent>()) {
        return changes;
    }
    const UUID id = pawnEntity.id();
    auto& pawn = pawnEntity.get<PawnComponent>();
    if (pawn.autoPossess != AutoPossess::Player) {
        pawn.autoPossess = AutoPossess::Player;
        changes.push_back(pawnEntity.name() + ": posse automática do jogador");
    }
    if (pawn.accept == PawnControllers::AI) {
        pawn.accept = PawnControllers::Any;
        changes.push_back(pawnEntity.name() + ": passa a aceitar o controlador do jogador");
    }
    entt::registry& registry = scene.registry();
    bool controllerPointed = false;
    for (const entt::entity handle : scene.entities()) {
        if (handle == pawnEntity.handle()) {
            continue;
        }
        if (auto* other = registry.try_get<PawnComponent>(handle); other && other->autoPossess == AutoPossess::Player) {
            other->autoPossess = AutoPossess::Disabled;
            changes.push_back(registry.get<NameComponent>(handle).name + ": deixa de ser o jogador");
        }
        auto* controller = registry.try_get<ControllerComponent>(handle);
        if (controller && controller->kind == ControllerKind::Player && !controllerPointed) {
            controllerPointed = true; // o primeiro controlador do jogador é o que vale
            if (controller->pawn != id) {
                controller->pawn = id;
                changes.push_back(registry.get<NameComponent>(handle).name + ": assume " + pawnEntity.name() +
                                  " ao iniciar");
            }
        }
    }
    return changes;
}

// ---------------------------------------------------------------------------
// GameMode e PlayerStart
// ---------------------------------------------------------------------------
std::vector<StartRow> listPlayerStarts(Scene& scene) {
    std::vector<StartRow> rows;
    entt::registry& registry = scene.registry();
    const std::string& tag = scene.gameMode().startTag;
    bool chosen = false;
    for (const entt::entity handle : scene.entities()) {
        const auto* start = registry.try_get<PlayerStartComponent>(handle);
        if (!start) {
            continue;
        }
        StartRow row;
        row.id = registry.get<IdComponent>(handle).id;
        row.name = registry.get<NameComponent>(handle).name;
        row.tag = start->tag;
        row.enabled = start->enabled;
        row.position = scene.worldPosition(handle);
        row.yaw = registry.get<TransformComponent>(handle).rotation.z;
        // A mesma regra do GameWorld: o primeiro ativo com a marca pedida (ou qualquer um).
        if (!chosen && start->enabled && (tag.empty() || start->tag == tag)) {
            row.chosen = chosen = true;
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

namespace {

struct SceneFacts {
    std::vector<entt::entity> playerPawns; // autoPossess == Player
    std::vector<entt::entity> playerControllers;
    std::vector<entt::entity> legacyPlayers; // "Jogador" sem Pawn
    std::size_t starts = 0;
    std::size_t enabledStarts = 0;
    bool tagFound = false;
};

SceneFacts gather(Scene& scene) {
    SceneFacts facts;
    entt::registry& registry = scene.registry();
    const std::string& tag = scene.gameMode().startTag;
    for (const entt::entity handle : scene.entities()) {
        if (const auto* pawn = registry.try_get<PawnComponent>(handle); pawn && pawn->autoPossess == AutoPossess::Player) {
            facts.playerPawns.push_back(handle);
        }
        if (const auto* c = registry.try_get<ControllerComponent>(handle); c && c->kind == ControllerKind::Player) {
            facts.playerControllers.push_back(handle);
        }
        const auto* character = registry.try_get<CharacterControllerComponent>(handle);
        if (character && character->playerControlled && !registry.all_of<PawnComponent>(handle)) {
            facts.legacyPlayers.push_back(handle);
        }
        if (const auto* start = registry.try_get<PlayerStartComponent>(handle)) {
            ++facts.starts;
            if (start->enabled) {
                ++facts.enabledStarts;
                facts.tagFound = facts.tagFound || tag.empty() || start->tag == tag;
            }
        }
    }
    return facts;
}

UUID idOf(Scene& scene, entt::entity handle) {
    return scene.registry().get<IdComponent>(handle).id;
}

} // namespace

std::vector<Issue> validateGameMode(Scene& scene, const std::function<bool(const std::string&)>& prefabExists) {
    std::vector<Issue> issues;
    const GameModeSettings& mode = scene.gameMode();
    const ActorTypeRegistry& types = scene.actorTypes();
    const SceneFacts facts = gather(scene);
    const bool spawns = mode.policy != PlayerSpawnPolicy::Disabled;

    if (mode.defaultPawnPrefab.empty()) {
        if (!types.contains(mode.defaultPawn)) {
            issues.push_back({Severity::Error, std::format("O Pawn padrão \"{}\" não é um tipo registrado.", mode.defaultPawn),
                              Fix::UseBuiltinPawn, "Usar PlayerCharacter", UUID::null()});
        } else if (!types.derivesFrom(mode.defaultPawn, "Pawn")) {
            issues.push_back({Severity::Error, std::format("\"{}\" não é um Pawn: o jogador não poderia ser controlado.", mode.defaultPawn),
                              Fix::UseBuiltinPawn, "Usar PlayerCharacter", UUID::null()});
        }
    } else if (prefabExists && !prefabExists(mode.defaultPawnPrefab)) {
        issues.push_back({Severity::Error, std::format("O prefab do Pawn \"{}\" não existe no projeto.", mode.defaultPawnPrefab),
                          Fix::ClearPrefab, "Usar o tipo em vez do prefab", UUID::null()});
    }
    if (!types.contains(mode.playerController) || !types.derivesFrom(mode.playerController, "PlayerController")) {
        issues.push_back({Severity::Error,
                          std::format("O controlador \"{}\" não é um PlayerController registrado.", mode.playerController),
                          Fix::UseBuiltinController, "Usar PlayerController", UUID::null()});
    }
    if (!mode.startTag.empty() && facts.starts > 0 && !facts.tagFound) {
        issues.push_back({Severity::Warning,
                          std::format("Nenhum Início do jogador ativo tem a marca \"{}\".", mode.startTag),
                          Fix::ClearStartTag, "Aceitar qualquer Início", UUID::null()});
    }
    if (facts.starts > 0 && facts.enabledStarts == 0) {
        issues.push_back({Severity::Warning, "Todos os Inícios do jogador estão desligados.", Fix::EnableStarts,
                          "Ligar todos", UUID::null()});
    }
    if (spawns && facts.playerPawns.empty() && facts.legacyPlayers.empty() && facts.starts == 0) {
        issues.push_back({Severity::Warning,
                          mode.policy == PlayerSpawnPolicy::AtPlayerStart
                              ? "Não há Início do jogador: o jogador vai nascer na origem do mundo."
                              : "A cena não tem jogador nem Início do jogador: ninguém será controlado.",
                          Fix::CreatePlayerStart, "Criar Início do jogador", UUID::null()});
    }
    if (facts.playerPawns.size() > 1) {
        issues.push_back({Severity::Warning,
                          std::format("{} Pawns estão marcados como jogador automático: só o primeiro ({}) será o jogador.",
                                      facts.playerPawns.size(),
                                      scene.registry().get<NameComponent>(facts.playerPawns.front()).name),
                          Fix::KeepFirstPlayer, "Deixar só o primeiro", idOf(scene, facts.playerPawns.front())});
    }
    if (!facts.legacyPlayers.empty()) {
        const entt::entity legacy = facts.legacyPlayers.front();
        const bool conflict = !facts.playerPawns.empty() || mode.policy == PlayerSpawnPolicy::AtPlayerStart;
        issues.push_back({conflict ? Severity::Warning : Severity::Info,
                          conflict ? std::format("\"{}\" é um personagem antigo que lê a entrada direto: ele e o "
                                                 "Pawn do jogador vão obedecer ao mesmo controle.",
                                                 scene.registry().get<NameComponent>(legacy).name)
                                   : std::format("\"{}\" é um personagem antigo (lê a entrada direto, sem "
                                                 "Controller). Funciona, mas não aparece para o GameMode.",
                                                 scene.registry().get<NameComponent>(legacy).name),
                          Fix::ConvertLegacyPlayer, "Converter em PlayerCharacter", idOf(scene, legacy)});
    }
    if (facts.playerControllers.size() > 1) {
        issues.push_back({Severity::Warning,
                          std::format("{} controladores do jogador na cena: só o primeiro recebe o jogador.",
                                      facts.playerControllers.size()),
                          Fix::None, {}, idOf(scene, facts.playerControllers[1])});
    }
    for (const entt::entity handle : scene.entities()) {
        const auto* controller = scene.registry().try_get<ControllerComponent>(handle);
        if (!controller || controller->pawn.isNull()) {
            continue;
        }
        const Entity target = scene.findById(controller->pawn);
        if (!target || !target.has<PawnComponent>()) {
            issues.push_back({Severity::Error,
                              std::format("\"{}\" aponta para um Pawn que não existe mais.",
                                          scene.registry().get<NameComponent>(handle).name),
                              Fix::ClearControllerPawn, "Limpar o Pawn inicial", idOf(scene, handle)});
        }
    }
    if (mode.policy == PlayerSpawnPolicy::AtPlayerStart && !facts.playerPawns.empty()) {
        issues.push_back({Severity::Info,
                          "Política \"No início do jogador\": um Pawn novo sempre nasce no Início; o jogador já "
                          "colocado na cena fica sem controle.",
                          Fix::None, {}, idOf(scene, facts.playerPawns.front())});
    }
    if (!spawns && facts.playerPawns.empty() && facts.playerControllers.empty() && facts.legacyPlayers.empty()) {
        issues.push_back({Severity::Info, "GameMode desligado: só scripts criam o jogador.", Fix::None, {}, UUID::null()});
    }
    return issues;
}

bool applyFix(Scene& scene, const Issue& issue, const glm::vec3& spawnPoint) {
    GameModeSettings& mode = scene.gameMode();
    switch (issue.fix) {
    case Fix::None: return false;
    case Fix::CreatePlayerStart: return static_cast<bool>(createPreset(scene, Preset::PlayerStart, spawnPoint));
    case Fix::UseBuiltinPawn: mode.defaultPawn = "PlayerCharacter"; return true;
    case Fix::UseBuiltinController: mode.playerController = "PlayerController"; return true;
    case Fix::ClearPrefab: mode.defaultPawnPrefab.clear(); return true;
    case Fix::ClearStartTag: mode.startTag.clear(); return true;
    case Fix::EnableStarts: {
        bool changed = false;
        for (auto [e, start] : scene.registry().view<PlayerStartComponent>().each()) {
            changed = changed || !start.enabled;
            start.enabled = true;
        }
        return changed;
    }
    case Fix::KeepFirstPlayer: {
        const Entity first = scene.findById(issue.entity);
        return first && !makeScenePlayer(scene, first).empty();
    }
    case Fix::ConvertLegacyPlayer: {
        Entity legacy = scene.findById(issue.entity);
        if (!legacy || legacy.has<PawnComponent>()) {
            return false;
        }
        std::string error;
        if (!scene.actorTypes().apply("PlayerCharacter", Actor::of(scene, legacy), error)) {
            return false;
        }
        makeScenePlayer(scene, legacy);
        return true;
    }
    case Fix::ClearControllerPawn: {
        Entity controller = scene.findById(issue.entity);
        if (!controller || !controller.has<ControllerComponent>()) {
            return false;
        }
        controller.get<ControllerComponent>().pawn = UUID::null();
        return true;
    }
    }
    return false;
}

StartPreview previewGameStart(const Scene& scene, const ScriptLoader& loader) {
    StartPreview preview;
    Scene copy;
    copy.actorTypes() = scene.actorTypes(); // tipos registrados pelo jogo também valem
    copy.setScriptLoader(loader);           // prefabs do projeto (Pawn padrão)
    std::string error;
    if (!SceneSerializer::fromString(copy, SceneSerializer::toString(scene), &error)) {
        preview.error = error.empty() ? "não foi possível copiar a cena" : error;
        return preview;
    }
    copy.registry().clear<ScriptComponent>(); // a simulação não roda o código do jogo
    std::set<UUID> existing;
    for (auto [e, id] : copy.registry().view<IdComponent>().each()) {
        existing.insert(id.id);
    }
    const std::size_t before = copy.entityCount();
    copy.beginPlay();
    GameWorld* world = copy.world();
    if (!world) {
        preview.error = "o jogo não começou";
        return preview;
    }
    preview.ok = true;
    preview.entitiesCreated = copy.entityCount() - before;
    if (const Pawn pawn = world->playerPawn()) {
        preview.pawn = pawn.id();
        preview.pawnName = pawn.name();
        preview.pawnType = pawn.typeName();
        preview.pawnCreated = !existing.contains(pawn.id());
        preview.position = pawn.worldPosition();
        preview.yaw = pawn.rotation().z;
    }
    if (const PlayerController controller = world->playerController()) {
        preview.controller = controller.id();
        preview.controllerName = controller.name();
        preview.controllerCreated = !existing.contains(controller.id());
    }
    for (const StartRow& start : listPlayerStarts(copy)) {
        if (start.chosen && preview.pawnCreated) {
            preview.start = start.id; // o GameMode criou o Pawn aqui
        }
    }
    copy.endPlay();
    return preview;
}

} // namespace izi::editor::gameplay
