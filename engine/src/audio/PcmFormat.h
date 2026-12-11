#pragma once

// Leitura de amostras PCM de arquivos WAV (AudioClip.cpp e AudioStream.cpp).

#include <cstdint>
#include <cstring>

namespace izi::pcm {

inline std::uint32_t readU32(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

inline std::uint16_t readU16(const std::uint8_t* p) {
    return static_cast<std::uint16_t>(p[0] | (p[1] << 8));
}

// Uma amostra do PCM como float em [-1, 1].
inline float readSample(const std::uint8_t* p, int bits, bool isFloat) {
    if (isFloat) {
        if (bits == 32) {
            float value = 0.0f;
            std::memcpy(&value, p, sizeof(value));
            return value;
        }
        double value = 0.0;
        std::memcpy(&value, p, sizeof(value));
        return static_cast<float>(value);
    }
    switch (bits) {
    case 8: return (static_cast<float>(p[0]) - 128.0f) / 128.0f;
    case 16: return static_cast<float>(static_cast<std::int16_t>(readU16(p))) / 32768.0f;
    case 24: {
        std::int32_t value = p[0] | (p[1] << 8) | (p[2] << 16);
        if (value & 0x800000) {
            value -= 0x1000000;
        }
        return static_cast<float>(value) / 8388608.0f;
    }
    default: return static_cast<float>(static_cast<std::int32_t>(readU32(p))) / 2147483648.0f;
    }
}

} // namespace izi::pcm
