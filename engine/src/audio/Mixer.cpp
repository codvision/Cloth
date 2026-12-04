#include "izi/audio/Mixer.h"

#include <algorithm>
#include <cmath>

namespace izi {

const char* audioBusKey(AudioBus bus) {
    switch (bus) {
    case AudioBus::Effects: return "effects";
    case AudioBus::Music: return "music";
    case AudioBus::Ambient: return "ambient";
    }
    return "effects";
}

const char* audioBusLabel(AudioBus bus) {
    switch (bus) {
    case AudioBus::Effects: return "Efeitos";
    case AudioBus::Music: return "Música";
    case AudioBus::Ambient: return "Ambiente";
    }
    return "Efeitos";
}

Mixer::Mixer(int outputRate) : outputRate_(std::max(outputRate, 1000)) {
    voices_.reserve(kMaxVoices);
}

VoiceId Mixer::play(std::shared_ptr<const AudioClip> clip, const VoiceParams& params) {
    if (!clip || clip->frames() == 0 || clip->channels < 1 || clip->channels > 2) {
        return 0;
    }
    std::lock_guard lock(mutex_);
    if (voices_.size() >= kMaxVoices) {
        return 0;
    }
    Voice voice;
    voice.id = nextId_++;
    if (nextId_ == 0) {
        nextId_ = 1;
    }
    voice.clip = std::move(clip);
    voice.pitch = std::clamp(params.pitch, 0.05f, 8.0f);
    voice.loop = params.loop;
    voice.bus = params.bus;
    voice.gain = std::max(params.gain, 0.0f);
    voice.pan = std::clamp(params.pan, -1.0f, 1.0f);
    if (params.fadeIn > 0.0f) {
        voice.fade = 0.0f;
        voice.fadeStep = 1.0f / (params.fadeIn * static_cast<float>(outputRate_));
    }
    const VoiceId id = voice.id;
    voices_.push_back(std::move(voice));
    return id;
}

Mixer::Voice* Mixer::find(VoiceId voice) {
    const auto it = std::find_if(voices_.begin(), voices_.end(), [&](const Voice& v) { return v.id == voice; });
    return it == voices_.end() ? nullptr : &*it;
}

const Mixer::Voice* Mixer::find(VoiceId voice) const {
    const auto it = std::find_if(voices_.begin(), voices_.end(), [&](const Voice& v) { return v.id == voice; });
    return it == voices_.end() ? nullptr : &*it;
}

void Mixer::stop(VoiceId voice, float fadeSeconds) {
    std::lock_guard lock(mutex_);
    if (Voice* v = find(voice)) {
        v->fadeStep = -1.0f / (std::max(fadeSeconds, 0.002f) * static_cast<float>(outputRate_));
    }
}

void Mixer::stopAll(float fadeSeconds) {
    std::lock_guard lock(mutex_);
    for (Voice& v : voices_) {
        v.fadeStep = -1.0f / (std::max(fadeSeconds, 0.002f) * static_cast<float>(outputRate_));
    }
}

void Mixer::setGainPan(VoiceId voice, float gain, float pan) {
    std::lock_guard lock(mutex_);
    if (Voice* v = find(voice)) {
        v->gain = std::max(gain, 0.0f);
        v->pan = std::clamp(pan, -1.0f, 1.0f);
    }
}

bool Mixer::isPlaying(VoiceId voice) const {
    std::lock_guard lock(mutex_);
    const Voice* v = find(voice);
    return v && v->fadeStep >= 0.0f;
}

std::size_t Mixer::voiceCount() const {
    std::lock_guard lock(mutex_);
    return voices_.size();
}

void Mixer::setMasterVolume(float volume) {
    std::lock_guard lock(mutex_);
    master_ = std::clamp(volume, 0.0f, 2.0f);
}

float Mixer::masterVolume() const {
    std::lock_guard lock(mutex_);
    return master_;
}

void Mixer::setBusVolume(AudioBus bus, float volume) {
    std::lock_guard lock(mutex_);
    busVolume_[static_cast<std::size_t>(bus)] = std::clamp(volume, 0.0f, 2.0f);
}

float Mixer::busVolume(AudioBus bus) const {
    std::lock_guard lock(mutex_);
    return busVolume_[static_cast<std::size_t>(bus)];
}

void Mixer::setPaused(bool paused) {
    std::lock_guard lock(mutex_);
    paused_ = paused;
}

bool Mixer::paused() const {
    std::lock_guard lock(mutex_);
    return paused_;
}

void Mixer::setOutputRate(int rate) {
    std::lock_guard lock(mutex_);
    outputRate_ = std::max(rate, 1000);
}

// Devolve false quando a voz terminou (fim do som ou saída completa).
bool Mixer::mixVoice(Voice& voice, float* out, std::size_t frames, float master) const {
    const AudioClip& clip = *voice.clip;
    const std::size_t clipFrames = clip.frames();
    const double length = static_cast<double>(clipFrames);
    const double step = static_cast<double>(clip.sampleRate) / static_cast<double>(outputRate_) *
                        static_cast<double>(voice.pitch);
    const bool stereo = clip.channels == 2;

    // Pan como balanço: no centro os dois lados tocam inteiros; indo para um lado, o
    // outro abaixa. Nada passa do volume original (sem o reforço de +3 dB nas pontas).
    const float volume = voice.gain * busVolume_[static_cast<std::size_t>(voice.bus)] * master;
    const float targetLeft = volume * std::min(1.0f, 1.0f - voice.pan);
    const float targetRight = volume * std::min(1.0f, 1.0f + voice.pan);
    if (voice.fresh) {
        voice.left = targetLeft;
        voice.right = targetRight;
        voice.fresh = false;
    }
    const float inv = 1.0f / static_cast<float>(frames);
    const float dLeft = (targetLeft - voice.left) * inv;
    const float dRight = (targetRight - voice.right) * inv;
    float left = voice.left;
    float right = voice.right;

    for (std::size_t f = 0; f < frames; ++f) {
        if (voice.position >= length) {
            if (!voice.loop) {
                return false;
            }
            voice.position = std::fmod(voice.position, length);
        }
        const auto i0 = static_cast<std::size_t>(voice.position);
        const float t = static_cast<float>(voice.position - static_cast<double>(i0));
        std::size_t i1 = i0 + 1;
        if (i1 >= clipFrames) {
            i1 = voice.loop ? 0 : i0;
        }
        left += dLeft;
        right += dRight;
        voice.fade = std::clamp(voice.fade + voice.fadeStep, 0.0f, 1.0f);
        const float fade = voice.fade;
        if (stereo) {
            const float l = clip.samples[i0 * 2] + (clip.samples[i1 * 2] - clip.samples[i0 * 2]) * t;
            const float r = clip.samples[i0 * 2 + 1] + (clip.samples[i1 * 2 + 1] - clip.samples[i0 * 2 + 1]) * t;
            out[f * 2] += l * left * fade;
            out[f * 2 + 1] += r * right * fade;
        } else {
            const float s = clip.samples[i0] + (clip.samples[i1] - clip.samples[i0]) * t;
            out[f * 2] += s * left * fade;
            out[f * 2 + 1] += s * right * fade;
        }
        if (voice.fadeStep < 0.0f && voice.fade <= 0.0f) {
            return false;
        }
        voice.position += step;
    }
    voice.left = targetLeft;
    voice.right = targetRight;
    return true;
}

void Mixer::mix(float* out, std::size_t frames) {
    std::fill(out, out + frames * 2, 0.0f);
    if (frames == 0) {
        return;
    }
    std::lock_guard lock(mutex_);
    if (paused_) {
        return;
    }
    // Vozes que terminaram são removidas aqui; o clipe é liberado com a última referência.
    std::erase_if(voices_, [&](Voice& voice) { return !mixVoice(voice, out, frames, master_); });
    // Limitador suave: soma de muitos sons não estoura em ruído digital.
    for (std::size_t i = 0; i < frames * 2; ++i) {
        const float x = out[i];
        out[i] = std::abs(x) <= 0.8f ? x : std::copysign(0.8f + 0.2f * std::tanh((std::abs(x) - 0.8f) / 0.2f), x);
    }
}

} // namespace izi
