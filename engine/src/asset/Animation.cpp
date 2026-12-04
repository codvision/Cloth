#include "izi/asset/Animation.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cctype>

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

} // namespace izi
