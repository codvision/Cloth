#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace izi {

// Som decodificado na memória: amostras float em [-1, 1], intercaladas por canal.
// Sons curtos e médios (efeitos, ambientes, músicas de alguns minutos) cabem bem assim.
struct AudioClip {
    int sampleRate = 44100;
    int channels = 1; // 1 (mono) ou 2 (estéreo)
    std::vector<float> samples;

    std::size_t frames() const {
        return channels > 0 ? samples.size() / static_cast<std::size_t>(channels) : 0;
    }
    float duration() const {
        return sampleRate > 0 ? static_cast<float>(frames()) / static_cast<float>(sampleRate) : 0.0f;
    }
};

// .wav (PCM 8/16/24/32 bits ou float) e .ogg (Vorbis).
bool isAudioFile(const std::filesystem::path& path);

std::optional<AudioClip> loadAudio(const std::filesystem::path& path, std::string* error = nullptr);
std::optional<AudioClip> decodeWav(std::span<const std::uint8_t> bytes, std::string* error = nullptr);
std::optional<AudioClip> decodeOgg(std::span<const std::uint8_t> bytes, std::string* error = nullptr);

// WAV PCM de 16 bits (ferramentas e testes).
std::vector<std::uint8_t> encodeWav(const AudioClip& clip);

} // namespace izi
