#include <doctest/doctest.h>

#include <izi/core/Log.h>
#include <izi/physics/PhysicsWorld.h>
#include <izi/scene/Scene.h>
#include <izi/scene/SceneSerializer.h>
#include <izi/script/ScriptRuntime.h>

#include <cmath>
#include <map>
#include <memory>
#include <string>

using namespace izi;

namespace {

constexpr float kDt = 1.0f / 60.0f;

// Arquivos "em memória": o teste escreve, o runtime lê; mudar o texto muda a versão.
struct FakeProject {
    std::map<std::string, std::string> files;
    std::map<std::string, std::uint64_t> versions;

    void write(const std::string& path, std::string text) {
        files[path] = std::move(text);
        ++versions[path];
    }

    ScriptLoader loader() {
        ScriptLoader l;
        l.load = [this](const std::string& path) -> std::optional<std::string> {
            const auto it = files.find(path);
            return it == files.end() ? std::nullopt : std::optional(it->second);
        };
        l.version = [this](const std::string& path) { return versions[path]; };
        return l;
    }
};

// Guarda as mensagens de erro do log durante o teste.
struct ErrorCapture {
    std::shared_ptr<log::MemorySink> sink = std::make_shared<log::MemorySink>();
    ErrorCapture() {
        log::setConsoleOutput(false);
        log::setMinLevel(log::Level::Info);
        log::addSink(sink);
    }
    ~ErrorCapture() {
        log::removeSink(sink);
        log::setMinLevel(log::Level::Error); // o padrão dos testes (tests/main.cpp)
        log::setConsoleOutput(true);
    }
    std::string errors() const {
        std::string text;
        sink->read([&](const auto& records) {
            for (const log::Record& r : records) {
                if (r.level == log::Level::Error) {
                    text += r.message + "\n";
                }
            }
        });
        return text;
    }
    std::string all() const {
        std::string text;
        sink->read([&](const auto& records) {
            for (const log::Record& r : records) {
                text += r.message + "\n";
            }
        });
        return text;
    }
};

Entity addScripted(Scene& scene, const char* name, const std::string& script, glm::vec3 position = {}) {
    Entity e = scene.createEntity(name);
    e.get<TransformComponent>().position = position;
    ScriptComponent component;
    component.path = script;
    e.add<ScriptComponent>(component);
    return e;
}

void run(Scene& scene, int frames, const PlayerInput& input = {}) {
    for (int i = 0; i < frames; ++i) {
        scene.update(kDt, input);
        scene.fixedUpdate(kDt);
        scene.lateUpdate(kDt, 1.0f);
    }
}

const char* kMover = R"(
local Mover = { properties = { speed = 2.0, label = "x", active = true } }
function Mover:start()
    self.starts = (self.starts or 0) + 1
    self.updates = 0
end
function Mover:update(dt)
    self.updates = self.updates + 1
    if self.active then
        self.entity:move(self.speed * dt, 0)
    end
end
return Mover
)";

} // namespace

TEST_CASE("script move a entidade com a propriedade padrão") {
    FakeProject project;
    project.write("scripts/mover.lua", kMover);
    Scene scene;
    scene.setScriptLoader(project.loader());
    Entity e = addScripted(scene, "Bloco", "scripts/mover.lua");
    scene.beginPlay();
    REQUIRE(scene.scripts());
    run(scene, 60);
    CHECK(e.get<TransformComponent>().position.x == doctest::Approx(2.0f).epsilon(0.01));
    CHECK(scene.scripts()->instanceCount() == 1);
    CHECK(scene.scripts()->failedCount() == 0);
}

TEST_CASE("propriedades ajustadas na entidade valem por instância") {
    FakeProject project;
    project.write("scripts/mover.lua", kMover);
    Scene scene;
    scene.setScriptLoader(project.loader());
    Entity fast = addScripted(scene, "Rápido", "scripts/mover.lua");
    fast.get<ScriptComponent>().properties["speed"] = 6.0;
    Entity off = addScripted(scene, "Parado", "scripts/mover.lua");
    off.get<ScriptComponent>().properties["active"] = false;
    scene.beginPlay();
    run(scene, 30);
    CHECK(fast.get<TransformComponent>().position.x == doctest::Approx(3.0f).epsilon(0.01));
    CHECK(off.get<TransformComponent>().position.x == doctest::Approx(0.0f));
}

TEST_CASE("start roda uma vez, antes do primeiro update") {
    FakeProject project;
    project.write("scripts/order.lua", R"(
local S = {}
function S:start() self.entity:setName("comecou") end
function S:update(dt)
    if self.entity:name() ~= "comecou" then error("update antes do start") end
    self.entity:move(1, 0)
end
return S
)");
    Scene scene;
    scene.setScriptLoader(project.loader());
    Entity e = addScripted(scene, "E", "scripts/order.lua");
    scene.beginPlay();
    run(scene, 3);
    CHECK(e.name() == "comecou");
    CHECK(e.get<TransformComponent>().position.x == doctest::Approx(3.0f));
    CHECK(scene.scripts()->failedCount() == 0);
}

TEST_CASE("erro num script desliga só aquela instância e aparece no log") {
    ErrorCapture capture;
    FakeProject project;
    project.write("scripts/mover.lua", kMover);
    project.write("scripts/bug.lua", R"(
local Bug = {}
function Bug:update(dt)
    local nada = nil
    return nada.campo -- linha 5
end
return Bug
)");
    Scene scene;
    scene.setScriptLoader(project.loader());
    Entity good = addScripted(scene, "Bom", "scripts/mover.lua");
    addScripted(scene, "Ruim", "scripts/bug.lua");
    scene.beginPlay();
    run(scene, 60);
    CHECK(good.get<TransformComponent>().position.x == doctest::Approx(2.0f).epsilon(0.01));
    CHECK(scene.scripts()->failedCount() == 1);
    const std::string errors = capture.errors();
    CHECK(errors.find("scripts/bug.lua:5") != std::string::npos);
    CHECK(errors.find("Ruim") != std::string::npos);
    // Um erro só: a instância desligada não repete a mensagem a cada passo.
    CHECK(errors.find("parou") == errors.rfind("parou"));
}

TEST_CASE("laço infinito é interrompido") {
    ErrorCapture capture;
    FakeProject project;
    project.write("scripts/loop.lua", R"(
local L = {}
function L:update(dt) while true do end end
return L
)");
    Scene scene;
    scene.setScriptLoader(project.loader());
    addScripted(scene, "Laço", "scripts/loop.lua");
    scene.beginPlay();
    run(scene, 2);
    CHECK(scene.scripts()->failedCount() == 1);
    CHECK(capture.errors().find("limite de instruções") != std::string::npos);
}

TEST_CASE("script com erro de sintaxe ou sem return") {
    ErrorCapture capture;
    FakeProject project;
    project.write("scripts/sintaxe.lua", "local S = {\nfunction S:update( end\nreturn S\n");
    project.write("scripts/semretorno.lua", "local S = {}\n");
    Scene scene;
    scene.setScriptLoader(project.loader());
    addScripted(scene, "A", "scripts/sintaxe.lua");
    addScripted(scene, "B", "scripts/semretorno.lua");
    addScripted(scene, "C", "scripts/naoexiste.lua");
    scene.beginPlay();
    run(scene, 2);
    CHECK(scene.scripts()->failedCount() == 3);
    const std::string errors = capture.errors();
    CHECK(errors.find("scripts/sintaxe.lua:2") != std::string::npos);
    CHECK(errors.find("return") != std::string::npos);
    CHECK(errors.find("não encontrado") != std::string::npos);
}

TEST_CASE("recarga automática troca o código e mantém o estado") {
    FakeProject project;
    project.write("scripts/count.lua", R"(
local C = { properties = { step = 1 } }
function C:start() self.total = 0 end
function C:update(dt) self.total = self.total + self.step; self.entity:setPosition(self.total, 0) end
return C
)");
    Scene scene;
    scene.setScriptLoader(project.loader());
    Entity e = addScripted(scene, "Contador", "scripts/count.lua");
    scene.beginPlay();
    run(scene, 10);
    CHECK(e.get<TransformComponent>().position.x == doctest::Approx(10.0f));

    // Código novo: soma 100 por passo e ganha uma propriedade nova.
    project.write("scripts/count.lua", R"(
local C = { properties = { step = 1, bonus = 100 } }
function C:start() self.total = 0 end
function C:update(dt) self.total = self.total + self.bonus; self.entity:setPosition(self.total, 0) end
return C
)");
    run(scene, 40); // a verificação de arquivos acontece a cada 0,5 s
    const float x = e.get<TransformComponent>().position.x;
    CHECK(x > 1000.0f); // continuou de onde estava (total não voltou a zero) e passou a somar 100
    CHECK(std::fmod(x - 10.0f, 1.0f) == doctest::Approx(0.0f));
}

TEST_CASE("recarga conserta um script que tinha parado com erro") {
    ErrorCapture capture;
    FakeProject project;
    project.write("scripts/fix.lua", "local F = {}\nfunction F:update(dt) error('quebrado') end\nreturn F\n");
    Scene scene;
    scene.setScriptLoader(project.loader());
    Entity e = addScripted(scene, "F", "scripts/fix.lua");
    scene.beginPlay();
    run(scene, 2);
    CHECK(scene.scripts()->failedCount() == 1);
    project.write("scripts/fix.lua", "local F = {}\nfunction F:update(dt) self.entity:move(1, 0) end\nreturn F\n");
    run(scene, 40);
    CHECK(scene.scripts()->failedCount() == 0);
    CHECK(e.get<TransformComponent>().position.x > 5.0f);
}

TEST_CASE("scene.find, e:script() e chamadas entre scripts") {
    FakeProject project;
    project.write("scripts/door.lua", R"(
local Door = {}
function Door:start() self.open = false end
function Door:openUp() self.open = true; self.entity:setPosition(0, 3) end
return Door
)");
    project.write("scripts/switch.lua", R"(
local Switch = { properties = { target = "Porta" } }
function Switch:update(dt)
    local door = scene.find(self.target)
    assert(door, "sem porta")
    assert(door == scene.find(self.target), "mesma entidade, mesmo objeto")
    if not self.done then
        door:script():openUp()
        self.done = true
    end
end
return Switch
)");
    Scene scene;
    scene.setScriptLoader(project.loader());
    Entity door = addScripted(scene, "Porta", "scripts/door.lua");
    addScripted(scene, "Alavanca", "scripts/switch.lua");
    scene.beginPlay();
    run(scene, 2);
    CHECK(scene.scripts()->failedCount() == 0);
    CHECK(door.get<TransformComponent>().position.y == doctest::Approx(3.0f));
}

TEST_CASE("destroy acontece no fim do passo e chama onDestroy") {
    FakeProject project;
    project.write("scripts/bomb.lua", R"(
local B = {}
function B:update(dt)
    if scene.time() > 0.1 then
        self.entity:destroy()
        assert(self.entity:valid(), "ainda existe até o fim do passo")
    end
end
function B:onDestroy() scene.find("Placar"):setName("explodiu") end
return B
)");
    Scene scene;
    scene.setScriptLoader(project.loader());
    Entity score = scene.createEntity("Placar");
    Entity bomb = addScripted(scene, "Bomba", "scripts/bomb.lua");
    scene.createEntity("Estilhaço"); // não é filho: continua
    Entity child = scene.createEntity("Pavio");
    scene.setParent(child, bomb);
    const UUID bombId = bomb.id();
    const UUID childId = child.id();
    scene.beginPlay();
    run(scene, 10);
    CHECK_FALSE(scene.findById(bombId));
    CHECK_FALSE(scene.findById(childId)); // filhos vão junto
    CHECK(scene.findByName("Estilhaço"));
    CHECK(score.name() == "explodiu");
    CHECK(scene.scripts()->instanceCount() == 0);
    CHECK(scene.scripts()->failedCount() == 0);
}

TEST_CASE("entidade criada por script ganha o próprio script no passo seguinte") {
    FakeProject project;
    project.write("scripts/mover.lua", kMover);
    project.write("scripts/spawner.lua", R"(
local S = {}
function S:start()
    local e = scene.create("Filhote", 5, 1)
    self.child = e
end
return S
)");
    Scene scene;
    scene.setScriptLoader(project.loader());
    addScripted(scene, "Ninho", "scripts/spawner.lua");
    scene.beginPlay();
    run(scene, 1);
    Entity spawned = scene.findByName("Filhote");
    REQUIRE(spawned);
    CHECK(spawned.get<TransformComponent>().position.x == doctest::Approx(5.0f));
    ScriptComponent component;
    component.path = "scripts/mover.lua";
    spawned.add<ScriptComponent>(component);
    run(scene, 31);
    CHECK(spawned.get<TransformComponent>().position.x == doctest::Approx(6.0f).epsilon(0.02));
}

TEST_CASE("instantiate cria um prefab a partir do script") {
    FakeProject project;
    Scene source;
    Entity crate = source.createEntity("Caixote");
    crate.add<BoxColliderComponent>();
    const entt::entity roots[] = {crate.handle()};
    project.files["prefabs/caixote.izprefab"] = SceneSerializer::entitiesToString(source, roots);
    project.write("scripts/factory.lua", R"(
local F = {}
function F:start()
    self.made = scene.instantiate("prefabs/caixote.izprefab", 3, 4, 5)
end
return F
)");
    Scene scene;
    scene.setScriptLoader(project.loader());
    addScripted(scene, "Fábrica", "scripts/factory.lua");
    scene.beginPlay();
    run(scene, 1);
    Entity made = scene.findByName("Caixote");
    REQUIRE(made);
    CHECK(made.has<BoxColliderComponent>());
    CHECK(made.get<TransformComponent>().position.x == doctest::Approx(3.0f));
    CHECK(made.get<TransformComponent>().position.y == doctest::Approx(4.0f));
    CHECK(made.get<TransformComponent>().position.z == doctest::Approx(5.0f));
}

TEST_CASE("física pelo script: velocidade, impulso e raycast") {
    FakeProject project;
    project.write("scripts/kick.lua", R"(
local K = {}
function K:update(dt)
    if not self.kicked then
        self.entity:applyImpulse(0, 0, 200) -- 20 kg: +10 m/s para cima
        self.kicked = true
    end
    local vx, vy, vz = self.entity:velocity()
    self.maxVz = math.max(self.maxVz or 0, vz)
    local hit = scene.raycast(-5, 0, 0.5, 5, 0, 0.5)
    if hit and hit.entity:name() == "Parede" and hit.nx < -0.9 and math.abs(hit.x - 2.5) < 0.01 then
        scene.find("Parede"):setName("Parede achada")
    end
end
return K
)");
    Scene scene;
    scene.setScriptLoader(project.loader());
    Entity floor = scene.createEntity("Chão");
    floor.get<TransformComponent>().position = {0, 0, -0.5f};
    floor.get<TransformComponent>().scale = {40, 40, 1};
    floor.add<BoxColliderComponent>();
    Entity wall = scene.createEntity("Parede");
    wall.get<TransformComponent>().position = {3, 0, 2};
    wall.get<TransformComponent>().scale = {1, 4, 4};
    wall.add<BoxColliderComponent>();
    Entity ball = addScripted(scene, "Bola", "scripts/kick.lua", {0, 0, 0.5f});
    ball.add<SphereColliderComponent>();
    RigidBodyComponent body;
    body.mass = 20.0f;
    ball.add<RigidBodyComponent>(body);
    scene.beginPlay();
    run(scene, 20);
    CHECK(ball.get<TransformComponent>().position.z > 2.0f);
    CHECK(scene.scripts()->failedCount() == 0);
    CHECK(wall.name() == "Parede achada");
}

TEST_CASE("trampolim lança o personagem mesmo apoiado no chão") {
    FakeProject project;
    project.write("scripts/spring.lua", R"(
local S = {}
function S:update(dt)
    local player = scene.find("Jogador")
    if player:grounded() and not self.used then
        local vx = player:velocity()
        player:setVelocity(vx, 0, 15)
        self.used = true
    end
end
return S
)");
    Scene scene;
    scene.setScriptLoader(project.loader());
    Entity floor = scene.createEntity("Chão");
    floor.get<TransformComponent>().position = {0, 0, -0.5f};
    floor.get<TransformComponent>().scale = {40, 40, 1};
    floor.add<BoxColliderComponent>();
    Entity player = scene.createEntity("Jogador");
    CapsuleColliderComponent capsule;
    capsule.offset = {0, 0, 0.85f};
    player.add<CapsuleColliderComponent>(capsule);
    player.add<CharacterControllerComponent>();
    addScripted(scene, "Mola", "scripts/spring.lua");
    scene.beginPlay();
    float peak = 0.0f;
    for (int i = 0; i < 90; ++i) {
        run(scene, 1);
        peak = std::max(peak, player.get<TransformComponent>().position.z);
    }
    CHECK(peak > 3.0f); // 15 m/s com gravidade 30: ~3,7 m acima do chão
}

TEST_CASE("entrada: apertar entre passos fixos não se perde") {
    FakeProject project;
    project.write("scripts/input.lua", R"(
local I = {}
function I:update(dt)
    if input.actionPressed() then self.entity:move(1, 0) end
    if input.moveY() < -0.5 then self.entity:move(0, -1) end
end
return I
)");
    Scene scene;
    scene.setScriptLoader(project.loader());
    Entity e = addScripted(scene, "E", "scripts/input.lua");
    scene.beginPlay();
    run(scene, 1);
    // Quadro com o botão apertado, mas sem passo fixo nele (tela rápida).
    PlayerInput press;
    press.actionPressed = true;
    press.actionHeld = true;
    scene.update(kDt * 0.3f, press);
    PlayerInput held;
    held.actionHeld = true;
    held.moveY = -1.0f;
    scene.update(kDt * 0.3f, held);
    scene.fixedUpdate(kDt);
    scene.fixedUpdate(kDt);
    const glm::vec3 p = e.get<TransformComponent>().position;
    CHECK(p.x == doctest::Approx(1.0f)); // uma vez só
    CHECK(p.y == doctest::Approx(-2.0f));
}

TEST_CASE("entrada: ações com nome do mapa de controles") {
    FakeProject project;
    project.write("scripts/acoes.lua", R"(
local A = {}
function A:update(dt)
    if input.pressed("atacar") then self.entity:move(1, 0) end
    if input.released("atacar") then self.entity:move(0, 1) end
    if input.down("correr") then self.entity:move(0, 0, input.value("correr")) end
    if input.pressed("pular") then self.entity:move(-1, 0) end
end
return A
)");
    Scene scene;
    scene.setScriptLoader(project.loader());
    Entity e = addScripted(scene, "E", "scripts/acoes.lua");
    scene.beginPlay();

    const auto frame = [](bool attackPressed, bool attackReleased, float run) {
        PlayerInput input;
        input.actions.push_back({"pular", 0.0f, false, false, false});
        input.actions.push_back({"atacar", attackPressed ? 1.0f : 0.0f, attackPressed, attackPressed, attackReleased});
        input.actions.push_back({"correr", run, run >= 0.5f, false, false});
        return input;
    };
    // Apertou num quadro sem passo fixo: o próximo passo ainda vê.
    scene.update(kDt * 0.3f, frame(true, false, 0.0f));
    scene.update(kDt * 0.3f, frame(false, false, 0.0f));
    scene.fixedUpdate(kDt);
    scene.update(kDt, frame(false, true, 0.75f));
    scene.fixedUpdate(kDt);
    const glm::vec3 p = e.get<TransformComponent>().position;
    CHECK(p.x == doctest::Approx(1.0f));
    CHECK(p.y == doctest::Approx(1.0f));
    CHECK(p.z == doctest::Approx(0.75f));
    CHECK(scene.scripts()->failedCount() == 0);
}

TEST_CASE("entrada: ação que não existe dá erro com a lista; sem mapa, as embutidas funcionam") {
    ErrorCapture capture;
    FakeProject project;
    project.write("scripts/errada.lua", R"(
local A = {}
function A:update(dt)
    if input.pressed("atakar") then end
end
return A
)");
    project.write("scripts/embutida.lua", R"(
local B = {}
function B:update(dt)
    if input.pressed("pular") then self.entity:move(0, 0, 1) end
    self.entity:move(input.value("direita") - input.value("esquerda"), 0)
end
return B
)");
    Scene scene;
    scene.setScriptLoader(project.loader());
    addScripted(scene, "Errada", "scripts/errada.lua");
    Entity ok = addScripted(scene, "Certa", "scripts/embutida.lua");
    scene.beginPlay();
    PlayerInput mapped;
    for (const char* name : {"direita", "esquerda", "pular", "atacar"}) {
        mapped.actions.push_back({name, 0.0f, false, false, false});
    }
    scene.update(kDt, mapped);
    scene.fixedUpdate(kDt);
    CHECK(capture.errors().find("a ação 'atakar' não existe") != std::string::npos);
    CHECK(capture.errors().find("Ações: direita, esquerda, pular, atacar") != std::string::npos);
    CHECK(scene.scripts()->failedCount() == 1);

    // Testes e replays que só preenchem os campos do personagem.
    PlayerInput plain;
    plain.moveX = -1.0f;
    plain.jumpPressed = true;
    plain.jumpHeld = true;
    scene.update(kDt, plain);
    scene.fixedUpdate(kDt);
    const glm::vec3 p = ok.get<TransformComponent>().position;
    CHECK(p.x == doctest::Approx(-1.0f)); // um passo andando para a esquerda
    CHECK(p.z == doctest::Approx(1.0f));
}

TEST_CASE("sandbox: sem io, os, dofile; load só aceita texto") {
    FakeProject project;
    project.write("scripts/sandbox.lua", R"(
local S = {}
function S:start()
    assert(io == nil and os == nil and dofile == nil and loadfile == nil, "bibliotecas perigosas")
    assert(load("return 1 + 1")() == 2, "load de texto funciona")
    local f = load(string.dump(function() end))
    assert(f == nil, "bytecode recusado")
    assert(math.clamp(5, 0, 1) == 1 and math.lerp(0, 10, 0.5) == 5 and math.sign(-3) == -1)
    assert(math.approach(0, 10, 3) == 3 and math.approach(9, 10, 3) == 10)
    self.entity:setName("seguro")
end
return S
)");
    Scene scene;
    scene.setScriptLoader(project.loader());
    Entity e = addScripted(scene, "Caixa de areia", "scripts/sandbox.lua");
    scene.beginPlay();
    run(scene, 1);
    CHECK(scene.scripts()->failedCount() == 0);
    CHECK(e.name() == "seguro");
}

TEST_CASE("require carrega módulos do projeto uma vez") {
    FakeProject project;
    project.write("scripts/util.lua", "loads = (loads or 0) + 1\nreturn { double = function(x) return x * 2 end }\n");
    project.write("scripts/a.lua", R"(
local util = require("scripts/util")
local A = {}
function A:start() self.entity:setPosition(util.double(2), loads) end
return A
)");
    Scene scene;
    scene.setScriptLoader(project.loader());
    Entity a = addScripted(scene, "A", "scripts/a.lua");
    Entity b = addScripted(scene, "B", "scripts/a.lua");
    scene.beginPlay();
    run(scene, 1);
    CHECK(a.get<TransformComponent>().position.x == doctest::Approx(4.0f));
    CHECK(b.get<TransformComponent>().position.y == doctest::Approx(1.0f));
}

TEST_CASE("print e log vão para o log da engine com arquivo e linha") {
    ErrorCapture capture;
    FakeProject project;
    project.write("scripts/talk.lua", "local T = {}\nfunction T:start()\n  print('ola', 42, true)\n  log.warn('cuidado')\nend\nreturn T\n");
    Scene scene;
    scene.setScriptLoader(project.loader());
    addScripted(scene, "T", "scripts/talk.lua");
    scene.beginPlay();
    run(scene, 1);
    const std::string all = capture.all();
    CHECK(scene.scripts()->failedCount() == 0);
    CHECK(all.find("[scripts/talk.lua:3] ola  42  true") != std::string::npos);
    CHECK(all.find("[scripts/talk.lua:4] cuidado") != std::string::npos);
}

TEST_CASE("sons e visibilidade pedidos por script") {
    FakeProject project;
    project.write("scripts/fx.lua", R"(
local F = {}
function F:start()
    self.entity:playSound()
    self.entity:setVisible(false)
    scene.playSound("sons/moeda.wav", 1, 2)
end
return F
)");
    Scene scene;
    scene.setScriptLoader(project.loader());
    Entity e = addScripted(scene, "Moeda", "scripts/fx.lua");
    e.add<MeshRendererComponent>();
    AudioSourceComponent source;
    source.clip = "sons/brilho.wav";
    source.playOnStart = false;
    e.add<AudioSourceComponent>(source);
    scene.beginPlay();
    run(scene, 1);
    CHECK(e.get<AudioSourceStateComponent>().playRequests == 1);
    CHECK_FALSE(e.get<MeshRendererComponent>().visible);
    const auto requests = scene.takeSoundRequests();
    REQUIRE(requests.size() == 1);
    CHECK(requests[0].clip == "sons/moeda.wav");
    CHECK(requests[0].position.x == doctest::Approx(1.0f));
}

TEST_CASE("fim do jogo chama onDestroy e solta tudo") {
    FakeProject project;
    project.write("scripts/bye.lua", "local B = {}\nfunction B:onDestroy() scene.find('Log'):setName('tchau') end\nreturn B\n");
    Scene scene;
    scene.setScriptLoader(project.loader());
    Entity logEntity = scene.createEntity("Log");
    addScripted(scene, "B", "scripts/bye.lua");
    scene.beginPlay();
    run(scene, 1);
    scene.endPlay();
    CHECK(logEntity.name() == "tchau");
    CHECK_FALSE(scene.scripts());
}

TEST_CASE("inspectScript lista propriedades e acusa erros") {
    const ScriptInfo info = inspectScript(kMover, "scripts/mover.lua");
    CHECK(info.error.empty());
    REQUIRE(info.properties.size() == 3);
    CHECK(info.properties[0].name == "active"); // ordem alfabética
    CHECK(std::get<bool>(info.properties[0].value) == true);
    CHECK(info.properties[1].name == "label");
    CHECK(std::get<std::string>(info.properties[1].value) == "x");
    CHECK(info.properties[2].name == "speed");
    CHECK(std::get<double>(info.properties[2].value) == doctest::Approx(2.0));
    CHECK_FALSE(info.properties[2].integer); // 2.0 é decimal no Lua

    const ScriptInfo counts = inspectScript("return { properties = { vidas = 3 } }", "scripts/c.lua");
    REQUIRE(counts.properties.size() == 1);
    CHECK(counts.properties[0].integer);

    const ScriptInfo broken = inspectScript("return {", "scripts/x.lua");
    CHECK(broken.error.find("scripts/x.lua:1") != std::string::npos);

    // Só compilar acusa a mesma linha, sem rodar nada (um laço infinito não trava).
    CHECK(checkScriptSyntax("return {", "scripts/x.lua").find("scripts/x.lua:1") != std::string::npos);
    CHECK(checkScriptSyntax("while true do end\nreturn {}", "scripts/l.lua").empty());

    const ScriptInfo templ = inspectScript(scriptTemplate("Porta"), "scripts/porta.lua");
    CHECK(templ.error.empty());
    CHECK(templ.properties.size() == 1);
}

TEST_CASE("ScriptComponent é salvo e lido com as propriedades") {
    Scene scene;
    Entity e = addScripted(scene, "Porta", "scripts/porta.lua");
    auto& props = e.get<ScriptComponent>().properties;
    props["altura"] = 3.5;
    props["aberta"] = true;
    props["alvo"] = std::string("Jogador");
    const std::string text = SceneSerializer::toString(scene);
    Scene loaded;
    REQUIRE(SceneSerializer::fromString(loaded, text));
    Entity copy = loaded.findByName("Porta");
    REQUIRE(copy);
    const auto& c = copy.get<ScriptComponent>();
    CHECK(c.path == "scripts/porta.lua");
    CHECK(std::get<double>(c.properties.at("altura")) == doctest::Approx(3.5));
    CHECK(std::get<bool>(c.properties.at("aberta")) == true);
    CHECK(std::get<std::string>(c.properties.at("alvo")) == "Jogador");
}

TEST_CASE("fileScriptLoader não sai da pasta do projeto") {
    const ScriptLoader loader = fileScriptLoader(IZI_SAMPLES_DIR "/demo");
    CHECK_FALSE(loader.load("../../CMakeLists.txt"));
    CHECK_FALSE(loader.load("/etc/hostname"));
    CHECK(loader.load("cenas/demo.izscene"));
    CHECK(loader.version("cenas/demo.izscene") != 0);
}

TEST_CASE("cena sem projeto: scripts não rodam e não derrubam nada") {
    Scene scene;
    addScripted(scene, "Solto", "scripts/x.lua");
    scene.beginPlay();
    run(scene, 2);
    CHECK_FALSE(scene.scripts());
}

TEST_CASE("script controla luz spot") {
    FakeProject project;
    project.write("scripts/holofote.lua", R"(
local H = {}
function H:start()
    self.entity:setLight(50, 20)
    self.entity:setSpot(25, 10)
    local i, r = self.entity:light()
    self.ok = (i == 50 and r == 20)
end
return H
)");
    Scene scene;
    scene.setScriptLoader(project.loader());
    Entity e = addScripted(scene, "Holofote", "scripts/holofote.lua");
    e.add<SpotLightComponent>();
    scene.beginPlay();
    run(scene, 1);
    const auto& spot = e.get<SpotLightComponent>();
    CHECK(spot.intensity == doctest::Approx(50.0f));
    CHECK(spot.range == doctest::Approx(20.0f));
    CHECK(spot.outerAngle == doctest::Approx(25.0f));
    CHECK(spot.innerAngle == doctest::Approx(10.0f));
    CHECK(scene.scripts()->failedCount() == 0);
}

// ---------------------------------------------------------------------------
// Eventos: gatilhos, toques e corrotinas
// ---------------------------------------------------------------------------
namespace {

// Chão grande e um jogador em `x`, de pé no chão.
Entity addFloorAndPlayer(Scene& scene, float x) {
    Entity floor = scene.createEntity("Chão");
    floor.get<TransformComponent>().position = {0, 0, -0.5f};
    floor.get<TransformComponent>().scale = {60, 20, 1};
    floor.add<BoxColliderComponent>();
    Entity player = scene.createEntity("Jogador");
    player.get<TransformComponent>().position = {x, 0, 0};
    CapsuleColliderComponent capsule;
    capsule.offset = {0, 0, 0.85f};
    player.add<CapsuleColliderComponent>(capsule);
    player.add<CharacterControllerComponent>();
    return player;
}

const char* kCounter = R"(
local C = {}
function C:start() self.enter, self.exit, self.last = 0, 0, "" end
function C:onEnter(other) self.enter = self.enter + 1; self.last = other:name() end
function C:onExit(other) self.exit = self.exit + 1 end
function C:update(dt) self.entity:setName(self.enter .. "/" .. self.exit .. ":" .. self.last) end
return C
)";

} // namespace

TEST_CASE("gatilho avisa quando o jogador entra e sai") {
    FakeProject project;
    project.write("scripts/contador.lua", kCounter);
    project.write("scripts/jogador.lua", R"(
local J = {}
function J:start() self.areas = 0 end
function J:onTriggerEnter(area) self.areas = self.areas + 1; self.entity:setName("Jogador em " .. area:id()) end
return J
)");
    Scene scene;
    scene.setScriptLoader(project.loader());
    Entity player = addFloorAndPlayer(scene, -4.0f);
    ScriptComponent playerScript;
    playerScript.path = "scripts/jogador.lua";
    player.add<ScriptComponent>(playerScript);
    Entity area = addScripted(scene, "Area", "scripts/contador.lua", {0, 0, 1});
    TriggerComponent trigger;
    trigger.size = {1, 4, 3};
    area.add<TriggerComponent>(trigger);
    // Uma caixa que cai dentro da área não conta: o gatilho é só do jogador.
    Entity crate = scene.createEntity("Caixa");
    crate.get<TransformComponent>().position = {0, 0, 2};
    crate.add<BoxColliderComponent>();
    crate.add<RigidBodyComponent>();

    scene.beginPlay();
    run(scene, 10);
    CHECK(area.name() == "0/0:");
    PlayerInput right;
    right.moveX = 1.0f;
    for (int i = 0; i < 240 && player.get<TransformComponent>().position.x < 4.0f; ++i) {
        run(scene, 1, right);
    }
    REQUIRE(player.get<TransformComponent>().position.x > 4.0f);
    run(scene, 2);
    CHECK(area.name() == "1/1:Jogador");
    CHECK(player.name() == "Jogador em " + area.id().toString());
    CHECK(scene.scripts()->failedCount() == 0);
}

TEST_CASE("gatilho de uma vez só dispara na primeira entrada") {
    FakeProject project;
    project.write("scripts/contador.lua", kCounter);
    Scene scene;
    scene.setScriptLoader(project.loader());
    addFloorAndPlayer(scene, -3.0f);
    Entity area = addScripted(scene, "Area", "scripts/contador.lua", {0, 0, 1});
    TriggerComponent trigger;
    trigger.size = {1, 4, 3};
    trigger.once = true;
    area.add<TriggerComponent>(trigger);
    scene.beginPlay();
    PlayerInput input;
    for (const float direction : {1.0f, -1.0f, 1.0f}) {
        input.moveX = direction;
        run(scene, 90, input); // 1,5 s a 5 m/s: atravessa a área de um lado ao outro
    }
    run(scene, 2);
    CHECK(area.name() == "1/1:Jogador");
}

TEST_CASE("onTouch avisa uma vez, mesmo com o corpo parado no chão") {
    FakeProject project;
    project.write("scripts/caixa.lua", R"(
local B = {}
function B:start() self.touches, self.ends = 0, 0 end
function B:onTouch(other) self.touches = self.touches + 1; self.other = other end
function B:onTouchEnd(other) self.ends = self.ends + 1 end
function B:update(dt)
    local list = self.entity:touching()
    local name = self.other and self.other:name() or "-"
    self.entity:setName(self.touches .. "/" .. self.ends .. ":" .. name .. ":" .. #list)
end
return B
)");
    Scene scene;
    scene.setScriptLoader(project.loader());
    Entity floor = scene.createEntity("Chão");
    floor.get<TransformComponent>().position = {0, 0, -0.5f};
    floor.get<TransformComponent>().scale = {20, 20, 1};
    floor.add<BoxColliderComponent>();
    Entity crate = addScripted(scene, "Caixa", "scripts/caixa.lua", {0, 0, 2});
    crate.add<BoxColliderComponent>();
    crate.add<RigidBodyComponent>();
    scene.beginPlay();
    run(scene, 300); // cai, quica e dorme (a Jolt para de relatar o contato)
    CHECK(crate.name() == "1/0:Chão:1");
    CHECK(scene.scripts()->failedCount() == 0);

    // Tirar a caixa do chão termina o toque.
    crate.get<TransformComponent>().position = {0, 0, 6};
    run(scene, 10);
    CHECK(crate.name() == "1/1:Chão:0");
}

TEST_CASE("personagem recebe onTouch do que encosta") {
    FakeProject project;
    project.write("scripts/toque.lua", R"(
local T = {}
function T:onTouch(other) if other:name() == "Parede" then self.entity:setName("bateu") end end
return T
)");
    Scene scene;
    scene.setScriptLoader(project.loader());
    Entity player = addFloorAndPlayer(scene, 0.0f);
    ScriptComponent script;
    script.path = "scripts/toque.lua";
    player.add<ScriptComponent>(script);
    Entity wall = scene.createEntity("Parede");
    wall.get<TransformComponent>().position = {2, 0, 1.5f};
    wall.get<TransformComponent>().scale = {0.5f, 6, 3};
    wall.add<BoxColliderComponent>();
    scene.beginPlay();
    PlayerInput right;
    right.moveX = 1.0f;
    run(scene, 60, right);
    CHECK(player.name() == "bateu");
}

TEST_CASE("spawn e wait esperam sem travar o jogo") {
    FakeProject project;
    project.write("scripts/espera.lua", R"(
local W = {}
function W:start()
    self.passos = 0
    spawn(function()
        self.entity:setName("comecou")
        wait(0.5)
        self.entity:setName("meio")
        wait(0.5)
        self.entity:setName("fim " .. self.passos)
    end)
    local outra = spawn(function() wait(0.2); self.entity:setName("cancelada não roda") end)
    cancel(outra)
end
function W:update(dt) self.passos = self.passos + 1 end
return W
)");
    Scene scene;
    scene.setScriptLoader(project.loader());
    Entity e = addScripted(scene, "E", "scripts/espera.lua");
    scene.beginPlay();
    run(scene, 1);
    CHECK(e.name() == "comecou");
    run(scene, 25); // 0,43 s
    CHECK(e.name() == "comecou");
    run(scene, 10); // 0,6 s
    CHECK(e.name() == "meio");
    run(scene, 40); // 1,27 s
    CHECK(e.name().starts_with("fim "));
    CHECK(scene.scripts()->failedCount() == 0);
}

TEST_CASE("wait fora de spawn e erro numa corrotina desligam só o script") {
    ErrorCapture capture;
    FakeProject project;
    project.write("scripts/fora.lua", R"(
local F = {}
function F:start() wait(1) end
return F
)");
    project.write("scripts/quebra.lua", R"(
local Q = {}
function Q:start() spawn(function() wait(0.1); local x = nil; x.campo = 1 end) end
return Q
)");
    project.write("scripts/some.lua", R"(
local S = {}
function S:start()
    spawn(function() while true do wait(0.05); self.entity:move(1, 0) end end)
    spawn(function() wait(0.3); self.entity:destroy() end)
end
return S
)");
    Scene scene;
    scene.setScriptLoader(project.loader());
    addScripted(scene, "Fora", "scripts/fora.lua");
    addScripted(scene, "Quebra", "scripts/quebra.lua");
    addScripted(scene, "Some", "scripts/some.lua");
    scene.beginPlay();
    run(scene, 60);
    const std::string errors = capture.errors();
    CHECK(errors.find("wait() só funciona dentro de spawn") != std::string::npos);
    CHECK(errors.find("scripts/quebra.lua:3") != std::string::npos);
    CHECK(scene.scripts()->failedCount() == 2);
    CHECK_FALSE(scene.findByName("Some")); // a corrotina sem fim sumiu junto com a entidade
}

TEST_CASE("gatilho é salvo e lido") {
    Scene scene;
    Entity area = scene.createEntity("Area");
    TriggerComponent trigger;
    trigger.size = {3, 4, 5};
    trigger.offset = {0, 0, 1};
    trigger.target = TriggerTarget::Anything;
    trigger.once = true;
    area.add<TriggerComponent>(trigger);
    Scene loaded;
    REQUIRE(SceneSerializer::fromString(loaded, SceneSerializer::toString(scene)));
    Entity again = loaded.findByName("Area");
    REQUIRE(again);
    REQUIRE(again.has<TriggerComponent>());
    const auto& read = again.get<TriggerComponent>();
    CHECK(read.size == glm::vec3(3, 4, 5));
    CHECK(read.offset == glm::vec3(0, 0, 1));
    CHECK(read.target == TriggerTarget::Anything);
    CHECK(read.once);
}

TEST_CASE("scripts leem e controlam juntas; onJointBreak avisa uma vez") {
    FakeProject project;
    project.write("scripts/alavanca.lua", R"(
local A = {}
function A:start() self.quebras = 0; self.entity:setMotor(90, 100000) end
function A:onJointBreak(outro) self.quebras = self.quebras + 1; self.outro = outro end
function A:update(dt)
    local e = self.entity
    if e:jointAngle() > 45 and not self.parou then
        self.parou = true
        e:setMotor(0)
    end
    if self.parou and not self.cortou then
        self.cortou = true
        self.forca = e:jointForce()
        e:breakJoint()
    end
    local outro = self.outro and self.outro:name() or "mundo"
    e:setName(self.quebras .. ":" .. tostring(e:jointBroken()) .. ":" .. outro)
end
return A
)");
    Scene scene;
    scene.setScriptLoader(project.loader());
    scene.physicsSettings().gravity = {0, 0, 0};
    Entity lever = addScripted(scene, "Alavanca", "scripts/alavanca.lua", {0, 0, 2});
    lever.get<TransformComponent>().scale = {2, 0.2f, 0.2f};
    lever.add<BoxColliderComponent>();
    lever.add<RigidBodyComponent>();
    lever.add<JointComponent>();
    scene.beginPlay();
    run(scene, 90);
    CHECK(scene.scripts()->failedCount() == 0);
    CHECK(lever.name() == "1:true:mundo");
    CHECK(lever.get<JointComponent>().motorTorque == doctest::Approx(100000.0f)); // setMotor(0) manteve a força
    CHECK(lever.get<JointStateComponent>().angle > 45.0f);
    CHECK(scene.physics()->jointCount() == 0);
}

TEST_CASE("scripts conversam com a máquina de estados e recebem eventos de animação") {
    FakeProject project;
    project.write("scripts/lutador.lua", R"(
local L = {}
function L:start() self.ouvidos = "" end
function L:onAnimationEvent(nome) self.ouvidos = self.ouvidos .. nome .. ";" end
function L:update(dt)
    local e = self.entity
    if not self.atacou then
        self.atacou = true
        e:triggerAnim("atacar")
        e:setAnimParam("raiva", true)
    end
    e:setName(e:animState() .. "|" .. e:animParam("raiva") .. "|" .. self.ouvidos)
end
return L
)");
    Scene scene;
    scene.setScriptLoader(project.loader());
    scene.setClipDurations([](const std::string&, const std::string&) { return 1.0f; });
    Entity fighter = addScripted(scene, "Lutador", "scripts/lutador.lua");
    Entity model = scene.createEntity("Modelo"); // o animador fica no filho
    MeshRendererComponent renderer;
    renderer.mesh = "lutador.glb";
    model.add<MeshRendererComponent>(renderer);
    AnimatorComponent animator;
    animator.followCharacter = false;
    AnimationGraph& g = animator.graph;
    g.enabled = true;
    g.params = {{"atacar", AnimParamType::Trigger, 0.0f}};
    g.states = {{"Parado", "idle", 1.0f, true, "", {}}, {"Golpe", "golpe", 2.0f, false, "", {}}};
    AnimTransition attack;
    attack.to = "Golpe";
    attack.conditions = {{"atacar", AnimCompare::IsTrue, 0.0f}};
    g.transitions = {attack};
    g.events = {{"golpe", 0.5f, "acertou"}};
    model.add<AnimatorComponent>(animator);
    scene.setParent(model, fighter);
    scene.beginPlay();
    run(scene, 30); // golpe com velocidade 2: o evento em 0,5 s chega em 0,25 s
    CHECK(scene.scripts()->failedCount() == 0);
    CHECK(fighter.name() == "Golpe|1.0|acertou;");
}

TEST_CASE("camera: tomadas por script, alvo, tremor e devolver o controle") {
    FakeProject project;
    project.write("scripts/director.lua", R"(
local Director = {}
function Director:start() self.frame = 0 end
function Director:update(dt)
    self.frame = self.frame + 1
    if self.frame == 1 then
        assert(not camera.scripted())
        camera.shot("Close", 0)
        camera.shake(0.5)
    elseif self.frame == 3 then
        assert(camera.scripted())
        assert(camera.zone():name() == "Close")
        camera.fixed(2, -9, 4, 0)
    elseif self.frame == 5 then
        assert(camera.zone() == nil)
        local x, y, z = camera.position()
        assert(math.abs(x - 2) < 0.01 and math.abs(y + 9) < 0.01 and math.abs(z - 4) < 0.01, "fixa")
        camera.release(0)
    elseif self.frame == 7 then
        assert(not camera.scripted())
        assert(camera.zone() == nil, "zona só por script não volta sozinha")
    end
end
return Director
)");
    project.write("scripts/bad.lua", R"(
local Bad = {}
function Bad:start() camera.shot("Diretor") end
return Bad
)");
    ErrorCapture capture;
    Scene scene;
    scene.setScriptLoader(project.loader());
    Entity player = scene.createEntity("Jogador");
    Entity cameraEntity = scene.createEntity("Câmera");
    CameraComponent cameraComponent;
    cameraComponent.target = player.id();
    cameraEntity.add<CameraComponent>(cameraComponent);
    Entity close = scene.createEntity("Close");
    CameraZoneComponent zone;
    zone.size = {4, 4, 4};
    zone.scriptOnly = true;
    zone.mode = CameraMode::Fixed;
    zone.fixedPosition = {0, -4, 1};
    close.add<CameraZoneComponent>(zone);
    addScripted(scene, "Diretor", "scripts/director.lua");
    addScripted(scene, "Ruim", "scripts/bad.lua");
    scene.beginPlay();
    run(scene, 8);
    CHECK(scene.scripts()->failedCount() == 1);
    CHECK(capture.errors().find("Zona de câmera") != std::string::npos);
    const auto data = scene.activeCamera();
    REQUIRE(data);
    CHECK(data->position.y < -5.0f); // voltou ao enquadramento normal
}

TEST_CASE("script com valores absurdos não derruba a engine") {
    ErrorCapture capture;
    FakeProject project;
    project.write("scripts/caos.lua", R"(
local C = {}
local nan, inf = 0/0, math.huge
local vals = { nan, inf, -inf, 1e300, -1, 0, "texto", {}, true }
local function try(f, ...) pcall(f, ...) end
function C:start()
    local e = self.entity
    local alvo = scene.find("Caixa")
    for _, v in ipairs(vals) do
        try(e.setPosition, e, v, v, v)
        try(e.move, e, v, v, v)
        try(e.setRotation, e, v, v, v)
        try(e.setScale, e, v, v, v)
        try(e.setVelocity, alvo, v, v, v)
        try(e.applyImpulse, alvo, v, v, v)
        try(alvo.setScale, alvo, v)
        try(e.setColor, e, v, v, v, v)
        try(e.setEmissive, e, v)
        try(e.setLight, e, v, v)
        try(e.setSpot, e, v, v)
        try(e.setName, e, v)
        try(e.setAnimParam, e, v, v)
        try(e.playAnimation, e, v, v)
        try(e.child, e, v)
        try(e.has, e, v)
        try(e.isTouching, e, v)
        try(scene.find, v)
        try(scene.findById, v)
        try(scene.create, v, v, v, v)
        try(scene.instantiate, v, v, v, v)
        try(scene.instantiate, "../../fora.izprefab", 0, 0)
        try(scene.raycast, v, v, v, v, v, v)
        try(scene.setGravity, v, v, v)
        try(scene.playSound, v, v, v, v, v)
        try(camera.fixed, v, v, v, v)
        try(camera.shake, v, v)
        try(camera.shot, v, v)
        try(camera.target, v)
        try(camera.release, v)
        try(math.clamp, v, v, v)
        try(math.approach, v, v, v)
        try(spawn, v)
        try(wait, v)
        try(cancel, v)
        try(input.pressed, v)
    end
    try(e.setName, e, string.rep("\255", 10))
    try(string.rep, "x", 2^40) -- memória que não existe: erro, não queda
    e:destroy()
    try(e.setPosition, e, 1, 1, 1)
end
function C:update(dt)
    self.entity:move(0, 0, 0)
end
return C
)");
    Scene scene;
    scene.setScriptLoader(project.loader());
    Entity box = scene.createEntity("Caixa");
    box.get<TransformComponent>().position = {0, 0, 3};
    RigidBodyComponent body;
    body.type = BodyType::Dynamic;
    box.add<RigidBodyComponent>(body);
    box.add<BoxColliderComponent>();
    Entity e = addScripted(scene, "Caos", "scripts/caos.lua");
    e.add<PointLightComponent>();
    e.add<MeshRendererComponent>();
    scene.beginPlay();
    run(scene, 30);
    for (auto [entity, t] : scene.registry().view<TransformComponent>().each()) {
        (void)entity;
        (void)t;
    }
    (void)scene.activeCamera();
    const std::string saved = SceneSerializer::toString(scene);
    CHECK_FALSE(saved.empty());
    scene.endPlay();
}

TEST_CASE("script que come memória sem fim para com erro") {
    ErrorCapture capture;
    FakeProject project;
    project.write("scripts/fome.lua", R"(
local F = {}
function F:update(dt)
    self.t = self.t or {}
    for i = 1, 100 do
        self.t[#self.t + 1] = string.rep("x", 8 * 1024 * 1024) .. #self.t
    end
end
return F
)");
    project.write("scripts/mover.lua", kMover);
    Scene scene;
    scene.setScriptLoader(project.loader());
    addScripted(scene, "Fome", "scripts/fome.lua");
    Entity good = addScripted(scene, "Bom", "scripts/mover.lua");
    scene.beginPlay();
    run(scene, 3);
    CHECK(scene.scripts()->failedCount() == 1);
    CHECK(capture.errors().find("memory") != std::string::npos);
    // O estado da que parou é solto: a memória volta para as outras.
    CHECK(scene.scripts()->memoryUsed() < 64u * 1024 * 1024);
    run(scene, 60);
    CHECK(good.get<TransformComponent>().position.x > 1.0f);
    scene.endPlay();
}
