#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace izi {

// Configuração de um jogo exportado: fica em `jogo.json`, ao lado do executável.
// O player a lê quando é aberto sem argumentos.
struct GameManifest {
    static constexpr const char* kFileName = "jogo.json";
    static constexpr const char* kContentFolder = "jogo"; // conteúdo do projeto, ao lado do executável

    std::string name = "Meu jogo";   // título da janela e nome do executável
    std::string startScene;          // relativo ao projeto ("cenas/fase1.izscene")
    int width = 1280;                // janela (fora da tela cheia)
    int height = 720;
    bool fullscreen = true;
    bool vsync = true;
};

std::string toString(const GameManifest& manifest);
std::optional<GameManifest> parseGameManifest(const std::string& text, std::string* error = nullptr);

// Nome de arquivo seguro a partir do nome do jogo ("Fuga da Cidade!" -> "Fuga da Cidade").
std::string executableName(const std::string& gameName);

struct PackageOptions {
    std::filesystem::path projectRoot;
    std::filesystem::path playerExecutable; // iziengine-player compilado
    std::filesystem::path shaderDir;        // pasta com os .spv
    std::filesystem::path resourceDir;      // fontes do menu do jogo (opcional; vai para resources/)
    std::filesystem::path output;           // pasta que vai receber o jogo
    GameManifest manifest;
};

struct PackageReport {
    bool ok = false;
    std::string error;
    std::vector<std::string> warnings;  // assets que as cenas usam e não existem, etc.
    std::size_t files = 0;
    std::uintmax_t bytes = 0;
    std::filesystem::path executable;   // caminho final do executável
};

// Monta a pasta do jogo:
//   <output>/<Nome>[.exe]   player renomeado
//   <output>/jogo.json      manifesto
//   <output>/shaders/       shaders compilados
//   <output>/resources/     fonte do menu de pausa (se resourceDir tiver)
//   <output>/jogo/          conteúdo do projeto (sem pastas ocultas, builds e arte-fonte)
// Uma exportação anterior na mesma pasta é substituída. Uma pasta com outros arquivos
// é recusada, para nunca apagar nada que não seja do jogo.
PackageReport packageGame(const PackageOptions& options);

// Arquivos do projeto que não vão para o jogo: arte-fonte (.blend, .psd...), temporários.
bool isSourceOnlyFile(const std::filesystem::path& path);

} // namespace izi
