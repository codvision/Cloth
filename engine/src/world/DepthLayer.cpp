#include "izi/world/DepthLayer.h"

namespace izi {

const char* depthLayerKey(DepthLayer layer) {
    switch (layer) {
    case DepthLayer::Foreground: return "foreground";
    case DepthLayer::Gameplay:   return "gameplay";
    case DepthLayer::Background: return "background";
    case DepthLayer::Far:        return "far";
    }
    return "gameplay";
}

const char* depthLayerLabel(DepthLayer layer) {
    switch (layer) {
    case DepthLayer::Foreground: return "Primeiro plano";
    case DepthLayer::Gameplay:   return "Plano de jogo";
    case DepthLayer::Background: return "Fundo";
    case DepthLayer::Far:        return "Horizonte";
    }
    return "?";
}

std::optional<DepthLayer> parseDepthLayer(std::string_view key) {
    for (DepthLayer layer : kAllDepthLayers) {
        if (key == depthLayerKey(layer)) {
            return layer;
        }
    }
    return std::nullopt;
}

} // namespace izi
