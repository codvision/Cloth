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

TEST_CASE("máquina de estados padrão do personagem troca clipes pelos parâmetros automáticos") {
    Scene scene;
    Entity player = scene.createEntity("Jogador");
    player.add<CharacterControllerComponent>();
    player.add<CapsuleColliderComponent>();
    Entity body = scene.createEntity("Boneco");
    AnimatorComponent animator;
    animator.graph = AnimationGraph::characterDefault("idle", "run", "jump", "fall", 0.1f);
    body.add<AnimatorComponent>(animator);
    REQUIRE(scene.setParent(body, player));
    scene.beginPlay();
    auto& character = player.get<CharacterStateComponent>();
    auto& state = body.get<AnimatorStateComponent>();
    const auto tick = [&] { systems::updateAnimators(scene, 1.0f / 60.0f); };

    character.grounded = true;
    tick();
    CHECK(state.node == "Parado");
    CHECK(state.clip == "idle");
    CHECK(state.params[kParamGrounded] == doctest::Approx(1.0f));

    character.velocity = {2.5f, 0.0f, 0.0f}; // metade da corrida: ritmo 0,5
    tick();
    CHECK(state.node == "Correndo");
    CHECK(state.clip == "run");
    CHECK(state.params[kParamPace] == doctest::Approx(0.5f));
    CHECK(state.params[kParamSprinting] == doctest::Approx(0.0f));
    character.mode = MovementMode::Sprinting; // comando de correr de um Controller
    tick();
    CHECK(state.params[kParamSprinting] == doctest::Approx(1.0f));
    character.mode = MovementMode::Walking;
    tick();
    const float before = state.time;
    tick();
    CHECK(state.time - before == doctest::Approx(0.5f / 60.0f)); // velocidade do clipe pelo parâmetro

    character.grounded = false;
    character.velocity = {0.0f, 0.0f, 5.0f};
    tick();
    CHECK(state.node == "Pulando");
    CHECK_FALSE(state.loop);
    character.velocity.z = -2.0f;
    tick();
    CHECK(state.node == "Caindo");
    character.grounded = true;
    character.velocity = {};
    tick();
    CHECK(state.node == "Parado");
}

TEST_CASE("gatilhos, tempo de saída, estado forçado e eventos de animação") {
    Scene scene;
    scene.setClipDurations([](const std::string&, const std::string& clip) {
        return clip == "golpe" ? 0.5f : clip == "passos" ? 1.0f : -1.0f;
    });
    Entity e = scene.createEntity("Lutador");
    MeshRendererComponent renderer;
    renderer.mesh = "modelos/lutador.glb";
    e.add<MeshRendererComponent>(renderer);
    AnimatorComponent animator;
    AnimationGraph& g = animator.graph;
    g.enabled = true;
    g.params = {{"atacar", AnimParamType::Trigger, 0.0f}, {"vida", AnimParamType::Number, 100.0f}};
    g.states = {{"Andando", "passos", 1.0f, true, "", {}},
                {"Golpe", "golpe", 1.0f, false, "", {}},
                {"Morto", "morte", 1.0f, false, "", {}}};
    AnimTransition attack;
    attack.from = "Andando";
    attack.to = "Golpe";
    attack.conditions = {{"atacar", AnimCompare::IsTrue, 0.0f}};
    AnimTransition back;
    back.from = "Golpe";
    back.to = "Andando";
    back.exitTime = 1.0f; // só no fim do golpe
    AnimTransition die;
    die.to = "Morto";
    die.conditions = {{"vida", AnimCompare::Less, 1.0f}};
    g.transitions = {attack, back, die};
    g.events = {{"passos", 0.25f, "pe_esquerdo"}, {"passos", 0.75f, "pe_direito"}, {"golpe", 0.2f, "acertou"}};
    e.add<AnimatorComponent>(animator);
    scene.beginPlay();
    auto& state = e.get<AnimatorStateComponent>();
    const auto run = [&](int frames) {
        for (int i = 0; i < frames; ++i) {
            systems::updateAnimators(scene, 0.05f);
        }
    };

    run(1);
    CHECK(state.node == "Andando");
    CHECK(state.params["vida"] == doctest::Approx(100.0f));
    run(29); // 1,5 s de passos: esquerdo, direito, esquerdo (a volta do laço repete)
    CHECK(state.events == std::vector<std::string>{"pe_esquerdo", "pe_direito", "pe_esquerdo"});
    state.events.clear();

    state.params["atacar"] = 1.0f;
    run(1);
    CHECK(state.node == "Golpe");
    CHECK(state.params["atacar"] == doctest::Approx(0.0f)); // gatilho consumido
    run(8); // 0,4 s: ainda no golpe
    CHECK(state.node == "Golpe");
    CHECK(state.events == std::vector<std::string>{"acertou"});
    run(3); // passou do fim (0,5 s): volta a andar
    CHECK(state.node == "Andando");

    state.forcedNode = "Golpe";
    run(1);
    CHECK(state.node == "Golpe");
    state.params["vida"] = 0.0f; // "de qualquer estado"
    run(1);
    CHECK(state.node == "Morto");
    run(5);
    CHECK(state.node == "Morto"); // não reentra
    CHECK(state.time == doctest::Approx(0.3f)); // anda desde o quadro em que entrou
}

TEST_CASE("eventos de animação: laço, sem laço e duração desconhecida") {
    AnimationGraph g;
    g.events = {{"c", 0.0f, "inicio"}, {"c", 0.5f, "meio"}};
    std::vector<std::string> out;
    collectAnimEvents(g, "c", 0.4f, 2.6f, 1.0f, true, out); // meio, inicio, meio, inicio, meio
    CHECK(out == std::vector<std::string>{"inicio", "inicio", "meio", "meio", "meio"});
    out.clear();
    collectAnimEvents(g, "c", 0.4f, 2.6f, 1.0f, false, out);
    CHECK(out == std::vector<std::string>{"meio"});
    out.clear();
    collectAnimEvents(g, "c", -0.001f, 0.6f, -1.0f, true, out);
    CHECK(out == std::vector<std::string>{"inicio", "meio"});
    out.clear();
    collectAnimEvents(g, "outro", 0.0f, 5.0f, 1.0f, true, out);
    CHECK(out.empty());
}

TEST_CASE("máquina de estados e IK de pés são salvos na cena") {
    Scene scene;
    Entity body = scene.createEntity("Boneco");
    AnimatorComponent animator;
    animator.graph = AnimationGraph::characterDefault("idle", "run", "jump", "fall", 0.2f);
    animator.graph.params = {{"atacar", AnimParamType::Trigger, 0.0f}};
    animator.graph.events = {{"run", 0.35f, "passo"}};
    animator.graph.transitions[0].exitTime = 0.8f;
    animator.graph.states[1].position = {12.0f, 34.0f};
    animator.footIK = true;
    animator.leftFoot = "pe.L";
    animator.footIKMaxStep = 0.3f;
    body.add<AnimatorComponent>(animator);

    Scene loaded;
    REQUIRE(SceneSerializer::fromString(loaded, SceneSerializer::toString(scene)));
    Entity readBody = loaded.findByName("Boneco");
    REQUIRE(readBody);
    const auto& read = readBody.get<AnimatorComponent>();
    CHECK(read.footIK);
    CHECK(read.leftFoot == "pe.L");
    CHECK(read.footIKMaxStep == doctest::Approx(0.3f));
    const AnimationGraph& g = read.graph;
    CHECK(g.enabled);
    CHECK(g.entry == "Parado");
    REQUIRE(g.states.size() == 4);
    CHECK(g.states[1].speedParam == kParamPace);
    CHECK(g.states[1].position.y == doctest::Approx(34.0f));
    CHECK_FALSE(g.states[2].loop);
    REQUIRE(g.transitions.size() == 4);
    CHECK(g.transitions[0].from == kAnyState);
    CHECK(g.transitions[0].exitTime == doctest::Approx(0.8f));
    CHECK(g.transitions[0].crossfade == doctest::Approx(0.2f));
    REQUIRE(g.transitions[0].conditions.size() == 2);
    CHECK(g.transitions[0].conditions[0].compare == AnimCompare::IsFalse);
    CHECK(g.transitions[3].conditions[1].compare == AnimCompare::Less);
    REQUIRE(g.params.size() == 1);
    CHECK(g.params[0].type == AnimParamType::Trigger);
    REQUIRE(g.events.size() == 1);
    CHECK(g.events[0].time == doctest::Approx(0.35f));
}

namespace {
glm::vec3 tipOf(const Skeleton& skeleton, const std::vector<JointPose>& pose, const LimbChain& chain,
                const glm::mat4& toWorld = glm::mat4(1.0f)) {
    std::vector<glm::mat4> global;
    computeGlobalMatrices(skeleton, pose, global);
    return glm::vec3(toWorld * global[static_cast<std::size_t>(chain.lower)] * glm::vec4(chain.endLocal, 1.0f));
}
} // namespace

TEST_CASE("pernas do boneco: canela sem pé ganha uma ponta virtual no chão") {
    const auto model = loadModel(kBoneco);
    REQUIRE(model);
    const Skeleton& skeleton = model->skeleton;
    const LimbChain left = findLegChain(skeleton, "", true);
    const LimbChain right = findLegChain(skeleton, "", false);
    REQUIRE(left.valid());
    REQUIRE(right.valid());
    CHECK(skeleton.joints[static_cast<std::size_t>(left.upper)].name == "coxa.L");
    CHECK(skeleton.joints[static_cast<std::size_t>(left.lower)].name == "canela.L");
    CHECK(skeleton.joints[static_cast<std::size_t>(right.lower)].name == "canela.R");
    const std::vector<JointPose> pose = skeleton.restPose();
    const glm::vec3 tip = tipOf(skeleton, pose, left);
    CHECK(tip.z < 0.2f); // o tornozelo fica perto do chão
    CHECK(tip.z > -0.15f);
    CHECK_FALSE(findLegChain(skeleton, "nao_existe", true).valid());
}

TEST_CASE("IK de duas juntas leva a ponta ao alvo e estica quando não alcança") {
    const auto model = loadModel(kBoneco);
    REQUIRE(model);
    const Skeleton& skeleton = model->skeleton;
    const LimbChain leg = findLegChain(skeleton, "", true);
    std::vector<JointPose> pose = skeleton.restPose();
    const glm::vec3 start = tipOf(skeleton, pose, leg);
    const glm::vec3 target = start + glm::vec3(0.1f, 0.05f, 0.25f); // pé no degrau
    solveTwoBoneIK(skeleton, pose, leg, target);
    CHECK(glm::distance(tipOf(skeleton, pose, leg), target) < 0.005f);

    std::vector<JointPose> far = skeleton.restPose();
    solveTwoBoneIK(skeleton, far, leg, start + glm::vec3(0.0f, 0.0f, -5.0f));
    const glm::vec3 stretched = tipOf(skeleton, far, leg);
    CHECK(std::isfinite(stretched.z));
    CHECK(stretched.z == doctest::Approx(start.z).epsilon(0.02)); // já estava esticada: fica, sem NaN

    // Alvo longe para a frente: a perna estica naquela direção.
    std::vector<JointPose> reach = skeleton.restPose();
    const glm::vec3 hip = start + glm::vec3(0.0f, 0.0f, 0.84f);
    solveTwoBoneIK(skeleton, reach, leg, hip + glm::vec3(0.0f, -3.0f, 0.0f));
    const glm::vec3 forward = tipOf(skeleton, reach, leg);
    CHECK(forward.y < -0.7f);
    CHECK(forward.z == doctest::Approx(hip.z).epsilon(0.1));
}

TEST_CASE("IK de pés: pé no degrau dobra a perna; chão mais baixo desce o corpo") {
    const auto model = loadModel(kBoneco);
    REQUIRE(model);
    const Skeleton& skeleton = model->skeleton;
    const LimbChain left = findLegChain(skeleton, "", true);
    const LimbChain right = findLegChain(skeleton, "", false);
    const glm::mat4 toWorld = glm::translate(glm::mat4(1.0f), {3.0f, 1.0f, 2.0f});
    const std::vector<JointPose> rest = skeleton.restPose();
    const glm::vec3 leftRest = tipOf(skeleton, rest, left, toWorld);
    const glm::vec3 rightRest = tipOf(skeleton, rest, right, toWorld);

    // Degrau de 0,2 m sob o pé esquerdo (o lado esquerdo do boneco fica em x maior ou menor:
    // decide pelo próprio pé).
    const float split = (leftRest.x + rightRest.x) * 0.5f;
    const bool leftIsHigherX = leftRest.x > split;
    const auto stepUnderLeft = [&](float height) {
        return [=](const glm::vec3& from, const glm::vec3&) -> std::optional<float> {
            const bool underLeft = leftIsHigherX ? from.x > split : from.x < split;
            return underLeft ? 2.0f + height : 2.0f;
        };
    };
    FootIKState state;
    std::vector<JointPose> pose = rest;
    const float pelvis = applyFootIK(skeleton, pose, toWorld, left, right, 0.45f, true, stepUnderLeft(0.2f), state, 0.016f);
    CHECK(pelvis == doctest::Approx(0.0f));
    CHECK(tipOf(skeleton, pose, left, toWorld).z == doctest::Approx(leftRest.z + 0.2f).epsilon(0.01));
    CHECK(tipOf(skeleton, pose, right, toWorld).z == doctest::Approx(rightRest.z).epsilon(0.01));

    // Buraco de 0,3 m sob o pé esquerdo: o corpo desce 0,3 e a perna direita dobra para
    // o pé direito continuar no chão de cima.
    FootIKState down;
    pose = rest;
    const float drop = applyFootIK(skeleton, pose, toWorld, left, right, 0.45f, true, stepUnderLeft(-0.3f), down, 0.016f);
    CHECK(drop == doctest::Approx(-0.3f));
    CHECK(tipOf(skeleton, pose, right, toWorld).z + drop == doctest::Approx(rightRest.z).epsilon(0.01));
    CHECK(tipOf(skeleton, pose, left, toWorld).z + drop == doctest::Approx(leftRest.z - 0.3f).epsilon(0.01));

    // No ar: volta a zero aos poucos.
    pose = rest;
    const float air = applyFootIK(skeleton, pose, toWorld, left, right, 0.45f, false, stepUnderLeft(-0.3f), down, 0.05f);
    CHECK(air > -0.3f);
    CHECK(air < 0.0f);
}
