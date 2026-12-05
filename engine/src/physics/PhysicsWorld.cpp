#include "izi/physics/PhysicsWorld.h"

#include "izi/core/Log.h"
#include "izi/scene/Scene.h"

#include <box2d/box2d.h>

#include <glm/geometric.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <unordered_map>
#include <vector>

namespace izi {

namespace {

// Categorias de colisão: o mover dos personagens consulta cenário e corpos dinâmicos,
// e o corpo cinemático de cada personagem só existe para os dinâmicos baterem nele.
constexpr std::uint64_t kWorldCategory = 1u << 0;     // estáticos e cinemáticos
constexpr std::uint64_t kDynamicCategory = 1u << 1;
constexpr std::uint64_t kCharacterCategory = 1u << 2;

constexpr float kMinExtent = 0.005f;   // caixas mais finas que isso viram isso
constexpr float kContactSkin = 0.03f;  // folga para detectar paredes e chão encostados
constexpr float kSnapDistance = 0.3f;  // gruda no chão ao descer rampas e degraus baixos
constexpr int kMaxPlanes = 16;

// b2Pos é b2Vec2 em precisão simples (o padrão) e double no modo de mundos grandes.
b2Pos toPos(glm::vec2 v) {
    return b2ToPos(b2Vec2{v.x, v.y});
}
glm::vec2 toGlm(b2Vec2 v) {
    return {v.x, v.y};
}
#if defined(BOX2D_DOUBLE_PRECISION)
glm::vec2 toGlm(b2Pos p) {
    return toGlm(b2ToVec2(p));
}
#endif
b2Vec2 toB2(glm::vec2 v) {
    return b2Vec2{v.x, v.y};
}

void* entityToUserData(entt::entity e) {
    return reinterpret_cast<void*>(static_cast<std::uintptr_t>(entt::to_integral(e)) + 1u);
}
entt::entity userDataToEntity(void* data) {
    const auto value = reinterpret_cast<std::uintptr_t>(data);
    return value == 0 ? entt::entity{entt::null}
                      : static_cast<entt::entity>(static_cast<entt::id_type>(value - 1u));
}

// Pose 2D de uma matriz do mundo: posição XY, ângulo em Z e escala XY.
struct Pose2D {
    glm::vec2 position{0.0f};
    float angle = 0.0f; // radianos
    glm::vec2 scale{1.0f};
};

Pose2D poseOf(const glm::mat4& world) {
    Pose2D pose;
    pose.position = {world[3].x, world[3].y};
    pose.angle = std::atan2(world[0].y, world[0].x);
    pose.scale = {glm::length(glm::vec3(world[0])), glm::length(glm::vec3(world[1]))};
    return pose;
}

float wrapAngle(float radians) {
    return std::remainder(radians, glm::two_pi<float>());
}

DepthLayer layerOf(const entt::registry& registry, entt::entity handle) {
    const auto* layer = registry.try_get<LayerComponent>(handle);
    return layer ? layer->layer : DepthLayer::Gameplay;
}

struct BodyRecord {
    b2BodyId body = b2_nullBodyId;
    std::vector<float> signature; // muda = recria o corpo
    BodyType type = BodyType::Static;
    bool character = false;
    Pose2D pose;                  // estáticos/cinemáticos: última pose aplicada
    glm::vec2 writtenPosition{0.0f}; // dinâmicos: o que foi escrito na transformação
    float writtenAngle = 0.0f;       // graus
    std::uint64_t seen = 0;
    // Personagens: o que está embaixo (plataformas que se movem carregam o personagem).
    b2BodyId ground = b2_nullBodyId;
    b2Vec2 groundLocal{0.0f, 0.0f}; // ponto de apoio no espaço do corpo
};

struct PlaneHit {
    b2CollisionPlane plane;
    b2ShapeId shape;
    glm::vec2 point; // no mundo
};

struct PlaneCollector {
    glm::vec2 origin{0.0f};
    std::vector<PlaneHit>* out = nullptr;
};

bool collectPlane(b2ShapeId shapeId, const b2PlaneResult* result, void* context) {
    auto& collector = *static_cast<PlaneCollector*>(context);
    if (!result->hit || collector.out->size() >= static_cast<std::size_t>(kMaxPlanes)) {
        return true;
    }
    PlaneHit hit;
    hit.plane = {result->plane, FLT_MAX, 0.0f, true};
    hit.shape = shapeId;
    hit.point = collector.origin + toGlm(result->point);
    collector.out->push_back(hit);
    return true;
}

} // namespace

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
    b2WorldId world = b2_nullWorldId;
    std::unordered_map<entt::entity, BodyRecord> bodies;
    std::uint64_t frame = 0;
    std::vector<PlaneHit> planes;

    b2QueryFilter moverFilter() const {
        b2QueryFilter filter = b2DefaultQueryFilter();
        filter.categoryBits = kCharacterCategory;
        filter.maskBits = kWorldCategory | kDynamicCategory;
        return filter;
    }

    void collide(glm::vec2 center, const b2Capsule& capsule, std::vector<PlaneHit>& out) const {
        out.clear();
        PlaneCollector collector{center, &out};
        b2World_CollideMover(world, toPos(center), &capsule, moverFilter(), collectPlane, &collector);
    }

    void destroy(BodyRecord& record) {
        if (b2Body_IsValid(record.body)) {
            b2DestroyBody(record.body);
        }
        record.body = b2_nullBodyId;
    }

    // Descrição de tudo o que exige recriar o corpo se mudar.
    static std::vector<float> signatureOf(const RigidBody2DComponent* rb, const BoxCollider2DComponent* box,
                                          const CircleCollider2DComponent* circle, glm::vec2 scale) {
        std::vector<float> s;
        s.reserve(24);
        s.push_back(rb ? static_cast<float>(rb->type) : -1.0f);
        if (rb) {
            s.insert(s.end(), {rb->mass, rb->gravityScale, rb->linearDamping, rb->angularDamping,
                               rb->fixedRotation ? 1.0f : 0.0f, rb->bullet ? 1.0f : 0.0f});
        }
        if (box) {
            s.insert(s.end(), {1.0f, box->size.x * scale.x, box->size.y * scale.y, box->offset.x * scale.x,
                               box->offset.y * scale.y, box->friction, box->restitution});
        }
        if (circle) {
            s.insert(s.end(), {2.0f, circle->radius * std::max(scale.x, scale.y), circle->offset.x * scale.x,
                               circle->offset.y * scale.y, circle->friction, circle->restitution});
        }
        for (float& v : s) {
            v = std::round(v * 1e4f) / 1e4f; // ruído de float não recria corpos
        }
        return s;
    }

    b2BodyId createBody(entt::entity e, const Pose2D& pose, const RigidBody2DComponent* rb,
                        const BoxCollider2DComponent* box, const CircleCollider2DComponent* circle) {
        const BodyType type = rb ? rb->type : BodyType::Static;
        b2BodyDef def = b2DefaultBodyDef();
        def.type = type == BodyType::Dynamic     ? b2_dynamicBody
                   : type == BodyType::Kinematic ? b2_kinematicBody
                                                 : b2_staticBody;
        def.position = toPos(pose.position);
        def.rotation = b2MakeRot(pose.angle);
        def.userData = entityToUserData(e);
        if (rb) {
            def.gravityScale = rb->gravityScale;
            def.linearDamping = std::max(rb->linearDamping, 0.0f);
            def.angularDamping = std::max(rb->angularDamping, 0.0f);
            def.motionLocks.angularZ = rb->fixedRotation;
            def.isBullet = rb->bullet;
            // Colisão contínua mais cedo que o padrão (0,5): caixas caindo rápido não afundam
            // no chão por um quadro. Jogos de câmera lateral têm poucos corpos: custa pouco.
            def.safetyFactor = 0.1f;
        }
        const b2BodyId body = b2CreateBody(world, &def);

        // Densidade a partir da massa desejada: designers pensam em kg, não em kg/m².
        float area = 0.0f;
        glm::vec2 half{0.0f};
        float radius = 0.0f;
        if (box) {
            half = glm::max(glm::abs(box->size * pose.scale) * 0.5f, glm::vec2(kMinExtent));
            area += 4.0f * half.x * half.y;
        }
        if (circle) {
            radius = std::max(std::abs(circle->radius) * std::max(pose.scale.x, pose.scale.y), kMinExtent);
            area += glm::pi<float>() * radius * radius;
        }
        const float density = (rb && type == BodyType::Dynamic && area > 0.0f) ? std::max(rb->mass, 0.01f) / area
                                                                                : 1.0f;
        auto shapeDef = [&](float friction, float restitution) {
            b2ShapeDef shape = b2DefaultShapeDef();
            shape.density = density;
            shape.material.friction = std::max(friction, 0.0f);
            shape.material.restitution = std::clamp(restitution, 0.0f, 1.0f);
            shape.filter.categoryBits = type == BodyType::Dynamic ? kDynamicCategory : kWorldCategory;
            shape.filter.maskBits = kWorldCategory | kDynamicCategory | kCharacterCategory;
            return shape;
        };
        if (box) {
            const b2ShapeDef shape = shapeDef(box->friction, box->restitution);
            const b2Polygon polygon =
                b2MakeOffsetBox(half.x, half.y, toB2(box->offset * pose.scale), b2Rot_identity);
            b2CreatePolygonShape(body, &shape, &polygon);
        }
        if (circle) {
            const b2ShapeDef shape = shapeDef(circle->friction, circle->restitution);
            const b2Circle disc{toB2(circle->offset * pose.scale), radius};
            b2CreateCircleShape(body, &shape, &disc);
        }
        return body;
    }

    BodyRecord& characterRecord(entt::entity e, glm::vec2 center, glm::vec2 halfSize) {
        BodyRecord& record = bodies[e];
        const std::vector<float> signature{-2.0f, halfSize.x, halfSize.y};
        if (!b2Body_IsValid(record.body) || record.signature != signature) {
            destroy(record);
            b2BodyDef def = b2DefaultBodyDef();
            def.type = b2_kinematicBody;
            def.position = toPos(center);
            def.userData = entityToUserData(e);
            record.body = b2CreateBody(world, &def);
            b2ShapeDef shape = b2DefaultShapeDef();
            shape.filter.categoryBits = kCharacterCategory;
            shape.filter.maskBits = kDynamicCategory;
            const float r = std::min(halfSize.x, halfSize.y);
            const b2Capsule capsule{{0.0f, -(halfSize.y - r)}, {0.0f, halfSize.y - r}, r * 0.95f};
            b2CreateCapsuleShape(record.body, &shape, &capsule);
            record.signature = signature;
            record.character = true;
        }
        record.seen = frame;
        return record;
    }
};

PhysicsWorld::PhysicsWorld(const PhysicsSettings& settings) : impl_(std::make_unique<Impl>()) {
    impl_->settings = settings;
    b2WorldDef def = b2DefaultWorldDef();
    def.gravity = toB2(settings.gravity);
    impl_->world = b2CreateWorld(&def);
}

PhysicsWorld::~PhysicsWorld() {
    if (b2World_IsValid(impl_->world)) {
        b2DestroyWorld(impl_->world);
    }
}

namespace {
b2BodyId dynamicBody(const std::unordered_map<entt::entity, BodyRecord>& bodies, entt::entity e) {
    const auto it = bodies.find(e);
    if (it == bodies.end() || it->second.character || it->second.type != BodyType::Dynamic ||
        !b2Body_IsValid(it->second.body)) {
        return b2_nullBodyId;
    }
    return it->second.body;
}
} // namespace

std::optional<glm::vec2> PhysicsWorld::velocity(entt::entity e) const {
    const b2BodyId body = dynamicBody(impl_->bodies, e);
    if (B2_IS_NULL(body)) {
        return std::nullopt;
    }
    const b2Vec2 v = b2Body_GetLinearVelocity(body);
    return glm::vec2{v.x, v.y};
}

bool PhysicsWorld::setVelocity(entt::entity e, glm::vec2 velocity) {
    const b2BodyId body = dynamicBody(impl_->bodies, e);
    if (B2_IS_NULL(body)) {
        return false;
    }
    b2Body_SetLinearVelocity(body, toB2(velocity));
    b2Body_SetAwake(body, true);
    return true;
}

bool PhysicsWorld::applyImpulse(entt::entity e, glm::vec2 impulse) {
    const b2BodyId body = dynamicBody(impl_->bodies, e);
    if (B2_IS_NULL(body)) {
        return false;
    }
    b2Body_ApplyLinearImpulseToCenter(body, toB2(impulse), true);
    return true;
}

std::size_t PhysicsWorld::bodyCount() const {
    return impl_->bodies.size();
}

void PhysicsWorld::setGravity(glm::vec2 gravity) {
    impl_->settings.gravity = gravity;
    b2World_SetGravity(impl_->world, toB2(gravity));
}

void PhysicsWorld::sync(Scene& scene, float dt) {
    Impl& self = *impl_;
    ++self.frame;
    entt::registry& registry = scene.registry();

    for (auto [e, transform] : registry.view<TransformComponent>(entt::exclude<CharacterControllerComponent>).each()) {
        const auto* box = registry.try_get<BoxCollider2DComponent>(e);
        const auto* circle = registry.try_get<CircleCollider2DComponent>(e);
        if ((!box && !circle) || layerOf(registry, e) != DepthLayer::Gameplay) {
            continue;
        }
        const auto* rb = registry.try_get<RigidBody2DComponent>(e);
        const BodyType type = rb ? rb->type : BodyType::Static;
        const Pose2D pose = poseOf(scene.worldMatrix(e, false));
        const std::vector<float> signature = Impl::signatureOf(rb, box, circle, pose.scale);

        auto [it, inserted] = self.bodies.try_emplace(e);
        BodyRecord& record = it->second;
        record.seen = self.frame;
        if (inserted || record.signature != signature || !b2Body_IsValid(record.body)) {
            self.destroy(record);
            record.body = self.createBody(e, pose, rb, box, circle);
            record.signature = signature;
            record.type = type;
            record.pose = pose;
            record.writtenPosition = glm::vec2(transform.position);
            record.writtenAngle = transform.rotation.z;
            if (type != BodyType::Static && !registry.all_of<ParentComponent>(e)) {
                InterpolationComponent interpolation;
                interpolation.previous = interpolation.render = transform.position;
                interpolation.rotation = true;
                interpolation.previousAngle = interpolation.renderAngle = transform.rotation.z;
                registry.emplace_or_replace<InterpolationComponent>(e, interpolation);
            }
            continue;
        }

        switch (type) {
        case BodyType::Static:
            if (glm::distance(pose.position, record.pose.position) > 1e-5f ||
                std::abs(wrapAngle(pose.angle - record.pose.angle)) > 1e-5f) {
                b2Body_SetTransform(record.body, toPos(pose.position), b2MakeRot(pose.angle));
                record.pose = pose;
            }
            break;
        case BodyType::Kinematic: {
            // Segue a transformação com velocidade: empurra o que estiver no caminho.
            const b2WorldTransform target{toPos(pose.position), b2MakeRot(pose.angle)};
            b2Body_SetTargetTransform(record.body, target, dt, true);
            record.pose = pose;
            break;
        }
        case BodyType::Dynamic:
            // Alguém mexeu na entidade (inspetor, gizmo durante o jogo): teletransporta.
            if (glm::distance(glm::vec2(transform.position), record.writtenPosition) > 1e-4f ||
                std::abs(transform.rotation.z - record.writtenAngle) > 1e-3f) {
                b2Body_SetTransform(record.body, toPos(pose.position), b2MakeRot(pose.angle));
                b2Body_SetLinearVelocity(record.body, b2Vec2_zero);
                b2Body_SetAngularVelocity(record.body, 0.0f);
                b2Body_SetAwake(record.body, true);
                record.writtenPosition = glm::vec2(transform.position);
                record.writtenAngle = transform.rotation.z;
            }
            break;
        }
    }

    // Personagens continuam se ainda existirem; o resto que não apareceu acima some.
    for (auto it = self.bodies.begin(); it != self.bodies.end();) {
        BodyRecord& record = it->second;
        const bool alive = registry.valid(it->first) &&
                           (record.character ? registry.all_of<CharacterControllerComponent>(it->first)
                                             : record.seen == self.frame);
        if (!alive) {
            self.destroy(record);
            it = self.bodies.erase(it);
        } else {
            ++it;
        }
    }
}

void PhysicsWorld::step(Scene& scene, float dt) {
    Impl& self = *impl_;
    b2World_Step(self.world, dt, std::clamp(self.settings.subSteps, 1, 16));

    entt::registry& registry = scene.registry();
    for (auto& [e, record] : self.bodies) {
        if (record.type != BodyType::Dynamic || record.character || !registry.valid(e) ||
            !b2Body_IsAwake(record.body)) {
            continue;
        }
        auto& transform = registry.get<TransformComponent>(e);
        const glm::vec2 position = toGlm(b2Body_GetPosition(record.body));
        const float angle = b2Rot_GetAngle(b2Body_GetRotation(record.body));
        const entt::entity parent = scene.parentOf(e);
        if (parent == entt::null) {
            transform.position.x = position.x;
            transform.position.y = position.y;
            // Ângulo contínuo: sem saltos de 360° (a interpolação agradece).
            const float degrees = glm::degrees(angle);
            transform.rotation.z += std::remainder(degrees - transform.rotation.z, 360.0f);
        } else {
            // Filho de alguém: converte a pose do mundo para o espaço do pai.
            glm::mat4 world = scene.worldMatrix(e, false);
            const glm::vec3 scale{glm::length(glm::vec3(world[0])), glm::length(glm::vec3(world[1])),
                                  glm::length(glm::vec3(world[2]))};
            const float z = world[3].z;
            world = glm::translate(glm::mat4(1.0f), glm::vec3(position, z)) *
                    glm::rotate(glm::mat4(1.0f), angle, glm::vec3(0, 0, 1)) * glm::scale(glm::mat4(1.0f), scale);
            transform.setFromMatrix(glm::inverse(scene.worldMatrix(parent, false)) * world);
        }
        record.writtenPosition = glm::vec2(transform.position);
        record.writtenAngle = transform.rotation.z;
    }
}

void PhysicsWorld::teleportCharacter(entt::entity e, glm::vec2 center) {
    const auto it = impl_->bodies.find(e);
    if (it != impl_->bodies.end() && b2Body_IsValid(it->second.body)) {
        b2Body_SetTransform(it->second.body, toPos(center), b2Rot_identity);
        b2Body_SetLinearVelocity(it->second.body, b2Vec2_zero);
    }
}

void PhysicsWorld::moveCharacter(Scene& scene, entt::entity e, const CharacterControllerComponent& controller,
                                 CharacterStateComponent& state, glm::vec2& center, glm::vec2 halfSize,
                                 bool jumped, float dt) {
    (void)scene;
    Impl& self = *impl_;
    halfSize = glm::max(halfSize, glm::vec2(0.05f));
    BodyRecord& record = self.characterRecord(e, center, halfSize);

    const float radius = std::min(halfSize.x, halfSize.y);
    const b2Capsule capsule{{0.0f, -(halfSize.y - radius)}, {0.0f, halfSize.y - radius}, radius};
    const b2QueryFilter filter = self.moverFilter();
    const float minGroundY = std::cos(glm::radians(std::clamp(controller.maxSlope, 0.0f, 89.0f)));
    const bool wasGrounded = state.grounded;
    const bool onGround = wasGrounded && !jumped;

    glm::vec2 velocity{state.velocity.x, state.velocity.y};
    const float fallSpeed = -velocity.y;

    // No chão, anda ao longo da superfície (sobe e desce rampas na mesma velocidade).
    glm::vec2 delta = velocity * dt;
    if (onGround) {
        const glm::vec2 n = state.groundNormal;
        delta = glm::vec2(n.y, -n.x) * (velocity.x * dt);
        // Em cima de algo que se move (plataforma, elevador, caixa): vai junto.
        if (b2Body_IsValid(record.ground) && b2Body_GetType(record.ground) != b2_staticBody) {
            const b2Vec2 point = b2Body_GetWorldPoint(record.ground, record.groundLocal);
            delta += toGlm(b2Body_GetWorldPointVelocity(record.ground, point)) * dt;
        }
    }

    // Resolve a posição como no exemplo de mover do Box2D: planos de contato + varredura.
    const glm::vec2 target = center + delta;
    std::vector<PlaneHit>& planes = self.planes;
    for (int iteration = 0; iteration < 5; ++iteration) {
        self.collide(center, capsule, planes);
        std::vector<b2CollisionPlane> solverPlanes;
        solverPlanes.reserve(planes.size());
        for (const PlaneHit& hit : planes) {
            solverPlanes.push_back(hit.plane);
        }
        const b2PlaneSolverResult result =
            b2SolvePlanes(toB2(target - center), solverPlanes.data(), static_cast<int>(solverPlanes.size()));
        const float fraction = b2World_CastMover(self.world, toPos(center), &capsule, result.delta, filter);
        const glm::vec2 moved = toGlm(result.delta) * fraction;
        center += moved;
        if (glm::dot(moved, moved) < 1e-6f) {
            break;
        }
    }

    // Descendo rampas ou degraus baixos: continua no chão em vez de "voar" por um instante.
    if (onGround && velocity.y <= 0.0f) {
        const b2Vec2 down{0.0f, -kSnapDistance};
        const float fraction = b2World_CastMover(self.world, toPos(center), &capsule, down, filter);
        if (fraction < 1.0f) {
            center.y -= kSnapDistance * fraction;
        }
    }

    // A varredura pode encostar com uma pequena invasão (~1 cm): resolve os planos sem
    // deslocamento desejado para sair dela, deixando o personagem rente às superfícies.
    {
        self.collide(center, capsule, planes);
        std::vector<b2CollisionPlane> solverPlanes;
        for (const PlaneHit& hit : planes) {
            if (b2Body_GetType(b2Shape_GetBody(hit.shape)) != b2_dynamicBody) {
                solverPlanes.push_back(hit.plane);
            }
        }
        if (!solverPlanes.empty()) {
            const b2PlaneSolverResult result =
                b2SolvePlanes(b2Vec2_zero, solverPlanes.data(), static_cast<int>(solverPlanes.size()));
            center += toGlm(result.delta);
        }
    }

    // Contatos com uma cápsula um pouco maior: chão, paredes e teto encostados.
    b2Capsule skin = capsule;
    skin.radius += kContactSkin;
    self.collide(center, skin, planes);

    bool grounded = false;
    glm::vec2 groundNormal{0.0f, 1.0f};
    b2BodyId groundBody = b2_nullBodyId;
    glm::vec2 groundPoint{0.0f};
    for (const PlaneHit& hit : planes) {
        const glm::vec2 n = toGlm(hit.plane.plane.normal);
        if (n.y >= minGroundY && velocity.y <= 0.01f && (!grounded || n.y > groundNormal.y)) {
            grounded = true;
            groundNormal = n;
            groundBody = b2Shape_GetBody(hit.shape);
            groundPoint = hit.point;
        }
    }

    // Empurra corpos dinâmicos (impulso só de afastar, como no exemplo do Box2D).
    const float invMassA = 1.0f / std::max(controller.mass, 1.0f);
    for (const PlaneHit& hit : planes) {
        const b2BodyId body = b2Shape_GetBody(hit.shape);
        if (b2Body_GetType(body) != b2_dynamicBody) {
            continue;
        }
        const glm::vec2 normal = -toGlm(hit.plane.plane.normal); // do personagem para o corpo
        if (grounded && B2_ID_EQUALS(body, groundBody)) {
            continue; // em cima dele: só o peso, abaixo
        }
        const float massB = b2Body_GetMass(body);
        const float inertiaB = b2Body_GetRotationalInertia(body);
        const float invMassB = massB > 0.0f ? 1.0f / massB : 0.0f;
        const float invIB = inertiaB > 0.0f ? 1.0f / inertiaB : 0.0f;
        const glm::vec2 rB = hit.point - toGlm(b2Body_GetWorldCenter(body));
        const float rnB = rB.x * normal.y - rB.y * normal.x;
        const float k = invMassA + invMassB + invIB * rnB * rnB;
        if (k <= 0.0f) {
            continue;
        }
        const glm::vec2 vB = toGlm(b2Body_GetWorldPointVelocity(body, toPos(hit.point)));
        const float vn = glm::dot(vB - velocity, normal);
        const float impulse = std::max(-vn / k, 0.0f);
        if (impulse > 0.0f) {
            velocity -= invMassA * impulse * normal;
            b2Body_ApplyLinearImpulse(body, toB2(impulse * normal), toPos(hit.point), true);
        }
    }
    record.ground = grounded ? groundBody : b2_nullBodyId;
    if (grounded && b2Body_IsValid(groundBody)) {
        record.groundLocal = b2Body_GetLocalPoint(groundBody, toPos(groundPoint));
    }

    // Peso sobre o que estiver embaixo (uma caixa dinâmica afunda, gangorras giram).
    if (grounded && b2Body_IsValid(groundBody) && b2Body_GetType(groundBody) == b2_dynamicBody) {
        b2Body_ApplyForce(groundBody, b2Vec2{0.0f, -controller.mass * controller.gravity}, toPos(groundPoint), true);
    }

    // Para de forçar contra paredes e teto (a animação vê a velocidade real). Rampas onde se
    // pode andar não cortam a velocidade: o movimento já segue a superfície.
    for (const PlaneHit& hit : planes) {
        const glm::vec2 n = toGlm(hit.plane.plane.normal);
        if (b2Body_GetType(b2Shape_GetBody(hit.shape)) == b2_dynamicBody) {
            continue; // corpos empurráveis já tiraram a parte deles acima
        }
        if (grounded && n.y >= minGroundY) {
            continue;
        }
        const float into = glm::dot(velocity, n);
        if (into < 0.0f) {
            velocity -= into * n;
        }
    }

    if (grounded) {
        velocity.y = 0.0f;
        if (!wasGrounded) {
            ++state.landings;
            state.landingSpeed = std::max(fallSpeed, 0.0f);
        }
    }
    state.grounded = grounded;
    state.groundNormal = groundNormal;
    state.velocity.x = velocity.x;
    state.velocity.y = velocity.y;

    // O corpo cinemático acompanha para que caixas caindo batam no personagem.
    b2Body_SetTargetTransform(record.body, b2WorldTransform{toPos(center), b2Rot_identity}, dt, true);
}

std::optional<PhysicsWorld::RayHit> PhysicsWorld::raycast(glm::vec2 from, glm::vec2 to) const {
    b2QueryFilter filter = b2DefaultQueryFilter();
    filter.maskBits = kWorldCategory | kDynamicCategory;
    const b2RayResult result = b2World_CastRayClosest(impl_->world, toPos(from), toB2(to - from), filter);
    if (!result.hit) {
        return std::nullopt;
    }
    RayHit hit;
    hit.entity = userDataToEntity(b2Body_GetUserData(b2Shape_GetBody(result.shapeId)));
    hit.point = toGlm(result.point);
    hit.normal = toGlm(result.normal);
    hit.fraction = result.fraction;
    return hit;
}

} // namespace izi
