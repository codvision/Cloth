#include "izi/asset/Animation.h"

#include <glm/geometric.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <initializer_list>

namespace izi {

namespace {

std::string lower(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

glm::quat toQuat(const glm::vec4& v) {
    return glm::quat(v.w, v.x, v.y, v.z); // glm: (w, x, y, z)
}

} // namespace

glm::mat4 JointPose::matrix() const {
    glm::mat4 m = glm::mat4_cast(rotation);
    m[0] *= scale.x;
    m[1] *= scale.y;
    m[2] *= scale.z;
    m[3] = glm::vec4(translation, 1.0f);
    return m;
}

int Skeleton::find(std::string_view name) const {
    for (std::size_t i = 0; i < joints.size(); ++i) {
        if (joints[i].name == name) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

std::vector<JointPose> Skeleton::restPose() const {
    std::vector<JointPose> pose(joints.size());
    for (std::size_t i = 0; i < joints.size(); ++i) {
        pose[i] = joints[i].rest;
    }
    return pose;
}

void sampleClip(const AnimationClip& clip, float time, std::span<JointPose> pose) {
    if (!std::isfinite(time)) {
        time = 0.0f; // NaN passaria pelos testes abaixo e a busca sairia do vetor
    }
    for (const AnimationChannel& channel : clip.channels) {
        if (channel.joint < 0 || static_cast<std::size_t>(channel.joint) >= pose.size() ||
            channel.times.empty() || channel.values.size() < channel.times.size()) {
            continue;
        }
        // Chave à esquerda do tempo pedido (busca binária) e fração até a próxima.
        const auto& times = channel.times;
        std::size_t i0 = 0;
        std::size_t i1 = 0;
        float t = 0.0f;
        if (time <= times.front()) {
            i0 = i1 = 0;
        } else if (time >= times.back()) {
            i0 = i1 = times.size() - 1;
        } else {
            const auto it = std::upper_bound(times.begin(), times.end(), time);
            i1 = static_cast<std::size_t>(it - times.begin());
            i0 = i1 - 1;
            const float span = times[i1] - times[i0];
            t = span > 0.0f ? (time - times[i0]) / span : 0.0f;
            if (channel.interpolation == Interpolation::Step) {
                t = 0.0f;
            }
        }
        const glm::vec4& a = channel.values[i0];
        const glm::vec4& b = channel.values[i1];
        JointPose& joint = pose[static_cast<std::size_t>(channel.joint)];
        switch (channel.path) {
        case AnimationChannel::Path::Translation:
            joint.translation = glm::mix(glm::vec3(a), glm::vec3(b), t);
            break;
        case AnimationChannel::Path::Scale:
            joint.scale = glm::mix(glm::vec3(a), glm::vec3(b), t);
            break;
        case AnimationChannel::Path::Rotation:
            joint.rotation = glm::normalize(glm::slerp(toQuat(a), toQuat(b), t));
            break;
        }
    }
}

void blendPoses(std::span<const JointPose> a, std::span<const JointPose> b, float t,
                std::span<JointPose> out) {
    const std::size_t count = std::min({a.size(), b.size(), out.size()});
    t = std::clamp(t, 0.0f, 1.0f);
    for (std::size_t i = 0; i < count; ++i) {
        out[i].translation = glm::mix(a[i].translation, b[i].translation, t);
        out[i].scale = glm::mix(a[i].scale, b[i].scale, t);
        out[i].rotation = glm::normalize(glm::slerp(a[i].rotation, b[i].rotation, t));
    }
}

void computeSkinMatrices(const Skeleton& skeleton, std::span<const JointPose> pose,
                         std::vector<glm::mat4>& out) {
    const std::size_t count = skeleton.joints.size();
    std::vector<glm::mat4> global(count, glm::mat4(1.0f));
    out.assign(count, glm::mat4(1.0f));
    for (int index : skeleton.order) {
        const auto i = static_cast<std::size_t>(index);
        const Joint& joint = skeleton.joints[i];
        const glm::mat4 local = i < pose.size() ? pose[i].matrix() : joint.rest.matrix();
        global[i] = (joint.parent >= 0 ? global[static_cast<std::size_t>(joint.parent)] : skeleton.root) * local;
        out[i] = global[i] * joint.inverseBind;
    }
}

int findClip(std::span<const AnimationClip> clips, std::string_view name) {
    if (name.empty()) {
        return -1;
    }
    const std::string wanted = lower(name);
    // 1º: nome igual; 2º: termina com "|nome" ou "_nome" (exportadores do Blender); 3º: contém.
    for (std::size_t i = 0; i < clips.size(); ++i) {
        if (lower(clips[i].name) == wanted) {
            return static_cast<int>(i);
        }
    }
    for (std::size_t i = 0; i < clips.size(); ++i) {
        const std::string n = lower(clips[i].name);
        if (n.size() > wanted.size() && n.ends_with(wanted) &&
            (n[n.size() - wanted.size() - 1] == '|' || n[n.size() - wanted.size() - 1] == '_')) {
            return static_cast<int>(i);
        }
    }
    for (std::size_t i = 0; i < clips.size(); ++i) {
        if (lower(clips[i].name).find(wanted) != std::string::npos) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void computeGlobalMatrices(const Skeleton& skeleton, std::span<const JointPose> pose, std::vector<glm::mat4>& out) {
    const std::size_t count = skeleton.joints.size();
    out.assign(count, glm::mat4(1.0f));
    for (int index : skeleton.order) {
        const auto i = static_cast<std::size_t>(index);
        const Joint& joint = skeleton.joints[i];
        const glm::mat4 local = i < pose.size() ? pose[i].matrix() : joint.rest.matrix();
        out[i] = (joint.parent >= 0 ? out[static_cast<std::size_t>(joint.parent)] : skeleton.root) * local;
    }
}

namespace {

bool containsAny(const std::string& text, std::initializer_list<const char*> words) {
    return std::any_of(words.begin(), words.end(), [&](const char* w) { return text.find(w) != std::string::npos; });
}

// Lado pelo nome: "left", "esquerd", ou sufixo/prefixo ".l", "_l", "-l", "l_", "l.".
bool sideMatches(const std::string& name, bool left) {
    const char letter = left ? 'l' : 'r';
    if (containsAny(name, left ? std::initializer_list<const char*>{"left", "esquerd"}
                               : std::initializer_list<const char*>{"right", "direit"})) {
        return true;
    }
    const std::size_t n = name.size();
    if (n >= 2 && name[n - 1] == letter && (name[n - 2] == '.' || name[n - 2] == '_' || name[n - 2] == '-')) {
        return true;
    }
    return n >= 2 && name[0] == letter && (name[1] == '_' || name[1] == '.');
}

glm::vec3 positionOf(const glm::mat4& m) {
    return glm::vec3(m[3]);
}

glm::quat rotationOf(const glm::mat4& m) {
    glm::vec3 axes[3] = {glm::vec3(m[0]), glm::vec3(m[1]), glm::vec3(m[2])};
    for (glm::vec3& axis : axes) {
        const float length = glm::length(axis);
        axis = length > 1e-8f ? axis / length : axis;
    }
    return glm::normalize(glm::quat_cast(glm::mat3(axes[0], axes[1], axes[2])));
}

float safeAcos(float x) {
    return std::acos(std::clamp(x, -1.0f, 1.0f));
}

glm::vec3 safeNormalize(const glm::vec3& v, const glm::vec3& fallback) {
    const float length = glm::length(v);
    return length > 1e-6f ? v / length : fallback;
}

} // namespace

LimbChain findLegChain(const Skeleton& skeleton, std::string_view foot, bool left) {
    const auto chainFromFoot = [&](int index) {
        LimbChain chain;
        const int lower = index >= 0 ? skeleton.joints[static_cast<std::size_t>(index)].parent : -1;
        const int upper = lower >= 0 ? skeleton.joints[static_cast<std::size_t>(lower)].parent : -1;
        if (upper >= 0) {
            chain.upper = upper;
            chain.lower = lower;
            chain.endLocal = skeleton.joints[static_cast<std::size_t>(index)].rest.translation;
        }
        return chain;
    };
    if (!foot.empty()) {
        return chainFromFoot(skeleton.find(foot));
    }
    for (std::size_t i = 0; i < skeleton.joints.size(); ++i) {
        const std::string name = lower(skeleton.joints[i].name);
        const bool isFoot = containsAny(name, {"foot", "ankle", "tornozelo"}) || name.starts_with("pe.") ||
                            name.starts_with("pe_") || name.starts_with("p\xc3\xa9");
        if (isFoot && sideMatches(name, left)) {
            if (LimbChain chain = chainFromFoot(static_cast<int>(i)); chain.valid()) {
                return chain;
            }
        }
    }
    // Sem pé: a canela é a junta de baixo e a ponta fica a um comprimento de coxa dela.
    for (std::size_t i = 0; i < skeleton.joints.size(); ++i) {
        const std::string name = lower(skeleton.joints[i].name);
        if (!containsAny(name, {"shin", "calf", "canela", "lowerleg", "knee", "joelho"}) || !sideMatches(name, left)) {
            continue;
        }
        const int upper = skeleton.joints[i].parent;
        if (upper < 0) {
            continue;
        }
        // A canela continua a direção da coxa (na pose de descanso), com o mesmo comprimento.
        std::vector<glm::mat4> global;
        computeGlobalMatrices(skeleton, skeleton.restPose(), global);
        const glm::vec3 thigh = positionOf(global[i]) - positionOf(global[static_cast<std::size_t>(upper)]);
        LimbChain chain;
        chain.upper = upper;
        chain.lower = static_cast<int>(i);
        chain.endLocal = glm::vec3(glm::inverse(global[i]) * glm::vec4(thigh, 0.0f));
        return chain;
    }
    return {};
}

void solveTwoBoneIK(const Skeleton& skeleton, std::span<JointPose> pose, const LimbChain& chain,
                    const glm::vec3& target) {
    if (!chain.valid() || static_cast<std::size_t>(std::max(chain.upper, chain.lower)) >= pose.size()) {
        return;
    }
    std::vector<glm::mat4> global;
    computeGlobalMatrices(skeleton, pose, global);
    const auto u = static_cast<std::size_t>(chain.upper);
    const auto l = static_cast<std::size_t>(chain.lower);
    const glm::vec3 a = positionOf(global[u]);
    const glm::vec3 b = positionOf(global[l]);
    const glm::vec3 c = glm::vec3(global[l] * glm::vec4(chain.endLocal, 1.0f));
    const float lab = glm::length(b - a);
    const float lcb = glm::length(c - b);
    if (lab < 1e-5f || lcb < 1e-5f) {
        return;
    }
    constexpr float kEps = 1e-3f;
    const float lat = std::clamp(glm::length(target - a), kEps, lab + lcb - kEps);

    const glm::vec3 ac = safeNormalize(c - a, glm::vec3(0, 0, -1));
    const glm::vec3 ab = safeNormalize(b - a, glm::vec3(0, 0, -1));
    const glm::vec3 ba = -ab;
    const glm::vec3 bc = safeNormalize(c - b, glm::vec3(0, 0, -1));
    const glm::vec3 at = safeNormalize(target - a, ac);

    const float acAb0 = safeAcos(glm::dot(ac, ab));
    const float baBc0 = safeAcos(glm::dot(ba, bc));
    const float acAt0 = safeAcos(glm::dot(ac, at));
    const float acAb1 = safeAcos((lcb * lcb - lab * lab - lat * lat) / (-2.0f * lab * lat));
    const float baBc1 = safeAcos((lat * lat - lab * lab - lcb * lcb) / (-2.0f * lab * lcb));

    const glm::quat upperRotation = rotationOf(global[u]);
    const glm::quat lowerRotation = rotationOf(global[l]);
    // Eixo do joelho: perpendicular à perna. Perna reta: usa o X da coxa (o mais comum).
    glm::vec3 bend = glm::cross(ac, ab);
    if (glm::length(bend) < 1e-4f) {
        bend = upperRotation * glm::vec3(1.0f, 0.0f, 0.0f);
    }
    bend = glm::normalize(bend);
    const glm::vec3 swing = safeNormalize(glm::cross(ac, at), bend);

    const glm::quat r0 = glm::angleAxis(acAb1 - acAb0, glm::inverse(upperRotation) * bend);
    const glm::quat r1 = glm::angleAxis(baBc1 - baBc0, glm::inverse(lowerRotation) * bend);
    const glm::quat r2 = glm::angleAxis(acAt0, glm::inverse(upperRotation) * swing);
    // Primeiro dobra (no plano da perna), depois gira a perna inteira para o alvo.
    pose[u].rotation = glm::normalize(pose[u].rotation * (r2 * r0));
    pose[l].rotation = glm::normalize(pose[l].rotation * r1);
}

float applyFootIK(const Skeleton& skeleton, std::span<JointPose> pose, const glm::mat4& modelToWorld,
                  const LimbChain& left, const LimbChain& right, float maxStep, bool active,
                  const GroundProbe& ground, FootIKState& state, float dt) {
    if (!left.valid() && !right.valid()) {
        return 0.0f;
    }
    maxStep = std::max(maxStep, 0.01f);
    std::vector<glm::mat4> global;
    computeGlobalMatrices(skeleton, pose, global);
    const float originZ = modelToWorld[3].z;
    const auto tipOf = [&](const LimbChain& chain) {
        return glm::vec3(modelToWorld * global[static_cast<std::size_t>(chain.lower)] * glm::vec4(chain.endLocal, 1.0f));
    };
    // Chão sob cada pé, relativo à origem (os pés da entidade).
    const auto probe = [&](const LimbChain& chain) {
        if (!chain.valid() || !active || !ground) {
            return 0.0f;
        }
        const glm::vec3 tip = tipOf(chain);
        const std::optional<float> hit = ground({tip.x, tip.y, originZ + maxStep}, {tip.x, tip.y, originZ - maxStep});
        return hit ? std::clamp(*hit - originZ, -maxStep, maxStep) : 0.0f;
    };
    const float targetLeft = probe(left);
    const float targetRight = probe(right);
    const float targetPelvis = std::min({targetLeft, targetRight, 0.0f});

    // Suaviza (degraus não estalam) e acompanha rápido o bastante para correr.
    const float k = state.ready ? 1.0f - std::exp(-std::max(dt, 0.0f) * 14.0f) : 1.0f;
    state.left += (targetLeft - state.left) * k;
    state.right += (targetRight - state.right) * k;
    state.pelvis += (targetPelvis - state.pelvis) * k;
    state.ready = true;

    const glm::mat4 worldToModel = glm::inverse(modelToWorld);
    const auto solve = [&](const LimbChain& chain, float offset) {
        const float raise = offset - state.pelvis; // o corpo desceu `pelvis`: o pé sobe o resto
        if (!chain.valid() || std::abs(raise) < 1e-4f) {
            return;
        }
        const glm::vec3 tip = tipOf(chain);
        const glm::vec3 target = glm::vec3(worldToModel * glm::vec4(tip + glm::vec3(0.0f, 0.0f, raise), 1.0f));
        solveTwoBoneIK(skeleton, pose, chain, target);
    };
    solve(left, state.left);
    solve(right, state.right);
    return state.pelvis;
}

} // namespace izi
