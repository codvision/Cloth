#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

// Partes da recarga de shaders que não dependem da GPU (ficam no izi::core e são testadas):
// quais arquivos usam um include, como chamar o compilador e como ler os erros dele.
namespace izi::shaders {

// Arquivos de estágio compilados para .spv (os .glsl só são incluídos).
bool isStageFile(const std::filesystem::path& path);
bool isShaderSource(const std::filesystem::path& path); // estágio ou .glsl

// Nomes em `#include "x.glsl"` (fora de comentários de linha).
std::vector<std::string> includesOf(std::string_view source);

// Estágios de `dir` que são o arquivo mudado ou o incluem (direta ou indiretamente).
std::vector<std::filesystem::path> stagesAffectedBy(const std::filesystem::path& dir,
                                                    const std::filesystem::path& changed);

struct Compiler {
    std::filesystem::path executable;
    bool glslc = false; // glslc (shaderc) em vez de glslangValidator
};
std::vector<std::string> compilerArguments(const Compiler& compiler, const std::filesystem::path& source,
                                           const std::filesystem::path& output);

struct Diagnostic {
    std::string file; // só o nome ("lit.frag")
    int line = 0;     // 0 quando o compilador não diz
    bool error = true;
    std::string message;
};
// Lê a saída do glslangValidator ("ERROR: caminho:linha: msg") ou do glslc
// ("caminho:linha: error: msg").
std::vector<Diagnostic> parseCompilerOutput(std::string_view output);

} // namespace izi::shaders
