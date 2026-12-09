#include <doctest/doctest.h>

#include <izi/asset/GamePackage.h>
#include <izi/scene/Scene.h>
#include <izi/scene/SceneSerializer.h>

#include <filesystem>
#include <fstream>
#include <random>
#include <string>

using namespace izi;
namespace fs = std::filesystem;

namespace {

// Pasta temporária apagada no fim do teste.
struct TempDir {
    fs::path path;
    TempDir() {
        std::random_device random;
        path = fs::temp_directory_path() / ("izi_pacote_" + std::to_string(random()));
        fs::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

void writeFile(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

// Projeto mínimo com uma cena que usa um modelo, um som que existe e um script que não.
struct FakeSetup {
    TempDir temp;
    fs::path project = temp.path / "Meu Projeto";
    PackageOptions options;

    FakeSetup() {
        writeFile(project / "projeto.izproject", "{}");
        writeFile(project / "modelos/caixa.glb", "glb");
        writeFile(project / "sons/pulo.wav", "wav");
        writeFile(project / "arte/caixa.blend", "fonte");     // arte-fonte: fica de fora
        writeFile(project / ".git/config", "git");            // oculta: fica de fora
        writeFile(project / "build/lixo.o", "obj");           // build: fica de fora
        writeFile(project / "exportar/antigo/x.txt", "velho"); // exportações: ficam de fora

        Scene scene;
        Entity box = scene.createEntity("Caixa");
        MeshRendererComponent mesh;
        mesh.mesh = "modelos/caixa.glb";
        box.add<MeshRendererComponent>(mesh);
        Entity floor = scene.createEntity("Chão");
        floor.add<MeshRendererComponent>(); // primitiva "cube": não é arquivo
        AudioSourceComponent audio;
        audio.clip = "sons/pulo.wav";
        box.add<AudioSourceComponent>(audio);
        ScriptComponent script;
        script.path = "scripts/sumiu.lua";
        box.add<ScriptComponent>(script);
        REQUIRE(SceneSerializer::save(scene, project / "cenas/fase1.izscene"));

        writeFile(temp.path / "bin/iziengine-player", "executavel");
        writeFile(temp.path / "bin/shaders/lit.frag.spv", "spirv");
        writeFile(temp.path / "bin/shaders/leia-me.txt", "não é shader");
        writeFile(temp.path / "bin/resources/fonts/Roboto-Medium.ttf", "fonte");
        writeFile(temp.path / "bin/resources/fonts/notas.txt", "não vai");

        options.projectRoot = project;
        options.playerExecutable = temp.path / "bin/iziengine-player";
        options.shaderDir = temp.path / "bin/shaders";
        options.resourceDir = temp.path / "bin/resources";
        options.output = temp.path / "saida/Fuga";
        options.manifest.name = "Fuga: a Cidade?";
        options.manifest.startScene = "cenas/fase1.izscene";
        options.manifest.fullscreen = false;
        options.manifest.width = 1920;
        options.manifest.height = 1080;
    }
};

} // namespace

TEST_CASE("exporta o jogo com executável, shaders, conteúdo e manifesto") {
    FakeSetup setup;
    const PackageReport report = packageGame(setup.options);
    INFO(report.error);
    REQUIRE(report.ok);
    const fs::path out = setup.options.output;

    CHECK(report.executable.filename() == "Fuga a Cidade");
    CHECK(fs::equivalent(report.executable.parent_path(), out)); // pode vir canônico (Windows: nomes curtos)
    CHECK(fs::is_regular_file(report.executable));
#ifndef _WIN32
    CHECK((fs::status(report.executable).permissions() & fs::perms::owner_exec) != fs::perms::none);
#endif
    CHECK(fs::is_regular_file(out / "shaders/lit.frag.spv"));
    CHECK_FALSE(fs::exists(out / "shaders/leia-me.txt"));
    CHECK(fs::is_regular_file(out / "resources/fonts/Roboto-Medium.ttf")); // menu de pausa
    CHECK_FALSE(fs::exists(out / "resources/fonts/notas.txt"));

    CHECK(fs::is_regular_file(out / "jogo/projeto.izproject"));
    CHECK(fs::is_regular_file(out / "jogo/cenas/fase1.izscene"));
    CHECK(fs::is_regular_file(out / "jogo/modelos/caixa.glb"));
    CHECK(fs::is_regular_file(out / "jogo/sons/pulo.wav"));
    CHECK_FALSE(fs::exists(out / "jogo/arte/caixa.blend"));
    CHECK_FALSE(fs::exists(out / "jogo/.git"));
    CHECK_FALSE(fs::exists(out / "jogo/build"));
    CHECK_FALSE(fs::exists(out / "jogo/exportar"));

    const auto text = SceneSerializer::loadText(out / GameManifest::kFileName);
    REQUIRE(text);
    const auto manifest = parseGameManifest(*text);
    REQUIRE(manifest);
    CHECK(manifest->name == "Fuga: a Cidade?");
    CHECK(manifest->startScene == "cenas/fase1.izscene");
    CHECK(manifest->width == 1920);
    CHECK_FALSE(manifest->fullscreen);

    // O script que falta vira aviso; o modelo, o som e a primitiva não.
    REQUIRE(report.warnings.size() == 1);
    CHECK(report.warnings[0].find("scripts/sumiu.lua") != std::string::npos);
    CHECK(report.files >= 7);
    CHECK(report.bytes > 0);
}

TEST_CASE("exportar de novo substitui a exportação anterior") {
    FakeSetup setup;
    REQUIRE(packageGame(setup.options).ok);
    writeFile(setup.options.output / "jogo/velho.txt", "sobra");
    fs::remove(setup.project / "sons/pulo.wav");
    const PackageReport again = packageGame(setup.options);
    REQUIRE(again.ok);
    CHECK_FALSE(fs::exists(setup.options.output / "jogo/velho.txt"));
    CHECK_FALSE(fs::exists(setup.options.output / "jogo/sons/pulo.wav"));
    CHECK(again.warnings.size() == 2); // agora o som também falta
}

TEST_CASE("exportação recusa destinos perigosos e dados incompletos") {
    FakeSetup setup;
    SUBCASE("pasta com outros arquivos") {
        writeFile(setup.options.output / "documento.txt", "importante");
        const PackageReport report = packageGame(setup.options);
        CHECK_FALSE(report.ok);
        CHECK(fs::exists(setup.options.output / "documento.txt")); // nada foi apagado
    }
    SUBCASE("o próprio projeto ou uma pasta acima dele") {
        setup.options.output = setup.project;
        CHECK_FALSE(packageGame(setup.options).ok);
        setup.options.output = setup.temp.path;
        CHECK_FALSE(packageGame(setup.options).ok);
        CHECK(fs::exists(setup.project / "cenas/fase1.izscene"));
    }
    SUBCASE("dentro do projeto é permitido, e não se copia para dentro de si") {
        setup.options.output = setup.project / "exportar/linux";
        const PackageReport report = packageGame(setup.options);
        REQUIRE(report.ok);
        CHECK_FALSE(fs::exists(setup.options.output / "jogo/exportar"));
    }
    SUBCASE("cena inicial inexistente") {
        setup.options.manifest.startScene = "cenas/nao.izscene";
        const PackageReport report = packageGame(setup.options);
        CHECK_FALSE(report.ok);
        CHECK(report.error.find("cenas/nao.izscene") != std::string::npos);
    }
    SUBCASE("player ausente") {
        setup.options.playerExecutable = setup.temp.path / "bin/nao-existe";
        CHECK_FALSE(packageGame(setup.options).ok);
    }
}

TEST_CASE("nomes de executável e manifesto") {
    CHECK(executableName("Fuga da Cidade") == "Fuga da Cidade");
    CHECK(executableName("  A/B:C*?  ") == "ABC");
    CHECK(executableName("Ação.") == "Ação");
    CHECK(executableName("???") == "Jogo");
    CHECK(isSourceOnlyFile("arte/x.BLEND"));
    CHECK(isSourceOnlyFile("arte/x.psd"));
    CHECK_FALSE(isSourceOnlyFile("modelos/x.glb"));

    CHECK_FALSE(parseGameManifest("{"));
    CHECK_FALSE(parseGameManifest(R"({"name": "x"})")); // sem cena inicial
    const auto clamped = parseGameManifest(R"({"startScene": "a.izscene", "width": 5, "height": 99999})");
    REQUIRE(clamped);
    CHECK(clamped->width == 320);
    CHECK(clamped->height == 16384);
}
