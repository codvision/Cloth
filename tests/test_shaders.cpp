#include <izi/render/ShaderSources.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>

using namespace izi;
namespace fs = std::filesystem;

namespace {

struct TempDir {
    fs::path path;
    TempDir() {
        path = fs::temp_directory_path() / ("izi_shaders_" + std::to_string(std::rand()));
        fs::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    void write(const std::string& name, const std::string& text) const {
        std::ofstream(path / name, std::ios::binary) << text;
    }
};

std::vector<std::string> names(const std::vector<fs::path>& paths) {
    std::vector<std::string> out;
    for (const fs::path& p : paths) {
        out.push_back(p.filename().string());
    }
    return out;
}

} // namespace

TEST_CASE("shaders: arquivos de estágio e includes") {
    CHECK(shaders::isStageFile("lit.frag"));
    CHECK(shaders::isStageFile("a/b/SHADOW.VERT"));
    CHECK_FALSE(shaders::isStageFile("common.glsl"));
    CHECK(shaders::isShaderSource("common.glsl"));
    CHECK_FALSE(shaders::isShaderSource("notas.txt"));

    const auto includes = shaders::includesOf("#version 450\n"
                                              "#extension GL_GOOGLE_include_directive : require\n"
                                              "  #include \"common.glsl\"\r\n"
                                              "# include \"lights.glsl\"\n"
                                              "// #include \"comentado.glsl\"\n"
                                              "void main() {}\n");
    REQUIRE(includes.size() == 2);
    CHECK(includes[0] == "common.glsl");
    CHECK(includes[1] == "lights.glsl");
}

TEST_CASE("shaders: mudar um include recompila quem usa, direta ou indiretamente") {
    TempDir dir;
    dir.write("common.glsl", "float x;\n");
    dir.write("lights.glsl", "#include \"common.glsl\"\n");
    dir.write("lit.frag", "#include \"lights.glsl\"\n");
    dir.write("sky.frag", "#include \"common.glsl\"\n");
    dir.write("fxaa.frag", "void main() {}\n");
    dir.write("ciclo_a.glsl", "#include \"ciclo_b.glsl\"\n");
    dir.write("ciclo_b.glsl", "#include \"ciclo_a.glsl\"\n");
    dir.write("ciclo.vert", "#include \"ciclo_a.glsl\"\n");

    CHECK(names(shaders::stagesAffectedBy(dir.path, dir.path / "common.glsl")) ==
          std::vector<std::string>{"lit.frag", "sky.frag"});
    CHECK(names(shaders::stagesAffectedBy(dir.path, dir.path / "lights.glsl")) ==
          std::vector<std::string>{"lit.frag"});
    CHECK(names(shaders::stagesAffectedBy(dir.path, dir.path / "fxaa.frag")) ==
          std::vector<std::string>{"fxaa.frag"});
    CHECK(names(shaders::stagesAffectedBy(dir.path, dir.path / "ciclo_b.glsl")) ==
          std::vector<std::string>{"ciclo.vert"});
    CHECK(shaders::stagesAffectedBy(dir.path, dir.path / "nada.glsl").empty());
}

TEST_CASE("shaders: argumentos do compilador") {
    const auto glslang = shaders::compilerArguments({"glslangValidator", false}, "a.frag", "a.frag.spv");
    CHECK(glslang == std::vector<std::string>{"glslangValidator", "-V", "a.frag", "-o", "a.frag.spv"});
    const auto glslc = shaders::compilerArguments({"glslc", true}, "a.frag", "a.frag.spv");
    CHECK(glslc == std::vector<std::string>{"glslc", "a.frag", "-o", "a.frag.spv"});
}

TEST_CASE("shaders: erros do glslangValidator") {
    const char* output = "/src/shaders/lit.frag\n"
                         "ERROR: /src/shaders/lit.frag:42: 'foo' : undeclared identifier \n"
                         "WARNING: /src/shaders/common.glsl:7: 'x' : unused\n"
                         "ERROR: /src/shaders/lit.frag:43: '' : compilation terminated \n"
                         "ERROR: 2 compilation errors.  No code generated.\n"
                         "\n"
                         "ERROR: Linking fragment stage: Missing entry point\n";
    const auto d = shaders::parseCompilerOutput(output);
    REQUIRE(d.size() == 2);
    CHECK(d[0].file == "lit.frag");
    CHECK(d[0].line == 42);
    CHECK(d[0].error);
    CHECK(d[0].message == "'foo' : undeclared identifier");
    CHECK(d[1].file == "common.glsl");
    CHECK(d[1].line == 7);
    CHECK_FALSE(d[1].error);
}

TEST_CASE("shaders: erros do glslc, com caminho do Windows") {
    const char* output = "C:/IziEngine/shaders/sky.frag:12: error: 'cor' : undeclared identifier\n"
                         "C:/IziEngine/shaders/sky.frag:3: warning: version 450 is unknown\n"
                         "1 error generated.\n";
    const auto d = shaders::parseCompilerOutput(output);
    REQUIRE(d.size() == 2);
    CHECK(d[0].file == "sky.frag");
    CHECK(d[0].line == 12);
    CHECK(d[0].error);
    CHECK(d[0].message == "'cor' : undeclared identifier");
    CHECK_FALSE(d[1].error);
}

TEST_CASE("shaders: falha sem linha ainda vira uma mensagem") {
    const auto d = shaders::parseCompilerOutput("ERROR: Cannot open file 'x.frag'\n");
    REQUIRE(d.size() == 1);
    CHECK(d[0].line == 0);
    CHECK(d[0].message == "Cannot open file 'x.frag'");
}
