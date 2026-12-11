#pragma once

#include "izi/audio/Reverb.h"
#include "izi/world/DepthLayer.h"

#include <array>
#include <cstddef>
#include <span>

namespace izi {

// Como os sons de cada camada de profundidade chegam ao ouvinte: o que está no fundo soa
// mais baixo, abafado e com mais eco, e o primeiro plano soa seco e perto.
struct AudioLayerEffect {
    float volume = 1.0f;
    float lowpass = 0.0f; // Hz: corta os agudos acima disso (0 = sem filtro)
    float reverb = 0.7f;  // quanto vai para a reverberação do lugar (0 a 1)
    bool operator==(const AudioLayerEffect&) const = default;
};

// Som da cena (vai no Environment).
struct AudioEnvironment {
    ReverbSettings outdoor{0.3f, 0.6f, 0.0f, 1.0f}; // fora das zonas de reverberação
    // Na ordem de DepthLayer.
    std::array<AudioLayerEffect, 4> layers{AudioLayerEffect{1.0f, 0.0f, 0.5f}, AudioLayerEffect{1.0f, 0.0f, 0.7f},
                                           AudioLayerEffect{0.85f, 4500.0f, 0.85f},
                                           AudioLayerEffect{0.65f, 1600.0f, 1.0f}};

    AudioLayerEffect& layer(DepthLayer l) { return layers[static_cast<std::size_t>(l)]; }
    const AudioLayerEffect& layer(DepthLayer l) const { return layers[static_cast<std::size_t>(l)]; }
    bool operator==(const AudioEnvironment&) const = default;
};

// Lugares prontos para zonas de reverberação e para o "ao ar livre".
struct ReverbPreset {
    const char* label;
    ReverbSettings settings;
};
std::span<const ReverbPreset> reverbPresets();

} // namespace izi
