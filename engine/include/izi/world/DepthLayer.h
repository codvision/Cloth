#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

// Convenção de coordenadas da IziEngine (destra, Y para cima, 1 unidade = 1 metro):
//   +X = direita na tela, +Y = cima, +Z = em direção à câmera.
//   O plano de jogo fica em z = 0; a câmera lateral fica em +Z olhando para -Z.

namespace izi {

// Papel de um objeto na composição em profundidade.
// Só a camada Gameplay participa da colisão do personagem; as demais são cenário 3D.
enum class DepthLayer : std::uint8_t {
    Foreground, // entre a câmera e o plano de jogo (silhuetas, colunas, folhagem)
    Gameplay,   // onde o jogador e os objetos interativos vivem
    Background, // cenário próximo atrás do plano
    Far,        // horizonte, montanhas
};

inline constexpr std::array kAllDepthLayers{DepthLayer::Foreground, DepthLayer::Gameplay,
                                            DepthLayer::Background, DepthLayer::Far};

const char* depthLayerKey(DepthLayer layer);   // nome estável usado nos arquivos
const char* depthLayerLabel(DepthLayer layer); // nome para a interface
std::optional<DepthLayer> parseDepthLayer(std::string_view key);

} // namespace izi
