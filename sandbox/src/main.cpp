// Sandbox: cena de teste da engine.
// Personagem (placeholder) se movendo no plano de jogo, com cenário 3D em camadas.
//   A/D ou setas: andar    Espaço/W/↑: pular    R: reiniciar    Esc: sair

#include <cloth/core/Application.h>
#include <cloth/core/Input.h>
#include <cloth/core/Log.h>
#include <cloth/render/Primitives.h>
#include <cloth/render/Renderer.h>
#include <cloth/scene/SideCamera.h>
#include <cloth/world/GameplayPlane.h>

#include <glm/common.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace cloth;

namespace {

struct Prop {
    glm::vec3 center;
    glm::vec3 size;
    glm::vec4 color;
    DepthLayer layer;
};

// Parâmetros de movimento do personagem (unidades em metros e segundos).
constexpr float kRunSpeed = 6.5f;
constexpr float kGroundAccel = 60.0f;
constexpr float kAirAccel = 25.0f;
constexpr float kGravity = 32.0f;
constexpr float kJumpSpeed = 12.5f;
constexpr float kMaxFallSpeed = 30.0f;
constexpr float kCoyoteTime = 0.10f; // ainda pode pular logo após sair da borda
constexpr float kJumpBuffer = 0.12f; // pulo apertado um pouco antes de tocar o chão vale
constexpr glm::vec3 kPlayerSize{0.7f, 1.7f, 0.7f};
constexpr glm::vec3 kSpawn{-14.0f, 2.0f, 0.0f};

float approach(float value, float target, float step) {
    return value < target ? std::min(value + step, target) : std::max(value - step, target);
}

// Pseudo-aleatório determinístico para variar o cenário sem mudar a cada execução.
float hash01(int i) {
    const float s = std::sin(static_cast<float>(i) * 12.9898f) * 43758.5453f;
    return s - std::floor(s);
}

class Sandbox final : public Application {
public:
    Sandbox() : Application(AppConfig{.title = "Cloth Sandbox"}) {}

private:
    void onInit() override {
        cube_ = renderer().createMesh(primitives::cube());
        buildLevel();
        respawn();
        log::info("Sandbox pronto: {} objetos na cena", props_.size());
    }

    void buildLevel() {
        const glm::vec4 ground{0.32f, 0.30f, 0.27f, 1.0f};
        const glm::vec4 stone{0.45f, 0.43f, 0.40f, 1.0f};

        // Plano de jogo: colide com o jogador.
        props_.push_back({{-10.0f, -0.5f, 0.0f}, {30.0f, 1.0f, 4.0f}, ground, DepthLayer::Gameplay});
        props_.push_back({{24.0f, -0.5f, 0.0f}, {32.0f, 1.0f, 4.0f}, ground, DepthLayer::Gameplay});
        props_.push_back({{-4.0f, 0.5f, 0.0f}, {1.2f, 1.0f, 1.5f}, stone, DepthLayer::Gameplay});
        props_.push_back({{12.0f, 2.0f, 0.0f}, {3.0f, 0.5f, 2.5f}, stone, DepthLayer::Gameplay});
        props_.push_back({{17.5f, 3.6f, 0.0f}, {3.0f, 0.5f, 2.5f}, stone, DepthLayer::Gameplay});
        props_.push_back({{26.0f, 1.0f, 0.0f}, {2.0f, 2.0f, 2.0f}, stone, DepthLayer::Gameplay});
        props_.push_back({{-25.5f, 4.0f, 0.0f}, {1.0f, 10.0f, 4.0f}, stone, DepthLayer::Gameplay});

        // Fundo: terreno mais baixo e prédios em várias profundidades.
        props_.push_back({{0.0f, -3.5f, -32.0f}, {260.0f, 1.0f, 60.0f}, ground, DepthLayer::Background});
        for (int i = 0; i < 30; ++i) {
            const float depth = -10.0f - 9.0f * static_cast<float>(i % 4) - 6.0f * hash01(i);
            const float height = 6.0f + 18.0f * hash01(i + 100);
            const float width = 3.0f + 4.0f * hash01(i + 200);
            const float x = -60.0f + 6.5f * static_cast<float>(i) + 3.0f * hash01(i + 300);
            const float shade = 0.35f + 0.15f * hash01(i + 400);
            props_.push_back({{x, height * 0.5f - 3.0f, depth},
                              {width, height, width},
                              {shade, shade * 1.02f, shade * 1.08f, 1.0f},
                              DepthLayer::Background});
        }

        // Horizonte: massas enormes e distantes que a névoa quase apaga.
        for (int i = 0; i < 8; ++i) {
            const float x = -120.0f + 35.0f * static_cast<float>(i);
            const float height = 30.0f + 40.0f * hash01(i + 500);
            props_.push_back({{x, height * 0.5f - 3.0f, -110.0f - 20.0f * hash01(i + 600)},
                              {28.0f, height, 20.0f},
                              {0.4f, 0.42f, 0.46f, 1.0f},
                              DepthLayer::Far});
        }

        // Primeiro plano: colunas escuras entre a câmera e o jogador.
        for (float x : {-9.0f, 7.0f, 23.0f, 39.0f}) {
            props_.push_back({{x, 4.0f, 5.0f}, {0.9f, 12.0f, 0.9f}, {0.05f, 0.05f, 0.06f, 1.0f},
                              DepthLayer::Foreground});
        }
    }

    void respawn() {
        position_ = plane_.project(kSpawn);
        previousPosition_ = position_;
        velocity_ = glm::vec3{0.0f};
        camera_.snapTo(position_);
    }

    void onUpdate(float dt) override {
        if (input().pressed(SDL_SCANCODE_ESCAPE)) {
            quit();
        }
        if (input().pressed(SDL_SCANCODE_R)) {
            respawn();
        }
        if (jumpPressed()) {
            jumpBuffer_ = kJumpBuffer;
        }
        jumpBuffer_ = std::max(jumpBuffer_ - dt, 0.0f);
    }

    void onFixedUpdate(float dt) override {
        previousPosition_ = position_;

        const Input& in = input();
        const float right = (in.down(SDL_SCANCODE_D) || in.down(SDL_SCANCODE_RIGHT)) ? 1.0f : 0.0f;
        const float left = (in.down(SDL_SCANCODE_A) || in.down(SDL_SCANCODE_LEFT)) ? 1.0f : 0.0f;
        const float accel = grounded_ ? kGroundAccel : kAirAccel;
        velocity_.x = approach(velocity_.x, (right - left) * kRunSpeed, accel * dt);

        coyote_ = grounded_ ? kCoyoteTime : std::max(coyote_ - dt, 0.0f);
        if (jumpBuffer_ > 0.0f && coyote_ > 0.0f) {
            velocity_.y = kJumpSpeed;
            jumpBuffer_ = 0.0f;
            coyote_ = 0.0f;
        }

        // Soltar o botão no meio do pulo aumenta a gravidade: pulo de altura variável.
        const bool rising = velocity_.y > 0.0f;
        const float gravity = (rising && !jumpHeld()) ? kGravity * 2.2f : kGravity;
        velocity_.y = std::max(velocity_.y - gravity * dt, -kMaxFallSpeed);

        moveAndCollide(dt);

        if (position_.y < -20.0f) {
            respawn();
        }
    }

    // Colisão 2D (XY) contra a camada de jogo. Placeholder até integrar o Jolt Physics.
    void moveAndCollide(float dt) {
        const glm::vec2 half{kPlayerSize.x * 0.5f, kPlayerSize.y * 0.5f};

        auto overlaps = [&](const Prop& p) {
            const glm::vec2 ph{p.size.x * 0.5f, p.size.y * 0.5f};
            return std::abs(position_.x - p.center.x) < half.x + ph.x &&
                   std::abs(position_.y - p.center.y) < half.y + ph.y;
        };

        position_.x += velocity_.x * dt;
        for (const Prop& p : props_) {
            if (p.layer != DepthLayer::Gameplay || !overlaps(p)) {
                continue;
            }
            const float ph = p.size.x * 0.5f;
            position_.x = velocity_.x > 0.0f ? p.center.x - ph - half.x : p.center.x + ph + half.x;
            velocity_.x = 0.0f;
        }

        grounded_ = false;
        position_.y += velocity_.y * dt;
        for (const Prop& p : props_) {
            if (p.layer != DepthLayer::Gameplay || !overlaps(p)) {
                continue;
            }
            const float ph = p.size.y * 0.5f;
            if (velocity_.y <= 0.0f) {
                position_.y = p.center.y + ph + half.y;
                grounded_ = true;
            } else {
                position_.y = p.center.y - ph - half.y;
            }
            velocity_.y = 0.0f;
        }

        position_ = plane_.project(position_);
    }

    void onLateUpdate(float dt, float alpha) override {
        renderPosition_ = glm::mix(previousPosition_, position_, alpha);
        camera_.update(renderPosition_, velocity_, dt);
    }

    void onRender(float /*alpha*/) override {
        Renderer& r = renderer();
        if (!r.beginFrame(camera_.data(), environment_)) {
            return;
        }
        for (const Prop& p : props_) {
            r.draw(cube_, glm::scale(glm::translate(glm::mat4{1.0f}, p.center), p.size), p.color);
        }
        const glm::mat4 player = glm::scale(glm::translate(glm::mat4{1.0f}, renderPosition_), kPlayerSize);
        r.draw(cube_, player, {0.75f, 0.12f, 0.08f, 1.0f});
        r.endFrame();
    }

    bool jumpPressed() const {
        return input().pressed(SDL_SCANCODE_SPACE) || input().pressed(SDL_SCANCODE_W) ||
               input().pressed(SDL_SCANCODE_UP);
    }
    bool jumpHeld() const {
        return input().down(SDL_SCANCODE_SPACE) || input().down(SDL_SCANCODE_W) ||
               input().down(SDL_SCANCODE_UP);
    }

    MeshHandle cube_;
    std::vector<Prop> props_;
    GameplayPlane plane_;
    SideCamera camera_;
    Environment environment_;

    glm::vec3 position_{0.0f};
    glm::vec3 previousPosition_{0.0f};
    glm::vec3 renderPosition_{0.0f};
    glm::vec3 velocity_{0.0f};
    bool grounded_ = false;
    float coyote_ = 0.0f;
    float jumpBuffer_ = 0.0f;
};

} // namespace

int main() {
    Sandbox game;
    return game.run();
}
