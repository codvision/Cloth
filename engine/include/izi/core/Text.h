#pragma once

#include <string>
#include <string_view>

namespace izi::text {

// Forma "dobrada" para buscas: minúsculas e sem acentos ("Esfera Metálica" -> "esfera metalica").
// Trata as letras acentuadas do Latin-1 em UTF-8 (português, espanhol, francês...).
std::string foldForSearch(std::string_view text);

// `query` aparece em `text`, ignorando maiúsculas e acentos. Busca vazia sempre encontra.
bool containsFolded(std::string_view text, std::string_view query);

} // namespace izi::text
