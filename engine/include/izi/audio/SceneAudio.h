#pragma once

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
// Fora do modo de jogo, tudo fica em silêncio.
class SceneAudio {
public:
    using ClipLoader = std::function<std::shared_ptr<const AudioClip>(const std::string& path)>;

    SceneAudio(Mixer& mixer, ClipLoader loader);
    ~SceneAudio();

    SceneAudio(const SceneAudio&) = delete;
    SceneAudio& operator=(const SceneAudio&) = delete;

    void update(Scene& scene, float dt);
    void stopAll();

    // Volume de 0 a 1 pela distância: cheio até `minDistance`, zero em `maxDistance`.
    static float attenuation(float distance, float minDistance, float maxDistance);
    // Ponto que "ouve": onde o olhar da câmera encontra o plano de jogo.
    static glm::vec3 listenerPosition(const CameraData& camera, float gameplayZ);

    struct Spatial {
        float gain = 1.0f;
        float pan = 0.0f;
    };
    static Spatial spatialize(const glm::vec3& source, const glm::vec3& listener, float minDistance,
                              float maxDistance);

private:
    void playOneShot(const std::string& clip, const glm::vec3& position, float volume, float pitchVariation);
    float random(); // [-1, 1]

    Mixer& mixer_;
    ClipLoader loader_;
    std::vector<VoiceId> voices_; // tudo o que esta cena começou a tocar
    std::vector<std::pair<entt::entity, VoiceId>> sourceVoices_; // sons de entidades
    glm::vec3 listener_{0.0f};
    std::uint32_t seed_ = 0x9E3779B9u;
    bool active_ = false;
};

} // namespace izi
