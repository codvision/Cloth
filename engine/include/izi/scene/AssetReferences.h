#pragma once

#include <functional>
#include <string>
#include <string_view>

namespace izi {

class Scene;

// Caminhos de assets do projeto guardados nos componentes de uma cena: malhas (modelos),
// sons, sons do personagem, scripts e os textos das propriedades de script. `fn` pode
// alterar o texto. Usado para seguir um arquivo renomeado ou movido no painel Assets.
void forEachAssetReference(Scene& scene, const std::function<void(std::string&)>& fn);

// Troca `from` por `to` (arquivo, ou pasta com tudo o que está dentro). Devolve quantas
// referências mudaram.
int remapAssetReferences(Scene& scene, std::string_view from, std::string_view to);

} // namespace izi
