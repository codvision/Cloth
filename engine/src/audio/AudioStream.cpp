#include "izi/audio/AudioStream.h"

#include "PcmFormat.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <iterator>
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

std::string lowerExtension(const std::filesystem::path& path) {
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext;
}

// Formato e onde ficam as amostras de um WAV (lê só os cabeçalhos dos blocos).
struct WavInfo {
    int format = 0;
    int channels = 0;
    int rate = 0;
    int bits = 0;
    std::streamoff dataOffset = 0;
    std::size_t dataSize = 0;
};

bool readWavInfo(std::ifstream& file, WavInfo& info, std::string* error) {
    std::uint8_t header[12] = {};
    if (!file.read(reinterpret_cast<char*>(header), 12) || std::memcmp(header, "RIFF", 4) != 0 ||
        std::memcmp(header + 8, "WAVE", 4) != 0) {
        return fail(error, "não é um arquivo WAV");
    }
    bool haveFormat = false;
    for (int guard = 0; guard < 1024; ++guard) {
        std::uint8_t chunk[8] = {};
        if (!file.read(reinterpret_cast<char*>(chunk), 8)) {
            break;
        }
        const std::size_t size = pcm::readU32(chunk + 4);
        const std::streamoff start = file.tellg();
        if (std::memcmp(chunk, "fmt ", 4) == 0 && size >= 16) {
            std::uint8_t fmt[40] = {};
            file.read(reinterpret_cast<char*>(fmt), static_cast<std::streamsize>(std::min<std::size_t>(size, 40)));
            info.format = pcm::readU16(fmt);
            info.channels = pcm::readU16(fmt + 2);
            info.rate = static_cast<int>(pcm::readU32(fmt + 4));
            info.bits = pcm::readU16(fmt + 14);
            if (info.format == 0xFFFE && size >= 26) {
                info.format = pcm::readU16(fmt + 24);
            }
            haveFormat = true;
        } else if (std::memcmp(chunk, "data", 4) == 0) {
            info.dataOffset = start;
            info.dataSize = size;
            break;
        }
        file.clear();
        file.seekg(start + static_cast<std::streamoff>(size + (size & 1u)));
    }
    const bool isFloat = info.format == 3;
    if (!haveFormat || (info.format != 1 && !isFloat)) {
        return fail(error, "formato WAV não suportado (use PCM ou float)");
    }
    if (info.channels < 1 || info.channels > 8 || info.rate < 1000 || info.rate > 384000 ||
        (isFloat ? (info.bits != 32 && info.bits != 64)
                 : (info.bits != 8 && info.bits != 16 && info.bits != 24 && info.bits != 32))) {
        return fail(error, "cabeçalho WAV inválido");
    }
    if (info.dataOffset == 0) {
        return fail(error, "WAV sem bloco de dados");
    }
    // Arquivo cortado: só o que existe.
    file.clear();
    file.seekg(0, std::ios::end);
    const std::streamoff end = file.tellg();
    info.dataSize = std::min<std::size_t>(info.dataSize, static_cast<std::size_t>(std::max<std::streamoff>(end - info.dataOffset, 0)));
    return true;
}

} // namespace

struct AudioStream::Decoder {
    virtual ~Decoder() = default;
    // Até `frames` quadros com `outChannels` canais; 0 = fim do arquivo.
    virtual std::size_t decode(float* out, std::size_t frames) = 0;
    virtual void rewind() = 0;
};

namespace {

struct OggDecoder final : AudioStream::Decoder {
    std::vector<std::uint8_t> bytes; // o arquivo comprimido fica na memória (pequeno)
    stb_vorbis* vorbis = nullptr;
    int outChannels = 1;

    ~OggDecoder() override {
        if (vorbis) {
            stb_vorbis_close(vorbis);
        }
    }
    std::size_t decode(float* out, std::size_t frames) override {
        const int count = stb_vorbis_get_samples_float_interleaved(
            vorbis, outChannels, out, static_cast<int>(frames * static_cast<std::size_t>(outChannels)));
        return static_cast<std::size_t>(std::max(count, 0));
    }
    void rewind() override { stb_vorbis_seek_start(vorbis); }
};

struct WavDecoder final : AudioStream::Decoder {
    std::ifstream file;
    WavInfo info;
    std::size_t position = 0; // bytes lidos dos dados
    std::vector<std::uint8_t> raw;

    std::size_t decode(float* out, std::size_t frames) override {
        const std::size_t bytesPerSample = static_cast<std::size_t>(info.bits / 8);
        const std::size_t sourceChannels = static_cast<std::size_t>(info.channels);
        const std::size_t frameBytes = bytesPerSample * sourceChannels;
        const std::size_t left = (info.dataSize - position) / frameBytes;
        const std::size_t count = std::min(frames, left);
        if (count == 0) {
            return 0;
        }
        raw.resize(count * frameBytes);
        file.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(raw.size()));
        const std::size_t got = static_cast<std::size_t>(std::max<std::streamsize>(file.gcount(), 0)) / frameBytes;
        position += got * frameBytes;
        const bool isFloat = info.format == 3;
        for (std::size_t f = 0; f < got; ++f) {
            const std::uint8_t* frame = raw.data() + f * frameBytes;
            if (sourceChannels <= 2) {
                for (std::size_t c = 0; c < sourceChannels; ++c) {
                    out[f * sourceChannels + c] = pcm::readSample(frame + c * bytesPerSample, info.bits, isFloat);
                }
            } else { // mais de 2 canais: pares à esquerda, ímpares à direita
                float sums[2] = {0.0f, 0.0f};
                for (std::size_t c = 0; c < sourceChannels; ++c) {
                    sums[c % 2] += pcm::readSample(frame + c * bytesPerSample, info.bits, isFloat);
                }
                const float scale = 2.0f / static_cast<float>(sourceChannels);
                out[f * 2] = sums[0] * scale;
                out[f * 2 + 1] = sums[1] * scale;
            }
        }
        return got;
    }
    void rewind() override {
        file.clear();
        file.seekg(info.dataOffset);
        position = 0;
    }
};

std::vector<std::uint8_t> readAll(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return {};
    }
    return std::vector<std::uint8_t>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

} // namespace

AudioStream::~AudioStream() = default;

std::shared_ptr<AudioStream> AudioStream::open(const std::filesystem::path& path, bool loop, std::string* error) {
    std::shared_ptr<AudioStream> stream(new AudioStream());
    stream->loop_ = loop;
    if (lowerExtension(path) == ".ogg") {
        auto decoder = std::make_unique<OggDecoder>();
        decoder->bytes = readAll(path);
        if (decoder->bytes.empty()) {
            fail(error, "não foi possível abrir " + path.generic_string());
            return nullptr;
        }
        if (decoder->bytes.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
            fail(error, "arquivo grande demais");
            return nullptr;
        }
        int code = 0;
        decoder->vorbis = stb_vorbis_open_memory(decoder->bytes.data(), static_cast<int>(decoder->bytes.size()), &code,
                                                 nullptr);
        if (!decoder->vorbis) {
            fail(error, "Ogg Vorbis inválido");
            return nullptr;
        }
        const stb_vorbis_info info = stb_vorbis_get_info(decoder->vorbis);
        decoder->outChannels = std::clamp(info.channels, 1, 2);
        stream->sampleRate_ = static_cast<int>(info.sample_rate);
        stream->channels_ = decoder->outChannels;
        stream->decoder_ = std::move(decoder);
    } else {
        auto decoder = std::make_unique<WavDecoder>();
        decoder->file.open(path, std::ios::binary);
        if (!decoder->file) {
            fail(error, "não foi possível abrir " + path.generic_string());
            return nullptr;
        }
        if (!readWavInfo(decoder->file, decoder->info, error)) {
            return nullptr;
        }
        decoder->rewind();
        stream->sampleRate_ = decoder->info.rate;
        stream->channels_ = std::min(decoder->info.channels, 2);
        stream->decoder_ = std::move(decoder);
    }
    stream->ring_.assign(kRingFrames * static_cast<std::size_t>(stream->channels_), 0.0f);
    stream->fill(); // começa cheio
    return stream;
}

std::size_t AudioStream::available() const {
    return written_.load(std::memory_order_acquire) - consumed_.load(std::memory_order_acquire);
}

void AudioStream::fill() {
    std::lock_guard lock(fillMutex_);
    if (!decoder_ || finished()) {
        return;
    }
    const std::size_t channels = static_cast<std::size_t>(channels_);
    std::size_t written = written_.load(std::memory_order_relaxed);
    std::size_t space = kRingFrames - (written - consumed_.load(std::memory_order_acquire));
    bool rewound = false; // um laço por chamada no máximo (arquivo vazio não trava)
    while (space > 0) {
        const std::size_t want = std::min<std::size_t>(space, 4096);
        scratch_.resize(want * channels);
        const std::size_t got = decoder_->decode(scratch_.data(), want);
        if (got == 0) {
            if (loop_ && !rewound) {
                decoder_->rewind();
                rewound = true;
                continue;
            }
            if (!loop_) {
                finished_.store(true, std::memory_order_release);
            }
            break;
        }
        rewound = false;
        for (std::size_t f = 0; f < got; ++f) {
            const std::size_t slot = ((written + f) % kRingFrames) * channels;
            for (std::size_t c = 0; c < channels; ++c) {
                ring_[slot + c] = scratch_[f * channels + c];
            }
        }
        written += got;
        written_.store(written, std::memory_order_release);
        space -= got;
    }
}

std::size_t AudioStream::read(float* out, std::size_t frames) {
    const std::size_t channels = static_cast<std::size_t>(channels_);
    const std::size_t consumed = consumed_.load(std::memory_order_relaxed);
    const std::size_t count = std::min(frames, written_.load(std::memory_order_acquire) - consumed);
    for (std::size_t f = 0; f < count; ++f) {
        const std::size_t slot = ((consumed + f) % kRingFrames) * channels;
        for (std::size_t c = 0; c < channels; ++c) {
            out[f * channels + c] = ring_[slot + c];
        }
    }
    consumed_.store(consumed + count, std::memory_order_release);
    return count;
}

std::optional<float> audioDuration(const std::filesystem::path& path) {
    if (lowerExtension(path) == ".ogg") {
        const std::vector<std::uint8_t> bytes = readAll(path);
        if (bytes.empty() || bytes.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
            return std::nullopt;
        }
        int code = 0;
        stb_vorbis* vorbis = stb_vorbis_open_memory(bytes.data(), static_cast<int>(bytes.size()), &code, nullptr);
        if (!vorbis) {
            return std::nullopt;
        }
        const float seconds = stb_vorbis_stream_length_in_seconds(vorbis);
        stb_vorbis_close(vorbis);
        return seconds;
    }
    std::ifstream file(path, std::ios::binary);
    WavInfo info;
    if (!file || !readWavInfo(file, info, nullptr)) {
        return std::nullopt;
    }
    const double frameBytes = static_cast<double>(info.bits / 8) * static_cast<double>(info.channels);
    return static_cast<float>(static_cast<double>(info.dataSize) / frameBytes / static_cast<double>(info.rate));
}

} // namespace izi
