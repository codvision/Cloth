#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

// Convenção de eixos: veja izi/world/Axes.h (Z para cima, Y profundidade).

namespace izi {

// Papel de um objeto na composição da cena (organização, filtros e foco no editor).
// Não muda a física: qualquer colisor colide, em qualquer camada.
enum class DepthLayer : std::uint8_t {
    Foreground, // entre a câmera e a ação (silhuetas, colunas, folhagem)
    Gameplay,   // onde o jogador e os objetos interativos vivem
    Background, // cenário próximo atrás da ação
    Far,        // horizonte, montanhas
};

inline constexpr std::array kAllDepthLayers{DepthLayer::Foreground, DepthLayer::Gameplay,
                                            DepthLayer::Background, DepthLayer::Far};

const char* depthLayerKey(DepthLayer layer);   // nome estável usado nos arquivos
const char* depthLayerLabel(DepthLayer layer); // nome para a interface
std::optional<DepthLayer> parseDepthLayer(std::string_view key);

} // namespace izi
