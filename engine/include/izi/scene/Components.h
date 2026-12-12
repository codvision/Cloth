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
#include "izi/audio/Reverb.h"
#include "izi/scene/AnimationGraph.h"
#include "izi/scene/CameraRig.h"
#include "izi/world/DepthLayer.h"

#include <entt/entity/entity.hpp>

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
#include <vector>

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

// Entidade que veio de um prefab e acompanha o arquivo dele (prefab ligado). Toda entidade
// da instância tem; só a raiz guarda o caminho. Salvo no arquivo de cena (campo "prefab").
struct PrefabLinkComponent {
    std::string path; // na raiz da instância: "prefabs/porta.izprefab"; vazio nas outras
    UUID source;      // id da entidade correspondente dentro do arquivo do prefab
    // O que esta instância mudou e não deve vir do prefab: "componente.campo", "name",
    // "+componente" (acrescentado), "-componente" (removido) e, na raiz, "-#<id>" (filho
    // do prefab apagado na instância). A posição e a rotação da raiz são sempre da instância.
    std::vector<std::string> overrides;

    bool isRoot() const { return !path.empty(); }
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

    // Define a rotação pelos ângulos mais próximos dos atuais: a mesma orientação tem dois
    // trios de Euler (x, y, z) e (x+180, 180-y, z+180), e voltas de 360°. Escolher o mais
    // perto evita saltos no inspetor e na interpolação quando a física gira um objeto.
    void setRotationNear(const glm::quat& q) {
        const glm::vec3 a = glm::degrees(glm::eulerAngles(q));
        const glm::vec3 b{a.x + 180.0f, 180.0f - a.y, a.z + 180.0f};
        auto near = [&](glm::vec3 v) {
            for (int i = 0; i < 3; ++i) {
                v[i] = rotation[i] + std::remainder(v[i] - rotation[i], 360.0f);
            }
            return v;
        };
        const glm::vec3 na = near(a);
        const glm::vec3 nb = near(b);
        rotation = glm::distance(na, rotation) <= glm::distance(nb, rotation) ? na : nb;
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

// Luz pontual (lâmpadas, tochas, telas). Ilumina tudo dentro do alcance. A posição é a
// da entidade no mundo (segue o pai). Com sombra, custa seis vistas da cena (uma por
// direção): use em poucas luzes importantes.
struct PointLightComponent {
    static constexpr const char* kKey = "pointLight";
    static constexpr const char* kLabel = "Luz pontual";

    glm::vec3 color{1.0f, 0.78f, 0.52f}; // linear
    float intensity = 6.0f;               // 1 = o brilho do sol de intensidade 1 a 1 m
    float range = 8.0f;                   // metros; a luz some suavemente até zero aqui
    bool castShadows = true;
};

// Luz spot (holofote, lanterna, poste com cúpula): ilumina um cone. Aponta para baixo
// (-Z local) e gira com a entidade: gire em X ou Y para inclinar o cone.
struct SpotLightComponent {
    static constexpr const char* kKey = "spotLight";
    static constexpr const char* kLabel = "Luz spot";

    glm::vec3 color{1.0f, 0.86f, 0.66f}; // linear
    float intensity = 14.0f;              // como na luz pontual, no centro do cone
    float range = 12.0f;                  // metros
    float innerAngle = 18.0f;             // graus a partir do centro: brilho cheio até aqui
    float outerAngle = 32.0f;             // graus: a luz some no limite do cone
    bool castShadows = true;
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
    std::string idleClip = "idle";
    std::string runClip = "run";
    std::string jumpClip = "jump";
    std::string fallClip = "fall";

    // Máquina de estados (ligada, vale mais que "Seguir personagem" e que o clipe fixo).
    AnimationGraph graph;

    // IK de pés: no chão, cada pé procura o chão embaixo dele e a perna dobra para
    // apoiar (degraus, rampas). O corpo desce o que for preciso para o pé mais baixo.
    bool footIK = false;
    std::string leftFoot;  // junta do pé (vazio = acha pelo nome: "foot" + "left"/"l")
    std::string rightFoot;
    float footIKMaxStep = 0.45f; // m: mais que isso, o pé não acompanha
};

// Som da cena: música, ambiente (vento, chuva) ou um som posicionado (máquina, rio).
// Com `spatial`, o volume cai com a distância até o ouvinte (o ponto que a câmera
// acompanha) e o som vai para a esquerda ou direita conforme o lado na tela.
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
    bool stream = false;       // toca direto do arquivo, aos poucos (músicas e ambientes longos)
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

// Colisores 3D. O tamanho é local: multiplicado pela escala da entidade e girado com
// ela. Sem RigidBodyComponent, o colisor é cenário fixo. Vários colisores na mesma
// entidade formam um corpo só.
struct BoxColliderComponent {
    static constexpr const char* kKey = "boxCollider";
    static constexpr const char* kLabel = "Colisor caixa";

    glm::vec3 size{1.0f};
    glm::vec3 offset{0.0f};
    float friction = 0.6f;
    float restitution = 0.0f; // 0 = não quica, 1 = quica sem perder energia
};

struct SphereColliderComponent {
    static constexpr const char* kKey = "sphereCollider";
    static constexpr const char* kLabel = "Colisor esfera";

    float radius = 0.5f; // multiplicado pela maior escala
    glm::vec3 offset{0.0f};
    float friction = 0.6f;
    float restitution = 0.0f;
};

// Cápsula em pé (eixo Z): personagens, postes, troncos.
struct CapsuleColliderComponent {
    static constexpr const char* kKey = "capsuleCollider";
    static constexpr const char* kLabel = "Colisor cápsula";

    float radius = 0.3f;  // multiplicado pela maior escala entre X e Y
    float height = 1.7f;  // altura total, com as pontas (multiplicada pela escala Z)
    glm::vec3 offset{0.0f};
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

// Corpo físico (Jolt) para os colisores da entidade.
struct RigidBodyComponent {
    static constexpr const char* kKey = "rigidBody";
    static constexpr const char* kLabel = "Corpo físico";

    BodyType type = BodyType::Dynamic;
    float mass = 20.0f; // kg (o personagem tem 70)
    float gravityScale = 1.0f;
    float linearDamping = 0.05f;
    float angularDamping = 0.1f;
    bool lockRotation = false; // não gira (caixas que só deslizam)
    bool lockDepth = false;    // fica no plano XZ: não anda em Y nem tomba para os lados (quebra-cabeças de vista lateral)
    bool bullet = false;       // objetos rápidos e pequenos: não atravessam paredes finas
};

// Personagem: anda livre no chão (X e Y), pula e cai em Z. O colisor é a
// CapsuleColliderComponent da entidade (sem ela, uma cápsula de 0,3 x 1,7 m). A entrada
// é relativa à câmera: "direita" é a direita da tela, "frente" é para dentro da cena.
struct CharacterControllerComponent {
    static constexpr const char* kKey = "characterController";
    static constexpr const char* kLabel = "Personagem";

    bool playerControlled = true;
    float runSpeed = 5.0f;            // m/s: velocidade normal
    float sprintSpeed = 8.0f;         // m/s: correndo (comando "correr" do Controller)
    float groundAcceleration = 40.0f; // m/s²: ganhando velocidade no chão
    float groundDeceleration = 40.0f; // m/s²: freando no chão sem comando de andar
    float airAcceleration = 15.0f;
    float gravity = 30.0f;
    float jumpSpeed = 9.5f;
    float maxFallSpeed = 30.0f;
    float jumpCutMultiplier = 2.2f;   // gravidade extra ao soltar o pulo (pulo variável)
    float coyoteTime = 0.10f;         // ainda pode pular logo após sair da borda
    float jumpBufferTime = 0.12f;     // pulo apertado um pouco antes de tocar o chão vale
    float killZ = -20.0f;             // abaixo dessa altura, volta ao ponto inicial
    float maxSlope = 50.0f;           // graus: rampas até aqui são chão; acima, parede
    float stepHeight = 0.35f;         // sobe degraus até esta altura sem pular
    float mass = 70.0f;               // kg: força ao empurrar objetos e peso sobre eles
    bool faceMovement = true;         // gira a entidade (em Z) para o lado em que anda
    float turnSpeed = 720.0f;         // graus por segundo ao virar
};

// Câmera do jogo. Segue o alvo com zona morta, antecipação e balanço de mão; nas zonas
// de câmera, troca de tomada com uma mistura suave.
struct CameraComponent {
    static constexpr const char* kKey = "camera";
    static constexpr const char* kLabel = "Câmera";

    UUID target = UUID::null();
    bool primary = true;
    CameraFraming framing; // tomada fora das zonas
    CameraFollow follow;
};

// Zona de câmera: enquanto o alvo está dentro da caixa, a câmera usa a tomada da zona.
// A caixa é local à entidade (gira com ela, sem escala). Com zonas sobrepostas, vale a
// de maior prioridade.
struct CameraZoneComponent {
    static constexpr const char* kKey = "cameraZone";
    static constexpr const char* kLabel = "Zona de câmera";

    glm::vec3 size{12.0f, 8.0f, 8.0f};
    int priority = 0;
    float blendTime = 1.2f; // segundos de mistura ao entrar
    CameraMode mode = CameraMode::Follow;
    CameraFraming framing;
    glm::vec3 fixedPosition{0.0f, -8.0f, 3.0f}; // modo Fixa: ponto local da câmera
    // Modo Trilho: pontos locais; a câmera corre na curva que passa por eles.
    std::vector<glm::vec3> railPoints{{-6.0f, -8.0f, 2.5f}, {6.0f, -8.0f, 2.5f}};
    bool scriptOnly = false; // só entra quando um script pede (camera.shot), não pela caixa
};

// Gatilho: uma caixa invisível que avisa os scripts quando algo entra e sai dela
// (onEnter/onExit no script do gatilho, onTriggerEnter/onTriggerExit no de quem entrou).
// A caixa é local à entidade e cresce com a escala, como os colisores. Não bloqueia nada.
enum class TriggerTarget : std::uint8_t {
    Player,     // só personagens controlados pelo jogador
    Characters, // qualquer personagem
    Anything,   // personagens e corpos que se movem (dinâmicos e cinemáticos)
};
const char* triggerTargetKey(TriggerTarget target);   // "player", "characters", "anything"
const char* triggerTargetLabel(TriggerTarget target); // "Jogador", "Personagens", "Tudo que se move"

struct TriggerComponent {
    static constexpr const char* kKey = "trigger";
    static constexpr const char* kLabel = "Gatilho";

    glm::vec3 size{2.0f};
    glm::vec3 offset{0.0f};
    TriggerTarget target = TriggerTarget::Player;
    bool once = false; // dispara só na primeira entrada (cutscene, checkpoint)
};

// Zona de reverberação: dentro da caixa (alinhada ao mundo, centrada na entidade), os
// sons ganham o eco do lugar: caverna, salão, esgoto. Vale onde o ouvinte (quem a câmera
// segue) está; perto da borda, mistura com o som de fora em `fade` metros.
struct ReverbZoneComponent {
    static constexpr const char* kKey = "reverbZone";
    static constexpr const char* kLabel = "Zona de reverberação";

    glm::vec3 size{12.0f, 8.0f, 6.0f};
    ReverbSettings reverb{0.88f, 0.25f, 0.38f, 1.0f}; // caverna
    float fade = 2.0f; // metros de transição na borda
};

// Volume de luz indireta (GI): uma caixa de sondas de luz em volta da entidade (alinhada
// aos eixos do mundo; rotação e escala não contam). O editor assa a luz da cena nas
// sondas e grava em `data` (.izgi); o renderer usa as sondas no lugar da luz difusa do
// céu dentro da caixa. Só um volume vale por cena (o primeiro com dados).
struct LightProbeVolumeComponent {
    static constexpr const char* kKey = "lightProbes";
    static constexpr const char* kLabel = "Luz indireta (GI)";

    glm::vec3 size{24.0f, 8.0f, 10.0f}; // metros
    float spacing = 2.0f;               // metros entre sondas
    int bounces = 2;                    // quantas vezes a luz rebate (1 a 4)
    float intensity = 1.0f;             // multiplica a luz indireta
    float specularOcclusion = 1.0f;     // quanto os reflexos do céu escurecem onde a luz indireta é fraca
    std::string data;                   // arquivo .izgi assado (relativo aos assets)
};

// Junta: prende o corpo desta entidade a outro corpo (ou ao mundo). Pontes de tábuas,
// cordas, pêndulos, alavancas, portas e plataformas que balançam.
//
// O corpo preso é o desta entidade ou, se ela não tiver colisor, o do pai mais próximo
// que tiver: para pôr duas juntas no mesmo corpo, crie uma entidade filha só com a junta.
// `anchor` é um ponto local da entidade (gira e cresce com ela). As juntas são montadas
// com os corpos na pose em que estão quando o jogo começa.
enum class JointType : std::uint8_t {
    Hinge,    // dobradiça: gira só em volta de um eixo (portas, alavancas, tábuas de ponte)
    Fixed,    // solda: os dois corpos se movem como um só (até quebrar)
    Distance, // corda: a distância entre as pontas fica entre um mínimo e um máximo
    Point,    // bola: o ponto fica preso, mas gira para qualquer lado (correntes, pêndulos)
};
const char* jointTypeKey(JointType type);   // "hinge", "fixed", "distance", "point"
const char* jointTypeLabel(JointType type); // "Dobradiça", "Solda", "Corda", "Bola"

struct JointComponent {
    static constexpr const char* kKey = "joint";
    static constexpr const char* kLabel = "Junta";

    JointType type = JointType::Hinge;
    UUID connectedTo = UUID::null(); // nulo = preso no mundo
    glm::vec3 anchor{0.0f};          // ponto local da junta
    // Corda: a outra ponta. Local ao outro corpo; presa no mundo, é relativa à âncora.
    glm::vec3 connectedAnchor{0.0f, 0.0f, 2.0f};
    glm::vec3 axis{0.0f, 1.0f, 0.0f}; // dobradiça: eixo local (Y = profundidade da cena)
    bool limitAngle = false;
    float minAngle = -45.0f; // graus, de -180 a 0
    float maxAngle = 45.0f;  // graus, de 0 a 180
    float motorSpeed = 0.0f;  // dobradiça: graus por segundo
    float motorTorque = 0.0f; // N·m (0 = sem motor)
    float friction = 0.0f;    // dobradiça: torque que segura parada (N·m)
    float minDistance = 0.0f; // corda: pode encurtar até aqui (m)
    float maxDistance = 0.0f; // corda: comprimento (0 = a distância no começo do jogo)
    float spring = 0.0f;      // corda: elástica, oscilações por segundo (0 = firme)
    float breakForce = 0.0f;  // N: força que arrebenta a junta (0 = nunca)
    bool collideConnected = false; // os dois corpos presos batem um no outro
};

// ---------------------------------------------------------------------------
// Gameplay framework: Actor, Pawn, Controller, PlayerStart (veja docs/GAMEPLAY.md).
// Toda entidade pode ser tratada como Actor (izi/gameplay/Actor.h); estes componentes dão
// a ela um tipo (classe), posse por um Controller e pontos de início do jogador.
// ---------------------------------------------------------------------------

// Tipo de Actor ("classe"): nome registrado no ActorTypeRegistry da cena. O tipo diz como
// montar o Actor ao criá-lo e qual comportamento em C++ (ActorBehavior) ele recebe no jogo.
// Os ticks só custam algo para Actors que têm comportamento.
struct ActorComponent {
    static constexpr const char* kKey = "actor";
    static constexpr const char* kLabel = "Actor";

    std::string type = "Actor";
    bool tick = true;      // tick(dt) a cada quadro
    bool fixedTick = true; // fixedTick(dt) a cada passo fixo, antes da física
    bool lateTick = true;  // lateTick(dt) depois da física, antes das câmeras
};

// Quem pode possuir (controlar) um Pawn.
enum class PawnControllers : std::uint8_t {
    Any,    // jogador ou IA
    Player, // só o controlador do jogador
    AI,     // só controladores de IA
};
const char* pawnControllersKey(PawnControllers value);   // "any", "player", "ai"
const char* pawnControllersLabel(PawnControllers value); // "Qualquer", "Só o jogador", "Só IA"

// Quem possui o Pawn sozinho quando ele entra no jogo.
enum class AutoPossess : std::uint8_t {
    Disabled, // ninguém: um Controller (ou o GameMode, ou um script) decide
    Player,   // o controlador do jogador (o GameMode cria um se não houver)
    AI,       // um controlador de IA novo
};
const char* autoPossessKey(AutoPossess value);   // "disabled", "player", "ai"
const char* autoPossessLabel(AutoPossess value); // "Não", "Jogador", "IA"

// Pawn: um Actor que um Controller pode possuir. O Pawn não lê teclado nem controle: recebe
// comandos (PawnCommand) do Controller que o possui. Com CharacterControllerComponent na
// mesma entidade, o Pawn é um Character: os comandos movem o personagem físico.
struct PawnComponent {
    static constexpr const char* kKey = "pawn";
    static constexpr const char* kLabel = "Pawn";

    AutoPossess autoPossess = AutoPossess::Disabled;
    PawnControllers accept = PawnControllers::Any;
};

enum class ControllerKind : std::uint8_t {
    Player, // lê as ações do mapa de controles do projeto
    AI,     // recebe comandos do código (C++, Lua): andar, ir até um ponto, pular
};
const char* controllerKindKey(ControllerKind kind);   // "player", "ai"
const char* controllerKindLabel(ControllerKind kind); // "Jogador", "IA"

// Nomes das ações (do mapa de controles do projeto) que o controlador do jogador traduz em
// comandos. Ações que o projeto não tem simplesmente não acionam nada.
struct ControllerActions {
    std::string right = "direita";
    std::string left = "esquerda";
    std::string forward = "frente";
    std::string back = "tras";
    std::string jump = "pular";
    std::string sprint = "correr"; // não é embutida: crie em Janela > Controles do jogo
    std::string interact = "acao";

    bool operator==(const ControllerActions&) const = default;
};

// Controller: possui um Pawn e manda nele. Controlador de jogador ou de IA.
struct ControllerComponent {
    static constexpr const char* kKey = "controller";
    static constexpr const char* kLabel = "Controlador";

    ControllerKind kind = ControllerKind::Player;
    UUID pawn = UUID::null();   // Pawn possuído no início do jogo (nulo = o GameMode escolhe)
    bool followCamera = true;   // jogador: a câmera principal passa a seguir o Pawn possuído
    ControllerActions actions;  // jogador: ações lidas
};

// Ponto de início do jogador: o GameMode cria o Pawn padrão aqui (pés na origem da
// entidade, virado para a rotação Z dela).
struct PlayerStartComponent {
    static constexpr const char* kKey = "playerStart";
    static constexpr const char* kLabel = "Início do jogador";

    std::string tag;     // o GameMode pode pedir um início com esta marca ("checkpoint_2")
    bool enabled = true;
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
// Como o personagem está se movendo (para animação, sons e scripts).
enum class MovementMode : std::uint8_t { Idle, Walking, Sprinting, Jumping, Falling };
const char* movementModeKey(MovementMode mode); // "idle", "walking", "sprinting", "jumping", "falling"

struct InterpolationComponent {
    glm::vec3 previous{0.0f}; // posição no passo fixo anterior
    glm::vec3 render{0.0f};   // posição interpolada usada para desenhar
    // Corpos físicos também giram: rotação interpolada.
    bool rotation = false;
    glm::quat previousRotation{1.0f, 0.0f, 0.0f, 0.0f};
    glm::quat renderRotation{1.0f, 0.0f, 0.0f, 0.0f};
};

struct CharacterStateComponent {
    glm::vec3 velocity{0.0f};  // própria (sem a do chão que se move)
    glm::vec3 spawn{0.0f};
    glm::vec2 moveInput{0.0f}; // x = direita, y = frente (para dentro da cena), relativo à câmera
    float inputYaw = 0.0f;     // graus: base da entrada (segue a câmera sem virar de repente)
    bool inputYawReady = false;
    float yaw = 0.0f;          // graus em Z: para onde o personagem olha
    bool jumpHeld = false;
    bool grounded = false;
    float coyote = 0.0f;
    float jumpBuffer = 0.0f;
    // Contadores de eventos, para sons e efeitos reagirem sem perder nada entre passos fixos.
    std::uint32_t jumps = 0;
    std::uint32_t landings = 0;
    std::uint32_t respawns = 0; // caiu do mundo e voltou ao início (a câmera corta)
    float landingSpeed = 0.0f; // velocidade de queda no último pouso (m/s)
    glm::vec3 groundNormal{0.0f, 0.0f, 1.0f};
    glm::vec3 groundVelocity{0.0f}; // plataforma embaixo
    // Impulso para cima vindo de fora (script: trampolim, explosão). Vale como um pulo
    // que não é cortado ao soltar o botão.
    bool launchPending = false;
    bool launched = false;
    // Movimento (preenchido a cada passo fixo).
    bool sprinting = false;               // comando de correr neste passo
    MovementMode mode = MovementMode::Idle;
    glm::vec2 desiredDirection{0.0f};     // direção pedida no mundo (XY, unitária ou zero)
};

// O que um Controller manda o Pawn fazer neste quadro. Reescrito pelo Controller a cada
// quadro; sem Controller, fica zerado (o Pawn para).
struct PawnCommand {
    glm::vec2 move{0.0f};      // -1..1. x = direita, y = frente
    bool cameraRelative = true; // true: relativo à câmera (jogador); false: X/Y do mundo (IA)
    bool jumpPressed = false;   // começou neste quadro
    bool jumpHeld = false;
    bool sprint = false;
    bool interactPressed = false;
    bool interactHeld = false;

    bool operator==(const PawnCommand&) const = default;
};

// Estado de execução de um Actor (criado quando ele entra no jogo; nunca salvo).
struct ActorStateComponent {
    bool spawned = false; // onSpawn já foi chamado
    bool begun = false;   // beginPlay já foi chamado
    bool ended = false;   // endPlay já foi chamado
};

// Marca de um Actor com destruição pedida (World::destroy) e ainda não feita.
struct PendingDestroyComponent {
    bool pending = true;
};

struct PawnStateComponent {
    UUID controller = UUID::null(); // quem possui agora
    bool byPlayer = false;          // o dono é um PlayerController (gatilhos "Jogador")
    PawnCommand command;
    std::uint32_t possessions = 0; // quantas vezes foi possuído (contador para testes e efeitos)
};

enum class MoveStatus : std::uint8_t { Idle, Moving, Arrived };

struct ControllerStateComponent {
    UUID pawn = UUID::null(); // Pawn possuído agora
    // IA: comando que fica valendo até mudar (o pulo vale uma vez).
    PawnCommand aiCommand{.cameraRelative = false};
    bool jumpRequested = false;
    bool hasMoveTarget = false;
    glm::vec3 moveTarget{0.0f};
    float acceptRadius = 0.5f;
    MoveStatus moveStatus = MoveStatus::Idle;
};

// Estado de execução de um gatilho: quem está dentro agora e no passo anterior (a
// diferença vira onEnter/onExit nos scripts).
struct TriggerStateComponent {
    std::vector<UUID> inside;
    std::vector<UUID> previous;
    bool fired = false; // gatilho "uma vez" que já disparou
};

// Estado de execução de uma junta (a física preenche a cada passo).
struct JointStateComponent {
    bool active = false;   // existe na física neste passo
    bool broken = false;   // arrebentou (ou foi quebrada por script): não volta
    bool breakReported = false; // onJointBreak já foi chamado
    float angle = 0.0f;    // dobradiça: graus desde o começo
    float force = 0.0f;    // N que a junta faz para segurar
    float distance = 0.0f; // corda: distância atual entre as pontas
    glm::vec3 point{0.0f};      // ponta desta entidade, no mundo
    glm::vec3 otherPoint{0.0f}; // ponta do outro lado (ou do mundo)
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
    glm::vec2 lastPosition{0.0f}; // no chão (XY)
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
    // Máquina de estados
    std::string node;                 // estado atual ("" = ainda não entrou)
    AnimParamValues params;           // valores dos parâmetros
    std::vector<std::string> events;  // eventos de animação ainda não entregues aos scripts
    std::string forcedNode;           // pedido de script: ir para este estado
};

// Tomada pedida por script (camera.shot, camera.fixed): vale até camera.release().
struct CameraScriptShot {
    enum class Kind : std::uint8_t { None, Zone, Fixed };
    Kind kind = Kind::None;
    UUID zone = UUID::null();
    glm::vec3 position{0.0f};
    float blend = -1.0f; // s; negativo = o da zona (ou 0,8 s)
    std::uint64_t id = 0;
};

struct CameraStateComponent {
    CameraRig rig;
    entt::entity zone = entt::null; // zona de câmera em uso (entt::null = enquadramento da câmera)
    CameraScriptShot scripted;
    UUID scriptTarget = UUID::null(); // camera.target: segue/olha outra entidade
    float releaseBlend = -1.0f;       // camera.release(mistura): tempo da volta, uma vez
    std::uint32_t targetRespawns = 0; // último renascer do alvo visto (muda = corte seco)
    float wallDistance = -1.0f;       // m livres até a parede (-1 = nada no caminho)
    bool hasSubject = false;
    glm::vec3 subject{0.0f};          // pés do alvo neste quadro
    bool cut = false;                 // próximo quadro corta seco (troca de Pawn do jogador)
};

// ---------------------------------------------------------------------------
template <class... T>
struct TypeList {};

// Ordem = ordem de exibição no inspetor e no arquivo.
using SerializableComponents =
    TypeList<TransformComponent, LayerComponent, MeshRendererComponent, PointLightComponent, SpotLightComponent,
             AnimatorComponent, AudioSourceComponent, CharacterAudioComponent,
             BoxColliderComponent, SphereColliderComponent, CapsuleColliderComponent, RigidBodyComponent,
             CharacterControllerComponent, ActorComponent, PawnComponent, ControllerComponent, PlayerStartComponent,
             CameraComponent, CameraZoneComponent, TriggerComponent, JointComponent,
             LightProbeVolumeComponent, ReverbZoneComponent, ScriptComponent>;

} // namespace izi
