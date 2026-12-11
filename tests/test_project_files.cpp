#include <doctest/doctest.h>

#include <izi/asset/ProjectFiles.h>
#include <izi/core/Text.h>
#include <izi/scene/AssetReferences.h>
#include <izi/scene/Components.h>
#include <izi/scene/Scene.h>
#include <izi/scene/SceneSerializer.h>

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>

using namespace izi;
namespace fs = std::filesystem;

namespace {

struct TempProject {
    fs::path root;
    TempProject() {
        std::random_device random;
        root = fs::temp_directory_path() / ("izi_arquivos_" + std::to_string(random()));
        fs::create_directories(root);
        write("projeto.izproject", R"({"format":"izi-project","version":1,"name":"Teste",)"
                                   R"("export":{"startScene":"cenas/fase.izscene"}})");
    }
    ~TempProject() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
    fs::path write(const std::string& relative, const std::string& content) const {
        const fs::path path = root / text::toPath(relative);
        fs::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary) << content;
        return path;
    }
    std::string read(const std::string& relative) const {
        std::ifstream in(root / text::toPath(relative), std::ios::binary);
        std::ostringstream buffer;
        buffer << in.rdbuf();
        return buffer.str();
    }
    bool exists(const std::string& relative) const { return fs::exists(root / text::toPath(relative)); }
};

} // namespace

TEST_CASE("Nomes de arquivo seguem as regras do Windows") {
    CHECK_FALSE(project::validateName("caixote.glb"));
    CHECK_FALSE(project::validateName("Música da fase"));
    CHECK(project::validateName(""));
    CHECK(project::validateName(".."));
    CHECK(project::validateName("a/b"));
    CHECK(project::validateName("a\\b"));
    CHECK(project::validateName("que?"));
    CHECK(project::validateName("dois:pontos"));
    CHECK(project::validateName("fim."));
    CHECK(project::validateName("fim "));
    CHECK(project::validateName("CON"));
    CHECK(project::validateName("nul.txt"));
    CHECK(project::validateName("com1"));
    CHECK_FALSE(project::validateName("com10"));
    CHECK_FALSE(project::validateName("console"));
}

TEST_CASE("Criar pasta e nome livre") {
    TempProject p;
    auto created = project::createFolder(p.root, "Fase 1");
    REQUIRE(created.ok);
    CHECK(fs::is_directory(created.path));
    CHECK_FALSE(project::createFolder(p.root, "Fase 1").ok); // já existe
    CHECK_FALSE(project::createFolder(p.root, "a|b").ok);

    CHECK(project::uniquePath(p.root, "Fase 1") == p.root / "Fase 1 2");
    CHECK(project::uniquePath(p.root, "Nova pasta") == p.root / "Nova pasta");
    p.write("scripts/porta.lua", "");
    CHECK(project::uniquePath(p.root / "scripts", "porta", ".lua") == p.root / "scripts" / "porta 2.lua");
}

TEST_CASE("Renomear, mover e duplicar") {
    TempProject p;
    const fs::path model = p.write("modelos/caixote.glb", "x");
    auto renamed = project::rename(model, "caixa velha.glb");
    REQUIRE(renamed.ok);
    CHECK(p.exists("modelos/caixa velha.glb"));
    CHECK_FALSE(p.exists("modelos/caixote.glb"));

    // Só trocar maiúsculas funciona, mesmo em sistemas que não diferenciam.
    auto cased = project::rename(renamed.path, "Caixa velha.glb");
    REQUIRE(cased.ok);
    CHECK(cased.path.filename() == "Caixa velha.glb");

    p.write("modelos/outro.glb", "y");
    CHECK_FALSE(project::rename(p.root / "modelos/outro.glb", "Caixa velha.glb").ok); // nome em uso

    fs::create_directories(p.root / "cenario");
    auto moved = project::move(cased.path, p.root / "cenario");
    REQUIRE(moved.ok);
    CHECK(p.exists("cenario/Caixa velha.glb"));

    // Pasta não entra nela mesma.
    fs::create_directories(p.root / "cenario/sub");
    CHECK_FALSE(project::move(p.root / "cenario", p.root / "cenario/sub").ok);
    CHECK_FALSE(project::move(p.root / "cenario", p.root / "cenario").ok);

    auto copy = project::duplicate(p.root / "cenario/Caixa velha.glb");
    REQUIRE(copy.ok);
    CHECK(copy.path.filename() == "Caixa velha copia.glb");
    auto copy2 = project::duplicate(p.root / "cenario/Caixa velha.glb");
    CHECK(copy2.path.filename() == "Caixa velha copia 2.glb");
    auto folderCopy = project::duplicate(p.root / "cenario");
    REQUIRE(folderCopy.ok);
    CHECK(p.exists("cenario copia/Caixa velha.glb"));
}

TEST_CASE("Importar copia sem sobrescrever") {
    TempProject p;
    TempProject outside;
    const fs::path source = outside.write("passo.wav", "som");
    auto first = project::copyInto(source, p.root / "sons");
    REQUIRE(first.ok);
    CHECK(first.path == p.root / "sons" / "passo.wav");
    auto second = project::copyInto(source, p.root / "sons");
    REQUIRE(second.ok);
    CHECK(second.path == p.root / "sons" / "passo 2.wav");

    CHECK(project::defaultFolderFor("x.GLB") == "modelos");
    CHECK(project::defaultFolderFor("x.ogg") == "sons");
    CHECK(project::defaultFolderFor("x.png") == "texturas");
    CHECK(project::defaultFolderFor("x.lua") == "scripts");
    CHECK(project::defaultFolderFor("x.izscene") == "cenas");
    CHECK(project::defaultFolderFor("x.izprefab") == "prefabs");
    CHECK(project::defaultFolderFor("x.txt").empty());
}

#ifndef _WIN32 // no Windows vai para a Lixeira do sistema (não mexemos nela nos testes)
TEST_CASE("Excluir manda para a lixeira do projeto, sem apagar") {
    TempProject p;
    p.write("sons/velho.wav", "abc");
    auto trashed = project::moveToTrash(p.root / "sons/velho.wav", p.root);
    REQUIRE(trashed.ok);
    CHECK_FALSE(p.exists("sons/velho.wav"));
    CHECK(fs::exists(trashed.path));
    CHECK(trashed.path.string().find(".lixeira") != std::string::npos);
    // A lixeira não aparece na busca.
    CHECK(project::search(p.root, "velho").empty());

    // Dois arquivos de mesmo nome, de pastas diferentes, apagados no mesmo segundo.
    p.write("a/x.png", "1");
    p.write("b/x.png", "2");
    const auto first = project::moveToTrash(p.root / "a/x.png", p.root);
    const auto second = project::moveToTrash(p.root / "b/x.png", p.root);
    CHECK(first.ok);
    CHECK(second.ok);
    CHECK(first.path != second.path);
}
#endif

TEST_CASE("Trocar referências: arquivo exato ou tudo dentro da pasta") {
    using project::remapPath;
    CHECK(remapPath("modelos/caixote.glb", "modelos/caixote.glb", "modelos/caixa.glb") == "modelos/caixa.glb");
    CHECK(remapPath("modelos/velho/a.glb", "modelos/velho", "modelos/novo") == "modelos/novo/a.glb");
    CHECK_FALSE(remapPath("modelos/velhos/a.glb", "modelos/velho", "modelos/novo"));
    CHECK_FALSE(remapPath("modelos/caixote.glb2", "modelos/caixote.glb", "x"));
    CHECK_FALSE(remapPath("cube", "modelos", "x"));
}

TEST_CASE("Renomear atualiza cenas, prefabs e o projeto; scripts só são listados") {
    TempProject p;
    p.write("cenas/fase.izscene", R"({"format":"izi-scene","version":2,"entities":[
        {"id":"1","name":"Caixa","components":{"meshRenderer":{"mesh":"modelos/caixote.glb"}}},
        {"id":"2","name":"Som","components":{"audioSource":{"clip":"sons/vento.ogg"}}}]})");
    p.write("prefabs/pilha.izprefab", R"({"entities":[{"components":{"meshRenderer":{"mesh":"modelos/caixote.glb"}}}]})");
    p.write("scripts/fase.lua", R"(scene.instantiate("modelos/caixote.glb"))");
    p.write("scripts/outro.lua", "-- nada");
    p.write("exportar/velho/cenas/fase.izscene", R"({"mesh":"modelos/caixote.glb"})"); // ignorado

    const auto report = project::updateReferences(p.root, "modelos/caixote.glb", "modelos/caixa.glb");
    CHECK(report.files == 2);
    CHECK(report.references == 2);
    REQUIRE(report.scripts.size() == 1);
    CHECK(report.scripts[0] == "scripts/fase.lua");
    CHECK(report.errors.empty());
    CHECK(p.read("cenas/fase.izscene").find("modelos/caixa.glb") != std::string::npos);
    CHECK(p.read("cenas/fase.izscene").find("sons/vento.ogg") != std::string::npos);
    CHECK(p.read("prefabs/pilha.izprefab").find("modelos/caixa.glb") != std::string::npos);
    CHECK(p.read("exportar/velho/cenas/fase.izscene").find("modelos/caixote.glb") != std::string::npos);
    CHECK(p.read("scripts/fase.lua").find("modelos/caixote.glb") != std::string::npos);

    CHECK(project::findReferences(p.root, "modelos/caixa.glb") ==
          std::vector<std::string>{"cenas/fase.izscene", "prefabs/pilha.izprefab"});
    CHECK(project::findReferences(p.root, "sons").size() == 1);
    CHECK(project::findReferences(p.root, "modelos/caixote.glb").empty());

    // Mover a pasta das cenas: o projeto (cena inicial da exportação) acompanha.
    const auto moved = project::updateReferences(p.root, "cenas", "fases");
    CHECK(moved.files == 1);
    CHECK(nlohmann::json::parse(p.read("projeto.izproject"))["export"]["startScene"] == "fases/fase.izscene");
}

TEST_CASE("Cena aberta segue o arquivo renomeado") {
    Scene scene;
    Entity box = scene.createEntity("Caixa");
    box.add<MeshRendererComponent>().mesh = "modelos/velho/caixote.glb";
    Entity cube = scene.createEntity("Cubo");
    cube.add<MeshRendererComponent>().mesh = "cube";
    Entity sound = scene.createEntity("Som");
    sound.add<AudioSourceComponent>().clip = "modelos/velho/zumbido.wav";
    ScriptComponent script;
    script.path = "scripts/porta.lua";
    script.properties["modelo"] = std::string("modelos/velho/porta.glb");
    script.properties["altura"] = 3.0;
    box.add<ScriptComponent>(script);
    scene.environment().skyImage = "modelos/velho/ceu.hdr";

    CHECK(remapAssetReferences(scene, "modelos/velho", "modelos/antigo") == 4);
    CHECK(scene.environment().skyImage == "modelos/antigo/ceu.hdr");
    CHECK(box.get<MeshRendererComponent>().mesh == "modelos/antigo/caixote.glb");
    CHECK(cube.get<MeshRendererComponent>().mesh == "cube");
    CHECK(sound.get<AudioSourceComponent>().clip == "modelos/antigo/zumbido.wav");
    CHECK(std::get<std::string>(box.get<ScriptComponent>().properties.at("modelo")) == "modelos/antigo/porta.glb");
}

TEST_CASE("Busca no projeto inteiro, sem acentos nem maiúsculas") {
    TempProject p;
    p.write("sons/Música calma.ogg", "");
    p.write("fases/floresta/musica_tema.wav", "");
    p.write("exportar/jogo/musica.wav", ""); // pasta ignorada
    const auto found = project::search(p.root, "MUSICA");
    CHECK(found.size() == 2);
    CHECK(project::search(p.root, "floresta").size() == 1);
}
