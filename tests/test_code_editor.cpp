#include "izi/script/CodeDocument.h"
#include "izi/script/LuaSyntax.h"

#include <doctest/doctest.h>

#include <algorithm>

using namespace izi::code;

namespace {

std::vector<TokenKind> kinds(std::string_view line, LineState state = {}) {
    std::vector<Token> tokens;
    tokenizeLine(line, state, tokens);
    std::vector<TokenKind> out;
    for (const Token& token : tokens) {
        out.push_back(token.kind);
    }
    return out;
}

bool hasLabel(const std::vector<Completion>& list, std::string_view label) {
    return std::any_of(list.begin(), list.end(), [&](const Completion& c) { return c.label == label; });
}

} // namespace

TEST_CASE("Código: texto, linhas e acentos") {
    CodeDocument doc("a\r\nb\n");
    CHECK(doc.lineCount() == 3);
    CHECK(doc.text() == "a\nb\n");

    doc.setText("ação");
    doc.setCursor({0, 1});
    doc.move(CodeDocument::Move::Right, false);
    CHECK(doc.cursor().column == 3); // "ç" tem 2 bytes
    doc.move(CodeDocument::Move::Right, false);
    CHECK(doc.cursor().column == 5);
    doc.backspace();
    CHECK(doc.text() == "aço");
    CHECK(CodeDocument::displayColumn("ação", 5) == 3);
    CHECK(CodeDocument::byteColumnAt("ação", 2) == 3);
    CHECK(CodeDocument::displayColumn("\tx", 2) == 5);
    // Coluna no meio de um caractere é corrigida.
    doc.setCursor({0, 2});
    CHECK(doc.cursor().column == 1);
}

TEST_CASE("Código: digitar, desfazer por palavras e salvo") {
    CodeDocument doc("");
    CHECK_FALSE(doc.modified());
    for (const char c : std::string("local x")) {
        doc.type(std::string(1, c));
    }
    CHECK(doc.text() == "local x");
    CHECK(doc.modified());
    doc.undo();
    CHECK(doc.text() == "local");
    doc.undo();
    CHECK(doc.text().empty());
    CHECK_FALSE(doc.modified()); // voltou ao que estava salvo
    doc.redo();
    doc.redo();
    CHECK(doc.text() == "local x");
    doc.markSaved();
    CHECK_FALSE(doc.modified());
}

TEST_CASE("Código: Enter recua depois de abrir um bloco") {
    CodeDocument doc("function Porta:update(dt)");
    doc.move(CodeDocument::Move::End, false);
    doc.newLine();
    CHECK(doc.line(1) == "    ");
    CHECK(doc.cursor() == Position{1, 4});
    doc.insert("if aberta then");
    doc.newLine();
    CHECK(doc.line(2) == "        ");

    // "end" digitado no mesmo recuo do corpo volta um nível.
    doc.insert("x = 1");
    doc.newLine();
    for (const char c : std::string("end")) {
        doc.type(std::string(1, c));
    }
    CHECK(doc.line(3) == "    end");
    // "endereco" não é "end": o recuo volta.
    doc.type("e");
    CHECK(doc.line(3) == "        ende");

    // Enter entre "{" e "}" abre uma linha recuada e deixa "}" alinhado.
    CodeDocument table("local t = {}");
    table.setCursor({0, 11});
    table.newLine();
    CHECK(table.lineCount() == 3);
    CHECK(table.line(1) == "    ");
    CHECK(table.line(2) == "}");
    CHECK(table.cursor() == Position{1, 4});
}

TEST_CASE("Código: recuo, comentário, mover e duplicar linhas") {
    CodeDocument doc("a\nb\nc");
    doc.setSelection({0, 0}, {1, 1});
    doc.indent();
    CHECK(doc.text() == "    a\n    b\nc");
    doc.unindent();
    CHECK(doc.text() == "a\nb\nc");

    doc.toggleComment();
    CHECK(doc.text() == "-- a\n-- b\nc");
    doc.toggleComment();
    CHECK(doc.text() == "a\nb\nc");

    doc.setCursor({0, 0});
    doc.moveLines(1);
    CHECK(doc.text() == "b\na\nc");
    CHECK(doc.cursor().line == 1);
    doc.duplicateLines();
    CHECK(doc.text() == "b\na\na\nc");
    doc.deleteLines();
    CHECK(doc.text() == "b\na\nc");

    // Tab sem seleção insere espaços até a próxima parada.
    doc.setCursor({2, 1});
    doc.indent();
    CHECK(doc.line(2) == "c   ");
    // Backspace no recuo apaga um nível.
    CodeDocument spaces("        x");
    spaces.setCursor({0, 8});
    spaces.backspace();
    CHECK(spaces.line(0) == "    x");
}

TEST_CASE("Código: busca e substituição") {
    CodeDocument doc("Moeda moeda\nmoedas");
    const auto first = doc.find("moeda", {0, 0}, true);
    REQUIRE(first);
    CHECK(first->begin == Position{0, 0});
    const auto second = doc.find("moeda", first->end, true);
    REQUIRE(second);
    CHECK(second->begin == Position{0, 6});
    const auto wrap = doc.find("moeda", {1, 3}, true);
    REQUIRE(wrap);
    CHECK(wrap->begin == Position{0, 0}); // deu a volta
    CHECK(doc.countMatches("moeda", {.matchCase = true}) == 2);
    CHECK(doc.countMatches("moeda", {.wholeWord = true}) == 2);
    CHECK(doc.replaceAll("moeda", "coin", {.wholeWord = true}) == 2);
    CHECK(doc.text() == "coin coin\nmoedas");
    doc.undo();
    CHECK(doc.text() == "Moeda moeda\nmoedas");
}

TEST_CASE("Código: realce de sintaxe Lua") {
    CHECK(kinds("local x = 10 -- dez") ==
          std::vector{TokenKind::Keyword, TokenKind::Text, TokenKind::Operator, TokenKind::Number, TokenKind::Comment});
    CHECK(kinds("print(\"oi\")") ==
          std::vector{TokenKind::Function, TokenKind::Punctuation, TokenKind::String, TokenKind::Punctuation});
    CHECK(kinds("scene.find") == std::vector{TokenKind::Api, TokenKind::Punctuation, TokenKind::Text});
    CHECK(kinds("function Moeda:start()") == std::vector{TokenKind::Keyword, TokenKind::Text, TokenKind::Punctuation,
                                                          TokenKind::Function, TokenKind::Punctuation,
                                                          TokenKind::Punctuation});

    std::vector<Token> tokens;
    const LineState open = tokenizeLine("x = 1 --[[ começa", {}, tokens);
    CHECK(open.longLevel == 0);
    CHECK(open.comment);
    CHECK(kinds("ainda comentário", open) == std::vector{TokenKind::Comment});
    const LineState closed = tokenizeLine("fim ]] y = nil", open, tokens);
    CHECK(closed.longLevel == -1);
    CHECK(tokens.front().kind == TokenKind::Comment);
    CHECK(tokens.back().kind == TokenKind::Constant);

    CHECK(blockBalance("function Moeda:update(dt)") == 1);
    CHECK(blockBalance("if a then b() end") == 0);
    CHECK(blockBalance("elseif b then") == 1);
    CHECK(blockBalance("else") == 1);
    CHECK(blockBalance("local t = { -- {") == 1);
    CHECK(blockBalance("end)") == -2);
}

TEST_CASE("Código: autocompletar da API e do arquivo") {
    const std::string source = "local Moeda = {}\nfunction Moeda:start()\n    self.alcance = 2\nend\n";

    const CompletionContext scene = completionContext("    scene.fi", 12);
    CHECK(scene.scope == "scene");
    CHECK(scene.separator == '.');
    CHECK(scene.prefix == "fi");
    CHECK(scene.prefixBegin == 10);
    const auto sceneList = complete(scene, source);
    REQUIRE_FALSE(sceneList.empty());
    CHECK(sceneList.front().label == "find");
    CHECK(hasLabel(sceneList, "findById"));

    const auto methods = complete(completionContext("self.entity:setP", 16), source);
    REQUIRE_FALSE(methods.empty());
    CHECK(methods.front().label == "setPosition");

    const auto fields = complete(completionContext("self.al", 7), source);
    CHECK(hasLabel(fields, "alcance"));

    const auto bare = complete(completionContext("Mo", 2), source);
    CHECK(hasLabel(bare, "Moeda"));
    CHECK(complete(completionContext("x = \"sce", 8), source).empty()); // dentro de texto
    CHECK(complete(completionContext("-- sce", 6), source).empty());   // dentro de comentário
    CHECK(completionContext("a .. b", 4).separator == 0);

    REQUIRE(findApi(":", "setPosition"));
    CHECK(findApi("scene", "nada") == nullptr);
}

TEST_CASE("Código: depois de \"function Nome:\" sugere os eventos com os parâmetros") {
    const std::string line = "function Moeda:onT";
    const CompletionContext context = completionContext(line, static_cast<int>(line.size()));
    CHECK(context.declaringFunction);
    const auto items = complete(context, line, 20);
    REQUIRE_FALSE(items.empty());
    CHECK(items[0].label == "onTouch");
    CHECK(items[0].insertText == "onTouch(outro)");
    const std::string call = "self.entity:in";
    CHECK_FALSE(completionContext(call, static_cast<int>(call.size())).declaringFunction);
}

TEST_CASE("Código: erros do Lua viram arquivo e linha") {
    const auto syntax = findErrorLocation("scripts/porta.lua:14: '=' expected near 'end'");
    REQUIRE(syntax);
    CHECK(syntax->path == "scripts/porta.lua");
    CHECK(syntax->line == 14);
    CHECK(syntax->message == "'=' expected near 'end'");

    const std::string runtime = "Script 'scripts/porta.lua' em 'Porta 2' parou: scripts/porta.lua:7: attempt to "
                                "index a nil value (local 'alvo')\npilha:\n    [C]: in ?";
    const auto location = findErrorLocation(runtime, "scripts/porta.lua");
    REQUIRE(location);
    CHECK(location->line == 7);
    CHECK(location->message.starts_with("attempt to index"));
    CHECK_FALSE(findErrorLocation(runtime, "scripts/outro.lua"));
    CHECK_FALSE(findErrorLocation("nada aqui.lua: sem linha"));
    CHECK_FALSE(findErrorLocation("a.lua:99999999999999999999: linha grande demais")); // sem exceção
    CHECK_FALSE(explainLuaError(location->message).empty());
}

TEST_CASE("mover linhas com a seleção terminando no começo da última linha") {
    CodeDocument doc("a\nb\nc");
    doc.setSelection({0, 0}, {2, 0}); // linhas a e b; c fica fora
    doc.moveLines(1);
    CHECK(doc.text() == "c\na\nb");
    const Range range = doc.selection();
    CHECK(range.begin == Position{1, 0});
    CHECK(range.end.line < doc.lineCount()); // antes: linha 3 de 3 (fora do texto)
    CHECK(doc.selectedText() == "a\nb");
    doc.insert("x"); // apagar a seleção não estoura mais
    CHECK(doc.text() == "c\nx");
    doc.undo();
    doc.undo();
    CHECK(doc.text() == "a\nb\nc");
}

TEST_CASE("comentar linhas recuadas com tab") {
    CodeDocument doc("\tlocal x = 1\n\t\tif x then end");
    doc.setSelection({0, 0}, {1, 3});
    doc.toggleComment(); // antes: exceção (recuo em colunas usado como byte)
    CHECK(doc.text() == "\t-- local x = 1\n\t-- \tif x then end");
    doc.toggleComment();
    CHECK(doc.text() == "\tlocal x = 1\n\t\tif x then end");
}
