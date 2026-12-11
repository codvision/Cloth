#pragma once

#include "izi/scene/Components.h"
#include "izi/scene/PlayerInput.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace izi {

class Scene;

// Onde os scripts são lidos. `load` devolve o texto do arquivo; `version` muda quando o
// arquivo muda (recarga automática). Caminhos são relativos ao projeto ("scripts/porta.lua").
struct ScriptLoader {
    std::function<std::optional<std::string>(const std::string& path)> load;
    std::function<std::uint64_t(const std::string& path)> version;

    explicit operator bool() const { return static_cast<bool>(load); }
};

// Lê scripts da pasta do projeto; a versão é a data de modificação do arquivo.
ScriptLoader fileScriptLoader(std::filesystem::path projectRoot);

// O que o editor precisa saber de um script sem rodá-lo na cena.
struct ScriptInfo {
    struct Property {
        std::string name;
        ScriptValue value; // valor padrão declarado no script
        bool integer = false; // número inteiro no script (3), não decimal (3.0)
    };
    std::vector<Property> properties; // em ordem alfabética
    std::string error;                // vazio se o script carregou
};
ScriptInfo inspectScript(const std::string& source, const std::string& chunkName);

// Só compila o texto (não executa nada): devolve o erro de sintaxe com a linha, ou vazio.
std::string checkScriptSyntax(const std::string& source, const std::string& chunkName);

// Texto inicial de um script novo (usado pelo editor). `trigger`: para uma entidade com
// Gatilho, já vem com onEnter e onExit.
std::string scriptTemplate(const std::string& className, bool trigger = false);

// Executa os scripts Lua das entidades com ScriptComponent. A Scene cria um em beginPlay()
// e o chama a cada passo fixo, antes da física.
//
// Um script é um módulo que devolve uma tabela:
//
//   local Porta = { properties = { altura = 3, velocidade = 2 } }
//   function Porta:start() end            -- uma vez, antes do primeiro update
//   function Porta:update(dt) end         -- a cada passo fixo (60 Hz)
//   function Porta:onDestroy() end        -- antes de a entidade sumir
//   return Porta
//
// Cada entidade ganha sua própria instância (`self`), com `self.entity` e as propriedades.
// Um erro desliga só aquela instância (até o arquivo mudar) e aparece no log com o arquivo
// e a linha. Laços infinitos são interrompidos por um limite de instruções.
class ScriptRuntime {
public:
    explicit ScriptRuntime(ScriptLoader loader);
    ~ScriptRuntime();

    ScriptRuntime(const ScriptRuntime&) = delete;
    ScriptRuntime& operator=(const ScriptRuntime&) = delete;

    // Entrada do quadro. "Apertou" acumula até o próximo passo fixo, para não se perder.
    void setInput(const PlayerInput& input);
    // Cria/remove instâncias, chama start e update, aplica destruições pedidas.
    void update(Scene& scene, float dt);
    // Avisa os scripts que o jogo acabou (onDestroy) e solta o estado Lua.
    void shutdown(Scene& scene);

    std::size_t instanceCount() const;
    std::size_t failedCount() const; // instâncias desligadas por erro
    std::size_t memoryUsed() const;  // bytes em uso pelos scripts (há um limite)
    double elapsed() const;          // segundos de jogo

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace izi
