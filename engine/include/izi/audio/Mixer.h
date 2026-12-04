#pragma once

#include "izi/audio/AudioBus.h"
#include "izi/audio/AudioClip.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace izi {

using VoiceId = std::uint32_t; // 0 = nenhuma

struct VoiceParams {
    float gain = 1.0f;
    float pan = 0.0f;   // -1 esquerda, 0 centro, +1 direita
    float pitch = 1.0f; // 2 = uma oitava acima (e o dobro da velocidade)
    bool loop = false;
    AudioBus bus = AudioBus::Effects;
    float fadeIn = 0.0f; // segundos
};

// Mistura vozes (sons tocando) num buffer estéreo float. Não sabe nada de SDL: o
// AudioDevice chama mix() da thread de áudio; o resto é chamado da thread do jogo.
// Mudanças de volume e pan são suavizadas dentro de cada bloco para não estalar.
class Mixer {
public:
    static constexpr std::size_t kMaxVoices = 96;

    explicit Mixer(int outputRate = 48000);

    VoiceId play(std::shared_ptr<const AudioClip> clip, const VoiceParams& params = {});
    void stop(VoiceId voice, float fadeSeconds = 0.04f);
    void stopAll(float fadeSeconds = 0.04f);
    void setGainPan(VoiceId voice, float gain, float pan);
    bool isPlaying(VoiceId voice) const;
    std::size_t voiceCount() const;

    void setMasterVolume(float volume);
    float masterVolume() const;
    void setBusVolume(AudioBus bus, float volume);
    float busVolume(AudioBus bus) const;
    // Pausado, a saída é silêncio e as vozes ficam onde estavam.
    void setPaused(bool paused);
    bool paused() const;

    int outputRate() const { return outputRate_; }
    void setOutputRate(int rate);

    // Escreve `frames` quadros estéreo intercalados (2 floats por quadro) em `out`.
    void mix(float* out, std::size_t frames);

private:
    struct Voice {
        VoiceId id = 0;
        std::shared_ptr<const AudioClip> clip;
        double position = 0.0; // em quadros do clipe
        float pitch = 1.0f;
        bool loop = false;
        AudioBus bus = AudioBus::Effects;
        float gain = 1.0f;
        float pan = 0.0f;
        float fade = 1.0f;      // envelope de entrada/saída
        float fadeStep = 0.0f;  // por quadro de saída (negativo = saindo)
        float left = 0.0f;      // ganhos aplicados no fim do último bloco
        float right = 0.0f;
        bool fresh = true;      // primeiro bloco: sem rampa a partir de zero
    };

    Voice* find(VoiceId voice);
    const Voice* find(VoiceId voice) const;
    bool mixVoice(Voice& voice, float* out, std::size_t frames, float master) const;

    mutable std::mutex mutex_;
    std::vector<Voice> voices_;
    std::array<float, kAudioBusCount> busVolume_{1.0f, 1.0f, 1.0f};
    float master_ = 1.0f;
    bool paused_ = false;
    int outputRate_;
    VoiceId nextId_ = 1;
};

} // namespace izi
