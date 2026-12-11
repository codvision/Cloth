#include "izi/audio/Mixer.h"

#include <algorithm>
#include <chrono>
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

namespace {
float finiteOr(float value, float fallback) {
    return std::isfinite(value) ? value : fallback;
}
} // namespace

Mixer::Mixer(int outputRate) : reverb_(std::max(outputRate, 1000)), outputRate_(std::max(outputRate, 1000)) {
    voices_.reserve(kMaxVoices);
}

Mixer::~Mixer() {
    {
        std::lock_guard lock(streamMutex_);
        streamStop_ = true;
    }
    streamWake_.notify_all();
    if (streamThread_.joinable()) {
        streamThread_.join();
    }
}

VoiceId Mixer::addVoice(Voice voice, const VoiceParams& params) {
    voice.pitch = std::clamp(finiteOr(params.pitch, 1.0f), 0.05f, 8.0f);
    voice.loop = params.loop;
    voice.bus = params.bus;
    voice.gain = std::clamp(finiteOr(params.gain, 0.0f), 0.0f, 16.0f);
    voice.pan = std::clamp(finiteOr(params.pan, 0.0f), -1.0f, 1.0f);
    voice.lowpass = std::max(finiteOr(params.lowpass, 0.0f), 0.0f);
    voice.send = std::clamp(finiteOr(params.reverbSend, 0.0f), 0.0f, 1.0f);
    std::lock_guard lock(mutex_);
    if (voices_.size() >= kMaxVoices) {
        return 0;
    }
    voice.id = nextId_++;
    if (nextId_ == 0) {
        nextId_ = 1;
    }
    if (finiteOr(params.fadeIn, 0.0f) > 0.0f) {
        voice.fade = 0.0f;
        voice.fadeStep = 1.0f / (params.fadeIn * static_cast<float>(outputRate_));
    }
    const VoiceId id = voice.id;
    voices_.push_back(std::move(voice));
    return id;
}

VoiceId Mixer::play(std::shared_ptr<const AudioClip> clip, const VoiceParams& params) {
    if (!clip || clip->frames() == 0 || clip->channels < 1 || clip->channels > 2) {
        return 0;
    }
    Voice voice;
    voice.clip = std::move(clip);
    return addVoice(std::move(voice), params);
}

VoiceId Mixer::play(std::shared_ptr<AudioStream> stream, const VoiceParams& params) {
    if (!stream || stream->channels() < 1 || stream->channels() > 2) {
        return 0;
    }
    Voice voice;
    // Espaço para um bloco grande com o tom no máximo: a thread de áudio não aloca.
    voice.window.reserve((8 * 8192 + 4) * static_cast<std::size_t>(stream->channels()));
    voice.stream = stream;
    const VoiceId id = addVoice(std::move(voice), params);
    if (id) {
        std::lock_guard lock(streamMutex_);
        streams_.push_back(stream);
        if (!streamThread_.joinable()) {
            streamThread_ = std::thread([this] { streamLoop(); });
        }
    }
    return id;
}

void Mixer::pumpStreams() {
    std::vector<std::shared_ptr<AudioStream>> active;
    {
        std::lock_guard lock(streamMutex_);
        std::erase_if(streams_, [](const std::weak_ptr<AudioStream>& s) { return s.expired(); });
        for (const auto& weak : streams_) {
            if (auto stream = weak.lock()) {
                active.push_back(std::move(stream));
            }
        }
    }
    for (const auto& stream : active) {
        stream->fill();
    }
}

void Mixer::streamLoop() {
    std::unique_lock lock(streamMutex_);
    while (!streamStop_) {
        lock.unlock();
        pumpStreams();
        lock.lock();
        // ~1/4 do anel por volta: sobra folga mesmo com a thread atrasada.
        streamWake_.wait_for(lock, std::chrono::milliseconds(20), [this] { return streamStop_; });
    }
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
        // NaN (posição de script) aqui viraria NaN na saída e no eco, para sempre.
        v->gain = std::clamp(finiteOr(gain, 0.0f), 0.0f, 16.0f);
        v->pan = std::clamp(finiteOr(pan, 0.0f), -1.0f, 1.0f);
    }
}

void Mixer::setEffects(VoiceId voice, float lowpass, float reverbSend) {
    std::lock_guard lock(mutex_);
    if (Voice* v = find(voice)) {
        v->lowpass = std::max(finiteOr(lowpass, 0.0f), 0.0f);
        v->send = std::clamp(finiteOr(reverbSend, 0.0f), 0.0f, 1.0f);
    }
}

void Mixer::setReverb(const ReverbSettings& settings) {
    std::lock_guard lock(mutex_);
    const auto unit = [](float v) { return std::clamp(finiteOr(v, 0.0f), 0.0f, 1.0f); };
    reverb_.setSettings({unit(settings.roomSize), unit(settings.damping), unit(settings.wet), unit(settings.width)});
}

ReverbSettings Mixer::reverb() const {
    std::lock_guard lock(mutex_);
    return reverb_.settings();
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
    master_ = std::clamp(finiteOr(volume, 1.0f), 0.0f, 2.0f);
}

float Mixer::masterVolume() const {
    std::lock_guard lock(mutex_);
    return master_;
}

void Mixer::setBusVolume(AudioBus bus, float volume) {
    std::lock_guard lock(mutex_);
    busVolume_[static_cast<std::size_t>(bus)] = std::clamp(finiteOr(volume, 1.0f), 0.0f, 2.0f);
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
    if (std::max(rate, 1000) != outputRate_) {
        outputRate_ = std::max(rate, 1000);
        reverb_.setSampleRate(outputRate_);
    }
}

float Mixer::lowpassAlpha(float hz) const {
    const float rate = static_cast<float>(outputRate_);
    if (hz <= 0.0f || hz >= rate * 0.45f) {
        return 1.0f;
    }
    return 1.0f - std::exp(-6.2831853f * hz / rate);
}

// Devolve false quando a voz terminou (fim do som ou saída completa).
bool Mixer::mixVoice(Voice& voice, float* out, float* send, std::size_t frames, float master) const {
    const int sampleRate = voice.stream ? voice.stream->sampleRate() : voice.clip->sampleRate;
    const std::size_t channels = static_cast<std::size_t>(voice.stream ? voice.stream->channels() : voice.clip->channels);
    const double step = static_cast<double>(sampleRate) / static_cast<double>(outputRate_) *
                        static_cast<double>(voice.pitch);
    const bool stereo = channels == 2;

    // De onde vêm as amostras: o clipe inteiro, ou a janela do stream (completada agora).
    const float* data = nullptr;
    std::size_t length = 0;
    bool loop = voice.loop;
    bool ended = false; // stream: não vem mais nada
    if (voice.stream) {
        const std::size_t needed = static_cast<std::size_t>(voice.position + static_cast<double>(frames) * step) + 2;
        const std::size_t have = voice.window.size() / channels;
        if (have < needed) {
            voice.window.resize(needed * channels);
            const std::size_t got = voice.stream->read(voice.window.data() + have * channels, needed - have);
            voice.window.resize((have + got) * channels);
        }
        data = voice.window.data();
        length = voice.window.size() / channels;
        loop = false;
        ended = voice.stream->finished() && voice.stream->available() == 0;
    } else {
        data = voice.clip->samples.data();
        length = voice.clip->frames();
    }
    const double lengthD = static_cast<double>(length);

    // Pan como balanço: no centro os dois lados tocam inteiros; indo para um lado, o
    // outro abaixa. Nada passa do volume original (sem o reforço de +3 dB nas pontas).
    const float volume = voice.gain * busVolume_[static_cast<std::size_t>(voice.bus)] * master;
    const float targetLeft = volume * std::min(1.0f, 1.0f - voice.pan);
    const float targetRight = volume * std::min(1.0f, 1.0f + voice.pan);
    const float targetAlpha = lowpassAlpha(voice.lowpass);
    if (voice.fresh) {
        voice.left = targetLeft;
        voice.right = targetRight;
        voice.alpha = targetAlpha;
        voice.sendLevel = voice.send;
        voice.fresh = false;
    }
    const float inv = 1.0f / static_cast<float>(frames);
    const float dLeft = (targetLeft - voice.left) * inv;
    const float dRight = (targetRight - voice.right) * inv;
    const float dAlpha = (targetAlpha - voice.alpha) * inv;
    const float dSend = (voice.send - voice.sendLevel) * inv;
    float left = voice.left;
    float right = voice.right;
    float alpha = voice.alpha;
    float sendLevel = voice.sendLevel;
    bool alive = true;

    for (std::size_t f = 0; f < frames; ++f) {
        if (voice.position >= lengthD) {
            if (loop && length > 0) {
                voice.position = std::fmod(voice.position, lengthD);
            } else if (voice.stream && !ended) {
                break; // o disco atrasou: este pedaço fica em silêncio
            } else {
                alive = false;
                break;
            }
        }
        const auto i0 = static_cast<std::size_t>(voice.position);
        const float t = static_cast<float>(voice.position - static_cast<double>(i0));
        std::size_t i1 = i0 + 1;
        if (i1 >= length) {
            i1 = loop ? 0 : i0;
        }
        left += dLeft;
        right += dRight;
        alpha += dAlpha;
        sendLevel += dSend;
        voice.fade = std::clamp(voice.fade + voice.fadeStep, 0.0f, 1.0f);
        const float fade = voice.fade;
        float l = 0.0f;
        float r = 0.0f;
        if (stereo) {
            l = data[i0 * 2] + (data[i1 * 2] - data[i0 * 2]) * t;
            r = data[i0 * 2 + 1] + (data[i1 * 2 + 1] - data[i0 * 2 + 1]) * t;
        } else {
            l = r = data[i0] + (data[i1] - data[i0]) * t;
        }
        // Passa-baixa de um polo (com o filtro aberto, alpha = 1, a saída é a entrada).
        voice.filterLeft += alpha * (l * fade - voice.filterLeft);
        voice.filterRight += alpha * (r * fade - voice.filterRight);
        const float outLeft = voice.filterLeft * left;
        const float outRight = voice.filterRight * right;
        out[f * 2] += outLeft;
        out[f * 2 + 1] += outRight;
        send[f * 2] += outLeft * sendLevel;
        send[f * 2 + 1] += outRight * sendLevel;
        if (voice.fadeStep < 0.0f && voice.fade <= 0.0f) {
            alive = false;
            break;
        }
        voice.position += step;
    }
    voice.left = targetLeft;
    voice.right = targetRight;
    voice.alpha = targetAlpha;
    voice.sendLevel = voice.send;
    if (voice.stream && alive) {
        // Descarta da janela o que já passou (fica o quadro atual, para interpolar).
        const std::size_t passed = std::min(static_cast<std::size_t>(voice.position), length);
        voice.window.erase(voice.window.begin(), voice.window.begin() + static_cast<std::ptrdiff_t>(passed * channels));
        voice.position -= static_cast<double>(passed);
    }
    return alive;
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
    if (send_.size() < frames * 2) {
        send_.resize(frames * 2);
    }
    std::fill(send_.begin(), send_.begin() + static_cast<std::ptrdiff_t>(frames * 2), 0.0f);
    // Vozes que terminaram são removidas aqui; o clipe é liberado com a última referência.
    std::erase_if(voices_, [&](Voice& voice) { return !mixVoice(voice, out, send_.data(), frames, master_); });
    reverb_.process(send_.data(), out, frames);
    // Limitador suave: soma de muitos sons não estoura em ruído digital.
    for (std::size_t i = 0; i < frames * 2; ++i) {
        const float x = out[i];
        out[i] = std::abs(x) <= 0.8f ? x : std::copysign(0.8f + 0.2f * std::tanh((std::abs(x) - 0.8f) / 0.2f), x);
    }
}

} // namespace izi
