#include "izi/audio/AudioClip.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>

#define STB_VORBIS_HEADER_ONLY
#include <stb_vorbis.c>

namespace izi {

namespace {

bool fail(std::string* error, std::string message) {
    if (error) {
        *error = std::move(message);
    }
    return false;
}

std::uint32_t readU32(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

std::uint16_t readU16(const std::uint8_t* p) {
    return static_cast<std::uint16_t>(p[0] | (p[1] << 8));
}

// Uma amostra do PCM como float em [-1, 1].
float readSample(const std::uint8_t* p, int bits, bool isFloat) {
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

// Mais de 2 canais: mistura tudo em estéreo (pares à esquerda, ímpares à direita).
void downmixToStereo(AudioClip& clip, int sourceChannels) {
    const std::size_t frames = clip.samples.size() / static_cast<std::size_t>(sourceChannels);
    std::vector<float> stereo(frames * 2);
    for (std::size_t f = 0; f < frames; ++f) {
        float left = 0.0f;
        float right = 0.0f;
        for (int c = 0; c < sourceChannels; ++c) {
            const float s = clip.samples[f * static_cast<std::size_t>(sourceChannels) + static_cast<std::size_t>(c)];
            (c % 2 == 0 ? left : right) += s;
        }
        const float scale = 2.0f / static_cast<float>(sourceChannels);
        stereo[f * 2] = left * scale;
        stereo[f * 2 + 1] = right * scale;
    }
    clip.samples = std::move(stereo);
    clip.channels = 2;
}

} // namespace

bool isAudioFile(const std::filesystem::path& path) {
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext == ".wav" || ext == ".ogg";
}

std::optional<AudioClip> decodeWav(std::span<const std::uint8_t> bytes, std::string* error) {
    if (bytes.size() < 12 || std::memcmp(bytes.data(), "RIFF", 4) != 0 ||
        std::memcmp(bytes.data() + 8, "WAVE", 4) != 0) {
        fail(error, "não é um arquivo WAV");
        return std::nullopt;
    }
    int format = 0;
    int channels = 0;
    int rate = 0;
    int bits = 0;
    const std::uint8_t* data = nullptr;
    std::size_t dataSize = 0;
    std::size_t offset = 12;
    while (offset + 8 <= bytes.size()) {
        const std::uint8_t* chunk = bytes.data() + offset;
        const std::size_t size = readU32(chunk + 4);
        const std::size_t available = std::min(size, bytes.size() - offset - 8);
        if (std::memcmp(chunk, "fmt ", 4) == 0 && available >= 16) {
            format = readU16(chunk + 8);
            channels = readU16(chunk + 10);
            rate = static_cast<int>(readU32(chunk + 12));
            bits = readU16(chunk + 22);
            if (format == 0xFFFE && available >= 26) { // WAVE_FORMAT_EXTENSIBLE: subformato
                format = readU16(chunk + 32);
            }
        } else if (std::memcmp(chunk, "data", 4) == 0) {
            data = chunk + 8;
            dataSize = available;
        }
        offset += 8 + size + (size & 1u); // blocos têm tamanho par
    }
    const bool isFloat = format == 3;
    if (format != 1 && !isFloat) {
        fail(error, "formato WAV não suportado (use PCM ou float)");
        return std::nullopt;
    }
    if (channels < 1 || channels > 8 || rate < 1000 || rate > 384000 ||
        (isFloat ? (bits != 32 && bits != 64) : (bits != 8 && bits != 16 && bits != 24 && bits != 32))) {
        fail(error, "cabeçalho WAV inválido");
        return std::nullopt;
    }
    if (!data) {
        fail(error, "WAV sem bloco de dados");
        return std::nullopt;
    }
    const std::size_t bytesPerSample = static_cast<std::size_t>(bits / 8);
    const std::size_t count = dataSize / bytesPerSample / static_cast<std::size_t>(channels) *
                              static_cast<std::size_t>(channels);
    AudioClip clip;
    clip.sampleRate = rate;
    clip.channels = channels;
    clip.samples.resize(count);
    for (std::size_t i = 0; i < count; ++i) {
        clip.samples[i] = readSample(data + i * bytesPerSample, bits, isFloat);
    }
    if (channels > 2) {
        downmixToStereo(clip, channels);
    }
    return clip;
}

std::optional<AudioClip> decodeOgg(std::span<const std::uint8_t> bytes, std::string* error) {
    if (bytes.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        fail(error, "arquivo grande demais");
        return std::nullopt;
    }
    int channels = 0;
    int rate = 0;
    short* output = nullptr;
    const int frames = stb_vorbis_decode_memory(bytes.data(), static_cast<int>(bytes.size()),
                                                &channels, &rate, &output);
    if (frames < 0 || !output || channels < 1) {
        std::free(output);
        fail(error, "Ogg Vorbis inválido");
        return std::nullopt;
    }
    AudioClip clip;
    clip.sampleRate = rate;
    clip.channels = channels;
    const std::size_t count = static_cast<std::size_t>(frames) * static_cast<std::size_t>(channels);
    clip.samples.resize(count);
    for (std::size_t i = 0; i < count; ++i) {
        clip.samples[i] = static_cast<float>(output[i]) / 32768.0f;
    }
    std::free(output);
    if (channels > 2) {
        downmixToStereo(clip, channels);
    }
    return clip;
}

std::optional<AudioClip> loadAudio(const std::filesystem::path& path, std::string* error) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        fail(error, "não foi possível abrir " + path.generic_string());
        return std::nullopt;
    }
    std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext == ".ogg" ? decodeOgg(bytes, error) : decodeWav(bytes, error);
}

std::vector<std::uint8_t> encodeWav(const AudioClip& clip) {
    const auto channels = static_cast<std::uint16_t>(clip.channels);
    const auto rate = static_cast<std::uint32_t>(clip.sampleRate);
    const auto dataSize = static_cast<std::uint32_t>(clip.samples.size() * 2);
    std::vector<std::uint8_t> out;
    out.reserve(44 + dataSize);
    auto put = [&](const char* tag) { out.insert(out.end(), tag, tag + 4); };
    auto u32 = [&](std::uint32_t v) {
        for (int i = 0; i < 4; ++i) {
            out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
        }
    };
    auto u16 = [&](std::uint16_t v) {
        out.push_back(static_cast<std::uint8_t>(v));
        out.push_back(static_cast<std::uint8_t>(v >> 8));
    };
    put("RIFF");
    u32(36 + dataSize);
    put("WAVE");
    put("fmt ");
    u32(16);
    u16(1);
    u16(channels);
    u32(rate);
    u32(rate * channels * 2u);
    u16(static_cast<std::uint16_t>(channels * 2u));
    u16(16);
    put("data");
    u32(dataSize);
    for (const float s : clip.samples) {
        const auto value = static_cast<std::int16_t>(std::lround(std::clamp(s, -1.0f, 1.0f) * 32767.0f));
        u16(static_cast<std::uint16_t>(value));
    }
    return out;
}

} // namespace izi
