#pragma once

#include <cstddef>
#include <cstdint>

namespace izi {

// Grupos de volume: o jogo pode oferecer "volume da música" e "volume dos efeitos".
enum class AudioBus : std::uint8_t { Effects, Music, Ambient };
inline constexpr std::size_t kAudioBusCount = 3;
const char* audioBusKey(AudioBus bus);   // "effects", "music", "ambient"
const char* audioBusLabel(AudioBus bus); // "Efeitos", "Música", "Ambiente"

} // namespace izi
