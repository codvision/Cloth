#include "izi/physics/PhysicsWorld.h"

#include "izi/core/Log.h"
#include "izi/scene/Scene.h"

// A Jolt só aparece aqui. As definições JPH_* vêm do alvo Jolt (CMake).
#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayerInterfaceTable.h>
#include <Jolt/Physics/Collision/BroadPhase/ObjectVsBroadPhaseLayerFilterTable.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/ObjectLayerPairFilterTable.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Constraints/DistanceConstraint.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/PointConstraint.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>

#include <glm/geometric.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <mutex>
#include <set>
#include <unordered_map>
#include <vector>

namespace izi {

namespace {

// Camadas de objeto: o personagem é um "CharacterVirtual" (consultas de colisão, sem
// corpo); o corpo interno dele (CHARACTER) só existe para os dinâmicos baterem nele.
namespace Layers {
constexpr JPH::ObjectLayer kStatic = 0;
constexpr JPH::ObjectLayer kMoving = 1;    // dinâmicos e cinemáticos
constexpr JPH::ObjectLayer kCharacter = 2;
constexpr JPH::uint kCount = 3;
} // namespace Layers

namespace BroadLayers {
constexpr JPH::BroadPhaseLayer kNonMoving{0};
constexpr JPH::BroadPhaseLayer kMoving{1};
constexpr JPH::uint kCount = 2;
} // namespace BroadLayers

constexpr float kMinExtent = 0.005f; // caixas mais finas que isso viram isso
constexpr float kMaxExtent = 1.0e4f;  // e maiores que isso (10 km) viram isso
constexpr float kMaxWorld = 1.0e6f;   // posições além disso: a Jolt perde precisão e trava

// Valores de arquivo ou script podem ser NaN ou enormes: a Jolt para com eles (assert ou
// inércia infinita). Tudo que vai para ela passa por aqui.
float sane(float value, float low, float high, float fallback) {
    return std::isfinite(value) ? std::clamp(value, low, high) : fallback;
}
glm::vec3 sane(const glm::vec3& v, float low, float high, float fallback) {
    return {sane(v.x, low, high, fallback), sane(v.y, low, high, fallback), sane(v.z, low, high, fallback)};
}

JPH::Vec3 toJ(const glm::vec3& v) {
    return {v.x, v.y, v.z};
}
JPH::RVec3 toJR(const glm::vec3& v) {
    return JPH::RVec3(v.x, v.y, v.z);
}
JPH::Quat toJ(const glm::quat& q) {
    return JPH::Quat(q.x, q.y, q.z, q.w).Normalized();
}
glm::vec3 toGlm(JPH::Vec3Arg v) {
    return {v.GetX(), v.GetY(), v.GetZ()};
}
#ifdef JPH_DOUBLE_PRECISION
glm::vec3 toGlm(JPH::RVec3Arg v) {
    return {static_cast<float>(v.GetX()), static_cast<float>(v.GetY()), static_cast<float>(v.GetZ())};
}
#endif
glm::quat toGlm(JPH::QuatArg q) {
    return glm::quat(q.GetW(), q.GetX(), q.GetY(), q.GetZ());
}

JPH::uint64 toUserData(entt::entity e) {
    return static_cast<JPH::uint64>(entt::to_integral(e)) + 1u;
}
entt::entity fromUserData(JPH::uint64 data) {
    return data == 0 ? entt::entity{entt::null} : static_cast<entt::entity>(static_cast<entt::id_type>(data - 1u));
}

// Inicialização global da Jolt: uma vez por processo (a Factory e os tipos registrados
// valem para todos os mundos).
void initJolt() {
    static std::once_flag once;
    std::call_once(once, [] {
        JPH::RegisterDefaultAllocator();
        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
    });
}

// Pose de uma matriz do mundo: posição, rotação e escala (sem cisalhamento).
struct Pose {
    glm::vec3 position{0.0f};
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 scale{1.0f};
};

Pose poseOf(const glm::mat4& world) {
    Pose pose;
    pose.position = glm::vec3(world[3]);
    glm::vec3 axes[3] = {glm::vec3(world[0]), glm::vec3(world[1]), glm::vec3(world[2])};
    for (int i = 0; i < 3; ++i) {
        pose.scale[i] = glm::length(axes[i]);
        if (pose.scale[i] > 1e-8f) {
            axes[i] /= pose.scale[i];
        }
    }
    if (glm::dot(glm::cross(axes[0], axes[1]), axes[2]) < 0.0f) {
        axes[0] = -axes[0]; // espelhado: a física usa só o tamanho
    }
    pose.rotation = glm::normalize(glm::quat_cast(glm::mat3(axes[0], axes[1], axes[2])));
    if (!std::isfinite(pose.rotation.x + pose.rotation.y + pose.rotation.z + pose.rotation.w)) {
        pose.rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    }
    pose.position = sane(pose.position, -kMaxWorld, kMaxWorld, 0.0f);
    pose.scale = sane(pose.scale, 0.0f, kMaxExtent, 1.0f);
    return pose;
}

bool samePose(const Pose& a, const Pose& b) {
    return glm::distance(a.position, b.position) < 1e-5f && std::abs(glm::dot(a.rotation, b.rotation)) > 1.0f - 1e-7f;
}

struct BodyRecord {
    JPH::BodyID body;
    std::vector<float> signature; // muda = recria o corpo
    BodyType type = BodyType::Static;
    Pose pose;                       // estáticos/cinemáticos: última pose aplicada
    glm::vec3 writtenPosition{0.0f}; // dinâmicos: o que foi escrito na transformação
    glm::vec3 writtenRotation{0.0f}; // graus
    std::uint64_t seen = 0;
};

struct JointRecord {
    JPH::Ref<JPH::TwoBodyConstraint> constraint;
    std::vector<float> signature; // muda = recria a junta
    JPH::BodyID bodyA;
    JPH::BodyID bodyB; // inválido = mundo
    entt::entity entityA = entt::null;
    entt::entity entityB = entt::null;
    JointType type = JointType::Hinge;
    glm::vec3 worldAnchorB{0.0f}; // corda presa no mundo
    std::uint64_t seen = 0;
};

struct CharacterRecord {
    JPH::Ref<JPH::CharacterVirtual> character;
    std::vector<float> signature;
};

// Consultas (raio, personagem) que ignoram os corpos internos dos personagens.
class WorldOnlyLayerFilter final : public JPH::ObjectLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer layer) const override { return layer != Layers::kCharacter; }
};

// Consultas da câmera: só o cenário parado.
class StaticOnlyLayerFilter final : public JPH::ObjectLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer layer) const override { return layer == Layers::kStatic; }
};

// Consultas de gatilho: só o que se move (corpos e personagens).
class MovingLayerFilter final : public JPH::ObjectLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer layer) const override { return layer != Layers::kStatic; }
};

using EntityPair = std::pair<entt::entity, entt::entity>;

EntityPair orderedPair(entt::entity a, entt::entity b) {
    return entt::to_integral(a) < entt::to_integral(b) ? EntityPair{a, b} : EntityPair{b, a};
}

// Contatos entre corpos relatados pela Jolt neste passo (novos e que continuam). Os
// corpos internos dos personagens ficam de fora: os contatos deles vêm do próprio
// personagem. O sistema de tarefas é de uma thread só; o mutex é só por garantia.
class ContactRecorder final : public JPH::ContactListener {
public:
    // Corpos presos por uma junta não batem um no outro (tábuas vizinhas de uma ponte se
    // encostam na dobradiça).
    JPH::ValidateResult OnContactValidate(const JPH::Body& a, const JPH::Body& b, JPH::RVec3Arg,
                                          const JPH::CollideShapeResult&) override {
        if (ignored.empty()) {
            return JPH::ValidateResult::AcceptAllContactsForThisBodyPair;
        }
        const EntityPair pair = orderedPair(fromUserData(a.GetUserData()), fromUserData(b.GetUserData()));
        return ignored.contains(pair) ? JPH::ValidateResult::RejectAllContactsForThisBodyPair
                                      : JPH::ValidateResult::AcceptAllContactsForThisBodyPair;
    }

    void OnContactAdded(const JPH::Body& a, const JPH::Body& b, const JPH::ContactManifold&,
                        JPH::ContactSettings&) override {
        record(a, b);
    }
    void OnContactPersisted(const JPH::Body& a, const JPH::Body& b, const JPH::ContactManifold&,
                            JPH::ContactSettings&) override {
        record(a, b);
    }

    std::vector<EntityPair> take() {
        const std::lock_guard lock(mutex_);
        return std::exchange(pairs_, {});
    }

private:
    void record(const JPH::Body& a, const JPH::Body& b) {
        if (a.GetObjectLayer() == Layers::kCharacter || b.GetObjectLayer() == Layers::kCharacter) {
            return;
        }
        const entt::entity ea = fromUserData(a.GetUserData());
        const entt::entity eb = fromUserData(b.GetUserData());
        if (ea == entt::null || eb == entt::null || ea == eb) {
            return;
        }
        const std::lock_guard lock(mutex_);
        pairs_.push_back(orderedPair(ea, eb));
    }

public:
    std::multiset<EntityPair> ignored; // duas juntas podem prender o mesmo par

private:
    std::mutex mutex_;
    std::vector<EntityPair> pairs_;
};

} // namespace

const char* jointTypeKey(JointType type) {
    switch (type) {
    case JointType::Hinge: return "hinge";
    case JointType::Fixed: return "fixed";
    case JointType::Distance: return "distance";
    case JointType::Point: return "point";
    }
    return "hinge";
}

const char* jointTypeLabel(JointType type) {
    switch (type) {
    case JointType::Hinge: return "Dobradiça";
    case JointType::Fixed: return "Solda";
    case JointType::Distance: return "Corda";
    case JointType::Point: return "Bola";
    }
    return "Dobradiça";
}

const char* bodyTypeKey(BodyType type) {
    switch (type) {
    case BodyType::Static: return "static";
    case BodyType::Dynamic: return "dynamic";
    case BodyType::Kinematic: return "kinematic";
    }
    return "dynamic";
}

const char* bodyTypeLabel(BodyType type) {
    switch (type) {
    case BodyType::Static: return "Estático";
    case BodyType::Dynamic: return "Dinâmico";
    case BodyType::Kinematic: return "Cinemático";
    }
    return "Dinâmico";
}

struct PhysicsWorld::Impl {
    PhysicsSettings settings;
    JPH::BroadPhaseLayerInterfaceTable broadPhaseLayers{Layers::kCount, BroadLayers::kCount};
    JPH::ObjectLayerPairFilterTable layerPairs{Layers::kCount};
    std::unique_ptr<JPH::ObjectVsBroadPhaseLayerFilterTable> objectVsBroadPhase;
    std::unique_ptr<JPH::TempAllocatorImpl> temp;
    std::unique_ptr<JPH::JobSystemSingleThreaded> jobs;
    std::unique_ptr<JPH::PhysicsSystem> system;
    // Depois do system: são destruídos antes dele. As juntas antes dos corpos.
    std::unordered_map<entt::entity, BodyRecord> bodies;
    std::unordered_map<entt::entity, JointRecord> joints;
    std::unordered_map<entt::entity, CharacterRecord> characters;
    std::uint64_t frame = 0;
    bool optimized = false;
    WorldOnlyLayerFilter worldOnly;
    MovingLayerFilter movingOnly;
    ContactRecorder contacts;
    std::vector<EntityPair> characterContacts; // deste passo (moveCharacter)
    std::vector<EntityPair> touching;          // resultado do último step()

    // Um corpo que se move está parado (dormindo), ou é cenário: o contato dele não muda.
    bool resting(entt::entity e) const {
        const auto it = bodies.find(e);
        if (it == bodies.end()) {
            return false; // sumiu ou é personagem: o contato tem de ser relatado de novo
        }
        return it->second.type == BodyType::Static || !system->GetBodyInterfaceNoLock().IsActive(it->second.body);
    }

    JPH::BodyInterface& bodyInterface() { return system->GetBodyInterface(); }

    void destroy(JointRecord& record) {
        if (record.constraint != nullptr) {
            system->RemoveConstraint(record.constraint);
            record.constraint = nullptr;
            // Corpos parados não percebem que ficaram soltos.
            for (const JPH::BodyID& body : {record.bodyA, record.bodyB}) {
                if (!body.IsInvalid()) {
                    bodyInterface().ActivateBody(body);
                }
            }
            if (record.entityA != entt::null && record.entityB != entt::null) {
                const auto it = contacts.ignored.find(orderedPair(record.entityA, record.entityB));
                if (it != contacts.ignored.end()) {
                    contacts.ignored.erase(it);
                }
            }
        }
    }

    void destroy(BodyRecord& record) {
        if (!record.body.IsInvalid()) {
            // As juntas guardam ponteiros para o corpo: saem antes dele.
            for (auto& [e, joint] : joints) {
                if (joint.constraint != nullptr && (joint.bodyA == record.body || joint.bodyB == record.body)) {
                    destroy(joint);
                }
            }
            bodyInterface().RemoveBody(record.body);
            bodyInterface().DestroyBody(record.body);
        }
        record.body = JPH::BodyID();
    }

    // Descrição de tudo o que exige recriar o corpo se mudar.
    static std::vector<float> signatureOf(const RigidBodyComponent* rb, const BoxColliderComponent* box,
                                          const SphereColliderComponent* sphere, const CapsuleColliderComponent* capsule,
                                          const glm::vec3& scale) {
        std::vector<float> s;
        s.reserve(40);
        s.push_back(rb ? static_cast<float>(rb->type) : -1.0f);
        if (rb) {
            s.insert(s.end(), {rb->mass, rb->gravityScale, rb->linearDamping, rb->angularDamping,
                               rb->lockRotation ? 1.0f : 0.0f, rb->lockDepth ? 1.0f : 0.0f, rb->bullet ? 1.0f : 0.0f});
        }
        s.insert(s.end(), {scale.x, scale.y, scale.z});
        if (box) {
            s.insert(s.end(), {1.0f, box->size.x, box->size.y, box->size.z, box->offset.x, box->offset.y,
                               box->offset.z, box->friction, box->restitution});
        }
        if (sphere) {
            s.insert(s.end(), {2.0f, sphere->radius, sphere->offset.x, sphere->offset.y, sphere->offset.z,
                               sphere->friction, sphere->restitution});
        }
        if (capsule) {
            s.insert(s.end(), {3.0f, capsule->radius, capsule->height, capsule->offset.x, capsule->offset.y,
                               capsule->offset.z, capsule->friction, capsule->restitution});
        }
        for (float& v : s) {
            v = std::round(v * 1e4f) / 1e4f; // ruído de float não recria corpos
        }
        return s;
    }

    // Cápsula em pé (Z). A da Jolt é deitada em Y: gira 90° em X.
    static JPH::RefConst<JPH::Shape> uprightCapsule(float radius, float height) {
        radius = sane(radius, kMinExtent, kMaxExtent, kMinExtent);
        height = sane(height, 0.0f, kMaxExtent, 0.0f);
        const float halfCylinder = height * 0.5f - radius;
        if (halfCylinder <= 1e-3f) {
            return new JPH::SphereShape(radius);
        }
        JPH::RotatedTranslatedShapeSettings rotated(JPH::Vec3::sZero(),
                                                     JPH::Quat::sRotation(JPH::Vec3::sAxisX(), JPH::JPH_PI * 0.5f),
                                                     new JPH::CapsuleShape(halfCylinder, radius));
        return rotated.Create().Get();
    }

    static JPH::RefConst<JPH::Shape> buildShape(const Pose& pose, const BoxColliderComponent* box,
                                                const SphereColliderComponent* sphere,
                                                const CapsuleColliderComponent* capsule, float& friction,
                                                float& restitution) {
        struct Part {
            JPH::RefConst<JPH::Shape> shape;
            glm::vec3 offset;
        };
        std::vector<Part> parts;
        const glm::vec3 scale = glm::abs(pose.scale);
        float frictionSum = 0.0f;
        float restitutionMax = 0.0f;
        if (box) {
            const glm::vec3 half = sane(glm::abs(box->size * scale) * 0.5f, kMinExtent, kMaxExtent, kMinExtent);
            const float convex = std::min(JPH::cDefaultConvexRadius, std::min({half.x, half.y, half.z}) * 0.5f);
            parts.push_back({new JPH::BoxShape(toJ(half), convex), sane(box->offset * scale, -kMaxExtent, kMaxExtent, 0.0f)});
            frictionSum += box->friction;
            restitutionMax = std::max(restitutionMax, box->restitution);
        }
        if (sphere) {
            const float radius =
                sane(std::abs(sphere->radius) * std::max({scale.x, scale.y, scale.z}), kMinExtent, kMaxExtent, kMinExtent);
            parts.push_back({new JPH::SphereShape(radius), sane(sphere->offset * scale, -kMaxExtent, kMaxExtent, 0.0f)});
            frictionSum += sphere->friction;
            restitutionMax = std::max(restitutionMax, sphere->restitution);
        }
        if (capsule) {
            parts.push_back({uprightCapsule(std::abs(capsule->radius) * std::max(scale.x, scale.y),
                                            std::abs(capsule->height) * scale.z),
                             sane(capsule->offset * scale, -kMaxExtent, kMaxExtent, 0.0f)});
            frictionSum += capsule->friction;
            restitutionMax = std::max(restitutionMax, capsule->restitution);
        }
        friction = sane(frictionSum / static_cast<float>(std::max<std::size_t>(parts.size(), 1)), 0.0f, 10.0f, 0.6f);
        restitution = sane(restitutionMax, 0.0f, 1.0f, 0.0f);
        if (parts.size() == 1 && glm::dot(parts[0].offset, parts[0].offset) < 1e-10f) {
            return parts[0].shape;
        }
        JPH::StaticCompoundShapeSettings compound;
        for (const Part& part : parts) {
            compound.AddShape(toJ(part.offset), JPH::Quat::sIdentity(), part.shape);
        }
        const JPH::ShapeSettings::ShapeResult result = compound.Create();
        if (result.HasError()) {
            log::warn("Física: forma composta inválida ({})", result.GetError().c_str());
            return parts[0].shape;
        }
        return result.Get();
    }

    JPH::BodyID createBody(entt::entity e, const Pose& pose, const RigidBodyComponent* rb,
                           const BoxColliderComponent* box, const SphereColliderComponent* sphere,
                           const CapsuleColliderComponent* capsule) {
        const BodyType type = rb ? rb->type : BodyType::Static;
        float friction = 0.6f;
        float restitution = 0.0f;
        const JPH::RefConst<JPH::Shape> shape = buildShape(pose, box, sphere, capsule, friction, restitution);
        const JPH::EMotionType motion = type == BodyType::Dynamic     ? JPH::EMotionType::Dynamic
                                        : type == BodyType::Kinematic ? JPH::EMotionType::Kinematic
                                                                      : JPH::EMotionType::Static;
        JPH::BodyCreationSettings bodySettings(shape, toJR(pose.position), toJ(pose.rotation), motion,
                                           type == BodyType::Static ? Layers::kStatic : Layers::kMoving);
        bodySettings.mUserData = toUserData(e);
        bodySettings.mFriction = friction;
        bodySettings.mRestitution = restitution;
        if (rb && type == BodyType::Dynamic) {
            bodySettings.mGravityFactor = sane(rb->gravityScale, -100.0f, 100.0f, 1.0f);
            bodySettings.mLinearDamping = sane(rb->linearDamping, 0.0f, 1.0f, 0.05f);
            bodySettings.mAngularDamping = sane(rb->angularDamping, 0.0f, 1.0f, 0.1f);
            // Designers pensam em kg, não em densidade.
            bodySettings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
            bodySettings.mMassPropertiesOverride.mMass = sane(rb->mass, 0.01f, 1.0e7f, 20.0f);
            bodySettings.mMotionQuality = rb->bullet ? JPH::EMotionQuality::LinearCast : JPH::EMotionQuality::Discrete;
            using D = JPH::EAllowedDOFs;
            D dofs = D::All;
            if (rb->lockDepth) {
                dofs = rb->lockRotation ? (D::TranslationX | D::TranslationZ)
                                        : (D::TranslationX | D::TranslationZ | D::RotationY);
            } else if (rb->lockRotation) {
                dofs = D::TranslationX | D::TranslationY | D::TranslationZ;
            }
            bodySettings.mAllowedDOFs = dofs;
        }
        if (type == BodyType::Kinematic) {
            bodySettings.mAllowSleeping = false;
        }
        return bodyInterface().CreateAndAddBody(bodySettings, type == BodyType::Static ? JPH::EActivation::DontActivate
                                                                                   : JPH::EActivation::Activate);
    }

    entt::entity bodyOwner(const Scene& scene, entt::entity e) const;
    void syncJoints(Scene& scene);
    void createJoint(Scene& scene, entt::entity e, const JointComponent& joint, JointRecord& record);
    void readJoints(Scene& scene, float dt);

    JPH::CharacterVirtual& characterFor(entt::entity e, const CharacterControllerComponent& controller,
                                        const CharacterCapsule& capsule, const glm::vec3& position) {
        CharacterRecord& record = characters[e];
        const float radius = sane(capsule.radius, 0.05f, 100.0f, 0.3f);
        const float height = std::max(sane(capsule.height, 0.0f, 400.0f, 1.7f), radius * 2.0f + 0.01f);
        const glm::vec3 offset = sane(capsule.offset, -100.0f, 100.0f, 0.0f);
        std::vector<float> signature{radius, height, offset.x, offset.y, offset.z};
        for (float& v : signature) {
            v = std::round(v * 1e4f) / 1e4f;
        }
        if (record.character == nullptr || record.signature != signature) {
            const glm::vec3 previous = record.character != nullptr ? toGlm(record.character->GetPosition())
                                                                   : sane(position, -kMaxWorld, kMaxWorld, 0.0f);
            record.character = nullptr; // remove o corpo interno antigo antes de criar outro

            const JPH::RefConst<JPH::Shape> shape = uprightCapsule(radius, height);
            JPH::Ref<JPH::CharacterVirtualSettings> characterSettings = new JPH::CharacterVirtualSettings();
            characterSettings->mUp = JPH::Vec3::sAxisZ();
            characterSettings->mShape = shape;
            characterSettings->mShapeOffset = toJ(offset);
            // Só contatos abaixo do centro da esfera de baixo sustentam o personagem.
            const float halfCylinder = height * 0.5f - radius;
            characterSettings->mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisZ(), -(offset.z - halfCylinder));
            characterSettings->mInnerBodyShape = shape;
            characterSettings->mInnerBodyLayer = Layers::kCharacter;
            characterSettings->mEnhancedInternalEdgeRemoval = true;
            record.character = new JPH::CharacterVirtual(characterSettings, toJR(previous), JPH::Quat::sIdentity(),
                                                         toUserData(e), system.get());
            record.signature = std::move(signature);
        }
        JPH::CharacterVirtual& character = *record.character;
        const float mass = sane(controller.mass, 1.0f, 1.0e6f, 70.0f);
        character.SetMaxSlopeAngle(glm::radians(sane(controller.maxSlope, 1.0f, 89.0f, 50.0f)));
        character.SetMass(mass);
        character.SetMaxStrength(mass * 6.0f);
        return character;
    }
};

// A Jolt precisa estar inicializada antes de qualquer membro do Impl (alocadores).
PhysicsWorld::PhysicsWorld(const PhysicsSettings& settings) : impl_((initJolt(), std::make_unique<Impl>())) {
    Impl& self = *impl_;
    self.settings = settings;

    self.broadPhaseLayers.MapObjectToBroadPhaseLayer(Layers::kStatic, BroadLayers::kNonMoving);
    self.broadPhaseLayers.MapObjectToBroadPhaseLayer(Layers::kMoving, BroadLayers::kMoving);
    self.broadPhaseLayers.MapObjectToBroadPhaseLayer(Layers::kCharacter, BroadLayers::kMoving);
    self.layerPairs.EnableCollision(Layers::kMoving, Layers::kStatic);
    self.layerPairs.EnableCollision(Layers::kMoving, Layers::kMoving);
    self.layerPairs.EnableCollision(Layers::kCharacter, Layers::kMoving);
    self.objectVsBroadPhase = std::make_unique<JPH::ObjectVsBroadPhaseLayerFilterTable>(
        self.broadPhaseLayers, BroadLayers::kCount, self.layerPairs, Layers::kCount);

    self.temp = std::make_unique<JPH::TempAllocatorImpl>(8 * 1024 * 1024);
    self.jobs = std::make_unique<JPH::JobSystemSingleThreaded>(JPH::cMaxPhysicsJobs);
    self.system = std::make_unique<JPH::PhysicsSystem>();
    self.system->Init(16384, 0, 16384, 8192, self.broadPhaseLayers, *self.objectVsBroadPhase, self.layerPairs);
    self.system->SetGravity(toJ(settings.gravity));
    self.system->SetContactListener(&self.contacts);
}

PhysicsWorld::~PhysicsWorld() {
    Impl& self = *impl_;
    self.system->SetContactListener(nullptr);
    self.characters.clear();
    for (auto& [e, record] : self.joints) {
        self.destroy(record);
    }
    self.joints.clear();
    for (auto& [e, record] : self.bodies) {
        self.destroy(record);
    }
    self.bodies.clear();
}

namespace {
JPH::BodyID dynamicBody(const std::unordered_map<entt::entity, BodyRecord>& bodies, entt::entity e) {
    const auto it = bodies.find(e);
    if (it == bodies.end() || it->second.type != BodyType::Dynamic) {
        return JPH::BodyID();
    }
    return it->second.body;
}
} // namespace

std::optional<glm::vec3> PhysicsWorld::velocity(entt::entity e) const {
    const JPH::BodyID body = dynamicBody(impl_->bodies, e);
    if (body.IsInvalid()) {
        return std::nullopt;
    }
    return toGlm(impl_->system->GetBodyInterface().GetLinearVelocity(body));
}

bool PhysicsWorld::setVelocity(entt::entity e, const glm::vec3& velocity) {
    const JPH::BodyID body = dynamicBody(impl_->bodies, e);
    if (body.IsInvalid()) {
        return false;
    }
    impl_->bodyInterface().SetLinearVelocity(body, toJ(sane(velocity, -1.0e4f, 1.0e4f, 0.0f))); // também acorda o corpo
    return true;
}

bool PhysicsWorld::applyImpulse(entt::entity e, const glm::vec3& impulse) {
    const JPH::BodyID body = dynamicBody(impl_->bodies, e);
    if (body.IsInvalid()) {
        return false;
    }
    impl_->bodyInterface().AddImpulse(body, toJ(sane(impulse, -1.0e9f, 1.0e9f, 0.0f)));
    return true;
}

const std::vector<std::pair<entt::entity, entt::entity>>& PhysicsWorld::touching() const {
    return impl_->touching;
}

std::vector<entt::entity> PhysicsWorld::overlapBox(const glm::vec3& center, const glm::quat& rotation,
                                                   const glm::vec3& halfExtents) const {
    const Impl& self = *impl_;
    const glm::vec3 half = sane(glm::abs(halfExtents), kMinExtent, kMaxExtent, kMinExtent);
    JPH::BoxShape box(toJ(half), std::min(JPH::cDefaultConvexRadius, std::min({half.x, half.y, half.z}) * 0.5f));
    box.SetEmbedded(); // na pilha: a contagem de referências não pode chegar a zero
    const glm::quat turn = std::isfinite(rotation.x + rotation.y + rotation.z + rotation.w) ? glm::normalize(rotation)
                                                                                         : glm::quat(1, 0, 0, 0);
    const JPH::RMat44 transform =
        JPH::RMat44::sRotationTranslation(toJ(turn), toJR(sane(center, -kMaxWorld, kMaxWorld, 0.0f)));
    JPH::CollideShapeSettings settings;
    settings.mBackFaceMode = JPH::EBackFaceMode::CollideWithBackFaces;
    JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> collector;
    self.system->GetNarrowPhaseQueryNoLock().CollideShape(&box, JPH::Vec3::sOne(), transform, settings,
                                                          JPH::RVec3::sZero(), collector, {}, self.movingOnly);
    std::vector<entt::entity> out;
    const JPH::BodyInterface& bodies = self.system->GetBodyInterfaceNoLock();
    for (const JPH::CollideShapeResult& hit : collector.mHits) {
        const entt::entity e = fromUserData(bodies.GetUserData(hit.mBodyID2));
        if (e != entt::null && std::find(out.begin(), out.end(), e) == out.end()) {
            out.push_back(e);
        }
    }
    return out;
}

std::size_t PhysicsWorld::bodyCount() const {
    return impl_->bodies.size() + impl_->characters.size();
}

std::size_t PhysicsWorld::jointCount() const {
    return static_cast<std::size_t>(std::count_if(impl_->joints.begin(), impl_->joints.end(),
                                                  [](const auto& entry) { return entry.second.constraint != nullptr; }));
}

void PhysicsWorld::setGravity(const glm::vec3& requested) {
    const glm::vec3 gravity = sane(requested, -1000.0f, 1000.0f, 0.0f);
    impl_->settings.gravity = gravity;
    impl_->system->SetGravity(toJ(gravity));
    // Corpos parados não percebem a gravidade nova sozinhos.
    for (auto& [e, record] : impl_->bodies) {
        if (record.type == BodyType::Dynamic) {
            impl_->bodyInterface().ActivateBody(record.body);
        }
    }
}

glm::vec3 PhysicsWorld::gravity() const {
    return impl_->settings.gravity;
}

// O corpo que a junta da entidade prende: o dela ou o do pai mais próximo que tenha um.
entt::entity PhysicsWorld::Impl::bodyOwner(const Scene& scene, entt::entity e) const {
    while (e != entt::null) {
        const auto it = bodies.find(e);
        if (it != bodies.end() && !it->second.body.IsInvalid()) {
            return e;
        }
        e = scene.parentOf(e);
    }
    return entt::null;
}

namespace {
// Assinatura do que exige recriar a junta (motor, atrito e força de quebra mudam ao vivo).
std::vector<float> jointSignature(const JointComponent& joint) {
    std::vector<float> s{static_cast<float>(joint.type),
                         joint.anchor.x,
                         joint.anchor.y,
                         joint.anchor.z,
                         joint.connectedAnchor.x,
                         joint.connectedAnchor.y,
                         joint.connectedAnchor.z,
                         joint.axis.x,
                         joint.axis.y,
                         joint.axis.z,
                         joint.limitAngle ? 1.0f : 0.0f,
                         joint.minAngle,
                         joint.maxAngle,
                         joint.minDistance,
                         joint.maxDistance,
                         joint.spring,
                         joint.collideConnected ? 1.0f : 0.0f};
    for (float& v : s) {
        v = std::round(v * 1e4f) / 1e4f;
    }
    return s;
}

// Ponto da junta no mundo, nas coordenadas de um dos corpos (o mundo tem a identidade).
glm::vec3 constraintPoint(const JPH::TwoBodyConstraint& constraint, bool first) {
    const JPH::Body& body = first ? *constraint.GetBody1() : *constraint.GetBody2();
    const JPH::Mat44 local = first ? constraint.GetConstraintToBody1Matrix() : constraint.GetConstraintToBody2Matrix();
    return toGlm(JPH::Vec3((body.GetCenterOfMassTransform() * local).GetTranslation()));
}
} // namespace

void PhysicsWorld::Impl::createJoint(Scene& scene, entt::entity e, const JointComponent& joint, JointRecord& record) {
    const glm::mat4 world = scene.worldMatrix(e, false);
    const glm::vec3 point = glm::vec3(world * glm::vec4(joint.anchor, 1.0f));
    const Pose pose = poseOf(world);

    // O outro lado (ou o mundo) é o corpo 1: o ângulo da dobradiça é o desta entidade.
    JPH::Ref<JPH::TwoBodyConstraintSettings> jointSettings;
    switch (joint.type) {
    case JointType::Hinge: {
        auto* hinge = new JPH::HingeConstraintSettings();
        hinge->mSpace = JPH::EConstraintSpace::WorldSpace;
        hinge->mPoint1 = hinge->mPoint2 = toJR(point);
        const glm::vec3 local = glm::length(joint.axis) > 1e-6f ? glm::normalize(joint.axis) : glm::vec3(0, 1, 0);
        const glm::vec3 axis = glm::normalize(pose.rotation * local);
        const glm::vec3 normal = glm::normalize(
            glm::cross(axis, std::abs(axis.z) < 0.9f ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(1.0f, 0.0f, 0.0f)));
        hinge->mHingeAxis1 = hinge->mHingeAxis2 = toJ(axis);
        hinge->mNormalAxis1 = hinge->mNormalAxis2 = toJ(normal);
        if (joint.limitAngle) {
            hinge->mLimitsMin = glm::radians(std::clamp(joint.minAngle, -180.0f, 0.0f));
            hinge->mLimitsMax = glm::radians(std::clamp(joint.maxAngle, 0.0f, 180.0f));
        }
        jointSettings = hinge;
        break;
    }
    case JointType::Fixed: {
        auto* fixed = new JPH::FixedConstraintSettings();
        fixed->mSpace = JPH::EConstraintSpace::WorldSpace;
        fixed->mPoint1 = fixed->mPoint2 = toJR(point);
        jointSettings = fixed;
        break;
    }
    case JointType::Point: {
        auto* ball = new JPH::PointConstraintSettings();
        ball->mSpace = JPH::EConstraintSpace::WorldSpace;
        ball->mPoint1 = ball->mPoint2 = toJR(point);
        jointSettings = ball;
        break;
    }
    case JointType::Distance: {
        glm::vec3 other = point + joint.connectedAnchor;
        if (!joint.connectedTo.isNull()) {
            if (const Entity connected = scene.findById(joint.connectedTo)) {
                other = glm::vec3(scene.worldMatrix(connected.handle(), false) * glm::vec4(joint.connectedAnchor, 1.0f));
            }
        }
        auto* rope = new JPH::DistanceConstraintSettings();
        rope->mSpace = JPH::EConstraintSpace::WorldSpace;
        rope->mPoint1 = toJR(other);
        rope->mPoint2 = toJR(point);
        const float initial = glm::distance(point, other);
        rope->mMaxDistance = joint.maxDistance > 0.0f ? joint.maxDistance : initial;
        rope->mMinDistance = std::clamp(joint.minDistance, 0.0f, rope->mMaxDistance);
        if (joint.spring > 0.0f) {
            rope->mLimitsSpringSettings.mFrequency = joint.spring;
            rope->mLimitsSpringSettings.mDamping = 0.3f;
        }
        record.worldAnchorB = other;
        jointSettings = rope;
        break;
    }
    }

    record.constraint = bodyInterface().CreateConstraint(jointSettings, record.bodyB, record.bodyA);
    if (record.constraint == nullptr) {
        return;
    }
    system->AddConstraint(record.constraint);
    for (const JPH::BodyID& body : {record.bodyA, record.bodyB}) {
        if (!body.IsInvalid()) {
            bodyInterface().ActivateBody(body);
        }
    }
    if (record.entityA != entt::null && record.entityB != entt::null) {
        contacts.ignored.insert(orderedPair(record.entityA, record.entityB));
    }
}

void PhysicsWorld::Impl::syncJoints(Scene& scene) {
    entt::registry& registry = scene.registry();
    for (auto [e, joint] : registry.view<JointComponent>().each()) {
        auto& state = registry.get_or_emplace<JointStateComponent>(e);
        JointRecord& record = joints[e];
        record.seen = frame;
        state.active = false;
        if (state.broken) {
            destroy(record);
            continue;
        }
        const entt::entity a = bodyOwner(scene, e);
        entt::entity b = entt::null;
        if (!joint.connectedTo.isNull()) {
            if (const Entity other = scene.findById(joint.connectedTo)) {
                b = bodyOwner(scene, other.handle());
            }
        }
        const auto moves = [this](entt::entity owner) {
            return owner != entt::null && bodies.at(owner).type == BodyType::Dynamic;
        };
        // Sem corpo, preso nele mesmo ou entre dois corpos que não se movem: não há o que prender.
        if (a == entt::null || a == b || (!moves(a) && !moves(b))) {
            destroy(record);
            continue;
        }
        const JPH::BodyID bodyA = bodies.at(a).body;
        const JPH::BodyID bodyB = b != entt::null ? bodies.at(b).body : JPH::BodyID();
        std::vector<float> signature = jointSignature(joint);
        if (record.constraint == nullptr || record.signature != signature || record.bodyA != bodyA ||
            record.bodyB != bodyB) {
            destroy(record);
            record.bodyA = bodyA;
            record.bodyB = bodyB;
            record.entityA = a;
            record.entityB = joint.collideConnected ? entt::null : b;
            record.type = joint.type;
            record.signature = std::move(signature);
            createJoint(scene, e, joint, record);
            if (record.constraint == nullptr) {
                continue;
            }
        }
        if (record.type == JointType::Hinge) {
            auto& hinge = static_cast<JPH::HingeConstraint&>(*record.constraint);
            hinge.SetMaxFrictionTorque(sane(joint.friction, 0.0f, 1.0e9f, 0.0f));
            const float torque = sane(joint.motorTorque, 0.0f, 1.0e9f, 0.0f);
            const float speed = sane(joint.motorSpeed, -1.0e5f, 1.0e5f, 0.0f);
            if (torque > 0.0f) {
                hinge.GetMotorSettings().SetTorqueLimit(torque);
                hinge.SetMotorState(JPH::EMotorState::Velocity);
                hinge.SetTargetAngularVelocity(glm::radians(speed));
                if (std::abs(speed) > 1e-4f) {
                    bodyInterface().ActivateBody(bodyA); // corpo parado não sente o motor
                }
            } else {
                hinge.SetMotorState(JPH::EMotorState::Off);
            }
        }
        state.active = true;
    }

    // Junta removida (ou a entidade): sai da física.
    for (auto it = joints.begin(); it != joints.end();) {
        if (!registry.valid(it->first) || it->second.seen != frame) {
            destroy(it->second);
            it = joints.erase(it);
        } else {
            ++it;
        }
    }
}

// Depois do passo: ângulo, distância e força de cada junta; as que passaram da força de
// quebra arrebentam (o script recebe onJointBreak).
void PhysicsWorld::Impl::readJoints(Scene& scene, float dt) {
    entt::registry& registry = scene.registry();
    const float solveDt = dt / static_cast<float>(std::clamp(settings.subSteps, 1, 8));
    for (auto& [e, record] : joints) {
        if (record.constraint == nullptr || !registry.valid(e)) {
            continue;
        }
        auto* state = registry.try_get<JointStateComponent>(e);
        const auto* joint = registry.try_get<JointComponent>(e);
        if (state == nullptr || joint == nullptr) {
            continue;
        }
        float impulse = 0.0f;
        switch (record.type) {
        case JointType::Hinge: {
            const auto& hinge = static_cast<const JPH::HingeConstraint&>(*record.constraint);
            impulse = hinge.GetTotalLambdaPosition().Length();
            state->angle = glm::degrees(hinge.GetCurrentAngle());
            break;
        }
        case JointType::Fixed:
            impulse = static_cast<const JPH::FixedConstraint&>(*record.constraint).GetTotalLambdaPosition().Length();
            break;
        case JointType::Point:
            impulse = static_cast<const JPH::PointConstraint&>(*record.constraint).GetTotalLambdaPosition().Length();
            break;
        case JointType::Distance:
            impulse = std::abs(static_cast<const JPH::DistanceConstraint&>(*record.constraint).GetTotalLambdaPosition());
            break;
        }
        state->otherPoint = constraintPoint(*record.constraint, true);
        state->point = constraintPoint(*record.constraint, false);
        state->distance = glm::distance(state->point, state->otherPoint);
        state->force = solveDt > 0.0f ? impulse / solveDt : 0.0f;
        if (joint->breakForce > 0.0f && state->force > joint->breakForce) {
            destroy(record);
            state->broken = true;
            state->active = false;
        }
    }
}

void PhysicsWorld::sync(Scene& scene, float dt) {
    Impl& self = *impl_;
    ++self.frame;
    entt::registry& registry = scene.registry();
    JPH::BodyInterface& bodies = self.bodyInterface();

    for (auto [e, transform] : registry.view<TransformComponent>(entt::exclude<CharacterControllerComponent>).each()) {
        const auto* box = registry.try_get<BoxColliderComponent>(e);
        const auto* sphere = registry.try_get<SphereColliderComponent>(e);
        const auto* capsule = registry.try_get<CapsuleColliderComponent>(e);
        if (!box && !sphere && !capsule) {
            continue;
        }
        const auto* rb = registry.try_get<RigidBodyComponent>(e);
        const BodyType type = rb ? rb->type : BodyType::Static;
        const Pose pose = poseOf(scene.worldMatrix(e, false));
        const std::vector<float> signature = Impl::signatureOf(rb, box, sphere, capsule, pose.scale);

        auto [it, inserted] = self.bodies.try_emplace(e);
        BodyRecord& record = it->second;
        record.seen = self.frame;
        if (inserted || record.signature != signature || record.body.IsInvalid()) {
            self.destroy(record);
            record.body = self.createBody(e, pose, rb, box, sphere, capsule);
            record.signature = signature;
            record.type = type;
            record.pose = pose;
            record.writtenPosition = transform.position;
            record.writtenRotation = transform.rotation;
            if (type != BodyType::Static && !registry.all_of<ParentComponent>(e)) {
                InterpolationComponent interpolation;
                interpolation.previous = interpolation.render = transform.position;
                interpolation.rotation = true;
                interpolation.previousRotation = interpolation.renderRotation = glm::quat(glm::radians(transform.rotation));
                registry.emplace_or_replace<InterpolationComponent>(e, interpolation);
            }
            continue;
        }

        switch (type) {
        case BodyType::Static:
            if (!samePose(pose, record.pose)) {
                bodies.SetPositionAndRotation(record.body, toJR(pose.position), toJ(pose.rotation),
                                              JPH::EActivation::DontActivate);
                record.pose = pose;
            }
            break;
        case BodyType::Kinematic:
            // Segue a transformação com velocidade: empurra o que estiver no caminho e
            // carrega o que estiver em cima.
            if (dt > 0.0f) {
                bodies.MoveKinematic(record.body, toJR(pose.position), toJ(pose.rotation), dt);
            } else {
                bodies.SetPositionAndRotation(record.body, toJR(pose.position), toJ(pose.rotation),
                                              JPH::EActivation::Activate);
            }
            record.pose = pose;
            break;
        case BodyType::Dynamic:
            // Alguém mexeu na entidade (inspetor, gizmo, script): teletransporta.
            if (glm::distance(transform.position, record.writtenPosition) > 1e-4f ||
                glm::distance(transform.rotation, record.writtenRotation) > 1e-3f) {
                bodies.SetPositionAndRotation(record.body, toJR(pose.position), toJ(pose.rotation),
                                              JPH::EActivation::Activate);
                bodies.SetLinearAndAngularVelocity(record.body, JPH::Vec3::sZero(), JPH::Vec3::sZero());
                record.writtenPosition = transform.position;
                record.writtenRotation = transform.rotation;
            }
            break;
        }
    }

    // O que não apareceu acima (entidade apagada, colisor removido) some.
    for (auto it = self.bodies.begin(); it != self.bodies.end();) {
        if (!registry.valid(it->first) || it->second.seen != self.frame) {
            self.destroy(it->second);
            it = self.bodies.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = self.characters.begin(); it != self.characters.end();) {
        if (!registry.valid(it->first) || !registry.all_of<CharacterControllerComponent>(it->first)) {
            it = self.characters.erase(it);
        } else {
            ++it;
        }
    }

    self.syncJoints(scene);

    if (!self.optimized && !self.bodies.empty()) {
        self.system->OptimizeBroadPhase(); // uma vez, com o cenário inteiro carregado
        self.optimized = true;
    }
}

void PhysicsWorld::step(Scene& scene, float dt) {
    Impl& self = *impl_;
    if (dt <= 0.0f) {
        return;
    }
    const JPH::EPhysicsUpdateError error =
        self.system->Update(dt, std::clamp(self.settings.subSteps, 1, 8), self.temp.get(), self.jobs.get());
    if (error != JPH::EPhysicsUpdateError::None) {
        log::warn("Física: passo com aviso ({}); aumente os limites se a cena for enorme",
                  static_cast<unsigned>(error));
    }

    // Contatos: os relatados agora, os dos personagens e os de corpos que dormiram
    // encostados (a Jolt deixa de relatar corpos parados).
    {
        std::set<EntityPair> now;
        for (const EntityPair& pair : self.contacts.take()) {
            now.insert(pair);
        }
        for (const EntityPair& pair : self.characterContacts) {
            now.insert(pair);
        }
        self.characterContacts.clear();
        for (const EntityPair& pair : self.touching) {
            if (!now.contains(pair) && self.resting(pair.first) && self.resting(pair.second)) {
                now.insert(pair);
            }
        }
        self.touching.assign(now.begin(), now.end());
    }

    self.readJoints(scene, dt);

    entt::registry& registry = scene.registry();
    const JPH::BodyInterface& bodies = self.system->GetBodyInterfaceNoLock();
    for (auto& [e, record] : self.bodies) {
        if (record.type != BodyType::Dynamic || !registry.valid(e) || !bodies.IsActive(record.body)) {
            continue;
        }
        auto& transform = registry.get<TransformComponent>(e);
        JPH::RVec3 jPosition;
        JPH::Quat jRotation;
        bodies.GetPositionAndRotation(record.body, jPosition, jRotation);
        const glm::vec3 position = toGlm(jPosition);
        const glm::quat rotation = toGlm(jRotation);
        const entt::entity parent = scene.parentOf(e);
        if (parent == entt::null) {
            transform.position = position;
            transform.setRotationNear(rotation);
        } else {
            // Filho de alguém: converte a pose do mundo para o espaço do pai.
            const glm::mat4 world = glm::translate(glm::mat4(1.0f), position) * glm::mat4_cast(rotation) *
                                    glm::scale(glm::mat4(1.0f), transform.scale);
            transform.setFromMatrix(glm::inverse(scene.worldMatrix(parent, false)) * world);
        }
        record.writtenPosition = transform.position;
        record.writtenRotation = transform.rotation;
    }
}

void PhysicsWorld::teleportCharacter(entt::entity e, const glm::vec3& position) {
    const auto it = impl_->characters.find(e);
    if (it != impl_->characters.end() && it->second.character != nullptr) {
        it->second.character->SetPosition(toJR(sane(position, -kMaxWorld, kMaxWorld, 0.0f)));
        it->second.character->SetLinearVelocity(JPH::Vec3::sZero());
    }
}

void PhysicsWorld::moveCharacter(entt::entity e, const CharacterControllerComponent& controller,
                                 CharacterStateComponent& state, glm::vec3& position, const CharacterCapsule& capsule,
                                 bool jumped, float dt) {
    Impl& self = *impl_;
    JPH::CharacterVirtual& character = self.characterFor(e, controller, capsule, position);
    if (glm::distance(toGlm(character.GetPosition()), position) > 1e-4f) {
        character.SetPosition(toJR(position)); // movido por fora (script, inspetor)
    }
    const bool wasGrounded = state.grounded;
    const float fallSpeed = -state.velocity.z;

    // Plataforma embaixo: o personagem vai junto (e herda o movimento ao pular).
    character.UpdateGroundVelocity();
    const glm::vec3 groundVelocity = wasGrounded ? toGlm(character.GetGroundVelocity()) : glm::vec3(0.0f);
    if (jumped && wasGrounded) {
        state.velocity.x += groundVelocity.x;
        state.velocity.y += groundVelocity.y;
        state.velocity.z += std::max(groundVelocity.z, 0.0f);
    }
    const bool onGround = wasGrounded && !jumped;
    glm::vec3 velocity = state.velocity;
    if (onGround) {
        velocity.z = 0.0f;
        velocity += groundVelocity;
    }
    velocity = sane(velocity, -1.0e4f, 1.0e4f, 0.0f); // velocidades de script podem ser NaN
    character.SetLinearVelocity(toJ(velocity));

    JPH::CharacterVirtual::ExtendedUpdateSettings update;
    update.mStickToFloorStepDown = onGround ? JPH::Vec3(0.0f, 0.0f, -0.5f) : JPH::Vec3::sZero();
    update.mWalkStairsStepUp = JPH::Vec3(0.0f, 0.0f, sane(controller.stepHeight, 0.0f, 10.0f, 0.35f));
    const JPH::Vec3 gravity(0.0f, 0.0f, -sane(controller.gravity, 0.0f, 1000.0f, 30.0f));
    // Consulta tudo menos personagens (o filtro de camada tira os corpos internos).
    character.ExtendedUpdate(dt, gravity, update, {}, self.worldOnly, {}, {}, *self.temp);

    // A Jolt não corta a velocidade pedida ao bater: a real vem do deslocamento.
    const glm::vec3 before = position;
    position = toGlm(character.GetPosition());
    const glm::vec3 actual = dt > 0.0f ? (position - before) / dt : velocity;
    const glm::vec3 ground = toGlm(character.GetGroundVelocity());
    const bool supported = character.GetGroundState() == JPH::CharacterBase::EGroundState::OnGround;
    // Subindo mais rápido que o chão: decolou (pulo), mesmo que o contato ainda apareça.
    const bool grounded = supported && (velocity.z - ground.z) < 0.1f;

    glm::vec3 own = state.velocity;
    // No chão: parede para o movimento (velocidade própria = deslocamento sem o do chão),
    // sem nunca passar do que foi pedido (degraus e "grudar no chão" não aceleram).
    const glm::vec2 carried = onGround ? glm::vec2(groundVelocity) : glm::vec2(0.0f);
    glm::vec2 horizontal = glm::vec2(actual) - carried;
    const float wanted = glm::length(glm::vec2(state.velocity));
    if (glm::length(horizontal) > wanted) {
        horizontal = wanted > 1e-5f ? glm::normalize(horizontal) * wanted : glm::vec2(0.0f);
    }
    own.x = horizontal.x;
    own.y = horizontal.y;
    if (grounded) {
        own.z = 0.0f;
        if (!wasGrounded) {
            ++state.landings;
            state.landingSpeed = std::max(fallSpeed, 0.0f);
        }
    } else if (own.z > 0.0f && actual.z < own.z * 0.5f) {
        own.z = std::max(actual.z, 0.0f); // bateu a cabeça
    }
    // O que o personagem tocou neste passo (chão, paredes, caixas, outros personagens).
    for (const JPH::CharacterVirtual::Contact& contact : character.GetActiveContacts()) {
        if (!contact.mHadCollision || contact.mIsSensorB) {
            continue;
        }
        const entt::entity other = fromUserData(contact.mUserData);
        if (other != entt::null && other != e) {
            self.characterContacts.push_back(orderedPair(e, other));
        }
    }

    state.velocity = own;
    state.grounded = grounded;
    state.groundNormal = grounded ? toGlm(character.GetGroundNormal()) : glm::vec3(0.0f, 0.0f, 1.0f);
    state.groundVelocity = grounded ? ground : glm::vec3(0.0f);
}

std::optional<float> PhysicsWorld::sphereCastStatic(const glm::vec3& from, const glm::vec3& to, float radius,
                                                    const std::function<bool(entt::entity)>& accept) const {
    const glm::vec3 delta = to - from;
    if (!std::isfinite(glm::dot(delta, delta)) || glm::dot(delta, delta) < 1e-8f ||
        !std::isfinite(from.x + from.y + from.z)) {
        return std::nullopt;
    }
    JPH::SphereShape sphere(sane(radius, 0.01f, kMaxExtent, 0.01f));
    sphere.SetEmbedded(); // na pilha: a contagem de referências não pode chegar a zero
    const JPH::RShapeCast cast = JPH::RShapeCast::sFromWorldTransform(
        &sphere, JPH::Vec3::sOne(), JPH::RMat44::sTranslation(toJR(from)), toJ(delta));
    JPH::ShapeCastSettings settings;
    settings.mBackFaceModeTriangles = JPH::EBackFaceMode::IgnoreBackFaces;
    settings.mBackFaceModeConvex = JPH::EBackFaceMode::IgnoreBackFaces;
    // Toques que já começam encostados (fração 0) ficam de fora: o personagem encostado
    // numa parede não deve puxar a câmera para dentro da cabeça dele.
    class Collector final : public JPH::CastShapeCollector {
    public:
        void AddHit(const JPH::ShapeCastResult& result) override {
            if (result.mFraction > 1e-4f && result.mFraction < best) {
                best = result.mFraction;
                UpdateEarlyOutFraction(best);
            }
        }
        float best = 1.0f;
        bool hit() const { return best < 1.0f; }
    } collector;
    class Accept final : public JPH::BodyFilter {
    public:
        explicit Accept(const std::function<bool(entt::entity)>& f) : filter(f) {}
        bool ShouldCollideLocked(const JPH::Body& body) const override {
            return !filter || filter(fromUserData(body.GetUserData()));
        }
        const std::function<bool(entt::entity)>& filter;
    } bodyFilter(accept);
    const StaticOnlyLayerFilter staticOnly;
    impl_->system->GetNarrowPhaseQueryNoLock().CastShape(cast, settings, JPH::RVec3::sZero(), collector, {},
                                                        staticOnly, bodyFilter);
    if (!collector.hit()) {
        return std::nullopt;
    }
    return collector.best;
}

std::optional<PhysicsWorld::RayHit> PhysicsWorld::raycast(const glm::vec3& from, const glm::vec3& to) const {
    const Impl& self = *impl_;
    if (!std::isfinite(from.x + from.y + from.z + to.x + to.y + to.z)) {
        return std::nullopt; // raio com NaN ou infinito (vindo de script)
    }
    const JPH::RRayCast ray{toJR(from), toJ(to - from)};
    JPH::RayCastResult result;
    const JPH::NarrowPhaseQuery& query = self.system->GetNarrowPhaseQueryNoLock();
    if (!query.CastRay(ray, result, {}, self.worldOnly)) {
        return std::nullopt;
    }
    RayHit hit;
    hit.fraction = result.mFraction;
    hit.point = from + (to - from) * result.mFraction;
    const JPH::BodyLockRead lock(self.system->GetBodyLockInterfaceNoLock(), result.mBodyID);
    if (lock.Succeeded()) {
        const JPH::Body& body = lock.GetBody();
        hit.entity = fromUserData(body.GetUserData());
        hit.normal = toGlm(body.GetWorldSpaceSurfaceNormal(result.mSubShapeID2, toJR(hit.point)));
    }
    return hit;
}

} // namespace izi
