#include "izi/scene/SceneSerializer.h"

#include "izi/scene/Components.h"
#include "izi/scene/Scene.h"
#include "izi/core/Text.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <optional>
#include <fstream>
#include <set>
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

// Número que cabe num float (arquivo editado à mão pode ter 1e999, texto, null...).
bool finiteFloat(const json& value) {
    if (!value.is_number()) {
        return false;
    }
    const double d = value.get<double>();
    return std::isfinite(d) && std::abs(d) <= static_cast<double>(std::numeric_limits<float>::max());
}

template <glm::length_t N, glm::qualifier Q>
void read(const json& j, const char* key, glm::vec<N, float, Q>& out) {
    const auto it = j.find(key);
    if (it == j.end() || !it->is_array() || it->size() != static_cast<std::size_t>(N)) {
        return;
    }
    glm::vec<N, float, Q> value;
    for (glm::length_t i = 0; i < N; ++i) {
        const json& item = (*it)[static_cast<std::size_t>(i)];
        if (!finiteFloat(item)) {
            return; // vetor com algo que não é número: fica o valor de antes, inteiro
        }
        value[i] = static_cast<float>(item.get<double>());
    }
    out = value;
}

void read(const json& j, const char* key, float& out) {
    if (const auto it = j.find(key); it != j.end() && finiteFloat(*it)) {
        out = static_cast<float>(it->get<double>());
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
        const double value = it->get<double>();
        if (std::isfinite(value)) { // converter fora da faixa do int é comportamento indefinido
            out = static_cast<int>(std::clamp(value, -2147483648.0, 2147483647.0));
        }
    }
}

// Texto ou número de um campo de cabeçalho, sem exceção se o tipo estiver errado.
std::string stringField(const json& j, const char* key) {
    std::string out;
    read(j, key, out);
    return out;
}
int intField(const json& j, const char* key, int fallback) {
    read(j, key, fallback);
    return fallback;
}
float floatField(const json& j, const char* key, float fallback) {
    read(j, key, fallback);
    return fallback;
}
bool boolField(const json& j, const char* key, bool fallback) {
    read(j, key, fallback);
    return fallback;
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
    j["footIK"] = c.footIK;
    j["leftFoot"] = c.leftFoot;
    j["rightFoot"] = c.rightFoot;
    j["footIKMaxStep"] = number(c.footIKMaxStep);
    const AnimationGraph& g = c.graph;
    if (!g.enabled && g.states.empty() && g.params.empty() && g.events.empty()) {
        return; // sem máquina de estados: arquivo enxuto
    }
    json graph = {{"enabled", g.enabled}, {"entry", g.entry}};
    json params = json::array();
    for (const AnimParam& p : g.params) {
        params.push_back({{"name", p.name}, {"type", animParamTypeKey(p.type)}, {"value", number(p.value)}});
    }
    json states = json::array();
    for (const AnimStateNode& n : g.states) {
        states.push_back({{"name", n.name},
                          {"clip", n.clip},
                          {"speed", number(n.speed)},
                          {"loop", n.loop},
                          {"speedParam", n.speedParam},
                          {"position", {number(n.position.x), number(n.position.y)}}});
    }
    json transitions = json::array();
    for (const AnimTransition& t : g.transitions) {
        json conditions = json::array();
        for (const AnimCondition& condition : t.conditions) {
            conditions.push_back({{"param", condition.param},
                                  {"compare", animCompareKey(condition.compare)},
                                  {"value", number(condition.value)}});
        }
        transitions.push_back({{"from", t.from},
                               {"to", t.to},
                               {"crossfade", number(t.crossfade)},
                               {"exitTime", number(t.exitTime)},
                               {"conditions", std::move(conditions)}});
    }
    json events = json::array();
    for (const AnimEvent& event : g.events) {
        events.push_back({{"clip", event.clip}, {"time", number(event.time)}, {"name", event.name}});
    }
    graph["params"] = std::move(params);
    graph["states"] = std::move(states);
    graph["transitions"] = std::move(transitions);
    graph["events"] = std::move(events);
    j["graph"] = std::move(graph);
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
    read(j, "footIK", c.footIK);
    read(j, "leftFoot", c.leftFoot);
    read(j, "rightFoot", c.rightFoot);
    read(j, "footIKMaxStep", c.footIKMaxStep);
    c.graph = {};
    const auto graph = j.find("graph");
    if (graph == j.end() || !graph->is_object()) {
        return;
    }
    AnimationGraph& g = c.graph;
    read(*graph, "enabled", g.enabled);
    read(*graph, "entry", g.entry);
    const auto list = [&](const char* key) -> const json* {
        const auto it = graph->find(key);
        return it != graph->end() && it->is_array() ? &*it : nullptr;
    };
    if (const json* params = list("params")) {
        for (const json& item : *params) {
            AnimParam p;
            read(item, "name", p.name);
            std::string type;
            read(item, "type", type);
            for (const AnimParamType t : {AnimParamType::Number, AnimParamType::Bool, AnimParamType::Trigger}) {
                if (type == animParamTypeKey(t)) {
                    p.type = t;
                }
            }
            read(item, "value", p.value);
            g.params.push_back(std::move(p));
        }
    }
    if (const json* states = list("states")) {
        for (const json& item : *states) {
            AnimStateNode n;
            read(item, "name", n.name);
            read(item, "clip", n.clip);
            read(item, "speed", n.speed);
            read(item, "loop", n.loop);
            read(item, "speedParam", n.speedParam);
            if (const auto it = item.find("position"); it != item.end() && it->is_array() && it->size() == 2) {
                n.position = {(*it)[0].get<float>(), (*it)[1].get<float>()};
            }
            g.states.push_back(std::move(n));
        }
    }
    if (const json* transitions = list("transitions")) {
        for (const json& item : *transitions) {
            AnimTransition t;
            read(item, "from", t.from);
            read(item, "to", t.to);
            read(item, "crossfade", t.crossfade);
            read(item, "exitTime", t.exitTime);
            if (const auto it = item.find("conditions"); it != item.end() && it->is_array()) {
                for (const json& entry : *it) {
                    AnimCondition condition;
                    read(entry, "param", condition.param);
                    std::string compare;
                    read(entry, "compare", compare);
                    for (const AnimCompare candidate : {AnimCompare::Greater, AnimCompare::Less, AnimCompare::Equal,
                                                        AnimCompare::NotEqual, AnimCompare::IsTrue, AnimCompare::IsFalse}) {
                        if (compare == animCompareKey(candidate)) {
                            condition.compare = candidate;
                        }
                    }
                    read(entry, "value", condition.value);
                    t.conditions.push_back(std::move(condition));
                }
            }
            g.transitions.push_back(std::move(t));
        }
    }
    if (const json* events = list("events")) {
        for (const json& item : *events) {
            AnimEvent event;
            read(item, "clip", event.clip);
            read(item, "time", event.time);
            read(item, "name", event.name);
            g.events.push_back(std::move(event));
        }
    }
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
    j["stream"] = c.stream;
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
    read(j, "stream", c.stream);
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
    j["sprintSpeed"] = number(c.sprintSpeed);
    j["groundAcceleration"] = number(c.groundAcceleration);
    j["groundDeceleration"] = number(c.groundDeceleration);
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
    // Arquivos de antes da corrida e da frenagem: frear igual a acelerar (como era) e
    // correr 60% mais rápido que andar.
    if (!j.contains("groundDeceleration")) {
        c.groundDeceleration = c.groundAcceleration;
    }
    read(j, "groundDeceleration", c.groundDeceleration);
    if (!j.contains("sprintSpeed")) {
        c.sprintSpeed = c.runSpeed * 1.6f;
    }
    read(j, "sprintSpeed", c.sprintSpeed);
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

// Gameplay framework
template <class E, std::size_t N>
void readEnum(const json& j, const char* key, E& value, const E (&candidates)[N], const char* (*keyOf)(E)) {
    std::string text;
    read(j, key, text);
    for (const E candidate : candidates) {
        if (text == keyOf(candidate)) {
            value = candidate;
        }
    }
}

void write(json& j, const ActorComponent& c) {
    j["type"] = c.type;
    j["tick"] = c.tick;
    j["fixedTick"] = c.fixedTick;
    j["lateTick"] = c.lateTick;
}
void read(const json& j, ActorComponent& c) {
    read(j, "type", c.type);
    if (c.type.empty()) {
        c.type = "Actor";
    }
    read(j, "tick", c.tick);
    read(j, "fixedTick", c.fixedTick);
    read(j, "lateTick", c.lateTick);
}

void write(json& j, const PawnComponent& c) {
    j["autoPossess"] = autoPossessKey(c.autoPossess);
    j["accept"] = pawnControllersKey(c.accept);
}
void read(const json& j, PawnComponent& c) {
    readEnum(j, "autoPossess", c.autoPossess, {AutoPossess::Disabled, AutoPossess::Player, AutoPossess::AI},
             autoPossessKey);
    readEnum(j, "accept", c.accept, {PawnControllers::Any, PawnControllers::Player, PawnControllers::AI},
             pawnControllersKey);
}

void write(json& j, const ControllerComponent& c) {
    j["kind"] = controllerKindKey(c.kind);
    j["pawn"] = c.pawn.isNull() ? "" : c.pawn.toString();
    j["followCamera"] = c.followCamera;
    j["actions"] = {
        {"right", c.actions.right},   {"left", c.actions.left},     {"forward", c.actions.forward},
        {"back", c.actions.back},     {"jump", c.actions.jump},     {"sprint", c.actions.sprint},
        {"interact", c.actions.interact},
    };
}
void read(const json& j, ControllerComponent& c) {
    readEnum(j, "kind", c.kind, {ControllerKind::Player, ControllerKind::AI}, controllerKindKey);
    c.pawn = readUuid(j, "pawn");
    read(j, "followCamera", c.followCamera);
    if (const auto it = j.find("actions"); it != j.end() && it->is_object()) {
        read(*it, "right", c.actions.right);
        read(*it, "left", c.actions.left);
        read(*it, "forward", c.actions.forward);
        read(*it, "back", c.actions.back);
        read(*it, "jump", c.actions.jump);
        read(*it, "sprint", c.actions.sprint);
        read(*it, "interact", c.actions.interact);
    }
}

void write(json& j, const PlayerStartComponent& c) {
    j["tag"] = c.tag;
    j["enabled"] = c.enabled;
}
void read(const json& j, PlayerStartComponent& c) {
    read(j, "tag", c.tag);
    read(j, "enabled", c.enabled);
}

json writeGameMode(const GameModeSettings& g) {
    return {
        {"policy", playerSpawnPolicyKey(g.policy)},
        {"defaultPawn", g.defaultPawn},
        {"defaultPawnPrefab", g.defaultPawnPrefab},
        {"playerController", g.playerController},
        {"startTag", g.startTag},
    };
}
void readGameMode(const json& j, GameModeSettings& g) {
    readEnum(j, "policy", g.policy,
             {PlayerSpawnPolicy::Auto, PlayerSpawnPolicy::AtPlayerStart, PlayerSpawnPolicy::Disabled},
             playerSpawnPolicyKey);
    read(j, "defaultPawn", g.defaultPawn);
    read(j, "defaultPawnPrefab", g.defaultPawnPrefab);
    read(j, "playerController", g.playerController);
    read(j, "startTag", g.startTag);
    if (g.defaultPawn.empty()) {
        g.defaultPawn = "PlayerCharacter";
    }
    if (g.playerController.empty()) {
        g.playerController = "PlayerController";
    }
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
        {"avoidWalls", f.avoidWalls},
        {"wallRadius", number(f.wallRadius)},
        {"fadeOccluders", f.fadeOccluders},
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
        read(*it, "avoidWalls", f.avoidWalls);
        read(*it, "wallRadius", f.wallRadius);
        read(*it, "fadeOccluders", f.fadeOccluders);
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

json writeReverb(const ReverbSettings& r) {
    return {{"roomSize", number(r.roomSize)}, {"damping", number(r.damping)}, {"wet", number(r.wet)},
            {"width", number(r.width)}};
}

void readReverb(const json& j, ReverbSettings& r) {
    read(j, "roomSize", r.roomSize);
    read(j, "damping", r.damping);
    read(j, "wet", r.wet);
    read(j, "width", r.width);
}

void write(json& j, const ReverbZoneComponent& c) {
    j["size"] = vec(c.size);
    j["reverb"] = writeReverb(c.reverb);
    j["fade"] = number(c.fade);
}
void read(const json& j, ReverbZoneComponent& c) {
    read(j, "size", c.size);
    if (const auto it = j.find("reverb"); it != j.end() && it->is_object()) {
        readReverb(*it, c.reverb);
    }
    read(j, "fade", c.fade);
}

void write(json& j, const LightProbeVolumeComponent& c) {
    j["size"] = vec(c.size);
    j["spacing"] = c.spacing;
    j["bounces"] = c.bounces;
    j["intensity"] = c.intensity;
    j["specularOcclusion"] = c.specularOcclusion;
    j["data"] = c.data;
}
void read(const json& j, LightProbeVolumeComponent& c) {
    read(j, "size", c.size);
    read(j, "spacing", c.spacing);
    read(j, "bounces", c.bounces);
    read(j, "intensity", c.intensity);
    read(j, "specularOcclusion", c.specularOcclusion);
    read(j, "data", c.data);
}

void write(json& j, const JointComponent& c) {
    j["type"] = jointTypeKey(c.type);
    j["connectedTo"] = c.connectedTo.isNull() ? "" : c.connectedTo.toString();
    j["anchor"] = vec(c.anchor);
    j["connectedAnchor"] = vec(c.connectedAnchor);
    j["axis"] = vec(c.axis);
    j["limitAngle"] = c.limitAngle;
    j["minAngle"] = number(c.minAngle);
    j["maxAngle"] = number(c.maxAngle);
    j["motorSpeed"] = number(c.motorSpeed);
    j["motorTorque"] = number(c.motorTorque);
    j["friction"] = number(c.friction);
    j["minDistance"] = number(c.minDistance);
    j["maxDistance"] = number(c.maxDistance);
    j["spring"] = number(c.spring);
    j["breakForce"] = number(c.breakForce);
    j["collideConnected"] = c.collideConnected;
}
void read(const json& j, JointComponent& c) {
    std::string type;
    read(j, "type", type);
    for (const JointType candidate : {JointType::Hinge, JointType::Fixed, JointType::Distance, JointType::Point}) {
        if (type == jointTypeKey(candidate)) {
            c.type = candidate;
        }
    }
    c.connectedTo = readUuid(j, "connectedTo");
    read(j, "anchor", c.anchor);
    read(j, "connectedAnchor", c.connectedAnchor);
    read(j, "axis", c.axis);
    read(j, "limitAngle", c.limitAngle);
    read(j, "minAngle", c.minAngle);
    read(j, "maxAngle", c.maxAngle);
    read(j, "motorSpeed", c.motorSpeed);
    read(j, "motorTorque", c.motorTorque);
    read(j, "friction", c.friction);
    read(j, "minDistance", c.minDistance);
    read(j, "maxDistance", c.maxDistance);
    read(j, "spring", c.spring);
    read(j, "breakForce", c.breakForce);
    read(j, "collideConnected", c.collideConnected);
}

void write(json& j, const CameraZoneComponent& c) {
    j["size"] = vec(c.size);
    j["priority"] = c.priority;
    j["blendTime"] = number(c.blendTime);
    j["mode"] = cameraModeKey(c.mode);
    j["framing"] = writeFraming(c.framing);
    j["fixedPosition"] = vec(c.fixedPosition);
    json rail = json::array();
    for (const glm::vec3& p : c.railPoints) {
        rail.push_back(vec(p));
    }
    j["railPoints"] = std::move(rail);
    if (c.scriptOnly) {
        j["scriptOnly"] = true;
    }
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
    if (const auto it = j.find("railPoints"); it != j.end() && it->is_array()) {
        c.railPoints.clear();
        for (const json& point : *it) {
            glm::vec3 p{0.0f};
            if (point.is_array() && point.size() >= 3) {
                p = {point[0].get<float>(), point[1].get<float>(), point[2].get<float>()};
            }
            c.railPoints.push_back(p);
        }
    } else if (j.contains("railStart") || j.contains("railEnd")) {
        // Cenas de antes das curvas: o segmento vira um trilho de dois pontos.
        glm::vec3 start = c.railPoints.front();
        glm::vec3 end = c.railPoints.back();
        read(j, "railStart", start);
        read(j, "railEnd", end);
        c.railPoints = {start, end};
    }
    read(j, "scriptOnly", c.scriptOnly);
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
    if (has("animator") && boolField(components["animator"], "followCharacter", true) &&
        boolField(components["animator"], "faceMovement", true) && has("transform")) {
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
                {"friction", number(floatField(old, "friction", 0.6f))},
                {"restitution", number(floatField(old, "restitution", 0.0f))},
            };
        } else {
            // Em 2D a profundidade era infinita; em 3D vale a do objeto (1 unidade local,
            // como a malha de cubo).
            components["boxCollider"] = {
                {"size", vec(glm::vec3(size.x, 1.0f, size.y))},
                {"offset", vec(glm::vec3(offset.x, 0.0f, offset.y))},
                {"friction", number(floatField(old, "friction", 0.6f))},
                {"restitution", number(floatField(old, "restitution", 0.0f))},
            };
        }
        components.erase("boxCollider2D");
    }
    if (has("circleCollider2D")) {
        const json& old = components["circleCollider2D"];
        const glm::vec2 offset = jsonVec2(old, "offset", glm::vec2(0.0f));
        components["sphereCollider"] = {
            {"radius", number(floatField(old, "radius", 0.5f))},
            {"offset", vec(glm::vec3(offset.x, 0.0f, offset.y))},
            {"friction", number(floatField(old, "friction", 0.6f))},
            {"restitution", number(floatField(old, "restitution", 0.0f))},
        };
        components.erase("circleCollider2D");
    }
    if (has("rigidBody2D")) {
        json body = components["rigidBody2D"];
        body["lockRotation"] = boolField(body, "fixedRotation", false);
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
json writeGrading(const ColorGrading& g) {
    return {
        {"temperature", number(g.temperature)},
        {"tint", number(g.tint)},
        {"contrast", number(g.contrast)},
        {"saturation", number(g.saturation)},
        {"shadows", vec(g.shadows)},
        {"midtones", vec(g.midtones)},
        {"highlights", vec(g.highlights)},
        {"lut", g.lut},
        {"lutStrength", number(g.lutStrength)},
    };
}

json writeDepthOfField(const DepthOfField& d) {
    json layers = json::object();
    for (DepthLayer layer : kAllDepthLayers) {
        layers[depthLayerKey(layer)] = number(d.blurOf(layer));
    }
    return {
        {"enabled", d.enabled},
        {"focusDistance", number(d.focusDistance)},
        {"focusRange", number(d.focusRange)},
        {"nearBlur", number(d.nearBlur)},
        {"farBlur", number(d.farBlur)},
        {"layerBlur", layers},
    };
}

void readDepthOfField(const json& j, DepthOfField& d) {
    read(j, "enabled", d.enabled);
    read(j, "focusDistance", d.focusDistance);
    read(j, "focusRange", d.focusRange);
    read(j, "nearBlur", d.nearBlur);
    read(j, "farBlur", d.farBlur);
    if (const auto it = j.find("layerBlur"); it != j.end() && it->is_object()) {
        for (DepthLayer layer : kAllDepthLayers) {
            read(*it, depthLayerKey(layer), d.blurOf(layer));
        }
    }
}

json writeAudioEnvironment(const AudioEnvironment& a) {
    json layers = json::object();
    for (DepthLayer layer : kAllDepthLayers) {
        const AudioLayerEffect& effect = a.layer(layer);
        layers[depthLayerKey(layer)] = {
            {"volume", number(effect.volume)}, {"lowpass", number(effect.lowpass)}, {"reverb", number(effect.reverb)}};
    }
    return {{"outdoor", writeReverb(a.outdoor)}, {"layers", layers}};
}

void readAudioEnvironment(const json& j, AudioEnvironment& a) {
    if (const auto it = j.find("outdoor"); it != j.end() && it->is_object()) {
        readReverb(*it, a.outdoor);
    }
    if (const auto it = j.find("layers"); it != j.end() && it->is_object()) {
        for (DepthLayer layer : kAllDepthLayers) {
            if (const auto l = it->find(depthLayerKey(layer)); l != it->end() && l->is_object()) {
                AudioLayerEffect& effect = a.layer(layer);
                read(*l, "volume", effect.volume);
                read(*l, "lowpass", effect.lowpass);
                read(*l, "reverb", effect.reverb);
            }
        }
    }
}

void readGrading(const json& j, ColorGrading& g) {
    read(j, "temperature", g.temperature);
    read(j, "tint", g.tint);
    read(j, "contrast", g.contrast);
    read(j, "saturation", g.saturation);
    read(j, "shadows", g.shadows);
    read(j, "midtones", g.midtones);
    read(j, "highlights", g.highlights);
    read(j, "lut", g.lut);
    read(j, "lutStrength", g.lutStrength);
}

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
        {"skyImage", e.skyImage},
        {"skyImageRotation", number(e.skyImageRotation)},
        {"skyImageIntensity", number(e.skyImageIntensity)},
        {"reflectionIntensity", number(e.reflectionIntensity)},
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
        {"antialiasing", antialiasingKey(e.antialiasing)},
        {"colorGrading", writeGrading(e.grading)},
        {"depthOfField", writeDepthOfField(e.depthOfField)},
        {"audio", writeAudioEnvironment(e.audio)},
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
    read(j, "skyImage", e.skyImage);
    read(j, "skyImageRotation", e.skyImageRotation);
    read(j, "skyImageIntensity", e.skyImageIntensity);
    read(j, "reflectionIntensity", e.reflectionIntensity);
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
    if (const auto it = j.find("antialiasing"); it != j.end()) {
        if (it->is_boolean()) {
            e.antialiasing = it->get<bool>() ? Antialiasing::Fxaa : Antialiasing::None; // formato antigo
        } else if (it->is_string()) {
            e.antialiasing = parseAntialiasing(it->get<std::string>()).value_or(Antialiasing::Fxaa);
        }
    }
    if (const auto it = j.find("colorGrading"); it != j.end() && it->is_object()) {
        readGrading(*it, e.grading);
    }
    if (const auto it = j.find("audio"); it != j.end() && it->is_object()) {
        readAudioEnvironment(*it, e.audio);
    }
    if (const auto it = j.find("depthOfField"); it != j.end() && it->is_object()) {
        readDepthOfField(*it, e.depthOfField);
    }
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
    if (const auto* link = registry.try_get<PrefabLinkComponent>(handle)) {
        json prefab = {{"source", link->source.toString()}};
        if (link->isRoot()) {
            prefab["path"] = link->path;
        }
        if (!link->overrides.empty()) {
            prefab["overrides"] = link->overrides;
        }
        entity["prefab"] = std::move(prefab);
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
    if (const auto p = item.find("prefab"); p != item.end() && p->is_object()) {
        PrefabLinkComponent link;
        read(*p, "path", link.path);
        link.source = readUuid(*p, "source");
        if (const auto o = p->find("overrides"); o != p->end() && o->is_array()) {
            for (const json& key : *o) {
                if (key.is_string()) {
                    link.overrides.push_back(key.get<std::string>());
                }
            }
        }
        if (!link.source.isNull()) {
            entity.add<PrefabLinkComponent>(std::move(link));
        }
    }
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
        {"gameMode", writeGameMode(scene.gameMode())},
        {"entities", std::move(entities)},
    };
    return root.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) + "\n";
}

bool SceneSerializer::fromString(Scene& scene, std::string_view text, std::string* error) {
    json root = json::parse(text, nullptr, false);
    if (root.is_discarded() || !root.is_object()) {
        return fail(error, "O arquivo não é um JSON válido");
    }
    if (stringField(root, "format") != kFormatName) {
        return fail(error, "O arquivo não é uma cena da IziEngine");
    }
    const int version = intField(root, "version", 0);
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
        if (const auto it = root.find("gameMode"); it != root.end() && it->is_object()) {
            readGameMode(*it, loaded.gameMode()); // cenas antigas não têm: fica o padrão (Automático)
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
        // Pais que não existem ou em ciclo (arquivo editado à mão): a entidade vira raiz.
        loaded.repairHierarchy();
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
    return root.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) + "\n";
}

namespace {
// Cria as entidades do texto com UUIDs novos. `sources` recebe, para cada entidade criada,
// o id que ela tinha no texto.
std::vector<Entity> instantiateEntities(Scene& scene, std::string_view text, std::string* error,
                                        std::vector<std::pair<Entity, UUID>>* sources);
} // namespace

std::vector<Entity> SceneSerializer::instantiate(Scene& scene, std::string_view text,
                                                 std::string* error) {
    return instantiateEntities(scene, text, error, nullptr);
}

namespace {
std::vector<Entity> instantiateEntities(Scene& scene, std::string_view text, std::string* error,
                                        std::vector<std::pair<Entity, UUID>>* sources) {
    using Serializer = SceneSerializer;
    constexpr const char* kPrefabFormatName = Serializer::kPrefabFormatName;
    std::vector<Entity> roots;
    json root = json::parse(text, nullptr, false);
    if (root.is_discarded() || !root.is_object() ||
        stringField(root, "format") != kPrefabFormatName) {
        fail(error, "O conteúdo não é um prefab da IziEngine");
        return roots;
    }
    const auto items = root.find("entities");
    if (items == root.end() || !items->is_array()) {
        fail(error, "O prefab não tem entidades");
        return roots;
    }
    if (intField(root, "version", 1) < 2) {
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
            if (sources) {
                sources->emplace_back(entity, readUuid(item, "id"));
            }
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
            if (auto* joint = entity.tryGet<JointComponent>()) {
                if (const auto it = remap.find(joint->connectedTo); it != remap.end()) {
                    joint->connectedTo = it->second;
                }
            }
            if (auto* controller = entity.tryGet<ControllerComponent>()) {
                if (const auto it = remap.find(controller->pawn); it != remap.end()) {
                    controller->pawn = it->second;
                }
            }
        }
        // Prefab com ciclo de pais (editado à mão): quem perdeu o pai vira raiz.
        for (entt::entity handle : scene.repairHierarchy()) {
            roots.push_back(scene.wrap(handle));
        }
    } catch (const json::exception& e) {
        fail(error, std::string("Erro ao ler o prefab: ") + e.what());
    }
    return roots;
}
} // namespace

// ---------------------------------------------------------------------------
// Prefabs ligados
// ---------------------------------------------------------------------------
namespace {

using OverrideSet = std::set<std::string>;

template <class... T>
void normalizeComponents(const json& in, json& out, TypeList<T...>) {
    (
        [&] {
            if (const auto it = in.find(T::kKey); it != in.end() && it->is_object()) {
                T component{};
                read(*it, component);
                json j = json::object();
                write(j, component);
                out[T::kKey] = std::move(j);
            }
        }(),
        ...);
}

// Componentes lidos e gravados de novo: mesmos campos e números que os da cena (um
// prefab antigo, sem um campo novo, não parece "alterado" por isso).
json normalized(const json& components) {
    json out = json::object();
    if (components.is_object()) {
        normalizeComponents(components, out, SerializableComponents{});
    }
    return out;
}

template <class... T>
void applyComponent(Entity entity, std::string_view key, const json* value, TypeList<T...>) {
    (
        [&] {
            if (key != T::kKey) {
                return;
            }
            if (value) {
                T component{};
                read(*value, component);
                entity.add<T>(std::move(component));
            } else if (entity.has<T>()) {
                entity.remove<T>();
            }
        }(),
        ...);
}

const json& emptyObject() {
    static const json empty = json::object();
    return empty;
}

std::set<std::string> unionKeys(const json& a, const json& b) {
    std::set<std::string> keys;
    for (auto it = a.begin(); it != a.end(); ++it) {
        keys.insert(it.key());
    }
    for (auto it = b.begin(); it != b.end(); ++it) {
        keys.insert(it.key());
    }
    return keys;
}

const json* field(const json& object, const std::string& key) {
    const auto it = object.find(key);
    return it != object.end() ? &*it : nullptr;
}

bool objectOrMissing(const json* value) {
    return value == nullptr || value->is_object();
}

// Campos em que a instância difere do prefab (objetos são comparados campo a campo:
// "script.properties.vidas").
void recordObject(const json& base, const json& instance, const std::string& prefix, OverrideSet& out) {
    for (const std::string& key : unionKeys(base, instance)) {
        const json* b = field(base, key);
        const json* i = field(instance, key);
        const std::string path = prefix + "." + key;
        if (objectOrMissing(b) && objectOrMissing(i)) {
            recordObject(b ? *b : emptyObject(), i ? *i : emptyObject(), path, out);
        } else if (!b || !i || *b != *i) {
            out.insert(path);
        }
    }
}

// O prefab, com os campos alterados na instância por cima.
json mergeObject(const json& prefab, const json& instance, const std::string& prefix, const OverrideSet& overrides) {
    json result = prefab;
    for (const std::string& key : unionKeys(prefab, instance)) {
        const json* p = field(prefab, key);
        const json* i = field(instance, key);
        const std::string path = prefix + "." + key;
        if (objectOrMissing(p) && objectOrMissing(i)) {
            json merged = mergeObject(p ? *p : emptyObject(), i ? *i : emptyObject(), path, overrides);
            if (p || !merged.empty()) {
                result[key] = std::move(merged);
            }
        } else if (overrides.contains(path)) {
            if (i) {
                result[key] = *i;
            } else {
                result.erase(key);
            }
        }
    }
    return result;
}

struct PrefabFile {
    std::vector<json> entities;                   // na ordem do arquivo (pais antes dos filhos)
    std::unordered_map<UUID, std::size_t> index;  // id -> posição
    std::unordered_map<UUID, UUID> parent;        // id -> pai (nulo na raiz)
};

bool parsePrefab(std::string_view text, PrefabFile& out, std::string* error) {
    json root = json::parse(text, nullptr, false);
    if (root.is_discarded() || !root.is_object() ||
        stringField(root, "format") != SceneSerializer::kPrefabFormatName) {
        return fail(error, "O conteúdo não é um prefab da IziEngine");
    }
    auto items = root.find("entities");
    if (items == root.end() || !items->is_array()) {
        return fail(error, "O prefab não tem entidades");
    }
    if (intField(root, "version", 1) < 2) {
        migrateEntitiesV1(*items);
    }
    for (json& item : *items) {
        if (!item.is_object()) {
            continue;
        }
        const UUID id = readUuid(item, "id");
        if (id.isNull() || out.index.contains(id)) {
            continue;
        }
        out.index[id] = out.entities.size();
        out.parent[id] = readUuid(item, "parent");
        out.entities.push_back(std::move(item));
    }
    if (out.entities.empty()) {
        return fail(error, "O prefab não tem entidades");
    }
    return true;
}

// Entidades do arquivo dentro da árvore de `root` (ela inclusa), na ordem do arquivo.
std::vector<UUID> prefabSubtree(const PrefabFile& file, UUID root) {
    std::vector<UUID> out;
    for (const json& item : file.entities) {
        const UUID id = readUuid(item, "id");
        UUID walk = id;
        for (int depth = 0; depth < 256 && !walk.isNull(); ++depth) {
            if (walk == root) {
                out.push_back(id);
                break;
            }
            const auto it = file.parent.find(walk);
            walk = it != file.parent.end() ? it->second : UUID::null();
        }
    }
    return out;
}

// Entidades da instância: a raiz e os descendentes ligados (não entra o que foi
// acrescentado na cena nem outra instância posta como filha).
void collectMembers(Scene& scene, entt::entity handle, std::vector<entt::entity>& out) {
    out.push_back(handle);
    for (const entt::entity child : scene.childrenOf(handle)) {
        const auto* link = scene.registry().try_get<PrefabLinkComponent>(child);
        if (link && !link->isRoot()) {
            collectMembers(scene, child, out);
        }
    }
}

struct Instance {
    std::vector<entt::entity> members;
    std::unordered_map<UUID, entt::entity> bySource; // id no prefab -> entidade
    std::unordered_map<UUID, UUID> toSource;         // id na cena -> id no prefab
    std::unordered_map<UUID, UUID> toScene;          // id no prefab -> id na cena
};

Instance gatherInstance(Scene& scene, entt::entity root) {
    Instance instance;
    collectMembers(scene, root, instance.members);
    const entt::registry& registry = scene.registry();
    for (const entt::entity handle : instance.members) {
        const auto& link = registry.get<PrefabLinkComponent>(handle);
        const UUID id = registry.get<IdComponent>(handle).id;
        instance.bySource[link.source] = handle;
        instance.toSource[id] = link.source;
        instance.toScene[link.source] = id;
    }
    return instance;
}

// Referências entre entidades guardadas nos componentes (alvo da câmera, junta).
void translateReferences(json& components, const std::unordered_map<UUID, UUID>& map) {
    const auto translate = [&](const char* component, const char* field) {
        const auto it = components.find(component);
        if (it == components.end() || !it->is_object()) {
            return;
        }
        if (const auto found = map.find(readUuid(*it, field)); found != map.end()) {
            (*it)[field] = found->second.toString();
        }
    };
    translate("camera", "target");
    translate("joint", "connectedTo");
    translate("controller", "pawn");
}

json instanceComponents(const entt::registry& registry, entt::entity handle, const Instance& instance) {
    json components = json::object();
    writeComponents(components, registry, handle, SerializableComponents{});
    translateReferences(components, instance.toSource);
    return components;
}

json prefabComponents(const json& item) {
    const auto it = item.find("components");
    return normalized(it != item.end() ? *it : emptyObject());
}

// A raiz fica onde a instância foi posta: posição e rotação nunca vêm do prefab.
OverrideSet overridesOf(const PrefabLinkComponent& link, bool isRoot) {
    OverrideSet set(link.overrides.begin(), link.overrides.end());
    if (isRoot) {
        set.insert("transform.position");
        set.insert("transform.rotation");
    }
    return set;
}

void storeOverrides(PrefabLinkComponent& link, OverrideSet set, bool isRoot) {
    if (isRoot) {
        set.erase("transform.position");
        set.erase("transform.rotation");
    }
    link.overrides.assign(set.begin(), set.end());
}

// Acha no arquivo a entidade que corresponde à raiz da instância. Um prefab salvo de
// novo a partir de outra entidade tem outra raiz: com uma raiz só, é ela.
std::optional<UUID> prefabRootFor(const PrefabFile& file, PrefabLinkComponent& link) {
    if (file.index.contains(link.source)) {
        return link.source;
    }
    std::optional<UUID> only;
    for (const auto& [id, parent] : file.parent) {
        if (parent.isNull() || !file.index.contains(parent)) {
            if (only) {
                return std::nullopt;
            }
            only = id;
        }
    }
    if (only) {
        link.source = *only;
    }
    return only;
}

} // namespace

std::vector<Entity> SceneSerializer::instantiatePrefab(Scene& scene, std::string_view text, const std::string& path,
                                                       std::string* error) {
    std::vector<std::pair<Entity, UUID>> sources;
    std::vector<Entity> roots = instantiateEntities(scene, text, error, &sources);
    for (auto& [entity, source] : sources) {
        PrefabLinkComponent link;
        link.source = source;
        if (std::find(roots.begin(), roots.end(), entity) != roots.end()) {
            link.path = path;
        }
        entity.add<PrefabLinkComponent>(std::move(link));
    }
    return roots;
}

std::string SceneSerializer::makePrefab(Scene& scene, Entity root, const std::string& path) {
    entt::registry& registry = scene.registry();
    std::vector<entt::entity> subtree;
    for (const entt::entity handle : scene.entities()) {
        if (handle == root.handle() || scene.isAncestor(root.handle(), handle)) {
            subtree.push_back(handle);
        }
    }
    // Continua a mesma instância só se já era deste prefab: os ids de origem se mantêm e
    // as outras instâncias acompanham. Senão, é um prefab novo: os ids são os da cena.
    const auto* rootLink = registry.try_get<PrefabLinkComponent>(root.handle());
    const bool samePrefab = rootLink && rootLink->path == path;
    std::unordered_map<UUID, UUID> toSource;
    for (const entt::entity handle : subtree) {
        const UUID id = registry.get<IdComponent>(handle).id;
        const auto* link = registry.try_get<PrefabLinkComponent>(handle);
        const bool keep = samePrefab && link && (handle == root.handle() || !link->isRoot());
        toSource[id] = keep ? link->source : id;
    }
    json entities = json::array();
    for (const entt::entity handle : subtree) {
        const UUID id = registry.get<IdComponent>(handle).id;
        json components = json::object();
        writeComponents(components, registry, handle, SerializableComponents{});
        translateReferences(components, toSource);
        json item = {
            {"id", toSource[id].toString()},
            {"name", registry.get<NameComponent>(handle).name},
            {"components", std::move(components)},
        };
        if (handle != root.handle()) {
            if (const auto* parent = registry.try_get<ParentComponent>(handle)) {
                const auto it = toSource.find(parent->parent);
                item["parent"] = (it != toSource.end() ? it->second : parent->parent).toString();
            }
        }
        entities.push_back(std::move(item));
        // A entidade passa a ser (ou continua) a instância, sem alterações próprias.
        PrefabLinkComponent link;
        link.source = toSource[id];
        if (handle == root.handle()) {
            link.path = path;
        }
        registry.emplace_or_replace<PrefabLinkComponent>(handle, std::move(link));
    }
    const json file = {
        {"format", kPrefabFormatName},
        {"version", kFormatVersion},
        {"entities", std::move(entities)},
    };
    return file.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) + "\n";
}

void SceneSerializer::recordPrefabOverrides(Scene& scene, Entity root, std::string_view base) {
    auto* rootLink = root ? root.tryGet<PrefabLinkComponent>() : nullptr;
    PrefabFile file;
    if (!rootLink || !rootLink->isRoot() || !parsePrefab(base, file, nullptr)) {
        return;
    }
    PrefabLinkComponent probe = *rootLink;
    const std::optional<UUID> prefabRoot = prefabRootFor(file, probe);
    if (!prefabRoot) {
        return;
    }
    entt::registry& registry = scene.registry();
    const Instance instance = gatherInstance(scene, root.handle());
    OverrideSet rootSet = overridesOf(*rootLink, true);
    for (const UUID source : prefabSubtree(file, *prefabRoot)) {
        const json& item = file.entities[file.index.at(source)];
        const bool isRoot = source == *prefabRoot;
        const auto it = instance.bySource.find(isRoot ? rootLink->source : source);
        if (it == instance.bySource.end()) {
            rootSet.insert("-#" + source.toString()); // filho apagado na instância
            continue;
        }
        auto& link = registry.get<PrefabLinkComponent>(it->second);
        OverrideSet set = isRoot ? rootSet : overridesOf(link, false);
        std::string name = "Entidade";
        read(item, "name", name);
        if (registry.get<NameComponent>(it->second).name != name) {
            set.insert("name");
        }
        const json theirs = prefabComponents(item);
        const json mine = instanceComponents(registry, it->second, instance);
        for (const std::string& key : unionKeys(theirs, mine)) {
            const json* b = field(theirs, key);
            const json* m = field(mine, key);
            if (b && !m) {
                set.insert("-" + key);
            } else if (!b && m) {
                set.insert("+" + key);
            } else if (!set.contains("+" + key) && !set.contains("-" + key)) {
                recordObject(*b, *m, key, set);
            }
        }
        if (isRoot) {
            rootSet = std::move(set);
        } else {
            storeOverrides(link, std::move(set), false);
        }
    }
    storeOverrides(registry.get<PrefabLinkComponent>(root.handle()), std::move(rootSet), true);
}

bool SceneSerializer::syncPrefab(Scene& scene, Entity root, std::string_view text, std::string* error) {
    auto* rootLink = root ? root.tryGet<PrefabLinkComponent>() : nullptr;
    if (!rootLink || !rootLink->isRoot()) {
        return fail(error, "A entidade não é uma instância de prefab");
    }
    PrefabFile file;
    if (!parsePrefab(text, file, error)) {
        return false;
    }
    entt::registry& registry = scene.registry();
    Instance instance = gatherInstance(scene, root.handle());
    const UUID oldRootSource = rootLink->source;
    const std::optional<UUID> prefabRoot = prefabRootFor(file, *rootLink);
    if (!prefabRoot) {
        return fail(error, "O prefab tem várias raízes e nenhuma corresponde à instância");
    }
    if (oldRootSource != *prefabRoot) {
        instance.bySource.erase(oldRootSource);
        instance.bySource[*prefabRoot] = root.handle();
        instance.toSource[root.id()] = *prefabRoot;
        instance.toScene.erase(oldRootSource);
        instance.toScene[*prefabRoot] = root.id();
    }
    const OverrideSet rootSet = overridesOf(*rootLink, true);
    bool changed = false;
    const std::vector<UUID> wanted = prefabSubtree(file, *prefabRoot);
    std::vector<std::pair<Entity, const json*>> merge;
    for (const UUID source : wanted) {
        const json& item = file.entities[file.index.at(source)];
        if (const auto it = instance.bySource.find(source); it != instance.bySource.end()) {
            merge.emplace_back(scene.wrap(it->second), &item);
            continue;
        }
        if (rootSet.contains("-#" + source.toString())) {
            continue; // apagado de propósito nesta instância
        }
        const auto parent = instance.bySource.find(file.parent[source]);
        if (parent == instance.bySource.end()) {
            continue; // o pai foi apagado na instância: o filho também fica de fora
        }
        UUID ignored;
        Entity created = readEntity(scene, item, UUID(), &ignored);
        created.remove<PrefabLinkComponent>();
        PrefabLinkComponent link;
        link.source = source;
        created.add<PrefabLinkComponent>(std::move(link));
        scene.setParent(created, scene.wrap(parent->second), false);
        instance.bySource[source] = created.handle();
        instance.toSource[created.id()] = source;
        instance.toScene[source] = created.id();
        instance.members.push_back(created.handle());
        merge.emplace_back(created, &item);
        changed = true;
    }
    // Entidades que o prefab não tem mais.
    std::vector<Entity> removed;
    for (const entt::entity handle : instance.members) {
        const UUID source = registry.get<PrefabLinkComponent>(handle).source;
        if (handle != root.handle() && std::find(wanted.begin(), wanted.end(), source) == wanted.end()) {
            removed.push_back(scene.wrap(handle));
        }
    }
    for (const auto& [entity, item] : merge) {
        const bool isRoot = entity == root;
        PrefabLinkComponent& link = entity.get<PrefabLinkComponent>();
        const OverrideSet set = isRoot ? rootSet : overridesOf(link, false);
        std::string name = "Entidade";
        read(*item, "name", name);
        if (!set.contains("name") && entity.name() != name) {
            entity.name() = name;
            changed = true;
        }
        json prefab = prefabComponents(*item);
        translateReferences(prefab, instance.toScene);
        json mine = json::object();
        writeComponents(mine, registry, entity.handle(), SerializableComponents{});
        for (const std::string& key : unionKeys(prefab, mine)) {
            const json* p = field(prefab, key);
            const json* m = field(mine, key);
            if (set.contains("+" + key) || set.contains("-" + key)) {
                continue; // acrescentado ou removido na instância
            }
            if (!p) {
                applyComponent(entity, key, nullptr, SerializableComponents{});
                changed = true;
                continue;
            }
            json result = m ? mergeObject(*p, *m, key, set) : *p;
            if (!m || result != *m) {
                applyComponent(entity, key, &result, SerializableComponents{});
                changed = true;
            }
        }
    }
    for (Entity entity : removed) {
        if (entity.valid()) {
            scene.destroyEntity(entity);
            changed = true;
        }
    }
    return changed;
}

bool SceneSerializer::revertPrefab(Scene& scene, Entity root, std::string_view text, std::string* error) {
    if (!root || !root.has<PrefabLinkComponent>()) {
        return fail(error, "A entidade não é uma instância de prefab");
    }
    const Instance instance = gatherInstance(scene, root.handle());
    for (const entt::entity handle : instance.members) {
        scene.registry().get<PrefabLinkComponent>(handle).overrides.clear();
    }
    return syncPrefab(scene, root, text, error);
}

void SceneSerializer::unlinkPrefab(Scene& scene, Entity root) {
    if (!root || !root.has<PrefabLinkComponent>()) {
        return;
    }
    const Instance instance = gatherInstance(scene, root.handle());
    for (const entt::entity handle : instance.members) {
        scene.registry().remove<PrefabLinkComponent>(handle);
    }
}

int SceneSerializer::syncPrefabsFromDisk(Scene& scene, const std::filesystem::path& root) {
    std::map<std::string, std::optional<std::string>> files;
    int changed = 0;
    for (Entity instance : prefabInstances(scene)) {
        if (!instance) {
            continue; // instância aninhada que sumiu com a sincronização de outra
        }
        const std::string path = instance.get<PrefabLinkComponent>().path;
        auto it = files.find(path);
        if (it == files.end()) {
            it = files.emplace(path, loadText(root / text::toPath(path))).first;
        }
        if (it->second && syncPrefab(scene, instance, *it->second)) {
            ++changed;
        }
    }
    return changed;
}

std::vector<Entity> SceneSerializer::prefabInstances(Scene& scene, std::string_view path) {
    std::vector<Entity> out;
    for (const entt::entity handle : scene.entities()) {
        const auto* link = scene.registry().try_get<PrefabLinkComponent>(handle);
        if (link && link->isRoot() && (path.empty() || link->path == path)) {
            out.push_back(scene.wrap(handle));
        }
    }
    return out;
}

Entity SceneSerializer::prefabRoot(Scene& scene, Entity entity) {
    for (int depth = 0; entity && depth < 256; ++depth) {
        const auto* link = entity.tryGet<PrefabLinkComponent>();
        if (!link) {
            return {};
        }
        if (link->isRoot()) {
            return entity;
        }
        entity = scene.wrap(scene.parentOf(entity.handle()));
    }
    return {};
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
