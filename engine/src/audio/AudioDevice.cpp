#include "izi/audio/AudioDevice.h"

#include "izi/core/Log.h"

#include <SDL3/SDL.h>

#include <algorithm>

namespace izi {

AudioDevice::AudioDevice() {
    if (!SDL_WasInit(SDL_INIT_AUDIO) && !SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        log::warn("Áudio indisponível: {}", SDL_GetError());
        return;
    }
    // Usa a taxa preferida do dispositivo: o SDL não precisa reamostrar.
    SDL_AudioSpec spec{SDL_AUDIO_F32, 2, 48000};
    SDL_AudioSpec preferred{};
    int frames = 0;
    if (SDL_GetAudioDeviceFormat(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &preferred, &frames) &&
        preferred.freq >= 8000) {
        spec.freq = preferred.freq;
    }
    mixer_.setOutputRate(spec.freq);
    stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, &AudioDevice::fill, this);
    if (!stream_) {
        log::warn("Não foi possível abrir a saída de áudio: {}", SDL_GetError());
        return;
    }
    const SDL_AudioDeviceID device = SDL_GetAudioStreamDevice(stream_);
    if (const char* name = SDL_GetAudioDeviceName(device)) {
        deviceName_ = name;
    }
    SDL_ResumeAudioStreamDevice(stream_);
    log::info("Áudio: {} ({} Hz, driver {})", deviceName_.empty() ? "padrão" : deviceName_, spec.freq,
              SDL_GetCurrentAudioDriver() ? SDL_GetCurrentAudioDriver() : "?");
}

AudioDevice::~AudioDevice() {
    if (stream_) {
        SDL_DestroyAudioStream(stream_); // para a thread de áudio antes de o mixer sumir
        stream_ = nullptr;
    }
}

void AudioDevice::fill(void* user, SDL_AudioStream* stream, int additional, int /*total*/) {
    auto& self = *static_cast<AudioDevice*>(user);
    constexpr int kFrameBytes = static_cast<int>(sizeof(float) * 2);
    int frames = additional / kFrameBytes;
    while (frames > 0) {
        const int chunk = std::min(frames, 1024); // blocos curtos: rampas de volume suaves
        self.buffer_.resize(static_cast<std::size_t>(chunk) * 2);
        self.mixer_.mix(self.buffer_.data(), static_cast<std::size_t>(chunk));
        SDL_PutAudioStreamData(stream, self.buffer_.data(), chunk * kFrameBytes);
        frames -= chunk;
    }
}

} // namespace izi
