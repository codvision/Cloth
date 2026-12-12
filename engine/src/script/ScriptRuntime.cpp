#include "izi/script/ScriptRuntime.h"

#include "izi/core/Profiler.h"

#include "ScriptInternal.h"

#include "izi/gameplay/GameWorld.h"

#include "izi/core/Log.h"
#include "izi/physics/PhysicsWorld.h"
#include "izi/scene/Scene.h"
#include "izi/scene/SceneSerializer.h"

#include <algorithm>
#include <cstdlib>
#include <format>
#include <optional>
#include <system_error>
#include <utility>

namespace izi {

namespace script {

namespace {

void instructionHook(lua_State* L, lua_Debug*) {
    State& state = State::from(L);
    if (++state.hookTicks > kMaxHookTicks) {
        state.hookTicks = 0; // o tratador de erro também precisa rodar
        luaL_error(L, "script interrompido: passou do limite de instruções (laço infinito?)");
    }
}

// Acrescenta o rastro da pilha à mensagem de erro.
int messageHandler(lua_State* L) {
    const char* message = lua_tostring(L, 1);
    if (!message) {
        if (luaL_callmeta(L, 1, "__tostring") && lua_type(L, -1) == LUA_TSTRING) {
            return 1;
        }
        message = lua_pushfstring(L, "(erro do tipo %s)", luaL_typename(L, 1));
    }
    luaL_traceback(L, L, message, 1);
    return 1;
}

// load() só aceita texto: bytecode malformado pode derrubar a máquina virtual.
int safeLoad(lua_State* L) {
    lua_settop(L, std::max(lua_gettop(L), 3));
    lua_pushliteral(L, "t");
    lua_replace(L, 3);
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_insert(L, 1);
    lua_call(L, lua_gettop(L) - 1, LUA_MULTRET);
    return lua_gettop(L);
}

std::string cleanMessage(std::string text) {
    // "stack traceback:" com tabulações vira um texto legível no console do editor.
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        if (c == '\t') {
            out += "    ";
        } else {
            out += c;
        }
    }
    const std::string header = "stack traceback:";
    if (const auto at = out.find(header); at != std::string::npos) {
        out.replace(at, header.size(), "pilha:");
    }
    return out;
}

// Executa o texto de um script; em sucesso, deixa a tabela do módulo no topo da pilha.
bool runChunk(State& state, const std::string& path, const std::string& text, std::string& error) {
    lua_State* L = state.L;
    const std::string chunkName = "@" + path;
    if (luaL_loadbufferx(L, text.data(), text.size(), chunkName.c_str(), "t") != LUA_OK) {
        error = lua_tostring(L, -1);
        lua_pop(L, 1);
        return false;
    }
    if (!protectedCall(L, 0, 1, error)) {
        return false;
    }
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        error = path + ": o script precisa terminar com \"return\" e a tabela dele";
        return false;
    }
    return true;
}

void loadModule(State& state, const std::string& path, Module& module) {
    lua_State* L = state.L;
    module.version = state.loader.version ? state.loader.version(path) : 0;
    std::string error;
    const std::optional<std::string> text = state.loader.load(path);
    if (!text) {
        error = path + ": arquivo não encontrado";
    } else if (runChunk(state, path, *text, error)) {
        if (module.table != LUA_NOREF) {
            luaL_unref(L, LUA_REGISTRYINDEX, module.table);
        }
        module.table = luaL_ref(L, LUA_REGISTRYINDEX);
        if (module.meta == LUA_NOREF) {
            lua_newtable(L);
            module.meta = luaL_ref(L, LUA_REGISTRYINDEX);
        }
        // Instâncias existentes passam a usar o código novo na hora.
        lua_rawgeti(L, LUA_REGISTRYINDEX, module.meta);
        lua_rawgeti(L, LUA_REGISTRYINDEX, module.table);
        lua_setfield(L, -2, "__index");
        lua_pop(L, 1);
        module.loaded = true;
        module.error.clear();
        return;
    }
    // Numa recarga com erro, o código anterior continua rodando.
    module.error = cleanMessage(error);
    log::error("{}", module.error);
}

Module& ensureModule(State& state, const std::string& path) {
    auto [it, inserted] = state.modules.try_emplace(path);
    if (inserted) {
        loadModule(state, path, it->second);
    }
    return it->second;
}

// Copia as propriedades declaradas (`properties = {...}`) para `self` (no topo da pilha),
// com os valores ajustados na entidade. onlyMissing: só as que `self` ainda não tem.
void applyProperties(State& state, const Module& module, const std::map<std::string, ScriptValue>& overrides,
                     bool onlyMissing) {
    lua_State* L = state.L;
    const int self = lua_absindex(L, -1);
    lua_rawgeti(L, LUA_REGISTRYINDEX, module.table);
    lua_getfield(L, -1, "properties");
    if (lua_istable(L, -1)) {
        const int properties = lua_absindex(L, -1);
        lua_pushnil(L);
        while (lua_next(L, properties) != 0) {
            if (lua_type(L, -2) == LUA_TSTRING) {
                const std::string key = lua_tostring(L, -2);
                bool skip = false;
                if (onlyMissing) {
                    lua_pushstring(L, key.c_str());
                    skip = lua_rawget(L, self) != LUA_TNIL;
                    lua_pop(L, 1);
                }
                if (!skip) {
                    if (const auto it = overrides.find(key); it != overrides.end()) {
                        pushScriptValue(L, it->second);
                    } else {
                        lua_pushvalue(L, -1);
                    }
                    lua_setfield(L, self, key.c_str());
                }
            }
            lua_pop(L, 1); // valor; a chave fica para o próximo lua_next
        }
    }
    lua_pop(L, 2);
}

std::string entityLabel(Scene& scene, UUID id) {
    const Entity entity = scene.findById(id);
    return entity ? entity.name() : id.toString();
}

void createInstance(State& state, entt::entity handle, const ScriptComponent& component, UUID id) {
    Instance instance;
    instance.id = id;
    instance.path = component.path;
    instance.profileName = profiler::intern(component.path);
    Module& module = ensureModule(state, component.path);
    if (!module.loaded) {
        instance.failed = true;
        state.instances[handle] = std::move(instance);
        return;
    }
    lua_State* L = state.L;
    lua_newtable(L);
    pushEntity(L, id);
    lua_setfield(L, -2, "entity");
    applyProperties(state, module, component.properties, false);
    lua_rawgeti(L, LUA_REGISTRYINDEX, module.meta);
    lua_setmetatable(L, -2);
    instance.self = luaL_ref(L, LUA_REGISTRYINDEX);
    state.instances[handle] = std::move(instance);
}

void reportFailure(State& state, Instance& instance, const std::string& error) {
    instance.failed = true;
    const std::string who = state.scene ? entityLabel(*state.scene, instance.id) : instance.id.toString();
    log::error("Script '{}' em '{}' parou: {}", instance.path, who, cleanMessage(error));
    if (error.find("not enough memory") != std::string::npos && instance.self != LUA_NOREF) {
        // Quem esgotou a memória a segura no próprio estado: solta, para as outras
        // instâncias continuarem. Recarregar o script cria uma do zero.
        luaL_unref(state.L, LUA_REGISTRYINDEX, instance.self);
        instance.self = LUA_NOREF;
        lua_gc(state.L, LUA_GCCOLLECT);
    }
}

// Argumento opcional de um método: número (dt) ou entidade (o outro de um evento).
struct Argument {
    std::optional<double> number = std::nullopt;
    std::optional<UUID> entity = std::nullopt;
    std::optional<std::string> text = std::nullopt;

    static Argument of(double value) { return Argument{value, std::nullopt, std::nullopt}; }
    static Argument of(UUID value) { return Argument{std::nullopt, value, std::nullopt}; }
    static Argument of(std::string value) { return Argument{std::nullopt, std::nullopt, std::move(value)}; }
};

bool callMethod(State& state, entt::entity handle, Instance& instance, const char* name, Argument argument = {}) {
    if (instance.failed || instance.self == LUA_NOREF) {
        return false;
    }
    lua_State* L = state.L;
    lua_rawgeti(L, LUA_REGISTRYINDEX, instance.self);
    lua_getfield(L, -1, name);
    if (!lua_isfunction(L, -1)) {
        lua_pop(L, 2);
        return true;
    }
    lua_insert(L, -2); // função, self
    int arguments = 1;
    if (argument.number) {
        lua_pushnumber(L, *argument.number);
        ++arguments;
    }
    if (argument.entity) {
        pushEntity(L, *argument.entity);
        ++arguments;
    }
    if (argument.text) {
        lua_pushlstring(L, argument.text->data(), argument.text->size());
        ++arguments;
    }
    const entt::entity previous = std::exchange(state.current, handle);
    std::string error;
    const bool ok = protectedCall(L, arguments, 0, error);
    state.current = previous;
    if (!ok) {
        reportFailure(state, instance, error);
        return false;
    }
    return true;
}

void releaseInstance(State& state, Instance& instance) {
    if (instance.self != LUA_NOREF) {
        luaL_unref(state.L, LUA_REGISTRYINDEX, instance.self);
        instance.self = LUA_NOREF;
    }
}

void collectSubtree(Scene& scene, entt::entity handle, std::vector<entt::entity>& out) {
    out.push_back(handle);
    for (const entt::entity child : scene.childrenOf(handle)) {
        collectSubtree(scene, child, out);
    }
}

void processDestroyQueue(State& state, Scene& scene) {
    // onDestroy pode pedir mais destruições: algumas rodadas, com limite.
    for (int round = 0; round < 8 && !state.destroyQueue.empty(); ++round) {
        const std::vector<UUID> queue = std::exchange(state.destroyQueue, {});
        for (const UUID id : queue) {
            Entity entity = scene.findById(id);
            if (!entity) {
                continue; // já foi (pedido duas vezes ou junto com o pai)
            }
            std::vector<entt::entity> subtree;
            collectSubtree(scene, entity.handle(), subtree);
            for (const entt::entity handle : subtree) {
                const auto it = state.instances.find(handle);
                if (it == state.instances.end()) {
                    continue;
                }
                if (it->second.started) {
                    callMethod(state, handle, it->second, "onDestroy");
                }
                releaseInstance(state, it->second);
                state.instances.erase(handle);
            }
            if (Entity again = scene.findById(id)) {
                scene.destroyEntity(again);
            }
        }
    }
}

void checkForChanges(State& state) {
    if (!state.loader.version) {
        return;
    }
    for (auto& [path, module] : state.modules) {
        if (state.loader.version(path) == module.version) {
            continue;
        }
        loadModule(state, path, module);
        if (!module.error.empty()) {
            continue;
        }
        log::info("Script recarregado: {}", path);
        lua_State* L = state.L;
        for (auto it = state.instances.begin(); it != state.instances.end();) {
            Instance& instance = it->second;
            if (instance.path != path) {
                ++it;
                continue;
            }
            if (instance.self == LUA_NOREF) {
                it = state.instances.erase(it); // nunca chegou a existir: recria no sync
                continue;
            }
            instance.failed = false;
            const ScriptComponent* component = nullptr;
            if (state.scene && state.scene->registry().valid(it->first)) {
                component = state.scene->registry().try_get<ScriptComponent>(it->first);
            }
            lua_rawgeti(L, LUA_REGISTRYINDEX, instance.self);
            applyProperties(state, module, component ? component->properties : std::map<std::string, ScriptValue>{},
                            true);
            lua_pop(L, 1);
            if (instance.started) {
                callMethod(state, it->first, instance, "onReload");
            }
            ++it;
        }
    }
}

// Chama o método na instância da entidade, se ela tiver script rodando.
void notify(State& state, Scene& scene, UUID target, const char* name, UUID other) {
    const Entity entity = scene.findById(target);
    if (!entity) {
        return;
    }
    const auto it = state.instances.find(entity.handle());
    if (it != state.instances.end() && it->second.started && it->second.id == target) {
        // Outro nulo (junta presa no mundo) chega como nil.
        callMethod(state, entity.handle(), it->second, name, other.isNull() ? Argument{} : Argument::of(other));
    }
}

// Folga para um contato sumir de verdade: 3 passos (50 ms). Evita onTouchEnd seguido de
// onTouch quando o personagem treme sobre uma emenda do chão.
constexpr int kTouchGrace = 3;

// Eventos do passo de física anterior: toques (onTouch/onTouchEnd) e gatilhos
// (onEnter/onExit no gatilho, onTriggerEnter/onTriggerExit em quem entrou).
void dispatchEvents(State& state, Scene& scene) {
    entt::registry& registry = scene.registry();
    using IdPair = std::pair<std::uint64_t, std::uint64_t>;
    std::vector<IdPair> began;
    std::vector<IdPair> ended;
    if (const PhysicsWorld* physics = scene.physics()) {
        std::vector<IdPair> now;
        for (const auto& [a, b] : physics->touching()) {
            if (!registry.valid(a) || !registry.valid(b)) {
                continue;
            }
            const std::uint64_t ia = registry.get<IdComponent>(a).id.value();
            const std::uint64_t ib = registry.get<IdComponent>(b).id.value();
            now.push_back(ia < ib ? IdPair{ia, ib} : IdPair{ib, ia});
        }
        std::sort(now.begin(), now.end());
        for (auto it = state.touching.begin(); it != state.touching.end();) {
            if (std::binary_search(now.begin(), now.end(), it->first)) {
                it->second = 0;
                ++it;
            } else if (++it->second > kTouchGrace || !scene.findById(UUID(it->first.first)) ||
                       !scene.findById(UUID(it->first.second))) {
                ended.push_back(it->first);
                it = state.touching.erase(it);
            } else {
                ++it;
            }
        }
        for (const IdPair& pair : now) {
            if (state.touching.try_emplace(pair, 0).second) {
                began.push_back(pair);
            }
        }
    }

    struct TriggerEvent {
        UUID trigger;
        UUID other;
        bool enter;
    };
    std::vector<TriggerEvent> triggers;
    for (auto [e, id, trigger] : registry.view<IdComponent, TriggerStateComponent>().each()) {
        for (const UUID other : trigger.inside) {
            if (std::find(trigger.previous.begin(), trigger.previous.end(), other) == trigger.previous.end()) {
                triggers.push_back({id.id, other, true});
            }
        }
        for (const UUID other : trigger.previous) {
            if (std::find(trigger.inside.begin(), trigger.inside.end(), other) == trigger.inside.end()) {
                triggers.push_back({id.id, other, false});
            }
        }
        trigger.previous = trigger.inside; // cada mudança vira evento uma vez só
    }

    struct JointBreak {
        UUID joint;
        UUID other;
    };
    std::vector<JointBreak> breaks;
    for (auto [e, id, joint, jointState] : registry.view<IdComponent, JointComponent, JointStateComponent>().each()) {
        if (jointState.broken && !jointState.breakReported) {
            jointState.breakReported = true;
            breaks.push_back({id.id, joint.connectedTo});
        }
    }

    struct AnimationEvent {
        UUID entity;
        std::string name;
    };
    std::vector<AnimationEvent> animationEvents;
    for (auto [e, id, animator] : registry.view<IdComponent, AnimatorStateComponent>().each()) {
        for (std::string& name : animator.events) {
            animationEvents.push_back({id.id, std::move(name)});
        }
        animator.events.clear();
    }

    std::vector<PossessionEvent> possessions;
    if (GameWorld* world = scene.world()) {
        possessions = world->takePossessionEvents();
    }

    // Os scripts podem criar e apagar entidades: os eventos já foram copiados acima.
    for (const IdPair& pair : began) {
        notify(state, scene, UUID(pair.first), "onTouch", UUID(pair.second));
        notify(state, scene, UUID(pair.second), "onTouch", UUID(pair.first));
    }
    for (const IdPair& pair : ended) {
        if (scene.findById(UUID(pair.first)) && scene.findById(UUID(pair.second))) {
            notify(state, scene, UUID(pair.first), "onTouchEnd", UUID(pair.second));
            notify(state, scene, UUID(pair.second), "onTouchEnd", UUID(pair.first));
        }
    }
    for (const TriggerEvent& event : triggers) {
        if (!scene.findById(event.other) || !scene.findById(event.trigger)) {
            continue;
        }
        notify(state, scene, event.trigger, event.enter ? "onEnter" : "onExit", event.other);
        notify(state, scene, event.other, event.enter ? "onTriggerEnter" : "onTriggerExit", event.trigger);
    }
    for (const JointBreak& event : breaks) {
        notify(state, scene, event.joint, "onJointBreak", event.other);
    }
    for (AnimationEvent& event : animationEvents) {
        // O evento vai para o script da entidade animada ou, sem script nela, do pai mais
        // próximo que tenha (o modelo costuma ser filho do personagem).
        Entity target = scene.findById(event.entity);
        while (target && !state.instances.contains(target.handle())) {
            target = scene.wrap(scene.parentOf(target.handle()));
        }
        if (!target) {
            continue;
        }
        const auto it = state.instances.find(target.handle());
        if (it->second.started) {
            callMethod(state, target.handle(), it->second, "onAnimationEvent", Argument::of(std::move(event.name)));
        }
    }
    // Posse: o Pawn recebe onPossessed/onUnpossessed(controlador) e o Controller,
    // onPossess/onUnpossess(pawn).
    for (const PossessionEvent& event : possessions) {
        notify(state, scene, event.pawn, event.possessed ? "onPossessed" : "onUnpossessed", event.controller);
        notify(state, scene, event.controller, event.possessed ? "onPossess" : "onUnpossess", event.pawn);
    }
}

void releaseCoroutine(State& state, Coroutine& coroutine) {
    if (coroutine.ref != LUA_NOREF) {
        luaL_unref(state.L, LUA_REGISTRYINDEX, coroutine.ref);
        coroutine.ref = LUA_NOREF;
    }
    coroutine.thread = nullptr;
    coroutine.done = true;
}

// Retoma as corrotinas cujo wait() acabou. As de instâncias que sumiram ou pararam por
// erro são descartadas.
void runCoroutines(State& state) {
    const std::size_t count = state.coroutines.size(); // as criadas agora já rodaram uma vez
    for (std::size_t i = 0; i < count; ++i) {
        Coroutine& coroutine = state.coroutines[i];
        if (coroutine.done) {
            continue;
        }
        const auto owner = state.instances.find(coroutine.owner);
        if (owner == state.instances.end() || owner->second.id != coroutine.ownerId || owner->second.failed) {
            releaseCoroutine(state, coroutine);
            continue;
        }
        if (state.elapsed + 1e-9 >= coroutine.wake) {
            resumeCoroutine(state, i, state.L, 0);
        }
    }
    // cancel() só marca (a corrotina pode estar rodando): a thread é solta aqui.
    std::erase_if(state.coroutines, [&state](Coroutine& coroutine) {
        if (coroutine.done) {
            releaseCoroutine(state, coroutine);
        }
        return coroutine.done;
    });
}

} // namespace

void resumeCoroutine(State& state, std::size_t index, lua_State* from, int nargs) {
    lua_State* thread = state.coroutines[index].thread;
    const entt::entity owner = state.coroutines[index].owner;
    const entt::entity previous = std::exchange(state.current, owner);
    state.hookTicks = 0;
    int results = 0;
    const int status = lua_resume(thread, from, nargs, &results);
    state.current = previous;
    // A corrotina pode ter criado outras: a referência só vale depois do resume.
    Coroutine& coroutine = state.coroutines[index];
    if (status == LUA_YIELD) {
        double seconds = 0.0;
        if (results > 0 && lua_isnumber(thread, -results)) {
            seconds = lua_tonumber(thread, -results);
        }
        lua_pop(thread, results);
        coroutine.wake = state.elapsed + std::max(seconds, 0.0);
        if (seconds <= 0.0) {
            coroutine.wake += 1e-6; // wait() sem tempo: no próximo passo, não neste
        }
        return;
    }
    if (status != LUA_OK) {
        const char* message = lua_tostring(thread, -1);
        luaL_traceback(from, thread, message ? message : "erro desconhecido", 0);
        const std::string error = lua_tostring(from, -1);
        lua_pop(from, 1);
        const auto it = state.instances.find(owner);
        if (it != state.instances.end()) {
            reportFailure(state, it->second, error);
        } else {
            log::error("Script parou: {}", cleanMessage(error));
        }
    }
    releaseCoroutine(state, coroutine);
}

bool protectedCall(lua_State* L, int nargs, int nresults, std::string& error) {
    State& state = State::from(L);
    state.hookTicks = 0;
    const int base = lua_gettop(L) - nargs;
    lua_pushcfunction(L, messageHandler);
    lua_insert(L, base);
    const int status = lua_pcall(L, nargs, nresults, base);
    lua_remove(L, base);
    if (status != LUA_OK) {
        const char* message = lua_tostring(L, -1);
        error = message ? message : "erro desconhecido";
        lua_pop(L, 1);
        return false;
    }
    return true;
}

void* limitedAlloc(void* userData, void* block, std::size_t oldSize, std::size_t newSize) {
    std::size_t& used = *static_cast<std::size_t*>(userData);
    const std::size_t old = block ? oldSize : 0; // sem bloco, oldSize diz só o tipo do objeto
    if (newSize == 0) {
        std::free(block);
        used -= old;
        return nullptr;
    }
    if (newSize > old && used - old + newSize > kMemoryLimit) {
        return nullptr; // o Lua transforma em erro "not enough memory" no script
    }
    void* grown = std::realloc(block, newSize);
    if (grown) {
        used = used - old + newSize;
    }
    return grown;
}

int panic(lua_State* L) {
    const char* message = lua_tostring(L, -1);
    log::error("Lua: erro fora de proteção: {}", message ? message : "?");
    return 0; // o Lua aborta em seguida
}

lua_State* createLuaState(State& state) {
    state.memoryUsed = 0;
    lua_State* L = lua_newstate(limitedAlloc, &state.memoryUsed);
    if (!L) {
        return nullptr;
    }
    lua_atpanic(L, panic);
    *static_cast<State**>(lua_getextraspace(L)) = &state;

    // Só bibliotecas sem acesso a arquivos, processos ou ao sistema.
    const luaL_Reg libraries[] = {
        {LUA_GNAME, luaopen_base},          {LUA_TABLIBNAME, luaopen_table},
        {LUA_STRLIBNAME, luaopen_string},   {LUA_MATHLIBNAME, luaopen_math},
        {LUA_UTF8LIBNAME, luaopen_utf8},    {LUA_COLIBNAME, luaopen_coroutine},
    };
    for (const luaL_Reg& library : libraries) {
        luaL_requiref(L, library.name, library.func, 1);
        lua_pop(L, 1);
    }
    lua_pushnil(L);
    lua_setglobal(L, "dofile");
    lua_pushnil(L);
    lua_setglobal(L, "loadfile");
    lua_getglobal(L, "load");
    lua_pushcclosure(L, safeLoad, 1);
    lua_setglobal(L, "load");

    lua_sethook(L, instructionHook, LUA_MASKCOUNT, kHookInterval);
    registerApi(L);
    return L;
}

} // namespace script

// ---------------------------------------------------------------------------
// ScriptRuntime
// ---------------------------------------------------------------------------
struct ScriptRuntime::Impl {
    script::State state;

    ~Impl() {
        if (state.L) {
            lua_close(state.L);
        }
    }
};

ScriptRuntime::ScriptRuntime(ScriptLoader loader) : impl_(std::make_unique<Impl>()) {
    impl_->state.loader = std::move(loader);
    impl_->state.L = script::createLuaState(impl_->state);
    if (!impl_->state.L) {
        log::error("Scripts: não foi possível criar a máquina Lua (sem memória?)");
    }
}

ScriptRuntime::~ScriptRuntime() = default;

void ScriptRuntime::setInput(const PlayerInput& input) {
    script::State& state = impl_->state;
    state.input = input;
    state.jumpPressed = state.jumpPressed || input.jumpPressed;
    state.actionPressed = state.actionPressed || input.actionPressed;
    for (const ActionState& action : input.actions) {
        if (action.pressed) {
            state.pressedActions.insert(action.name);
        }
        if (action.released) {
            state.releasedActions.insert(action.name);
        }
    }
}

void ScriptRuntime::update(Scene& scene, float dt) {
    script::State& state = impl_->state;
    if (!state.L || !state.loader) {
        return;
    }
    state.scene = &scene;
    state.elapsed += dt;

    state.reloadTimer += dt;
    if (state.reloadTimer >= 0.5f) {
        state.reloadTimer = 0.0f;
        script::checkForChanges(state);
    }

    // --- instâncias: cria as novas, troca as que mudaram de script, solta as que sumiram
    entt::registry& registry = scene.registry();
    const std::vector<entt::entity> sceneOrder = scene.entities(); // cópia: scripts criam entidades
    std::vector<entt::entity> order;
    for (const entt::entity handle : sceneOrder) {
        if (!registry.valid(handle)) {
            continue;
        }
        const auto* component = registry.try_get<ScriptComponent>(handle);
        if (!component || component->path.empty()) {
            continue;
        }
        const UUID id = registry.get<IdComponent>(handle).id;
        auto it = state.instances.find(handle);
        if (it != state.instances.end() && (it->second.id != id || it->second.path != component->path)) {
            if (it->second.started) {
                script::callMethod(state, handle, it->second, "onDestroy");
            }
            script::releaseInstance(state, it->second);
            state.instances.erase(it);
            it = state.instances.end();
            // onDestroy roda Lua, que pode mexer nos componentes: busca de novo em vez de confiar no ponteiro.
            component = registry.valid(handle) ? registry.try_get<ScriptComponent>(handle) : nullptr;
            if (!component || component->path.empty()) {
                continue;
            }
        }
        if (it == state.instances.end()) {
            script::createInstance(state, handle, *component, id);
        }
        order.push_back(handle);
    }
    for (auto it = state.instances.begin(); it != state.instances.end();) {
        const entt::entity handle = it->first;
        const bool alive = registry.valid(handle) && registry.all_of<ScriptComponent>(handle) &&
                           registry.get<IdComponent>(handle).id == it->second.id;
        if (alive) {
            ++it;
            continue;
        }
        script::releaseInstance(state, it->second);
        it = state.instances.erase(it);
    }

    // --- start (uma vez) e update, na ordem da cena
    for (const entt::entity handle : order) {
        const auto it = state.instances.find(handle);
        if (it != state.instances.end() && !it->second.started && !it->second.failed) {
            it->second.started = true;
            script::callMethod(state, handle, it->second, "start");
        }
    }
    // --- eventos da física (toques e gatilhos), depois update e corrotinas
    {
        IZI_PROFILE("Eventos");
        script::dispatchEvents(state, scene);
    }
    for (const entt::entity handle : order) {
        const auto it = state.instances.find(handle);
        if (it != state.instances.end() && it->second.started) {
            IZI_PROFILE(it->second.profileName);
            script::callMethod(state, handle, it->second, "update", script::Argument::of(static_cast<double>(dt)));
        }
    }
    {
        IZI_PROFILE("Corrotinas");
        script::runCoroutines(state);
    }

    script::processDestroyQueue(state, scene);
    state.jumpPressed = false;
    state.actionPressed = false;
    state.pressedActions.clear();
    state.releasedActions.clear();
    lua_settop(state.L, 0);
    state.scene = nullptr;
}

void ScriptRuntime::shutdown(Scene& scene) {
    script::State& state = impl_->state;
    if (!state.L) {
        return;
    }
    state.scene = &scene;
    for (const entt::entity handle : scene.entities()) {
        const auto it = state.instances.find(handle);
        if (it != state.instances.end() && it->second.started) {
            script::callMethod(state, handle, it->second, "onDestroy");
        }
    }
    for (script::Coroutine& coroutine : state.coroutines) {
        script::releaseCoroutine(state, coroutine);
    }
    state.coroutines.clear();
    state.touching.clear();
    for (auto& [handle, instance] : state.instances) {
        script::releaseInstance(state, instance);
    }
    state.instances.clear();
    state.destroyQueue.clear();
    state.scene = nullptr;
}

std::size_t ScriptRuntime::instanceCount() const {
    return impl_->state.instances.size();
}

std::size_t ScriptRuntime::failedCount() const {
    return static_cast<std::size_t>(std::count_if(impl_->state.instances.begin(), impl_->state.instances.end(),
                                                  [](const auto& item) { return item.second.failed; }));
}

std::size_t ScriptRuntime::memoryUsed() const {
    return impl_->state.memoryUsed;
}

double ScriptRuntime::elapsed() const {
    return impl_->state.elapsed;
}

// ---------------------------------------------------------------------------
// Utilidades
// ---------------------------------------------------------------------------
namespace {

// Caminhos de scripts e prefabs ficam dentro do projeto: nada de absolutos nem "..".
bool isSafeProjectPath(const std::filesystem::path& path) {
    if (path.empty() || path.is_absolute() || path.has_root_name() || path.has_root_directory()) {
        return false;
    }
    return std::none_of(path.begin(), path.end(), [](const std::filesystem::path& part) { return part == ".."; });
}

} // namespace

ScriptLoader fileScriptLoader(std::filesystem::path projectRoot) {
    ScriptLoader loader;
    loader.load = [projectRoot](const std::string& path) -> std::optional<std::string> {
        const std::filesystem::path relative(reinterpret_cast<const char8_t*>(path.c_str()));
        if (!isSafeProjectPath(relative)) {
            return std::nullopt;
        }
        return SceneSerializer::loadText(projectRoot / relative);
    };
    loader.version = [projectRoot](const std::string& path) -> std::uint64_t {
        const std::filesystem::path relative(reinterpret_cast<const char8_t*>(path.c_str()));
        if (!isSafeProjectPath(relative)) {
            return 0;
        }
        std::error_code ec;
        const auto time = std::filesystem::last_write_time(projectRoot / relative, ec);
        return ec ? 0 : static_cast<std::uint64_t>(time.time_since_epoch().count());
    };
    return loader;
}

std::string checkScriptSyntax(const std::string& source, const std::string& chunkName) {
    lua_State* L = luaL_newstate();
    if (!L) {
        return "sem memória para o Lua";
    }
    const std::string name = "@" + chunkName; // mesmo nome do runChunk: "scripts/x.lua:3: ..."
    std::string error;
    if (luaL_loadbufferx(L, source.data(), source.size(), name.c_str(), "t") != LUA_OK) {
        const char* message = lua_tostring(L, -1);
        error = script::cleanMessage(message ? message : "erro de sintaxe");
    }
    lua_close(L);
    return error;
}

ScriptInfo inspectScript(const std::string& source, const std::string& chunkName) {
    ScriptInfo info;
    script::State state;
    state.loader.load = [](const std::string&) -> std::optional<std::string> { return std::nullopt; };
    state.L = script::createLuaState(state);
    if (!state.L) {
        info.error = "sem memória para o Lua";
        return info;
    }
    lua_State* L = state.L;
    std::string error;
    if (script::runChunk(state, chunkName, source, error)) {
        lua_getfield(L, -1, "properties");
        if (lua_istable(L, -1)) {
            lua_pushnil(L);
            while (lua_next(L, -2) != 0) {
                ScriptValue value;
                if (lua_type(L, -2) == LUA_TSTRING && script::toScriptValue(L, -1, value)) {
                    info.properties.push_back({lua_tostring(L, -2), std::move(value), lua_isinteger(L, -1) != 0});
                }
                lua_pop(L, 1);
            }
        }
        std::sort(info.properties.begin(), info.properties.end(),
                  [](const ScriptInfo::Property& a, const ScriptInfo::Property& b) { return a.name < b.name; });
    } else {
        info.error = script::cleanMessage(error);
    }
    lua_close(L);
    state.L = nullptr;
    return info;
}

std::string scriptTemplate(const std::string& className, bool trigger) {
    if (trigger) {
        return std::format(R"(-- {0}: gatilho da IziEngine (Lua 5.4).
-- Guia da API: docs/SCRIPTS.md. Salve o arquivo com o jogo rodando: ele recarrega sozinho.

local {0} = {{
    -- Propriedades aparecem no inspetor e podem mudar em cada entidade.
    properties = {{
        mensagem = "Entrou na área",
    }},
}}

-- Alguém entrou na caixa do gatilho (quem conta: "Dispara com", no inspetor).
function {0}:onEnter(outro)
    log.info(self.mensagem .. ": " .. outro:name())
end

-- Saiu da caixa.
function {0}:onExit(outro)
end

-- Exemplo de espera sem travar o jogo:
--   spawn(function()
--       wait(1.5)
--       scene.find("Porta"):setPosition(0, 0, 3)
--   end)

return {0}
)",
                           className);
    }
    return std::format(R"(-- {0}: script de jogo da IziEngine (Lua 5.4).
-- Guia da API: docs/SCRIPTS.md. Salve o arquivo com o jogo rodando: ele recarrega sozinho.

local {0} = {{
    -- Propriedades aparecem no inspetor e podem mudar em cada entidade.
    properties = {{
        velocidade = 2.0,
    }},
}}

-- Uma vez, antes do primeiro update.
function {0}:start()
    self.inicio = {{ self.entity:position() }}
end

-- A cada passo fixo (60 vezes por segundo). dt = duração do passo em segundos.
function {0}:update(dt)
end

-- Encostou em algo (chão, parede, caixa, personagem).
-- function {0}:onTouch(outro) end

return {0}
)",
                       className);
}

} // namespace izi
