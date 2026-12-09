// Mapa de controles: ações nomeadas no projeto e as trocas que o jogador salva.
#include <doctest/doctest.h>

#include <izi/asset/Project.h>
#include <izi/scene/InputMap.h>

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>

using namespace izi;

TEST_CASE("InputMap: ações padrão do personagem") {
    const InputMap map = InputMap::defaults();
    REQUIRE(map.actions.size() == 6);
    CHECK(map.actions.front().name == "direita");
    REQUIRE(map.find("pular"));
    CHECK(map.find("pular")->bindings == std::vector<std::string>{"tecla:Space", "botao:a"});
    CHECK(map.find("frente")->bindings.back() == "eixo:lefty-");
    CHECK(InputMap::isBuiltin("acao"));
    CHECK_FALSE(InputMap::isBuiltin("correr"));
    CHECK(InputMap::validName("correr_2"));
    CHECK_FALSE(InputMap::validName("Correr"));
    CHECK_FALSE(InputMap::validName("2x"));
    CHECK_FALSE(InputMap::validName("ação"));
    CHECK_FALSE(InputMap::validName(""));
}

TEST_CASE("InputMap: ler do JSON mantém as embutidas e descarta o inválido") {
    const nlohmann::json j = nlohmann::json::parse(R"({
        "actions": [
            {"name": "correr", "label": "Correr", "bindings": ["tecla:Left Shift", "eixo:righttrigger+", "tecla:Left Shift"]},
            {"name": "pular", "bindings": ["tecla:K"]},
            {"name": "Inválida", "bindings": ["tecla:Q"]},
            {"name": "correr", "bindings": ["tecla:R"]},
            {"label": "sem nome"}
        ]})");
    const InputMap map = InputMap::fromJson(j);
    REQUIRE(map.actions.size() == 7);
    CHECK(map.actions[4].name == "pular"); // embutidas primeiro, na ordem padrão
    CHECK(map.actions[4].label == "Pular");
    CHECK(map.actions[4].bindings == std::vector<std::string>{"tecla:K"});
    CHECK(map.actions[6].name == "correr");
    CHECK(map.actions[6].bindings == std::vector<std::string>{"tecla:Left Shift", "eixo:righttrigger+"});
    CHECK(map.find("direita")->bindings == InputMap::defaultBindings("direita"));
    CHECK(InputMap::fromJson(map.toJson()) == map);
}

TEST_CASE("InputMap: preferências do jogador guardam só o que ele trocou") {
    const InputMap base = InputMap::defaults();
    InputMap mine = base;
    mine.find("pular")->bindings = {"tecla:K", "botao:b"};
    const nlohmann::json prefs = mine.differencesFrom(base);
    CHECK(prefs.size() == 1);
    CHECK(prefs["pular"] == nlohmann::json({"tecla:K", "botao:b"}));

    InputMap restored = base;
    restored.applyPreferences(nlohmann::json::parse(R"({"pular": ["tecla:K", "botao:b"], "sumiu": ["tecla:Z"]})"));
    CHECK(restored == mine);
}

TEST_CASE("InputMap: gravado no arquivo do projeto sem perder o resto") {
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "izi_input_map_test";
    std::filesystem::remove_all(root);
    REQUIRE(project::create(root, "Teste"));
    InputMap map = InputMap::defaults();
    map.actions.push_back({"atacar", "Atacar", {"tecla:J", "botao:x"}});
    REQUIRE(project::saveInputMap(root, map));
    const auto info = project::open(root);
    REQUIRE(info);
    CHECK(info->name == "Teste");
    CHECK(info->input == map);

    // Voltar ao padrão tira a seção do arquivo.
    REQUIRE(project::saveInputMap(root, InputMap::defaults()));
    nlohmann::json j;
    {
        std::ifstream in(root / project::kProjectFileName); // fechado antes de apagar (Windows)
        j = nlohmann::json::parse(in);
    }
    CHECK_FALSE(j.contains("controles"));
    CHECK(j["name"] == "Teste");
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
}
