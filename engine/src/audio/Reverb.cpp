#include "izi/audio/Reverb.h"

#include "izi/audio/AudioEnvironment.h"

#include <algorithm>
#include <cmath>

namespace izi {

namespace {

// Atrasos do Freeverb original, em amostras a 44,1 kHz.
constexpr std::array<int, 8> kCombTuning{1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617};
constexpr std::array<int, 4> kAllpassTuning{556, 441, 341, 225};
constexpr int kStereoSpread = 23;
constexpr float kFixedGain = 0.015f;
constexpr float kScaleRoom = 0.28f;
constexpr float kOffsetRoom = 0.7f;
constexpr float kScaleDamp = 0.4f;
constexpr float kScaleWet = 3.0f;

std::size_t scaled(int samples, int rate) {
    return static_cast<std::size_t>(std::max(1, static_cast<int>(std::lround(samples * rate / 44100.0))));
}

} // namespace

std::span<const ReverbPreset> reverbPresets() {
    static constexpr ReverbPreset kPresets[] = {
        {"Ao ar livre", {0.30f, 0.60f, 0.00f, 1.0f}},
        {"Floresta", {0.45f, 0.75f, 0.08f, 1.0f}},
        {"Sala pequena", {0.40f, 0.60f, 0.18f, 0.8f}},
        {"Salão", {0.75f, 0.40f, 0.28f, 1.0f}},
        {"Corredor de pedra", {0.70f, 0.20f, 0.30f, 0.6f}},
        {"Caverna", {0.88f, 0.25f, 0.38f, 1.0f}},
        {"Esgoto", {0.82f, 0.15f, 0.42f, 0.7f}},
        {"Catedral", {0.96f, 0.30f, 0.40f, 1.0f}},
    };
    return kPresets;
}

ReverbSettings mixReverb(const ReverbSettings& a, const ReverbSettings& b, float t) {
    if (t <= 0.0f) {
        return a;
    }
    if (t >= 1.0f) {
        return b; // exato: dentro da zona, o eco é o dela
    }
    const auto lerp = [t](float x, float y) { return x + (y - x) * t; };
    return {lerp(a.roomSize, b.roomSize), lerp(a.damping, b.damping), lerp(a.wet, b.wet), lerp(a.width, b.width)};
}

float Reverb::Comb::process(float input, float feedback, float damp1, float damp2) {
    const float output = buffer[index];
    filter = output * damp2 + filter * damp1;
    buffer[index] = input + filter * feedback;
    if (++index >= buffer.size()) {
        index = 0;
    }
    return output;
}

float Reverb::Allpass::process(float input) {
    const float delayed = buffer[index];
    const float output = delayed - input;
    buffer[index] = input + delayed * 0.5f;
    if (++index >= buffer.size()) {
        index = 0;
    }
    return output;
}

Reverb::Reverb(int sampleRate) {
    setSampleRate(sampleRate);
}

void Reverb::setSampleRate(int sampleRate) {
    sampleRate_ = std::max(sampleRate, 1000);
    for (std::size_t i = 0; i < combL_.size(); ++i) {
        combL_[i].buffer.assign(scaled(kCombTuning[i], sampleRate_), 0.0f);
        combR_[i].buffer.assign(scaled(kCombTuning[i] + kStereoSpread, sampleRate_), 0.0f);
    }
    for (std::size_t i = 0; i < allpassL_.size(); ++i) {
        allpassL_[i].buffer.assign(scaled(kAllpassTuning[i], sampleRate_), 0.0f);
        allpassR_[i].buffer.assign(scaled(kAllpassTuning[i] + kStereoSpread, sampleRate_), 0.0f);
    }
    clear();
}

void Reverb::clear() {
    for (auto* combs : {&combL_, &combR_}) {
        for (Comb& c : *combs) {
            std::fill(c.buffer.begin(), c.buffer.end(), 0.0f);
            c.index = 0;
            c.filter = 0.0f;
        }
    }
    for (auto* allpasses : {&allpassL_, &allpassR_}) {
        for (Allpass& a : *allpasses) {
            std::fill(a.buffer.begin(), a.buffer.end(), 0.0f);
            a.index = 0;
        }
    }
}

void Reverb::process(const float* send, float* out, std::size_t frames) {
    if (frames == 0) {
        return;
    }
    // Sala e amortecimento valem para o bloco inteiro; o nível anda em rampa (sem estalo).
    const ReverbSettings start = current_;
    current_ = target_;
    const float feedback = std::clamp(current_.roomSize, 0.0f, 1.0f) * kScaleRoom + kOffsetRoom;
    const float damp1 = std::clamp(current_.damping, 0.0f, 1.0f) * kScaleDamp;
    const float damp2 = 1.0f - damp1;
    if (start.wet <= 0.0f && current_.wet <= 0.0f) {
        // Desligada: a cauda continua morrendo em silêncio, para não voltar velha depois.
        for (std::size_t f = 0; f < frames; ++f) {
            for (std::size_t i = 0; i < combL_.size(); ++i) {
                combL_[i].process(0.0f, feedback, damp1, damp2);
                combR_[i].process(0.0f, feedback, damp1, damp2);
            }
        }
        return;
    }
    const float inv = 1.0f / static_cast<float>(frames);
    for (std::size_t f = 0; f < frames; ++f) {
        const float t = static_cast<float>(f + 1) * inv;
        const float wet = (start.wet + (current_.wet - start.wet) * t) * kScaleWet;
        const float width = start.width + (current_.width - start.width) * t;
        const float wet1 = wet * (width * 0.5f + 0.5f);
        const float wet2 = wet * ((1.0f - width) * 0.5f);

        const float input = (send[f * 2] + send[f * 2 + 1]) * kFixedGain;
        float left = 0.0f;
        float right = 0.0f;
        for (std::size_t i = 0; i < combL_.size(); ++i) {
            left += combL_[i].process(input, feedback, damp1, damp2);
            right += combR_[i].process(input, feedback, damp1, damp2);
        }
        for (std::size_t i = 0; i < allpassL_.size(); ++i) {
            left = allpassL_[i].process(left);
            right = allpassR_[i].process(right);
        }
        out[f * 2] += left * wet1 + right * wet2;
        out[f * 2 + 1] += right * wet1 + left * wet2;
    }
}

} // namespace izi
