#pragma once

// Partes internas do runtime de scripts, compartilhadas entre ScriptRuntime.cpp e
// ScriptBindings.cpp. O Lua é compilado como C++: um erro do Lua (luaL_error) vira uma
// exceção, então os destrutores rodam normalmente.

#include "izi/core/UUID.h"
#include "izi/scene/Entity.h"
#include "izi/script/ScriptRuntime.h"

#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>

#include <entt/entity/entity.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace izi::script {

struct Module {
    int table = LUA_NOREF; // tabela devolvida pelo script
    int meta = LUA_NOREF;  // metatabela das instâncias ({__index = tabela}); sobrevive à recarga
    std::uint64_t version = 0;
    std::string error;     // falha ao carregar (vazio = ok)
    bool loaded = false;
};

struct Instance {
    UUID id;
    std::string path;
    const char* profileName = ""; // "scripts/x.lua", guardado no profiler
    int self = LUA_NOREF;
    bool started = false;
    bool failed = false;
};

// Corrotina criada com spawn(): pertence à instância que a criou e some com ela.
struct Coroutine {
    entt::entity owner = entt::null;
    UUID ownerId;
    lua_State* thread = nullptr;
    int ref = LUA_NOREF; // segura a thread contra o coletor de lixo
    double wake = 0.0;   // retoma quando o tempo de jogo chegar aqui
    int id = 0;
    bool done = false;
};

// Estado de um runtime. Fica no "extra space" do lua_State, de onde as funções da API o leem.
struct State {
    ScriptLoader loader;
    lua_State* L = nullptr;
    Scene* scene = nullptr; // só durante update()/shutdown()

    PlayerInput input;
    bool jumpPressed = false;   // acumulado entre passos fixos
    bool actionPressed = false;
    std::set<std::string> pressedActions;  // ações do mapa, acumuladas entre passos fixos
    std::set<std::string> releasedActions;
    double elapsed = 0.0;
    int hookTicks = 0;
    std::size_t memoryUsed = 0; // bytes que o Lua pediu (o alocador recusa passar do limite)

    std::unordered_map<std::string, Module> modules;
    std::unordered_map<entt::entity, Instance> instances;
    std::vector<UUID> destroyQueue;
    float reloadTimer = 0.0f;

    entt::entity current = entt::null; // instância cujo código está rodando (dona do spawn)
    std::vector<Coroutine> coroutines;
    int nextCoroutine = 1;
    // Pares de entidades encostadas (ids, o menor primeiro) -> passos seguidos sem o
    // contato aparecer. Uma folga curta evita onTouchEnd/onTouch repetidos ao tremer.
    std::map<std::pair<std::uint64_t, std::uint64_t>, int> touching;

    static State& from(lua_State* L) { return **static_cast<State**>(lua_getextraspace(L)); }
};

// Memória máxima dos scripts: uma tabela que cresce sem fim vira erro no script, e não
// um editor sem memória.
inline constexpr std::size_t kMemoryLimit = std::size_t{512} * 1024 * 1024;

// Limite de instruções por chamada: 2000 x 10000 = 20 milhões (laço infinito).
inline constexpr int kHookInterval = 10000;
inline constexpr int kMaxHookTicks = 2000;

// Cria o lua_State com as bibliotecas seguras e a API da engine.
lua_State* createLuaState(State& state);
void registerApi(lua_State* L);

// Entidades no Lua: userdata com o UUID (sempre o mesmo objeto para a mesma entidade).
void pushEntity(lua_State* L, UUID id);
Scene& requireScene(lua_State* L);

// Valores de propriedades entre o Lua e o C++.
bool toScriptValue(lua_State* L, int index, ScriptValue& out);
void pushScriptValue(lua_State* L, const ScriptValue& value);

// Chama a função no topo com `nargs` argumentos, com limite de instruções e mensagem com
// o rastro da pilha. Em erro, deixa a mensagem em `error`.
bool protectedCall(lua_State* L, int nargs, int nresults, std::string& error);

// Roda a corrotina `index` até o próximo wait() ou o fim. `from` é quem está chamando.
// Em erro, desliga a instância dona e escreve no log.
void resumeCoroutine(State& state, std::size_t index, lua_State* from, int nargs);

} // namespace izi::script
