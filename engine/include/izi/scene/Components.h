#pragma once

// Componentes da IziEngine.
//
// Como adicionar um componente novo (veja docs/ARCHITECTURE.md):
//   1. Declare o struct aqui, com kKey (nome no arquivo) e kLabel (nome na interface).
//   2. Inclua-o em SerializableComponents (fim deste arquivo).
//   3. Escreva write()/read() em src/scene/SceneSerializer.cpp.
//   4. Escreva drawComponent() no inspetor do editor (editor/src/panels/InspectorPanel.cpp).
// Sistemas que usam o componente ficam em src/scene/systems/.

#include "izi/audio/AudioBus.h"
#include "izi/core/UUID.h"
#include "izi/scene/SideCamera.h"
#include "izi/world/DepthLayer.h"

#include <glm/geometric.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <variant>

namespace izi {

// ---------------------------------------------------------------------------
// Identidade (toda entidade tem; gerenciados pela Scene)
// ---------------------------------------------------------------------------
struct IdComponent {
    UUID id;
};

struct NameComponent {
    std::string name;
};

// ---------------------------------------------------------------------------
// Componentes serializáveis (editáveis no editor e salvos no arquivo de cena)
// ---------------------------------------------------------------------------
struct TransformComponent {
    static constexpr const char* kKey = "transform";
    static constexpr const char* kLabel = "Transformação";

    glm::vec3 position{0.0f};
    glm::vec3 rotation{0.0f}; // graus (X, Y, Z), aplicados nessa ordem
    glm::vec3 scale{1.0f};

    glm::mat4 matrix() const {
        return glm::translate(glm::mat4(1.0f), position) *
               glm::mat4_cast(glm::quat(glm::radians(rotation))) *
               glm::scale(glm::mat4(1.0f), scale);
    }

    // Decompõe uma matriz (sem cisalhamento) em posição, rotação e escala.
    void setFromMatrix(const glm::mat4& m) {
        position = glm::vec3(m[3]);
        glm::vec3 axes[3] = {glm::vec3(m[0]), glm::vec3(m[1]), glm::vec3(m[2])};
        scale = {glm::length(axes[0]), glm::length(axes[1]), glm::length(axes[2])};
        if (glm::dot(glm::cross(axes[0], axes[1]), axes[2]) < 0.0f) {
            scale.x = -scale.x; // espelhado
        }
        for (int i = 0; i < 3; ++i) {
            if (std::abs(scale[i]) > 1e-8f) {
                axes[i] /= scale[i];
            }
        }
        const glm::quat q = glm::quat_cast(glm::mat3(axes[0], axes[1], axes[2]));
        rotation = glm::degrees(glm::eulerAngles(q));
        // Tira o ruído de ponto flutuante (0.39999998 -> 0.4, -0 -> 0): o inspetor e o
        // arquivo ficam limpos.
        for (glm::vec3* v : {&position, &rotation, &scale}) {
            for (int i = 0; i < 3; ++i) {
                const float rounded = std::round((*v)[i] * 1e4f) / 1e4f;
                if (std::abs((*v)[i] - rounded) < 2e-5f) {
                    (*v)[i] = rounded + 0.0f;
                }
            }
        }
    }
};

struct LayerComponent {
    static constexpr const char* kKey = "layer";
    static constexpr const char* kLabel = "Camada";

    DepthLayer layer = DepthLayer::Gameplay;
};

struct MeshRendererComponent {
    static constexpr const char* kKey = "meshRenderer";
    static constexpr const char* kLabel = "Malha e material";

    std::string mesh = "cube";
    // Material PBR (metallic/roughness). Cores em espaço linear.
    glm::vec4 color{0.8f, 0.8f, 0.8f, 1.0f}; // cor base (albedo); alfa 0 esconde
    float metallic = 0.0f;
    float roughness = 0.7f;
    glm::vec3 emissive{1.0f, 1.0f, 1.0f};
    float emissiveIntensity = 0.0f; // 0 = não emite luz
    bool castShadows = true;
    bool visible = true; // invisível: não desenha nem projeta sombra (scripts ligam/desligam)
};

// Luz pontual (lâmpadas, tochas, telas). Ilumina tudo dentro do alcance, sem sombra
// por enquanto. A posição é a da entidade no mundo (segue o pai).
struct PointLightComponent {
    static constexpr const char* kKey = "pointLight";
    static constexpr const char* kLabel = "Luz pontual";

    glm::vec3 color{1.0f, 0.78f, 0.52f}; // linear
    float intensity = 6.0f;               // 1 = o brilho do sol de intensidade 1 a 1 m
    float range = 8.0f;                   // metros; a luz some suavemente até zero aqui
};

// Luz spot (holofote, lanterna, poste com cúpula): ilumina um cone. Aponta para baixo
// (-Y local) e gira com a entidade; a rotação Z inclina o cone no plano de jogo.
struct SpotLightComponent {
    static constexpr const char* kKey = "spotLight";
    static constexpr const char* kLabel = "Luz spot";

    glm::vec3 color{1.0f, 0.86f, 0.66f}; // linear
    float intensity = 14.0f;              // como na luz pontual, no centro do cone
    float range = 12.0f;                  // metros
    float innerAngle = 18.0f;             // graus a partir do centro: brilho cheio até aqui
    float outerAngle = 32.0f;             // graus: a luz some no limite do cone
};

// Ângulos de um spot já limitados (0 < interno < externo <= 89 graus).
inline void clampSpotAngles(float& innerAngle, float& outerAngle) {
    outerAngle = outerAngle < 1.0f ? 1.0f : (outerAngle > 89.0f ? 89.0f : outerAngle);
    innerAngle = innerAngle < 0.0f ? 0.0f : (innerAngle > outerAngle - 0.5f ? outerAngle - 0.5f : innerAngle);
}

// Toca as animações do modelo da entidade (MeshRendererComponent com um modelo que tem
// esqueleto). Com `followCharacter`, escolhe sozinho entre parado, correndo, pulando e
// caindo, olhando o personagem da própria entidade ou de um pai (o caso comum: o
// personagem é o pai com o colisor, e o modelo animado é um filho).
struct AnimatorComponent {
    static constexpr const char* kKey = "animator";
    static constexpr const char* kLabel = "Animação";

    std::string clip = "idle"; // clipe tocado quando não segue um personagem
    float speed = 1.0f;
    bool loop = true;
    float crossfade = 0.15f;    // segundos de transição entre clipes

    bool followCharacter = true;
    bool faceMovement = true;   // gira o modelo para o lado em que o personagem anda
    std::string idleClip = "idle";
    std::string runClip = "run";
    std::string jumpClip = "jump";
    std::string fallClip = "fall";
};

// Som da cena: música, ambiente (vento, chuva) ou um som posicionado (máquina, rio).
// Com `spatial`, o volume cai com a distância até o ouvinte (o ponto que a câmera
// acompanha no plano de jogo) e o som vai para a esquerda ou direita conforme o lado.
struct AudioSourceComponent {
    static constexpr const char* kKey = "audioSource";
    static constexpr const char* kLabel = "Som";

    std::string clip;         // caminho no projeto ("sons/vento.ogg")
    AudioBus bus = AudioBus::Effects;
    float volume = 1.0f;
    float pitch = 1.0f;
    bool loop = true;
    bool playOnStart = true;
    bool spatial = true;
    float minDistance = 2.0f; // até aqui, volume cheio
    float maxDistance = 25.0f; // daqui em diante, silêncio
};

// Sons do personagem (desta entidade ou de um pai): pulo, pouso e passos. Os passos
// acompanham a distância percorrida no chão, então seguem a velocidade da corrida.
struct CharacterAudioComponent {
    static constexpr const char* kKey = "characterAudio";
    static constexpr const char* kLabel = "Sons do personagem";

    std::string jumpClip;
    std::string landClip;
    std::string stepClip;
    float volume = 0.8f;
    float stepDistance = 1.6f; // metros entre passos
    float pitchVariation = 0.08f; // ± variação aleatória, para não soar repetitivo
};

// Pai na hierarquia de entidades. A transformação da entidade passa a ser relativa ao pai.
// Não é um componente "de inspetor": é salvo como o campo "parent" da entidade.
// Use Scene::setParent para mudar (verifica ciclos e preserva a posição no mundo).
struct ParentComponent {
    UUID parent;
};

// Colisores no plano de jogo (XY). Só a camada de jogo colide. O tamanho é local,
// multiplicado pela escala; a rotação em Z da entidade gira a caixa (rampas!).
// Sem RigidBody2DComponent, o colisor é parte fixa do cenário.
struct BoxCollider2DComponent {
    static constexpr const char* kKey = "boxCollider2D";
    static constexpr const char* kLabel = "Colisor caixa 2D";

    glm::vec2 size{1.0f};
    glm::vec2 offset{0.0f};
    float friction = 0.6f;
    float restitution = 0.0f; // 0 = não quica, 1 = quica sem perder energia
};

struct CircleCollider2DComponent {
    static constexpr const char* kKey = "circleCollider2D";
    static constexpr const char* kLabel = "Colisor círculo 2D";

    float radius = 0.5f; // multiplicado pela maior escala entre X e Y
    glm::vec2 offset{0.0f};
    float friction = 0.6f;
    float restitution = 0.0f;
};

enum class BodyType : std::uint8_t {
    Static,    // não se move (igual a não ter corpo)
    Dynamic,   // cai, rola e é empurrado
    Kinematic, // segue a transformação (plataformas móveis), empurra os dinâmicos
};
const char* bodyTypeKey(BodyType type);   // "static", "dynamic", "kinematic"
const char* bodyTypeLabel(BodyType type); // "Estático", "Dinâmico", "Cinemático"

// Corpo físico (Box2D) para os colisores da entidade.
struct RigidBody2DComponent {
    static constexpr const char* kKey = "rigidBody2D";
    static constexpr const char* kLabel = "Corpo físico";

    BodyType type = BodyType::Dynamic;
    float mass = 20.0f; // kg (o personagem tem 70)
    float gravityScale = 1.0f;
    float linearDamping = 0.0f;
    float angularDamping = 0.1f;
    bool fixedRotation = false; // não gira (caixas que só deslizam)
    bool bullet = false;        // objetos rápidos e pequenos: não atravessam paredes finas
};

struct CharacterControllerComponent {
    static constexpr const char* kKey = "characterController";
    static constexpr const char* kLabel = "Personagem";

    bool playerControlled = true;
    float runSpeed = 6.5f;            // m/s
    float groundAcceleration = 60.0f; // m/s²
    float airAcceleration = 25.0f;
    float gravity = 32.0f;
    float jumpSpeed = 12.5f;
    float maxFallSpeed = 30.0f;
    float jumpCutMultiplier = 2.2f;   // gravidade extra ao soltar o pulo (pulo variável)
    float coyoteTime = 0.10f;         // ainda pode pular logo após sair da borda
    float jumpBufferTime = 0.12f;     // pulo apertado um pouco antes de tocar o chão vale
    float killY = -20.0f;             // abaixo disso, volta ao ponto inicial
    float maxSlope = 50.0f;           // graus: rampas até aqui são chão; acima, parede
    float mass = 70.0f;               // kg: força ao empurrar objetos e peso sobre eles
};

struct SideCameraComponent {
    static constexpr const char* kKey = "sideCamera";
    static constexpr const char* kLabel = "Câmera lateral";

    SideCameraSettings settings;
    UUID target = UUID::null();
    bool primary = true;
};

// ---------------------------------------------------------------------------
// Script de jogo (Lua). As propriedades declaradas no script (`properties = {...}`)
// podem ser ajustadas por entidade: aqui ficam só os valores que mudaram.
// ---------------------------------------------------------------------------
using ScriptValue = std::variant<double, bool, std::string>;

struct ScriptComponent {
    static constexpr const char* kKey = "script";
    static constexpr const char* kLabel = "Script";

    std::string path; // caminho no projeto ("scripts/porta.lua")
    std::map<std::string, ScriptValue> properties;
};

// ---------------------------------------------------------------------------
// Estado de execução (criado no beginPlay; nunca salvo)
// ---------------------------------------------------------------------------
struct InterpolationComponent {
    glm::vec3 previous{0.0f}; // posição no passo fixo anterior
    glm::vec3 render{0.0f};   // posição interpolada usada para desenhar
    // Corpos físicos também giram: rotação em Z interpolada (graus).
    bool rotation = false;
    float previousAngle = 0.0f;
    float renderAngle = 0.0f;
};

struct CharacterStateComponent {
    glm::vec3 velocity{0.0f};
    glm::vec3 spawn{0.0f};
    float moveInput = 0.0f;
    bool jumpHeld = false;
    bool grounded = false;
    float coyote = 0.0f;
    float jumpBuffer = 0.0f;
    // Contadores de eventos, para sons e efeitos reagirem sem perder nada entre passos fixos.
    std::uint32_t jumps = 0;
    std::uint32_t landings = 0;
    float landingSpeed = 0.0f; // velocidade de queda no último pouso (m/s)
    glm::vec2 groundNormal{0.0f, 1.0f}; // inclinação do chão (rampas)
    // Impulso para cima vindo de fora (script: trampolim, explosão). Vale como um pulo
    // que não é cortado ao soltar o botão.
    bool launchPending = false;
    bool launched = false;
};

// Estado de execução do áudio (criado em beginPlay).
struct AudioSourceStateComponent {
    std::uint32_t voice = 0; // VoiceId do mixer
    bool started = false;
    // Pedidos de scripts (contadores: nenhum pedido se perde entre quadros).
    std::uint32_t playRequests = 0;
    std::uint32_t playHandled = 0;
    std::uint32_t stopRequests = 0;
    std::uint32_t stopHandled = 0;
};

struct CharacterAudioStateComponent {
    std::uint32_t jumps = 0;
    std::uint32_t landings = 0;
    float stepTravel = 0.0f;
    float lastX = 0.0f;
    bool initialized = false;
};

// Estado de execução do AnimatorComponent (criado em beginPlay).
struct AnimatorStateComponent {
    std::string clip;
    float time = 0.0f;
    bool loop = true;
    std::string previousClip; // clipe que está saindo (transição)
    float previousTime = 0.0f;
    bool previousLoop = true;
    float blend = 1.0f; // 0..1: quanto do clipe atual já entrou
    float yaw = 0.0f;   // direção do modelo (graus em Y) quando segue o personagem
};

struct SideCameraStateComponent {
    SideCamera camera;
};

// ---------------------------------------------------------------------------
template <class... T>
struct TypeList {};

// Ordem = ordem de exibição no inspetor e no arquivo.
using SerializableComponents =
    TypeList<TransformComponent, LayerComponent, MeshRendererComponent, PointLightComponent, SpotLightComponent,
             AnimatorComponent, AudioSourceComponent, CharacterAudioComponent,
             BoxCollider2DComponent, CircleCollider2DComponent, RigidBody2DComponent,
             CharacterControllerComponent, SideCameraComponent, ScriptComponent>;

} // namespace izi
