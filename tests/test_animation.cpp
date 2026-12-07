#include "izi/asset/Animation.h"
#include "izi/asset/ModelLoader.h"
#include "izi/scene/Scene.h"
#include "izi/scene/SceneSerializer.h"
#include "izi/scene/Systems.h"

#include <doctest/doctest.h>

#include <izi/world/Axes.h>
#include <glm/gtc/matrix_transform.hpp>

#include <filesystem>

using namespace izi;

namespace {
const std::filesystem::path kBoneco = std::filesystem::path(IZI_SAMPLES_DIR) / "demo/modelos/boneco.glb";

bool nearMatrix(const glm::mat4& a, const glm::mat4& b, float eps = 1e-4f) {
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) {
            if (std::abs(a[c][r] - b[c][r]) > eps) {
                return false;
            }
        }
    }
    return true;
}
} // namespace

TEST_CASE("boneco: esqueleto, skin e clipes importados") {
    std::string error;
    const auto model = loadModel(kBoneco, &error);
    REQUIRE_MESSAGE(model, error);

    const Skeleton& skeleton = model->skeleton;
    REQUIRE(skeleton.joints.size() == 11);
    CHECK(skeleton.joints[0].name == "quadril");
    CHECK(skeleton.joints[0].parent == -1);
    CHECK(skeleton.joints[skeleton.find("canela.L")].parent == skeleton.find("coxa.L"));
    // Ordem de avaliação: todo pai vem antes do filho.
    std::vector<int> position(skeleton.joints.size());
    for (std::size_t i = 0; i < skeleton.order.size(); ++i) {
        position[static_cast<std::size_t>(skeleton.order[i])] = static_cast<int>(i);
    }
    for (std::size_t j = 0; j < skeleton.joints.size(); ++j) {
        if (skeleton.joints[j].parent >= 0) {
            CHECK(position[static_cast<std::size_t>(skeleton.joints[j].parent)] < position[j]);
        }
    }

    REQUIRE(model->parts.size() == 2);
    for (const ModelPart& part : model->parts) {
        CHECK(part.skinned());
        CHECK(part.joints.size() == part.mesh.vertices.size());
    }
    const Aabb box = model->bounds();
    // O boneco do glTF (Y para cima) fica em pé no Z da engine.
    CHECK(box.min.z < 0.05f);
    CHECK(box.max.z > 1.7f);

    REQUIRE(model->animations.size() == 4);
    CHECK(findClip(model->animations, "run") >= 0);
    CHECK(model->animations[static_cast<std::size_t>(findClip(model->animations, "IDLE"))].name == "idle");
    CHECK(model->animations[static_cast<std::size_t>(findClip(model->animations, "run"))].duration ==
          doctest::Approx(0.7f));
}

TEST_CASE("pose de descanso gera só a rotação Y para cima -> Z para cima") {
    const auto model = loadModel(kBoneco);
    REQUIRE(model);
    std::vector<glm::mat4> skin;
    computeSkinMatrices(model->skeleton, model->skeleton.restPose(), skin);
    REQUIRE(skin.size() == 11);
    for (const glm::mat4& m : skin) {
        CHECK(nearMatrix(m, axes::yUpToZUp()));
    }
}

TEST_CASE("amostrar um clipe move as juntas e respeita os limites de tempo") {
    const auto model = loadModel(kBoneco);
    REQUIRE(model);
    const AnimationClip& run = model->animations[static_cast<std::size_t>(findClip(model->animations, "run"))];
    const int thigh = model->skeleton.find("coxa.L");

    std::vector<JointPose> pose = model->skeleton.restPose();
    sampleClip(run, run.duration * 0.25f, pose); // perna no ponto mais à frente/atrás
    const float angle = glm::degrees(glm::angle(pose[static_cast<std::size_t>(thigh)].rotation));
    CHECK(angle == doctest::Approx(40.0f).epsilon(0.05));

    // Antes do início e depois do fim: primeira e última chave (o laço é de quem chama).
    std::vector<JointPose> before = model->skeleton.restPose();
    std::vector<JointPose> start = model->skeleton.restPose();
    sampleClip(run, -1.0f, before);
    sampleClip(run, 0.0f, start);
    CHECK(glm::all(glm::epsilonEqual(before[2].translation, start[2].translation, 1e-5f)));
}

TEST_CASE("misturar poses interpola rotação e posição") {
    JointPose a;
    JointPose b;
    b.translation = {2, 0, 0};
    b.rotation = glm::angleAxis(glm::radians(90.0f), glm::vec3(0, 0, 1));
    JointPose out;
    blendPoses({&a, 1}, {&b, 1}, 0.5f, {&out, 1});
    CHECK(out.translation.x == doctest::Approx(1.0f));
    CHECK(glm::degrees(glm::angle(out.rotation)) == doctest::Approx(45.0f));
}

TEST_CASE("findClip entende nomes com prefixo do Blender") {
    std::vector<AnimationClip> clips(3);
    clips[0].name = "Armature|Idle";
    clips[1].name = "Armature|Run_Fast";
    clips[2].name = "Armature|Run";
    CHECK(findClip(clips, "idle") == 0);
    CHECK(findClip(clips, "run") == 2); // "|Run" vence "Run_Fast"
    CHECK(findClip(clips, "fast") == 1);
    CHECK(findClip(clips, "jump") == -1);
    CHECK(findClip(clips, "") == -1);
}

TEST_CASE("animador segue o personagem pai: clipe e transição") {
    using namespace izi;
    Scene scene;
    Entity player = scene.createEntity("Jogador");
    player.add<CharacterControllerComponent>();
    player.add<CapsuleColliderComponent>();
    Entity body = scene.createEntity("Boneco");
    body.add<AnimatorComponent>();
    REQUIRE(scene.setParent(body, player));

    scene.beginPlay();
    auto& character = player.get<CharacterStateComponent>();
    auto& state = body.get<AnimatorStateComponent>();
    character.grounded = true;
    character.velocity = {0.0f, 0.0f, 0.0f};
    systems::updateAnimators(scene, 1.0f / 60.0f);
    CHECK(state.clip == "idle");
    CHECK(state.blend == doctest::Approx(1.0f)); // primeiro clipe entra sem transição

    character.velocity = {-3.0f, 4.0f, 0.0f}; // correndo na diagonal: vale a velocidade no chão
    systems::updateAnimators(scene, 1.0f / 60.0f);
    CHECK(state.clip == "run");
    CHECK(state.previousClip == "idle");
    CHECK(state.blend < 1.0f);
    for (int i = 0; i < 30; ++i) {
        systems::updateAnimators(scene, 1.0f / 60.0f);
    }
    CHECK(state.blend == doctest::Approx(1.0f));

    character.grounded = false;
    character.velocity = {0.0f, 0.0f, 4.0f};
    systems::updateAnimators(scene, 1.0f / 60.0f);
    CHECK(state.clip == "jump");
    CHECK_FALSE(state.loop);
    character.velocity = {0.0f, 0.0f, -4.0f};
    systems::updateAnimators(scene, 1.0f / 60.0f);
    CHECK(state.clip == "fall");

    scene.endPlay();
    CHECK_FALSE(body.has<AnimatorStateComponent>());
}

TEST_CASE("AnimatorComponent sobrevive a salvar e carregar") {
    using namespace izi;
    Scene scene;
    Entity body = scene.createEntity("Boneco");
    AnimatorComponent animator;
    animator.followCharacter = false;
    animator.clip = "acenar";
    animator.speed = 1.25f;
    animator.runClip = "correr";
    body.add<AnimatorComponent>(animator);

    Scene loaded;
    REQUIRE(SceneSerializer::fromString(loaded, SceneSerializer::toString(scene)));
    Entity readBody = loaded.findByName("Boneco");
    REQUIRE(readBody);
    const auto& read = readBody.get<AnimatorComponent>();
    CHECK_FALSE(read.followCharacter);
    CHECK(read.clip == "acenar");
    CHECK(read.speed == doctest::Approx(1.25f));
    CHECK(read.runClip == "correr");
}
