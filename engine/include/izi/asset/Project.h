#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace izi::project {

// Um projeto é uma pasta com o arquivo `projeto.izproject`. Caminhos de assets nas cenas
// ("modelos/caixote.glb") são relativos à pasta do projeto, com barras "/".
inline constexpr const char* kProjectFileName = "projeto.izproject";

struct Info {
    std::string name;
    std::filesystem::path root;
};

// Pasta do projeto de um arquivo: a pasta mais próxima, subindo, que tem `projeto.izproject`.
// Sem projeto, a própria pasta do arquivo.
std::filesystem::path findRoot(const std::filesystem::path& file);

// Lê o projeto de uma pasta (nullopt se não houver arquivo de projeto).
std::optional<Info> open(const std::filesystem::path& root);

// Cria a estrutura de um projeto novo: arquivo de projeto + pastas cenas/, modelos/, texturas/.
bool create(const std::filesystem::path& root, std::string_view name, std::string* error = nullptr);

// Caminho relativo à raiz, com "/", ou vazio se `path` estiver fora dela.
std::string relativeAssetPath(const std::filesystem::path& root, const std::filesystem::path& path);

} // namespace izi::project
