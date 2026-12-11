#pragma once

#include "izi/audio/AudioBus.h"
#include "izi/audio/AudioClip.h"
#include "izi/audio/AudioStream.h"
#include "izi/audio/Reverb.h"

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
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
    float lowpass = 0.0f;    // Hz: corta os agudos acima disso (som abafado, longe); 0 = sem filtro
    float reverbSend = 0.0f; // quanto do som vai para a reverberação (0 a 1)
};

// Mistura vozes (sons tocando) num buffer estéreo float. Não sabe nada de SDL: o
// AudioDevice chama mix() da thread de áudio; o resto é chamado da thread do jogo.
// Mudanças de volume, pan, filtro e envio são suavizadas dentro de cada bloco para não
// estalar. Cada voz pode passar por um passa-baixa e mandar parte para a reverberação
// (uma só, a do lugar onde o ouvinte está). Vozes de AudioStream tocam direto do arquivo:
// uma thread do mixer decodifica à frente.
class Mixer {
public:
    static constexpr std::size_t kMaxVoices = 96;

    explicit Mixer(int outputRate = 48000);
    ~Mixer();

    Mixer(const Mixer&) = delete;
    Mixer& operator=(const Mixer&) = delete;

    VoiceId play(std::shared_ptr<const AudioClip> clip, const VoiceParams& params = {});
    // Do arquivo, aos poucos (o laço vem do próprio stream).
    VoiceId play(std::shared_ptr<AudioStream> stream, const VoiceParams& params = {});
    void stop(VoiceId voice, float fadeSeconds = 0.04f);
    void stopAll(float fadeSeconds = 0.04f);
    void setGainPan(VoiceId voice, float gain, float pan);
    void setEffects(VoiceId voice, float lowpass, float reverbSend);
    void setReverb(const ReverbSettings& settings);
    ReverbSettings reverb() const;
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
    // Decodifica à frente os streams tocando (a thread do mixer chama; testes também).
    void pumpStreams();

private:
    struct Voice {
        VoiceId id = 0;
        std::shared_ptr<const AudioClip> clip;
        std::shared_ptr<AudioStream> stream;
        std::vector<float> window; // stream: quadros já lidos e ainda não passados
        double position = 0.0;     // em quadros do clipe (stream: dentro de `window`)
        float pitch = 1.0f;
        bool loop = false;
        AudioBus bus = AudioBus::Effects;
        float gain = 1.0f;
        float pan = 0.0f;
        float fade = 1.0f;      // envelope de entrada/saída
        float fadeStep = 0.0f;  // por quadro de saída (negativo = saindo)
        float left = 0.0f;      // ganhos aplicados no fim do último bloco
        float right = 0.0f;
        float lowpass = 0.0f;   // Hz (0 = sem filtro)
        float send = 0.0f;
        float alpha = 1.0f;     // coeficiente do passa-baixa no fim do último bloco
        float sendLevel = 0.0f; // envio no fim do último bloco
        float filterLeft = 0.0f;
        float filterRight = 0.0f;
        bool fresh = true;      // primeiro bloco: sem rampa a partir de zero
    };

    Voice* find(VoiceId voice);
    const Voice* find(VoiceId voice) const;
    VoiceId addVoice(Voice voice, const VoiceParams& params);
    bool mixVoice(Voice& voice, float* out, float* send, std::size_t frames, float master) const;
    float lowpassAlpha(float hz) const;
    void streamLoop();

    mutable std::mutex mutex_;
    std::vector<Voice> voices_;
    std::vector<float> send_; // o que vai para a reverberação neste bloco
    Reverb reverb_;
    std::array<float, kAudioBusCount> busVolume_{1.0f, 1.0f, 1.0f};
    float master_ = 1.0f;
    bool paused_ = false;
    int outputRate_;
    VoiceId nextId_ = 1;

    // Thread que decodifica os streams (começa no primeiro stream tocado).
    std::mutex streamMutex_;
    std::condition_variable streamWake_;
    std::vector<std::weak_ptr<AudioStream>> streams_;
    std::thread streamThread_;
    bool streamStop_ = false;
};

} // namespace izi
