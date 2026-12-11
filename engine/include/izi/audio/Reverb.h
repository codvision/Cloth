#pragma once

#include <array>
#include <cstddef>
#include <vector>

namespace izi {

// Como o espaço soa: quanto o som rebate e some. Valores de 0 a 1.
struct ReverbSettings {
    float roomSize = 0.5f; // tamanho do lugar: quanto mais, mais longa a cauda
    float damping = 0.5f;  // paredes macias (1) engolem os agudos; pedra (0) não
    float wet = 0.0f;      // nível da reverberação (0 = desligada)
    float width = 1.0f;    // abertura estéreo da cauda

    bool operator==(const ReverbSettings&) const = default;
};

// Mistura linear (para passar de uma zona a outra sem degrau).
ReverbSettings mixReverb(const ReverbSettings& a, const ReverbSettings& b, float t);

// Reverberação estéreo no estilo Freeverb (Jezar): 8 filtros pente com amortecimento em
// paralelo e 4 passa-tudo em série por canal, com o canal direito um pouco deslocado.
// Recebe o que as vozes mandam para ela (envio) e soma a cauda na saída.
class Reverb {
public:
    explicit Reverb(int sampleRate = 48000);

    void setSampleRate(int sampleRate);
    void setSettings(const ReverbSettings& settings) { target_ = settings; }
    const ReverbSettings& settings() const { return target_; }
    void clear(); // apaga a cauda

    // `send` e `out`: `frames` quadros estéreo intercalados. A cauda é somada em `out`.
    void process(const float* send, float* out, std::size_t frames);

private:
    struct Comb {
        std::vector<float> buffer;
        std::size_t index = 0;
        float filter = 0.0f;
        float process(float input, float feedback, float damp1, float damp2);
    };
    struct Allpass {
        std::vector<float> buffer;
        std::size_t index = 0;
        float process(float input);
    };

    std::array<Comb, 8> combL_, combR_;
    std::array<Allpass, 4> allpassL_, allpassR_;
    ReverbSettings target_;
    ReverbSettings current_;
    int sampleRate_ = 48000;
};

} // namespace izi
