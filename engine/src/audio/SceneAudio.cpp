#include "izi/audio/SceneAudio.h"

#include "izi/scene/Scene.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>
#include <glm/mat4x4.hpp>

namespace izi {

namespace {

// Largura lateral (m) do cenário que vai de um lado ao outro do estéreo: perto da metade
// da largura visível numa câmera lateral típica.
constexpr float kPanWidth = 9.0f;
constexpr float kMaxPan = 0.8f; // nunca só num ouvido: soa artificial

const CharacterStateComponent* findCharacter(const Scene& scene, entt::entity e) {
    const entt::registry& registry = scene.registry();
    int guard = 0;
    for (entt::entity current = e; current != entt::null && guard < 256;
         current = scene.parentOf(current), ++guard) {
        if (const auto* state = registry.try_get<CharacterStateComponent>(current)) {
            return state;
        }
    }
    return nullptr;
}

} // namespace

SceneAudio::SceneAudio(Mixer& mixer, ClipLoader loader) : mixer_(mixer), loader_(std::move(loader)) {}

SceneAudio::~SceneAudio() {
    stopAll();
}

float SceneAudio::attenuation(float distance, float minDistance, float maxDistance) {
    minDistance = std::max(minDistance, 0.0f);
    maxDistance = std::max(maxDistance, minDistance + 0.01f);
    if (distance <= minDistance) {
        return 1.0f;
    }
    if (distance >= maxDistance) {
        return 0.0f;
    }
    const float x = (distance - minDistance) / (maxDistance - minDistance);
    return (1.0f - x) * (1.0f - x); // cai rápido no começo e some sem degrau no fim
}

SceneAudio::Listener SceneAudio::listenerFor(const CameraData& camera, float distance) {
    const glm::mat4 world = glm::inverse(camera.view);
    const glm::vec3 forward = -glm::vec3(world[2]);
    Listener listener;
    listener.position = camera.position + forward * distance;
    glm::vec3 right = glm::vec3(world[0]);
    right.z = 0.0f;
    if (glm::length(right) > 1e-4f) {
        listener.right = glm::normalize(right);
    }
    return listener;
}

SceneAudio::Spatial SceneAudio::spatialize(const glm::vec3& source, const Listener& listener, float minDistance,
                                           float maxDistance) {
    const glm::vec3 delta = source - listener.position;
    const glm::vec3 ahead = glm::cross(glm::vec3(0.0f, 0.0f, 1.0f), listener.right); // para dentro da cena
    const float lateral = glm::dot(delta, listener.right);
    const float depth = glm::dot(delta, ahead) * 0.5f; // profundidade pesa menos: o fundo não some só por estar atrás
    const float height = delta.z;
    Spatial result;
    result.gain = attenuation(std::sqrt(lateral * lateral + depth * depth + height * height), minDistance, maxDistance);
    result.pan = std::clamp(lateral / kPanWidth, -1.0f, 1.0f) * kMaxPan;
    return result;
}

float SceneAudio::random() {
    seed_ = seed_ * 1664525u + 1013904223u;
    return static_cast<float>(seed_ >> 8) / static_cast<float>(1u << 23) - 1.0f;
}

void SceneAudio::stopAll() {
    for (const VoiceId voice : voices_) {
        mixer_.stop(voice, 0.15f);
    }
    voices_.clear();
    sourceVoices_.clear();
    active_ = false;
}

void SceneAudio::playOneShot(const std::string& clip, const glm::vec3& position, float volume,
                             float pitchVariation) {
    if (clip.empty() || volume <= 0.0f) {
        return;
    }
    auto data = loader_(clip);
    if (!data) {
        return;
    }
    const Spatial spatial = spatialize(position, listener_, 4.0f, 30.0f);
    VoiceParams params;
    params.gain = volume * spatial.gain;
    params.pan = spatial.pan;
    params.pitch = 1.0f + random() * pitchVariation;
    params.bus = AudioBus::Effects;
    if (const VoiceId voice = mixer_.play(std::move(data), params)) {
        voices_.push_back(voice);
    }
}

void SceneAudio::update(Scene& scene, float dt) {
    (void)dt;
    if (!scene.isPlaying()) {
        if (active_) {
            stopAll();
        }
        return;
    }
    active_ = true;
    if (const auto camera = scene.activeCamera()) {
        listener_ = listenerFor(*camera, 8.0f);
        if (const auto focus = scene.cameraFocus()) {
            listener_.position = *focus; // quem a câmera acompanha é quem "ouve"
        }
    }

    entt::registry& registry = scene.registry();
    for (auto [e, source, state] : registry.view<const AudioSourceComponent, AudioSourceStateComponent>().each()) {
        const glm::vec3 position = scene.worldPosition(e);
        Spatial spatial;
        if (source.spatial) {
            spatial = spatialize(position, listener_, source.minDistance, source.maxDistance);
        }
        const float gain = source.volume * spatial.gain;
        // Pedidos de scripts: parar e (re)começar.
        if (state.stopHandled != state.stopRequests) {
            state.stopHandled = state.stopRequests;
            if (state.voice) {
                mixer_.stop(state.voice, 0.1f);
                state.voice = 0;
            }
        }
        bool start = false;
        if (!state.started) {
            state.started = true;
            start = source.playOnStart;
        }
        if (state.playHandled != state.playRequests) {
            state.playHandled = state.playRequests;
            start = true;
        }
        if (start) {
            if (source.clip.empty()) {
                continue;
            }
            if (state.voice) {
                mixer_.stop(state.voice, 0.05f); // recomeçar: corta o anterior
                state.voice = 0;
            }
            auto clip = loader_(source.clip);
            if (!clip) {
                continue;
            }
            VoiceParams params;
            params.gain = gain;
            params.pan = spatial.pan;
            params.pitch = source.pitch;
            params.loop = source.loop;
            params.bus = source.bus;
            params.fadeIn = source.loop ? 0.3f : 0.0f; // laços entram sem estalo
            state.voice = mixer_.play(std::move(clip), params);
            if (state.voice) {
                voices_.push_back(state.voice);
                sourceVoices_.emplace_back(e, state.voice);
            }
        } else if (state.voice) {
            mixer_.setGainPan(state.voice, gain, spatial.pan);
        }
    }

    // Entidade excluída durante o jogo (por um script, por exemplo): o som dela para.
    std::erase_if(sourceVoices_, [&](const std::pair<entt::entity, VoiceId>& item) {
        const auto* state = registry.valid(item.first) ? registry.try_get<AudioSourceStateComponent>(item.first)
                                                       : nullptr;
        if (state && state->voice == item.second) {
            return false;
        }
        if (!state) {
            mixer_.stop(item.second, 0.1f);
        }
        return true;
    });

    for (const SoundRequest& request : scene.takeSoundRequests()) {
        playOneShot(request.clip, request.position, request.volume, 0.0f);
    }

    for (auto [e, sounds, state] : registry.view<const CharacterAudioComponent, CharacterAudioStateComponent>().each()) {
        const CharacterStateComponent* character = findCharacter(scene, e);
        if (!character) {
            continue;
        }
        const glm::vec3 position = scene.worldPosition(e);
        if (!state.initialized) {
            state.initialized = true;
            state.jumps = character->jumps;
            state.landings = character->landings;
            state.lastPosition = glm::vec2(position);
            continue;
        }
        if (character->jumps != state.jumps) {
            state.jumps = character->jumps;
            playOneShot(sounds.jumpClip, position, sounds.volume, sounds.pitchVariation);
        }
        if (character->landings != state.landings) {
            state.landings = character->landings;
            const float strength = std::clamp(character->landingSpeed / 15.0f, 0.3f, 1.0f);
            playOneShot(sounds.landClip, position, sounds.volume * strength, sounds.pitchVariation);
            state.stepTravel = sounds.stepDistance * 0.5f; // o próximo passo vem logo depois
        }
        const float moved = glm::distance(glm::vec2(position), state.lastPosition);
        state.lastPosition = glm::vec2(position);
        if (character->grounded && glm::length(glm::vec2(character->velocity)) > 0.5f && moved < 2.0f) {
            state.stepTravel += moved;
            if (state.stepTravel >= sounds.stepDistance) {
                state.stepTravel = std::fmod(state.stepTravel, std::max(sounds.stepDistance, 0.1f));
                playOneShot(sounds.stepClip, position, sounds.volume * 0.6f, sounds.pitchVariation);
            }
        }
    }

    // Esquece vozes que já terminaram (o mixer as removeu sozinho).
    std::erase_if(voices_, [&](VoiceId voice) { return !mixer_.isPlaying(voice); });
}

} // namespace izi
