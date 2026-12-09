#include "izi/scene/SceneSerializer.h"

#include "izi/scene/Components.h"
#include "izi/scene/Scene.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <fstream>
#include <sstream>
#include <system_error>
#include <unordered_map>
#include <variant>

namespace izi {

using json = nlohmann::json;

namespace {

// Floats saem com a menor representação (0.1 e não 0.10000000149011612).
double number(float value) {
    return std::stod(std::format("{}", value));
}

template <glm::length_t N, glm::qualifier Q>
json vec(const glm::vec<N, float, Q>& v) {
    json array = json::array();
    for (glm::length_t i = 0; i < N; ++i) {
        array.push_back(number(v[i]));
    }
    return array;
}

template <glm::length_t N, glm::qualifier Q>
void read(const json& j, const char* key, glm::vec<N, float, Q>& out) {
    const auto it = j.find(key);
    if (it == j.end() || !it->is_array() || it->size() != static_cast<std::size_t>(N)) {
        return;
    }
    for (glm::length_t i = 0; i < N; ++i) {
        out[i] = (*it)[static_cast<std::size_t>(i)].get<float>();
    }
}

void read(const json& j, const char* key, float& out) {
    if (const auto it = j.find(key); it != j.end() && it->is_number()) {
        out = it->get<float>();
    }
}

void read(const json& j, const char* key, bool& out) {
    if (const auto it = j.find(key); it != j.end() && it->is_boolean()) {
        out = it->get<bool>();
    }
}

void read(const json& j, const char* key, std::string& out) {
    if (const auto it = j.find(key); it != j.end() && it->is_string()) {
        out = it->get<std::string>();
    }
}

void read(const json& j, const char* key, int& out) {
    if (const auto it = j.find(key); it != j.end() && it->is_number()) {
        out = static_cast<int>(it->get<double>());
    }
}

UUID readUuid(const json& j, const char* key) {
    std::string text;
    read(j, key, text);
    return UUID::parse(text).value_or(UUID::null());
}

// ---------------------------------------------------------------------------
// Componentes: um par write/read por tipo.
// ---------------------------------------------------------------------------
void write(json& j, const TransformComponent& c) {
    j["position"] = vec(c.position);
    j["rotation"] = vec(c.rotation);
    j["scale"] = vec(c.scale);
}
void read(const json& j, TransformComponent& c) {
    read(j, "position", c.position);
    read(j, "rotation", c.rotation);
    read(j, "scale", c.scale);
}

void write(json& j, const LayerComponent& c) {
    j["layer"] = depthLayerKey(c.layer);
}
void read(const json& j, LayerComponent& c) {
    std::string key;
    read(j, "layer", key);
    c.layer = parseDepthLayer(key).value_or(DepthLayer::Gameplay);
}

void write(json& j, const MeshRendererComponent& c) {
    j["mesh"] = c.mesh;
    j["color"] = vec(c.color);
    j["metallic"] = number(c.metallic);
    j["roughness"] = number(c.roughness);
    j["emissive"] = vec(c.emissive);
    j["emissiveIntensity"] = number(c.emissiveIntensity);
    j["castShadows"] = c.castShadows;
    if (!c.visible) {
        j["visible"] = false; // só grava o que foge do padrão: cenas antigas ficam iguais
    }
}
void read(const json& j, MeshRendererComponent& c) {
    read(j, "mesh", c.mesh);
    read(j, "color", c.color);
    read(j, "metallic", c.metallic);
    read(j, "roughness", c.roughness);
    read(j, "emissive", c.emissive);
    read(j, "emissiveIntensity", c.emissiveIntensity);
    read(j, "castShadows", c.castShadows);
    read(j, "visible", c.visible);
}

void write(json& j, const AnimatorComponent& c) {
    j["clip"] = c.clip;
    j["speed"] = number(c.speed);
    j["loop"] = c.loop;
    j["crossfade"] = number(c.crossfade);
    j["followCharacter"] = c.followCharacter;
    j["idleClip"] = c.idleClip;
    j["runClip"] = c.runClip;
    j["jumpClip"] = c.jumpClip;
    j["fallClip"] = c.fallClip;
}
void read(const json& j, AnimatorComponent& c) {
    read(j, "clip", c.clip);
    read(j, "speed", c.speed);
    read(j, "loop", c.loop);
    read(j, "crossfade", c.crossfade);
    read(j, "followCharacter", c.followCharacter);
    read(j, "idleClip", c.idleClip);
    read(j, "runClip", c.runClip);
    read(j, "jumpClip", c.jumpClip);
    read(j, "fallClip", c.fallClip);
}

void write(json& j, const PointLightComponent& c) {
    j["color"] = vec(c.color);
    j["intensity"] = number(c.intensity);
    j["range"] = number(c.range);
    j["castShadows"] = c.castShadows;
}
void read(const json& j, PointLightComponent& c) {
    read(j, "color", c.color);
    read(j, "intensity", c.intensity);
    read(j, "range", c.range);
    read(j, "castShadows", c.castShadows);
}

void write(json& j, const SpotLightComponent& c) {
    j["color"] = vec(c.color);
    j["intensity"] = number(c.intensity);
    j["range"] = number(c.range);
    j["innerAngle"] = number(c.innerAngle);
    j["outerAngle"] = number(c.outerAngle);
    j["castShadows"] = c.castShadows;
}
void read(const json& j, SpotLightComponent& c) {
    read(j, "color", c.color);
    read(j, "intensity", c.intensity);
    read(j, "range", c.range);
    read(j, "innerAngle", c.innerAngle);
    read(j, "outerAngle", c.outerAngle);
    read(j, "castShadows", c.castShadows);
    clampSpotAngles(c.innerAngle, c.outerAngle);
}

void write(json& j, const AudioSourceComponent& c) {
    j["clip"] = c.clip;
    j["bus"] = audioBusKey(c.bus);
    j["volume"] = number(c.volume);
    j["pitch"] = number(c.pitch);
    j["loop"] = c.loop;
    j["playOnStart"] = c.playOnStart;
    j["spatial"] = c.spatial;
    j["minDistance"] = number(c.minDistance);
    j["maxDistance"] = number(c.maxDistance);
}
void read(const json& j, AudioSourceComponent& c) {
    read(j, "clip", c.clip);
    std::string bus;
    read(j, "bus", bus);
    for (std::size_t i = 0; i < kAudioBusCount; ++i) {
        if (bus == audioBusKey(static_cast<AudioBus>(i))) {
            c.bus = static_cast<AudioBus>(i);
        }
    }
    read(j, "volume", c.volume);
    read(j, "pitch", c.pitch);
    read(j, "loop", c.loop);
    read(j, "playOnStart", c.playOnStart);
    read(j, "spatial", c.spatial);
    read(j, "minDistance", c.minDistance);
    read(j, "maxDistance", c.maxDistance);
}

void write(json& j, const CharacterAudioComponent& c) {
    j["jumpClip"] = c.jumpClip;
    j["landClip"] = c.landClip;
    j["stepClip"] = c.stepClip;
    j["volume"] = number(c.volume);
    j["stepDistance"] = number(c.stepDistance);
    j["pitchVariation"] = number(c.pitchVariation);
}
void read(const json& j, CharacterAudioComponent& c) {
    read(j, "jumpClip", c.jumpClip);
    read(j, "landClip", c.landClip);
    read(j, "stepClip", c.stepClip);
    read(j, "volume", c.volume);
    read(j, "stepDistance", c.stepDistance);
    read(j, "pitchVariation", c.pitchVariation);
}

void write(json& j, const BoxColliderComponent& c) {
    j["size"] = vec(c.size);
    j["offset"] = vec(c.offset);
    j["friction"] = number(c.friction);
    j["restitution"] = number(c.restitution);
}
void read(const json& j, BoxColliderComponent& c) {
    read(j, "size", c.size);
    read(j, "offset", c.offset);
    read(j, "friction", c.friction);
    read(j, "restitution", c.restitution);
}

void write(json& j, const SphereColliderComponent& c) {
    j["radius"] = number(c.radius);
    j["offset"] = vec(c.offset);
    j["friction"] = number(c.friction);
    j["restitution"] = number(c.restitution);
}
void read(const json& j, SphereColliderComponent& c) {
    read(j, "radius", c.radius);
    read(j, "offset", c.offset);
    read(j, "friction", c.friction);
    read(j, "restitution", c.restitution);
}

void write(json& j, const CapsuleColliderComponent& c) {
    j["radius"] = number(c.radius);
    j["height"] = number(c.height);
    j["offset"] = vec(c.offset);
    j["friction"] = number(c.friction);
    j["restitution"] = number(c.restitution);
}
void read(const json& j, CapsuleColliderComponent& c) {
    read(j, "radius", c.radius);
    read(j, "height", c.height);
    read(j, "offset", c.offset);
    read(j, "friction", c.friction);
    read(j, "restitution", c.restitution);
}

void write(json& j, const RigidBodyComponent& c) {
    j["type"] = bodyTypeKey(c.type);
    j["mass"] = number(c.mass);
    j["gravityScale"] = number(c.gravityScale);
    j["linearDamping"] = number(c.linearDamping);
    j["angularDamping"] = number(c.angularDamping);
    j["lockRotation"] = c.lockRotation;
    j["lockDepth"] = c.lockDepth;
    j["bullet"] = c.bullet;
}
void read(const json& j, RigidBodyComponent& c) {
    std::string type;
    read(j, "type", type);
    for (const BodyType candidate : {BodyType::Static, BodyType::Dynamic, BodyType::Kinematic}) {
        if (type == bodyTypeKey(candidate)) {
            c.type = candidate;
        }
    }
    read(j, "mass", c.mass);
    read(j, "gravityScale", c.gravityScale);
    read(j, "linearDamping", c.linearDamping);
    read(j, "angularDamping", c.angularDamping);
    read(j, "lockRotation", c.lockRotation);
    read(j, "lockDepth", c.lockDepth);
    read(j, "bullet", c.bullet);
}

void write(json& j, const CharacterControllerComponent& c) {
    j["playerControlled"] = c.playerControlled;
    j["runSpeed"] = number(c.runSpeed);
    j["groundAcceleration"] = number(c.groundAcceleration);
    j["airAcceleration"] = number(c.airAcceleration);
    j["gravity"] = number(c.gravity);
    j["jumpSpeed"] = number(c.jumpSpeed);
    j["maxFallSpeed"] = number(c.maxFallSpeed);
    j["jumpCutMultiplier"] = number(c.jumpCutMultiplier);
    j["coyoteTime"] = number(c.coyoteTime);
    j["jumpBufferTime"] = number(c.jumpBufferTime);
    j["killZ"] = number(c.killZ);
    j["maxSlope"] = number(c.maxSlope);
    j["stepHeight"] = number(c.stepHeight);
    j["mass"] = number(c.mass);
    j["faceMovement"] = c.faceMovement;
    j["turnSpeed"] = number(c.turnSpeed);
}
void read(const json& j, CharacterControllerComponent& c) {
    read(j, "playerControlled", c.playerControlled);
    read(j, "runSpeed", c.runSpeed);
    read(j, "groundAcceleration", c.groundAcceleration);
    read(j, "airAcceleration", c.airAcceleration);
    read(j, "gravity", c.gravity);
    read(j, "jumpSpeed", c.jumpSpeed);
    read(j, "maxFallSpeed", c.maxFallSpeed);
    read(j, "jumpCutMultiplier", c.jumpCutMultiplier);
    read(j, "coyoteTime", c.coyoteTime);
    read(j, "jumpBufferTime", c.jumpBufferTime);
    read(j, "killZ", c.killZ);
    read(j, "maxSlope", c.maxSlope);
    read(j, "stepHeight", c.stepHeight);
    read(j, "mass", c.mass);
    read(j, "faceMovement", c.faceMovement);
    read(j, "turnSpeed", c.turnSpeed);
}

json writeFraming(const CameraFraming& f) {
    return {
        {"distance", number(f.distance)},     {"yaw", number(f.yaw)},
        {"pitch", number(f.pitch)},           {"fov", number(f.fov)},
        {"aimHeight", number(f.aimHeight)},   {"offset", vec(f.offset)},
        {"depthFollow", number(f.depthFollow)}, {"aimInfluence", number(f.aimInfluence)},
        {"lookAhead", number(f.lookAhead)},
    };
}
void readFraming(const json& j, const char* key, CameraFraming& f) {
    const auto it = j.find(key);
    if (it == j.end() || !it->is_object()) {
        return;
    }
    read(*it, "distance", f.distance);
    read(*it, "yaw", f.yaw);
    read(*it, "pitch", f.pitch);
    read(*it, "fov", f.fov);
    read(*it, "aimHeight", f.aimHeight);
    read(*it, "offset", f.offset);
    read(*it, "depthFollow", f.depthFollow);
    read(*it, "aimInfluence", f.aimInfluence);
    read(*it, "lookAhead", f.lookAhead);
}

void write(json& j, const CameraComponent& c) {
    j["target"] = c.target.isNull() ? "" : c.target.toString();
    j["primary"] = c.primary;
    j["framing"] = writeFraming(c.framing);
    const CameraFollow& f = c.follow;
    j["follow"] = {
        {"deadZone", vec(f.deadZone)},
        {"lateralSharpness", number(f.lateralSharpness)},
        {"verticalSharpness", number(f.verticalSharpness)},
        {"depthSharpness", number(f.depthSharpness)},
        {"rotationSharpness", number(f.rotationSharpness)},
        {"lookAheadSharpness", number(f.lookAheadSharpness)},
        {"handheld", number(f.handheld)},
        {"handheldSpeed", number(f.handheldSpeed)},
        {"roll", number(f.roll)},
        {"nearZ", number(f.nearZ)},
        {"farZ", number(f.farZ)},
    };
}
void read(const json& j, CameraComponent& c) {
    c.target = readUuid(j, "target");
    read(j, "primary", c.primary);
    readFraming(j, "framing", c.framing);
    if (const auto it = j.find("follow"); it != j.end() && it->is_object()) {
        CameraFollow& f = c.follow;
        read(*it, "deadZone", f.deadZone);
        read(*it, "lateralSharpness", f.lateralSharpness);
        read(*it, "verticalSharpness", f.verticalSharpness);
        read(*it, "depthSharpness", f.depthSharpness);
        read(*it, "rotationSharpness", f.rotationSharpness);
        read(*it, "lookAheadSharpness", f.lookAheadSharpness);
        read(*it, "handheld", f.handheld);
        read(*it, "handheldSpeed", f.handheldSpeed);
        read(*it, "roll", f.roll);
        read(*it, "nearZ", f.nearZ);
        read(*it, "farZ", f.farZ);
    }
}

void write(json& j, const TriggerComponent& c) {
    j["size"] = vec(c.size);
    j["offset"] = vec(c.offset);
    j["target"] = triggerTargetKey(c.target);
    j["once"] = c.once;
}
void read(const json& j, TriggerComponent& c) {
    read(j, "size", c.size);
    read(j, "offset", c.offset);
    std::string target;
    read(j, "target", target);
    for (const TriggerTarget candidate : {TriggerTarget::Player, TriggerTarget::Characters, TriggerTarget::Anything}) {
        if (target == triggerTargetKey(candidate)) {
            c.target = candidate;
        }
    }
    read(j, "once", c.once);
}

void write(json& j, const CameraZoneComponent& c) {
    j["size"] = vec(c.size);
    j["priority"] = c.priority;
    j["blendTime"] = number(c.blendTime);
    j["mode"] = cameraModeKey(c.mode);
    j["framing"] = writeFraming(c.framing);
    j["fixedPosition"] = vec(c.fixedPosition);
    j["railStart"] = vec(c.railStart);
    j["railEnd"] = vec(c.railEnd);
}
void read(const json& j, CameraZoneComponent& c) {
    read(j, "size", c.size);
    read(j, "priority", c.priority);
    read(j, "blendTime", c.blendTime);
    std::string mode;
    read(j, "mode", mode);
    for (const CameraMode candidate : {CameraMode::Follow, CameraMode::Fixed, CameraMode::Rail}) {
        if (mode == cameraModeKey(candidate)) {
            c.mode = candidate;
        }
    }
    readFraming(j, "framing", c.framing);
    read(j, "fixedPosition", c.fixedPosition);
    read(j, "railStart", c.railStart);
    read(j, "railEnd", c.railEnd);
}

// ---------------------------------------------------------------------------
// Migração da versão 1 (Y para cima, física 2D no plano XY, câmera lateral) para a 2
// (Z para cima, física 3D). Feita no JSON, antes de ler os componentes: cenas e prefabs
// antigos abrem iguais na tela.
// ---------------------------------------------------------------------------
float jsonFloat(const json& j, const char* key, float fallback) {
    read(j, key, fallback);
    return fallback;
}

glm::vec3 jsonVec3(const json& j, const char* key, glm::vec3 fallback) {
    read(j, key, fallback);
    return fallback;
}

glm::vec2 jsonVec2(const json& j, const char* key, glm::vec2 fallback) {
    read(j, key, fallback);
    return fallback;
}

// Rotação de +90° em X: (x, y, z) Y-up -> (x, -z, y) Z-up.
glm::vec3 fromYUp(const glm::vec3& v) {
    return {v.x, -v.z, v.y};
}

void migrateEntityV1(json& components) {
    if (!components.is_object()) {
        return;
    }
    auto has = [&](const char* key) { return components.contains(key) && components[key].is_object(); };

    // Modelos que viravam sozinhos para o movimento: o giro vinha do jogo (rotação Y
    // sobrescrita); agora quem gira é o personagem.
    if (has("animator") && components["animator"].value("followCharacter", true) &&
        components["animator"].value("faceMovement", true) && has("transform")) {
        glm::vec3 rotation = jsonVec3(components["transform"], "rotation", glm::vec3(0.0f));
        rotation.y = 0.0f;
        components["transform"]["rotation"] = vec(rotation);
    }

    if (has("transform")) {
        json& t = components["transform"];
        const glm::vec3 position = jsonVec3(t, "position", glm::vec3(0.0f));
        const glm::vec3 rotation = jsonVec3(t, "rotation", glm::vec3(0.0f));
        const glm::vec3 scale = jsonVec3(t, "scale", glm::vec3(1.0f));
        const glm::quat r = glm::angleAxis(glm::half_pi<float>(), glm::vec3(1.0f, 0.0f, 0.0f));
        const glm::quat q = r * glm::quat(glm::radians(rotation)) * glm::inverse(r);
        TransformComponent converted;
        converted.setFromMatrix(glm::translate(glm::mat4(1.0f), fromYUp(position)) * glm::mat4_cast(q) *
                                glm::scale(glm::mat4(1.0f), glm::vec3(scale.x, scale.z, scale.y)));
        // A escala sai positiva da matriz; espelhamentos antigos ficam como estavam.
        converted.scale = {scale.x, scale.z, scale.y};
        t["position"] = vec(converted.position);
        t["rotation"] = vec(converted.rotation);
        t["scale"] = vec(converted.scale);
    }

    const bool character = has("characterController");
    if (has("boxCollider2D")) {
        const json& old = components["boxCollider2D"];
        const glm::vec2 size = jsonVec2(old, "size", glm::vec2(1.0f));
        const glm::vec2 offset = jsonVec2(old, "offset", glm::vec2(0.0f));
        if (character) {
            components["capsuleCollider"] = {
                {"radius", number(std::max(size.x * 0.5f, 0.05f))},
                {"height", number(std::max(size.y, size.x))},
                {"offset", vec(glm::vec3(offset.x, 0.0f, offset.y))},
                {"friction", old.value("friction", 0.6)},
                {"restitution", old.value("restitution", 0.0)},
            };
        } else {
            // Em 2D a profundidade era infinita; em 3D vale a do objeto (1 unidade local,
            // como a malha de cubo).
            components["boxCollider"] = {
                {"size", vec(glm::vec3(size.x, 1.0f, size.y))},
                {"offset", vec(glm::vec3(offset.x, 0.0f, offset.y))},
                {"friction", old.value("friction", 0.6)},
                {"restitution", old.value("restitution", 0.0)},
            };
        }
        components.erase("boxCollider2D");
    }
    if (has("circleCollider2D")) {
        const json& old = components["circleCollider2D"];
        const glm::vec2 offset = jsonVec2(old, "offset", glm::vec2(0.0f));
        components["sphereCollider"] = {
            {"radius", old.value("radius", 0.5)},
            {"offset", vec(glm::vec3(offset.x, 0.0f, offset.y))},
            {"friction", old.value("friction", 0.6)},
            {"restitution", old.value("restitution", 0.0)},
        };
        components.erase("circleCollider2D");
    }
    if (has("rigidBody2D")) {
        json body = components["rigidBody2D"];
        body["lockRotation"] = body.value("fixedRotation", false);
        body.erase("fixedRotation");
        components["rigidBody"] = std::move(body);
        components.erase("rigidBody2D");
    }
    if (character) {
        json& c = components["characterController"];
        if (c.contains("killY")) {
            c["killZ"] = c["killY"];
            c.erase("killY");
        }
    }
    if (has("sideCamera")) {
        const json& old = components["sideCamera"];
        const json settings = old.contains("settings") && old["settings"].is_object() ? old["settings"] : json::object();
        const float distance = jsonFloat(settings, "distance", 14.0f);
        const float height = jsonFloat(settings, "height", 2.0f);
        const float lookAtHeight = jsonFloat(settings, "lookAtHeight", 1.0f);
        CameraComponent camera;
        camera.target = readUuid(old, "target");
        read(old, "primary", camera.primary);
        camera.framing.distance = std::sqrt(distance * distance + (height - lookAtHeight) * (height - lookAtHeight));
        camera.framing.pitch = glm::degrees(std::atan2(height - lookAtHeight, distance));
        camera.framing.fov = jsonFloat(settings, "fovYDegrees", 38.0f);
        camera.framing.aimHeight = lookAtHeight;
        camera.framing.lookAhead = jsonFloat(settings, "lookAhead", 2.5f);
        camera.framing.depthFollow = 1.0f; // a câmera antiga acompanhava o plano inteiro
        camera.framing.aimInfluence = 0.0f;
        camera.follow.deadZone = {0.0f, 0.0f};
        camera.follow.lateralSharpness = jsonFloat(settings, "followSharpness", 5.0f);
        camera.follow.verticalSharpness = jsonFloat(settings, "verticalSharpness", 3.0f);
        camera.follow.lookAheadSharpness = jsonFloat(settings, "lookAheadSharpness", 1.5f);
        camera.follow.handheld = 0.0f;
        camera.follow.nearZ = jsonFloat(settings, "nearZ", 0.1f);
        camera.follow.farZ = jsonFloat(settings, "farZ", 400.0f);
        json converted = json::object();
        write(converted, camera);
        components["camera"] = std::move(converted);
        components.erase("sideCamera");
    }
}

void migrateEntitiesV1(json& entities) {
    if (!entities.is_array()) {
        return;
    }
    for (json& item : entities) {
        if (item.is_object() && item.contains("components")) {
            migrateEntityV1(item["components"]);
        }
    }
}

// Script: {"path": "...", "properties": {"altura": 3, "aberta": false, "alvo": "Jogador"}}
void write(json& j, const ScriptComponent& c) {
    j["path"] = c.path;
    json properties = json::object();
    for (const auto& [name, value] : c.properties) {
        std::visit([&](const auto& v) { properties[name] = v; }, value);
    }
    j["properties"] = std::move(properties);
}
void read(const json& j, ScriptComponent& c) {
    read(j, "path", c.path);
    c.properties.clear();
    if (const auto it = j.find("properties"); it != j.end() && it->is_object()) {
        for (const auto& [name, value] : it->items()) {
            if (value.is_boolean()) {
                c.properties[name] = value.get<bool>();
            } else if (value.is_number()) {
                c.properties[name] = value.get<double>();
            } else if (value.is_string()) {
                c.properties[name] = value.get<std::string>();
            }
        }
    }
}

// ---------------------------------------------------------------------------
json writeEnvironment(const Environment& e) {
    return {
        {"sunAzimuthDegrees", number(e.sunAzimuthDegrees)},
        {"sunElevationDegrees", number(e.sunElevationDegrees)},
        {"sunColor", vec(e.sunColor)},
        {"sunIntensity", number(e.sunIntensity)},
        {"skyColor", vec(e.skyColor)},
        {"skyIntensity", number(e.skyIntensity)},
        {"groundColor", vec(e.groundColor)},
        {"groundIntensity", number(e.groundIntensity)},
        {"skyZenithColor", vec(e.skyZenithColor)},
        {"fogColor", vec(e.fogColor)},
        {"fogDensity", number(e.fogDensity)},
        {"fogStart", number(e.fogStart)},
        {"fogSunScatter", number(e.fogSunScatter)},
        {"shadows", e.shadows},
        {"shadowDistance", number(e.shadowDistance)},
        {"shadowSoftness", number(e.shadowSoftness)},
        {"localShadows", e.localShadows},
        {"volumetricFog", e.volumetricFog},
        {"volumetricDensity", number(e.volumetricDensity)},
        {"volumetricHeightFalloff", number(e.volumetricHeightFalloff)},
        {"volumetricBaseHeight", number(e.volumetricBaseHeight)},
        {"volumetricAnisotropy", number(e.volumetricAnisotropy)},
        {"volumetricIntensity", number(e.volumetricIntensity)},
        {"volumetricDistance", number(e.volumetricDistance)},
        {"exposure", number(e.exposure)},
        {"bloomIntensity", number(e.bloomIntensity)},
        {"vignette", number(e.vignette)},
        {"antialiasing", e.antialiasing},
    };
}

void readEnvironment(const json& j, Environment& e) {
    read(j, "sunAzimuthDegrees", e.sunAzimuthDegrees);
    read(j, "sunElevationDegrees", e.sunElevationDegrees);
    read(j, "sunColor", e.sunColor);
    read(j, "sunIntensity", e.sunIntensity);
    read(j, "skyColor", e.skyColor);
    read(j, "skyIntensity", e.skyIntensity);
    read(j, "groundColor", e.groundColor);
    read(j, "groundIntensity", e.groundIntensity);
    read(j, "skyZenithColor", e.skyZenithColor);
    read(j, "fogColor", e.fogColor);
    read(j, "fogDensity", e.fogDensity);
    read(j, "fogStart", e.fogStart);
    read(j, "fogSunScatter", e.fogSunScatter);
    read(j, "shadows", e.shadows);
    read(j, "shadowDistance", e.shadowDistance);
    read(j, "shadowSoftness", e.shadowSoftness);
    read(j, "localShadows", e.localShadows);
    read(j, "volumetricFog", e.volumetricFog);
    read(j, "volumetricDensity", e.volumetricDensity);
    read(j, "volumetricHeightFalloff", e.volumetricHeightFalloff);
    read(j, "volumetricBaseHeight", e.volumetricBaseHeight);
    read(j, "volumetricAnisotropy", e.volumetricAnisotropy);
    read(j, "volumetricIntensity", e.volumetricIntensity);
    read(j, "volumetricDistance", e.volumetricDistance);
    read(j, "exposure", e.exposure);
    read(j, "bloomIntensity", e.bloomIntensity);
    read(j, "vignette", e.vignette);
    read(j, "antialiasing", e.antialiasing);
}

template <class... T>
void writeComponents(json& out, const entt::registry& registry, entt::entity handle,
                     TypeList<T...>) {
    (
        [&] {
            if (const T* component = registry.try_get<T>(handle)) {
                json j = json::object();
                write(j, *component);
                out[T::kKey] = std::move(j);
            }
        }(),
        ...);
}

template <class... T>
void readComponents(const json& in, Entity entity, TypeList<T...>) {
    (
        [&] {
            if (const auto it = in.find(T::kKey); it != in.end() && it->is_object()) {
                T component{};
                read(*it, component);
                entity.add<T>(std::move(component));
            }
        }(),
        ...);
}

json writeEntity(const entt::registry& registry, entt::entity handle) {
    json components = json::object();
    writeComponents(components, registry, handle, SerializableComponents{});
    json entity = {
        {"id", registry.get<IdComponent>(handle).id.toString()},
        {"name", registry.get<NameComponent>(handle).name},
        {"components", std::move(components)},
    };
    if (const auto* parent = registry.try_get<ParentComponent>(handle)) {
        entity["parent"] = parent->parent.toString();
    }
    return entity;
}

// Cria uma entidade a partir do JSON. Devolve o UUID do pai lido (nulo se raiz).
Entity readEntity(Scene& scene, const json& item, UUID id, UUID* parent) {
    std::string name = "Entidade";
    read(item, "name", name);
    Entity entity = scene.createEntity(std::move(name), id);
    if (const auto c = item.find("components"); c != item.end() && c->is_object()) {
        readComponents(*c, entity, SerializableComponents{});
    }
    *parent = readUuid(item, "parent");
    return entity;
}

bool fail(std::string* error, std::string message) {
    if (error) {
        *error = std::move(message);
    }
    return false;
}

} // namespace

std::string SceneSerializer::toString(const Scene& scene) {
    const auto& registry = scene.registry();

    json entities = json::array();
    for (entt::entity handle : scene.entities()) {
        entities.push_back(writeEntity(registry, handle));
    }

    const json root = {
        {"format", kFormatName},
        {"version", kFormatVersion},
        {"name", scene.name()},
        {"environment", writeEnvironment(scene.environment())},
        {"physics", {{"gravity", vec(scene.physicsSettings().gravity)},
                     {"subSteps", scene.physicsSettings().subSteps}}},
        {"entities", std::move(entities)},
    };
    return root.dump(2) + "\n";
}

bool SceneSerializer::fromString(Scene& scene, std::string_view text, std::string* error) {
    json root = json::parse(text, nullptr, false);
    if (root.is_discarded() || !root.is_object()) {
        return fail(error, "O arquivo não é um JSON válido");
    }
    if (root.value("format", std::string()) != kFormatName) {
        return fail(error, "O arquivo não é uma cena da IziEngine");
    }
    const int version = root.value("version", 0);
    if (version < 1 || version > kFormatVersion) {
        return fail(error, std::format("Versão de cena {} não suportada (esta engine lê até a {})",
                                       version, kFormatVersion));
    }

    try {
        if (version < 2 && root.contains("entities")) {
            migrateEntitiesV1(root["entities"]);
        }
        Scene loaded;
        read(root, "name", loaded.name());
        if (const auto it = root.find("environment"); it != root.end() && it->is_object()) {
            readEnvironment(*it, loaded.environment());
        }
        if (const auto it = root.find("physics"); it != root.end() && it->is_object()) {
            if (version < 2) {
                // Gravidade 2D (x, y) vira (x, 0, z); os sub-passos do Box2D não valem para a Jolt.
                const glm::vec2 gravity = jsonVec2(*it, "gravity", glm::vec2(0.0f, -20.0f));
                loaded.physicsSettings().gravity = {gravity.x, 0.0f, gravity.y};
            } else {
                read(*it, "gravity", loaded.physicsSettings().gravity);
                if (const auto steps = it->find("subSteps"); steps != it->end() && steps->is_number_integer()) {
                    loaded.physicsSettings().subSteps = std::clamp(steps->get<int>(), 1, 8);
                }
            }
        }
        if (const auto it = root.find("entities"); it != root.end() && it->is_array()) {
            for (const json& item : *it) {
                if (!item.is_object()) {
                    continue;
                }
                UUID parent;
                Entity entity = readEntity(loaded, item, readUuid(item, "id"), &parent);
                if (!parent.isNull()) {
                    entity.add<ParentComponent>(ParentComponent{parent});
                }
            }
        }
        // Pais que não existem (arquivo editado à mão): a entidade vira raiz.
        for (entt::entity handle : loaded.entities()) {
            if (loaded.registry().all_of<ParentComponent>(handle) &&
                loaded.parentOf(handle) == entt::null) {
                loaded.registry().remove<ParentComponent>(handle);
            }
        }
        scene.swap(loaded);
    } catch (const json::exception& e) {
        return fail(error, std::string("Erro ao ler a cena: ") + e.what());
    }
    return true;
}

std::string SceneSerializer::entitiesToString(const Scene& scene,
                                              std::span<const entt::entity> roots) {
    const auto& registry = scene.registry();
    // Raízes + descendentes, na ordem da cena, sem repetir (uma raiz pode estar dentro de outra).
    std::vector<entt::entity> selected;
    for (entt::entity handle : scene.entities()) {
        for (entt::entity root : roots) {
            if (handle == root || scene.isAncestor(root, handle)) {
                selected.push_back(handle);
                break;
            }
        }
    }
    json entities = json::array();
    for (entt::entity handle : selected) {
        json entity = writeEntity(registry, handle);
        // Quem é raiz do prefab não leva o pai de fora junto.
        if (std::find(roots.begin(), roots.end(), handle) != roots.end()) {
            entity.erase("parent");
        }
        entities.push_back(std::move(entity));
    }
    const json root = {
        {"format", kPrefabFormatName},
        {"version", kFormatVersion},
        {"entities", std::move(entities)},
    };
    return root.dump(2) + "\n";
}

std::vector<Entity> SceneSerializer::instantiate(Scene& scene, std::string_view text,
                                                 std::string* error) {
    std::vector<Entity> roots;
    json root = json::parse(text, nullptr, false);
    if (root.is_discarded() || !root.is_object() ||
        root.value("format", std::string()) != kPrefabFormatName) {
        fail(error, "O conteúdo não é um prefab da IziEngine");
        return roots;
    }
    const auto items = root.find("entities");
    if (items == root.end() || !items->is_array()) {
        fail(error, "O prefab não tem entidades");
        return roots;
    }
    if (root.value("version", 1) < 2) {
        migrateEntitiesV1(*items);
    }
    try {
        // Valida tudo antes de mexer na cena.
        for (const json& item : *items) {
            if (!item.is_object()) {
                fail(error, "Entidade inválida no prefab");
                return roots;
            }
        }
        std::unordered_map<UUID, UUID> remap;
        std::vector<std::pair<Entity, UUID>> created;
        for (const json& item : *items) {
            UUID parent;
            Entity entity = readEntity(scene, item, UUID(), &parent); // UUID novo
            remap[readUuid(item, "id")] = entity.id();
            created.emplace_back(entity, parent);
        }
        for (auto& [entity, parent] : created) {
            if (const auto it = remap.find(parent); !parent.isNull() && it != remap.end()) {
                entity.add<ParentComponent>(ParentComponent{it->second});
            } else {
                roots.push_back(entity);
            }
            if (auto* camera = entity.tryGet<CameraComponent>()) {
                if (const auto it = remap.find(camera->target); it != remap.end()) {
                    camera->target = it->second;
                }
            }
        }
    } catch (const json::exception& e) {
        fail(error, std::string("Erro ao ler o prefab: ") + e.what());
    }
    return roots;
}

bool SceneSerializer::saveText(const std::string& text, const std::filesystem::path& path,
                               std::string* error) {
    std::filesystem::path temporary = path;
    temporary += ".tmp";
    if (path.has_parent_path()) {
        std::error_code folderError;
        std::filesystem::create_directories(path.parent_path(), folderError);
    }
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        if (!file) {
            return fail(error, "Não foi possível criar " + temporary.string());
        }
        file << text;
        if (!file.good()) {
            return fail(error, "Falha ao gravar " + temporary.string());
        }
    }
    std::error_code ec;
    std::filesystem::rename(temporary, path, ec);
    if (ec) {
        std::filesystem::remove(temporary, ec);
        return fail(error, "Não foi possível salvar em " + path.string());
    }
    return true;
}

std::optional<std::string> SceneSerializer::loadText(const std::filesystem::path& path,
                                                     std::string* error) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        fail(error, "Não foi possível abrir " + path.string());
        return std::nullopt;
    }
    std::ostringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

bool SceneSerializer::save(const Scene& scene, const std::filesystem::path& path,
                           std::string* error) {
    // Grava num arquivo temporário e renomeia: uma queda no meio não corrompe a cena.
    return saveText(toString(scene), path, error);
}

bool SceneSerializer::load(Scene& scene, const std::filesystem::path& path, std::string* error) {
    const auto text = loadText(path, error);
    return text && fromString(scene, *text, error);
}

} // namespace izi
