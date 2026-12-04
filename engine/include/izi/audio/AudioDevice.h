#pragma once

#include "izi/audio/Mixer.h"

#include <string>
#include <vector>

struct SDL_AudioStream;

namespace izi {

// Saída de som do sistema (SDL3). O mixer sempre existe: sem placa de som, ou com o
// áudio desligado, ele só não é ouvido, e o jogo segue igual.
class AudioDevice {
public:
    AudioDevice();
    ~AudioDevice();

    AudioDevice(const AudioDevice&) = delete;
    AudioDevice& operator=(const AudioDevice&) = delete;

    Mixer& mixer() { return mixer_; }
    bool available() const { return stream_ != nullptr; }
    const std::string& deviceName() const { return deviceName_; }

private:
    static void fill(void* user, SDL_AudioStream* stream, int additional, int total);

    Mixer mixer_;
    SDL_AudioStream* stream_ = nullptr;
    std::vector<float> buffer_;
    std::string deviceName_;
};

} // namespace izi
