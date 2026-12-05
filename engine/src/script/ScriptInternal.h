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

#include <string>
#include <unordered_map>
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
    int self = LUA_NOREF;
    bool started = false;
    bool failed = false;
};

// Estado de um runtime. Fica no "extra space" do lua_State, de onde as funções da API o leem.
struct State {
    ScriptLoader loader;
    lua_State* L = nullptr;
    Scene* scene = nullptr; // só durante update()/shutdown()

    PlayerInput input;
    bool jumpPressed = false;   // acumulado entre passos fixos
    bool actionPressed = false;
    double elapsed = 0.0;
    int hookTicks = 0;

    std::unordered_map<std::string, Module> modules;
    std::unordered_map<entt::entity, Instance> instances;
    std::vector<UUID> destroyQueue;
    float reloadTimer = 0.0f;

    static State& from(lua_State* L) { return **static_cast<State**>(lua_getextraspace(L)); }
};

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

} // namespace izi::script
