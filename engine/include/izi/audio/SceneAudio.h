#pragma once

#include "izi/audio/AudioEnvironment.h"
#include "izi/audio/Mixer.h"
#include "izi/scene/CameraData.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <entt/entity/entity.hpp>
#include <glm/vec3.hpp>

namespace izi {

class Scene;

// Liga a cena ao mixer, como o SceneRenderer liga a cena à GPU:
//  - AudioSourceComponent: toca ao começar o jogo; sons espaciais têm volume e pan
//    atualizados a cada quadro pela posição em relação ao ouvinte.
//  - CharacterAudioComponent: pulo, pouso e passos a partir do estado do personagem.
//  - ReverbZoneComponent: o eco do lugar onde o ouvinte está (misturado nas bordas).
//  - Environment::audio: volume, abafamento e eco por camada de profundidade.
// Fora do modo de jogo, tudo fica em silêncio.
class SceneAudio {
public:
    using ClipLoader = std::function<std::shared_ptr<const AudioClip>(const std::string& path)>;
    // Abre um som para tocar do disco (fontes com `stream`); sem ele, carregam inteiras.
    using StreamOpener = std::function<std::shared_ptr<AudioStream>(const std::string& path, bool loop)>;

    SceneAudio(Mixer& mixer, ClipLoader loader, StreamOpener opener = {});
    ~SceneAudio();

    SceneAudio(const SceneAudio&) = delete;
    SceneAudio& operator=(const SceneAudio&) = delete;

    void update(Scene& scene, float dt);
    void stopAll();

    // Volume de 0 a 1 pela distância: cheio até `minDistance`, zero em `maxDistance`.
    static float attenuation(float distance, float minDistance, float maxDistance);
    // Ouvinte: um ponto `distance` à frente da câmera (sem foco conhecido), com a direita
    // da tela como lado direito.
    struct Listener {
        glm::vec3 position{0.0f};
        glm::vec3 right{1.0f, 0.0f, 0.0f}; // horizontal
    };
    static Listener listenerFor(const CameraData& camera, float distance);

    struct Spatial {
        float gain = 1.0f;
        float pan = 0.0f;
    };
    static Spatial spatialize(const glm::vec3& source, const Listener& listener, float minDistance,
                              float maxDistance);

    // Peso de uma zona num ponto: 0 fora da caixa, sobe até 1 a `fade` metros para dentro.
    static float zoneWeight(const glm::vec3& point, const glm::vec3& center, const glm::vec3& size, float fade);
    // Eco de um ponto da cena: a zona mais forte ali, misturada com o de fora.
    static ReverbSettings reverbAt(const Scene& scene, const glm::vec3& point);
    // Efeito da camada de uma entidade (a dela ou do ancestral mais próximo com camada).
    static AudioLayerEffect layerEffect(const Scene& scene, entt::entity entity);

private:
    void playOneShot(const std::string& clip, const glm::vec3& position, float volume, float pitchVariation,
                     const AudioLayerEffect& effect);
    float random(); // [-1, 1]

    Mixer& mixer_;
    ClipLoader loader_;
    StreamOpener opener_;
    std::vector<VoiceId> voices_; // tudo o que esta cena começou a tocar
    std::vector<std::pair<entt::entity, VoiceId>> sourceVoices_; // sons de entidades
    Listener listener_;
    std::uint32_t seed_ = 0x9E3779B9u;
    bool active_ = false;
};

} // namespace izi
