#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace izi::code {

// ---- Realce de sintaxe ------------------------------------------------------
enum class TokenKind : std::uint8_t {
    Text,       // identificadores comuns
    Keyword,    // if, function, local...
    Constant,   // nil, true, false
    Number,
    String,
    Comment,
    Function,   // nome logo antes de "(" ou depois de "function"
    Api,        // scene, input, log, self, math...
    Operator,   // + - = < ...
    Punctuation // ( ) { } , ; . :
};

struct Token {
    int begin = 0; // bytes na linha
    int end = 0;
    TokenKind kind = TokenKind::Text;
};

// O que continua de uma linha para a outra: comentário ou texto longo ([[ ... ]], --[==[ ...).
struct LineState {
    int longLevel = -1;   // número de "=" do colchete aberto; -1 = nenhum
    bool comment = false; // o bloco aberto é um comentário
    auto operator<=>(const LineState&) const = default;
};

// Separa uma linha em tokens e devolve o estado no fim da linha.
LineState tokenizeLine(std::string_view line, LineState state, std::vector<Token>& out);

// Saldo de blocos abertos na linha (function/do/then/repeat/else/{/( menos end/until/}/)),
// ignorando textos e comentários. Usado no recuo automático.
int blockBalance(std::string_view line);
bool isIdentifierChar(char c);

// ---- Autocompletar e ajuda da API -------------------------------------------
enum class CompletionKind : std::uint8_t { Keyword, Global, Function, Method, Field, Word, Snippet };

struct ApiEntry {
    std::string_view scope;       // "" (global), "scene", "input", "log", "math", ":" (entidade)...
    std::string_view name;
    std::string_view signature;   // "(x, y [, z])"
    std::string_view description; // em português
    CompletionKind kind = CompletionKind::Function;
};
std::span<const ApiEntry> luaApi();
const ApiEntry* findApi(std::string_view scope, std::string_view name);

// O que está sendo digitado no cursor: "scene.fi" -> escopo "scene", separador '.', prefixo "fi".
struct CompletionContext {
    std::string scope;  // tabela antes do separador ("" se não houver)
    char separator = 0; // '.', ':' ou 0
    std::string prefix; // parte já digitada
    int prefixBegin = 0; // coluna (bytes) onde o prefixo começa
    bool insideString = false;
    bool insideComment = false;
    bool declaringFunction = false; // "function Nome:" — sugere os eventos (onTouch, onEnter...)
};
CompletionContext completionContext(std::string_view line, int column, LineState lineStart = {});

struct Completion {
    std::string label;      // o que aparece na lista
    std::string insertText; // o que entra no texto
    std::string detail;     // assinatura e descrição
    CompletionKind kind = CompletionKind::Word;
};
// Sugestões para o contexto. `documentText` fornece as palavras do próprio arquivo
// (variáveis locais, campos de self). A primeira é a mais provável.
std::vector<Completion> complete(const CompletionContext& context, std::string_view documentText,
                                 std::size_t maxResults = 50);

// ---- Erros ----------------------------------------------------------------
// Encontra "arquivo.lua:12: mensagem" num texto de erro do Lua ou do Console.
struct ErrorLocation {
    std::string path;    // como aparece na mensagem ("scripts/porta.lua")
    int line = 0;        // 1 = primeira linha
    std::string message; // depois de "linha: ", até o fim da linha
};
// Com `path`, só aceita erros daquele arquivo.
std::optional<ErrorLocation> findErrorLocation(std::string_view text, std::string_view path = {});

// Tradução das mensagens mais comuns do Lua para o português (o original continua junto).
std::string explainLuaError(std::string_view message);

} // namespace izi::code
