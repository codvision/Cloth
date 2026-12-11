#pragma once

#include <atomic>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace izi {

// Som tocado direto do arquivo (.ogg ou .wav), decodificado aos poucos: só cerca de um
// segundo fica na memória. Para músicas e ambientes longos, que decodificados inteiros
// ocupariam centenas de MB.
//
// Duas threads: a de decodificação chama fill() (o Mixer tem uma) e a de áudio chama
// read(). Um anel sem trava liga as duas. Ao abrir, o anel já vem cheio: o som começa na
// hora, mesmo antes da primeira volta da decodificação.
class AudioStream {
public:
    static constexpr std::size_t kRingFrames = 1 << 16; // ~1,4 s a 48 kHz

    static std::shared_ptr<AudioStream> open(const std::filesystem::path& path, bool loop,
                                             std::string* error = nullptr);
    ~AudioStream();

    AudioStream(const AudioStream&) = delete;
    AudioStream& operator=(const AudioStream&) = delete;

    int sampleRate() const { return sampleRate_; }
    int channels() const { return channels_; } // 1 ou 2
    bool loop() const { return loop_; }

    // Decodifica até encher o anel (thread de decodificação; seguro de várias).
    void fill();
    // O arquivo acabou (sem laço) e tudo já foi decodificado.
    bool finished() const { return finished_.load(std::memory_order_acquire); }
    // Quadros prontos para ler.
    std::size_t available() const;
    // Copia até `frames` quadros (canais intercalados) e devolve quantos (thread de áudio).
    std::size_t read(float* out, std::size_t frames);

    struct Decoder; // .ogg ou .wav (AudioStream.cpp)

private:
    AudioStream() = default;

    std::unique_ptr<Decoder> decoder_;
    int sampleRate_ = 44100;
    int channels_ = 1;
    bool loop_ = false;
    std::vector<float> ring_;              // kRingFrames * canais
    std::atomic<std::size_t> written_{0};  // quadros escritos desde o começo
    std::atomic<std::size_t> consumed_{0}; // quadros lidos desde o começo
    std::atomic<bool> finished_{false};
    std::mutex fillMutex_; // fill() de mais de uma thread (a do mixer e quem abriu)
    std::vector<float> scratch_;
};

// Duração em segundos sem decodificar o arquivo (vazio se não der para ler).
std::optional<float> audioDuration(const std::filesystem::path& path);

} // namespace izi
