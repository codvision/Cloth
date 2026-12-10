#include <izi/render/ShaderReloader.h>

#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>

using namespace izi;
namespace fs = std::filesystem;

namespace {

std::string read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

void write(const fs::path& path, const std::string& text) {
    std::ofstream(path, std::ios::binary) << text;
}

// Chama poll até a compilação terminar (ou desistir em alguns segundos).
bool pollUntilDone(ShaderReloader& reloader, bool& reloaded) {
    reloaded = false;
    const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    bool started = false;
    while (std::chrono::steady_clock::now() < limit) {
        reloaded = reloader.poll() || reloaded;
        started = started || reloader.busy();
        if (started && !reloader.busy()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return false;
}

} // namespace

TEST_CASE("recarga de shaders: compila, detecta a mudança e mantém o .spv antigo se der erro") {
    const shaders::Compiler compiler = ShaderReloader::builtInCompiler();
    std::error_code ec;
    if (compiler.executable.empty() || !fs::exists(compiler.executable, ec)) {
        MESSAGE("compilador de shaders indisponível; teste pulado");
        return;
    }
    const fs::path root = fs::temp_directory_path() / ("izi_reload_" + std::to_string(std::rand()));
    const fs::path src = root / "src";
    const fs::path out = root / "out";
    fs::create_directories(src);
    fs::create_directories(out);
    write(src / "cor.glsl", "vec4 cor() { return vec4(1.0, 0.5, 0.25, 1.0); }\n");
    write(src / "teste.frag", "#version 450\n"
                              "#extension GL_GOOGLE_include_directive : require\n"
                              "#include \"cor.glsl\"\n"
                              "layout(location = 0) out vec4 saida;\n"
                              "void main() { saida = cor(); }\n");
    {
        ShaderReloader reloader(src, compiler, out);
        REQUIRE(reloader.available());

        // Tudo de uma vez
        reloader.requestAll();
        bool reloaded = false;
        REQUIRE(pollUntilDone(reloader, reloaded));
        CHECK(reloaded);
        CHECK(reloader.diagnostics().empty());
        REQUIRE(fs::exists(out / "teste.frag.spv"));
        const std::string good = read(out / "teste.frag.spv");
        CHECK(good.size() > 20);

        // Um erro no include: o .spv que funcionava fica
        std::this_thread::sleep_for(std::chrono::milliseconds(1100)); // horário do arquivo muda de verdade
        write(src / "cor.glsl", "vec4 cor() { return vec4(sem_isso); }\n");
        REQUIRE(pollUntilDone(reloader, reloaded));
        CHECK_FALSE(reloaded);
        REQUIRE_FALSE(reloader.diagnostics().empty());
        CHECK(reloader.diagnostics().front().error);
        CHECK(reloader.diagnostics().front().line == 1);
        CHECK(reloader.diagnostics().front().message.find("sem_isso") != std::string::npos);
        CHECK(read(out / "teste.frag.spv") == good);
        CHECK_FALSE(fs::exists(out / "teste.frag.spv.novo"));

        // Corrigido: volta a recarregar
        std::this_thread::sleep_for(std::chrono::milliseconds(1100));
        write(src / "cor.glsl", "vec4 cor() { return vec4(0.0, 1.0, 0.0, 1.0); }\n");
        REQUIRE(pollUntilDone(reloader, reloaded));
        CHECK(reloaded);
        CHECK(reloader.diagnostics().empty());
        CHECK(read(out / "teste.frag.spv") != good);
    }
    fs::remove_all(root, ec);
}

TEST_CASE("recarga de shaders: sem fontes ou sem compilador fica desligada") {
    const fs::path missing = fs::temp_directory_path() / "izi_nao_existe_123";
    ShaderReloader noSources(missing, ShaderReloader::builtInCompiler(), fs::temp_directory_path());
    CHECK_FALSE(noSources.available());
    CHECK_FALSE(noSources.unavailableReason().empty());
    CHECK_FALSE(noSources.poll());

    ShaderReloader noCompiler(fs::temp_directory_path(), shaders::Compiler{missing / "glslc", true},
                              fs::temp_directory_path());
    CHECK_FALSE(noCompiler.available());
}
