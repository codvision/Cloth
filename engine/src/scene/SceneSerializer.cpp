#include "izi/scene/SceneSerializer.h"

#include "izi/scene/Components.h"
#include "izi/scene/Scene.h"

#include <nlohmann/json.hpp>

#include <algorithm>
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
    j["faceMovement"] = c.faceMovement;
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
    read(j, "faceMovement", c.faceMovement);
    read(j, "idleClip", c.idleClip);
    read(j, "runClip", c.runClip);
    read(j, "jumpClip", c.jumpClip);
    read(j, "fallClip", c.fallClip);
}

void write(json& j, const PointLightComponent& c) {
    j["color"] = vec(c.color);
    j["intensity"] = number(c.intensity);
    j["range"] = number(c.range);
}
void read(const json& j, PointLightComponent& c) {
    read(j, "color", c.color);
    read(j, "intensity", c.intensity);
    read(j, "range", c.range);
}

void write(json& j, const SpotLightComponent& c) {
    j["color"] = vec(c.color);
    j["intensity"] = number(c.intensity);
    j["range"] = number(c.range);
    j["innerAngle"] = number(c.innerAngle);
    j["outerAngle"] = number(c.outerAngle);
}
void read(const json& j, SpotLightComponent& c) {
    read(j, "color", c.color);
    read(j, "intensity", c.intensity);
    read(j, "range", c.range);
    read(j, "innerAngle", c.innerAngle);
    read(j, "outerAngle", c.outerAngle);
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

void write(json& j, const BoxCollider2DComponent& c) {
    j["size"] = vec(c.size);
    j["offset"] = vec(c.offset);
    j["friction"] = number(c.friction);
    j["restitution"] = number(c.restitution);
}
void read(const json& j, BoxCollider2DComponent& c) {
    read(j, "size", c.size);
    read(j, "offset", c.offset);
    read(j, "friction", c.friction);
    read(j, "restitution", c.restitution);
}

void write(json& j, const CircleCollider2DComponent& c) {
    j["radius"] = number(c.radius);
    j["offset"] = vec(c.offset);
    j["friction"] = number(c.friction);
    j["restitution"] = number(c.restitution);
}
void read(const json& j, CircleCollider2DComponent& c) {
    read(j, "radius", c.radius);
    read(j, "offset", c.offset);
    read(j, "friction", c.friction);
    read(j, "restitution", c.restitution);
}

void write(json& j, const RigidBody2DComponent& c) {
    j["type"] = bodyTypeKey(c.type);
    j["mass"] = number(c.mass);
    j["gravityScale"] = number(c.gravityScale);
    j["linearDamping"] = number(c.linearDamping);
    j["angularDamping"] = number(c.angularDamping);
    j["fixedRotation"] = c.fixedRotation;
    j["bullet"] = c.bullet;
}
void read(const json& j, RigidBody2DComponent& c) {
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
    read(j, "fixedRotation", c.fixedRotation);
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
    j["killY"] = number(c.killY);
    j["maxSlope"] = number(c.maxSlope);
    j["mass"] = number(c.mass);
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
    read(j, "killY", c.killY);
    read(j, "maxSlope", c.maxSlope);
    read(j, "mass", c.mass);
}

void write(json& j, const SideCameraComponent& c) {
    j["target"] = c.target.isNull() ? "" : c.target.toString();
    j["primary"] = c.primary;
    const SideCameraSettings& s = c.settings;
    j["settings"] = {
        {"distance", number(s.distance)},
        {"height", number(s.height)},
        {"lookAtHeight", number(s.lookAtHeight)},
        {"lookAhead", number(s.lookAhead)},
        {"followSharpness", number(s.followSharpness)},
        {"verticalSharpness", number(s.verticalSharpness)},
        {"lookAheadSharpness", number(s.lookAheadSharpness)},
        {"fovYDegrees", number(s.fovYDegrees)},
        {"nearZ", number(s.nearZ)},
        {"farZ", number(s.farZ)},
    };
}
void read(const json& j, SideCameraComponent& c) {
    c.target = readUuid(j, "target");
    read(j, "primary", c.primary);
    if (const auto it = j.find("settings"); it != j.end() && it->is_object()) {
        SideCameraSettings& s = c.settings;
        read(*it, "distance", s.distance);
        read(*it, "height", s.height);
        read(*it, "lookAtHeight", s.lookAtHeight);
        read(*it, "lookAhead", s.lookAhead);
        read(*it, "followSharpness", s.followSharpness);
        read(*it, "verticalSharpness", s.verticalSharpness);
        read(*it, "lookAheadSharpness", s.lookAheadSharpness);
        read(*it, "fovYDegrees", s.fovYDegrees);
        read(*it, "nearZ", s.nearZ);
        read(*it, "farZ", s.farZ);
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
        {"gameplayPlane", {{"z", number(scene.gameplayPlane().z)}}},
        {"environment", writeEnvironment(scene.environment())},
        {"physics", {{"gravity", vec(scene.physicsSettings().gravity)},
                     {"subSteps", scene.physicsSettings().subSteps}}},
        {"entities", std::move(entities)},
    };
    return root.dump(2) + "\n";
}

bool SceneSerializer::fromString(Scene& scene, std::string_view text, std::string* error) {
    const json root = json::parse(text, nullptr, false);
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
        Scene loaded;
        read(root, "name", loaded.name());
        if (const auto it = root.find("gameplayPlane"); it != root.end() && it->is_object()) {
            read(*it, "z", loaded.gameplayPlane().z);
        }
        if (const auto it = root.find("environment"); it != root.end() && it->is_object()) {
            readEnvironment(*it, loaded.environment());
        }
        if (const auto it = root.find("physics"); it != root.end() && it->is_object()) {
            read(*it, "gravity", loaded.physicsSettings().gravity);
            if (const auto steps = it->find("subSteps"); steps != it->end() && steps->is_number_integer()) {
                loaded.physicsSettings().subSteps = std::clamp(steps->get<int>(), 1, 16);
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
    const json root = json::parse(text, nullptr, false);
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
            if (auto* camera = entity.tryGet<SideCameraComponent>()) {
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
