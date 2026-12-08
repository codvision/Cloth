#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace izi::text {

// Forma "dobrada" para buscas: minúsculas e sem acentos ("Esfera Metálica" -> "esfera metalica").
// Trata as letras acentuadas do Latin-1 em UTF-8 (português, espanhol, francês...).
std::string foldForSearch(std::string_view text);

// `query` aparece em `text`, ignorando maiúsculas e acentos. Busca vazia sempre encontra.
bool containsFolded(std::string_view text, std::string_view query);

// Caminhos <-> texto UTF-8, igual em todo sistema (no Windows, path::string() usaria a
// página de código da máquina e estragaria acentos).
std::filesystem::path toPath(std::string_view utf8);
std::string fromPath(const std::filesystem::path& path);         // separadores do sistema
std::string fromPathGeneric(const std::filesystem::path& path);  // sempre com "/"

} // namespace izi::text
