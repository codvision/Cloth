#pragma once

#include "izi/asset/Animation.h"
#include "izi/geometry/Aabb.h"
#include "izi/scene/CameraData.h"

#include <entt/entity/entity.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

struct SDL_GPUBuffer;
struct SDL_GPUCommandBuffer;
struct SDL_GPUTransferBuffer;
struct SDL_GPUGraphicsPipeline;
struct SDL_GPURenderPass;
struct SDL_GPUSampler;
struct SDL_GPUTexture;
struct SDL_GPUTextureSamplerBinding;

namespace izi {

class RenderDevice;
class RenderTarget;
class Scene;
struct Environment;
struct ColorGrading;
struct GpuMeshPart;
struct GpuModel;
struct AnimatorComponent;
namespace probes {
struct ShL1;
struct ProbeGrid;
} // namespace probes

struct RenderStats {
    std::uint32_t drawCalls = 0;       // objetos desenhados na câmera
    std::uint32_t shadowDrawCalls = 0; // objetos desenhados no mapa de sombra
    std::uint32_t culled = 0;          // objetos fora da câmera (não desenhados)
    std::uint32_t pointLights = 0;     // luzes pontuais usadas no quadro
    std::uint32_t shadowedLights = 0;  // luzes locais com sombra no quadro
    std::uint32_t shadowTiles = 0;     // ladrilhos do atlas usados (spot 1, pontual 6)
    std::uint32_t shadowTilesRedrawn = 0; // ladrilhos redesenhados (os outros vieram do cache)
    bool sunShadowCached = false;      // mapa do sol reaproveitado do quadro anterior
};

// Desenha uma cena num RenderTarget. Etapas de cada quadro:
//   1. Sombras: do sol (mapa ajustado à área visível) e das luzes locais (atlas)
//   2. Cena em HDR: materiais PBR, ambiente, névoa e céu
//   2b. Névoa volumétrica (meia resolução), aplicada sobre a cena
//   2c. Antisserrilhado temporal (TAA): acumula quadros com deslocamento de subpixel
//   2d. Profundidade de campo (meia resolução), aplicada sobre a cena
//   3. Bloom (cadeia de reduções e ampliações)
//   4. Composição: exposição, tonemapping ACES, vinheta, gama
//   5. FXAA (opcional)
class SceneRenderer {
public:
    static constexpr std::uint32_t kShadowMapSize = 2048;
    static constexpr int kMaxLights = 1024;            // luzes locais visíveis por quadro (Forward+)
    static constexpr int kMaxLightIndices = 1 << 16;   // entradas nas listas dos clusters
    static constexpr int kMaxPointLights = 16;         // as mais próximas, na névoa volumétrica (MAX_POINT_LIGHTS)
    static constexpr int kClusterTilesX = 16;
    static constexpr int kClusterTilesY = 9;
    static constexpr int kClusterSlices = 24;
    static constexpr int kClusterCount = kClusterTilesX * kClusterTilesY * kClusterSlices;
    static constexpr int kVolumetricSteps = 40; // amostras por pixel da névoa volumétrica

    explicit SceneRenderer(RenderDevice& device);
    ~SceneRenderer();

    SceneRenderer(const SceneRenderer&) = delete;
    SceneRenderer& operator=(const SceneRenderer&) = delete;

    void render(SDL_GPUCommandBuffer* commandBuffer, RenderTarget& target, const Scene& scene,
                const CameraData& camera);

    const RenderStats& stats() const { return stats_; }

    // Mede o tempo de cada etapa na GPU (vai para o profiler). Cada etapa vira um envio
    // separado e a CPU espera a GPU terminar: o quadro fica mais lento enquanto estiver
    // ligado. A composição na tela (quando o destino é a janela) não é medida à parte.
    void setGpuTiming(bool enabled) { gpuTiming_ = enabled; }

    // Lê de novo os .spv e recria os pipelines. Se algum falhar, os atuais continuam e a
    // mensagem vai para `error`.
    bool reloadPipelines(std::string* error = nullptr);
    bool gpuTiming() const { return gpuTiming_; }
    // Profundidade de campo precisa do HDR em RGBA16F (em GPUs sem ele, fica desligada).
    bool depthOfFieldSupported() const { return depthOfFieldSupported_; }
    // Antisserrilhado temporal (sem ele, o modo TAA usa FXAA).
    bool temporalAASupported() const { return temporalSupported_; }

    // Luz do céu (IBL): recalculada numa thread separada quando o céu muda.
    // Erro ao ler o panorama do céu da cena (vazio = tudo certo).
    const std::string& skyImageError() const;
    bool environmentBaking() const; // recalculando agora
    // Luz que o panorama `skyImage`, com brilho 1, dá numa superfície virada para cima
    // (luminância). Vazio enquanto ele não foi calculado.
    std::optional<float> skyImageUpLuminance(const std::string& skyImage) const;
    // Erro ao ler a LUT da correção de cor (vazio = tudo certo).
    const std::string& colorLutError() const;

    // Luz indireta (LightProbes.h). O renderer usa o .izgi do primeiro volume de sondas da
    // cena que tiver um (recarrega quando o arquivo muda).
    // Assar precisa do HDR em RGBA16F (para ler as faces de volta).
    bool lightProbesSupported() const { return depthOfFieldSupported_; }
    // Erro ao ler o .izgi da cena (vazio = tudo certo).
    const std::string& lightProbeError() const;
    // Captura a luz em volta de cada ponto: desenha a cena (sem objetos animados, sem
    // pós-processamento) nas 6 direções e projeta em harmônicos. `indirect` é a rebatida
    // anterior (nula = só luz direta e céu). O sol usa um mapa de sombra que cobre a esfera
    // (sunCenter, sunRadius). Espera a GPU terminar; chame fora de qualquer passe.
    static constexpr int kProbeFaceSize = 32;
    bool captureLightProbes(const Scene& scene, std::span<const glm::vec3> positions, std::span<probes::ShL1> out,
                            const probes::ProbeGrid* indirect, const glm::vec3& sunCenter, float sunRadius,
                            std::string* error = nullptr);

private:
    // Recriados juntos ao recarregar os shaders (reloadPipelines).
    struct Pipelines {
        SDL_GPUGraphicsPipeline* shadow = nullptr;
        SDL_GPUGraphicsPipeline* shadowSkinned = nullptr;
        SDL_GPUGraphicsPipeline* shadowClear = nullptr; // apaga um ladrilho do atlas (profundidade 1)
        SDL_GPUGraphicsPipeline* litSkinned = nullptr;
        SDL_GPUGraphicsPipeline* litSkinnedDoubleSided = nullptr;
        SDL_GPUGraphicsPipeline* lit = nullptr;
        SDL_GPUGraphicsPipeline* litDoubleSided = nullptr;
        SDL_GPUGraphicsPipeline* sky = nullptr;
        SDL_GPUGraphicsPipeline* volumetric = nullptr;
        SDL_GPUGraphicsPipeline* volumetricApply = nullptr;
        SDL_GPUGraphicsPipeline* taa = nullptr;
        SDL_GPUGraphicsPipeline* dofPrepare = nullptr;
        SDL_GPUGraphicsPipeline* dofTiles = nullptr;
        SDL_GPUGraphicsPipeline* dofBlur = nullptr;
        SDL_GPUGraphicsPipeline* dofApply = nullptr;
        SDL_GPUGraphicsPipeline* bloomDown = nullptr;
        SDL_GPUGraphicsPipeline* bloomUp = nullptr;
        SDL_GPUGraphicsPipeline* composite = nullptr;
        SDL_GPUGraphicsPipeline* fxaa = nullptr;
    };

    struct DrawItem {
        const GpuMeshPart* part;
        glm::mat4 model;
        glm::mat4 previousModel; // no quadro anterior (vetor de movimento do TAA)
        Aabb worldBounds;
        glm::vec4 baseColor;
        glm::vec4 emissive;
        glm::vec4 params; // x: metálico, y: rugosidade, z: normal map, w: oclusão
        glm::vec4 alpha;  // x: limite de recorte (< 0 = sem recorte)
        SDL_GPUTexture* textures[5];
        bool castShadows;
        bool doubleSided;
        int palette; // índice em palettes_ (malhas com skin), -1 = estática
        entt::entity entity;
    };

    // Luz local: pontual ou spot (cosOuter < -1 = pontual).
    struct PointLight {
        glm::vec3 position;
        float range;
        glm::vec3 radiance; // cor * intensidade
        glm::vec3 direction{0.0f, -1.0f, 0.0f};
        float cosOuter = -2.0f;
        float coneScale = 0.0f; // 1 / (cos interno - cos externo)
        float outerDegrees = 0.0f;
        bool castShadows = false;
        int firstTile = -1;          // no atlas de sombras (-1 = sem sombra neste quadro)
        float texelAtOneMeter = 0.0f;
        entt::entity entity = entt::null;
    };

    struct FrameTextures {
        glm::uvec2 size{0};
        SDL_GPUTexture* hdr = nullptr;
        SDL_GPUTexture* depth = nullptr;
        SDL_GPUTexture* ldr = nullptr; // entrada do FXAA
        SDL_GPUTexture* volume = nullptr; // névoa volumétrica (meia resolução)
        glm::uvec2 volumeSize{0};
        SDL_GPUTexture* velocity = nullptr;   // movimento na tela de cada pixel desde o quadro anterior
        SDL_GPUTexture* history[2] = {};      // resultado do TAA (um lê o anterior, o outro recebe)
        SDL_GPUTexture* dofHalf = nullptr;  // cena em meia resolução + raio do desfoque
        SDL_GPUTexture* dofBlur = nullptr;  // desfoque + quanto substitui a cena
        SDL_GPUTexture* dofTiles = nullptr; // maior raio à frente por bloco de 8x8
        glm::uvec2 dofHalfSize{0};
        std::vector<SDL_GPUTexture*> bloom;
        std::vector<glm::uvec2> bloomSizes;
    };

    // Luz do céu (SceneRendererEnvironment.cpp).
    struct EnvironmentLighting;
    void createEnvironmentLighting();
    void releaseEnvironmentLighting();
    void updateEnvironmentLighting(const Environment& env);
    glm::vec4 environmentUniforms(const Environment& env) const;
    void environmentIrradiance(glm::vec4* out) const; // 9 vec4
    glm::vec4 skyImageUniforms(const Environment& env) const;
    glm::vec3 averageAmbient(const Environment& env) const;
    SDL_GPUTextureSamplerBinding environmentCubeBinding() const;
    SDL_GPUTextureSamplerBinding skyImageBinding() const;
    // LUT 3D da correção de cor (carregada e enviada quando muda; neutra sem LUT).
    struct LutBinding {
        SDL_GPUTexture* texture;
        int size; // < 2 = sem LUT
        glm::vec3 domainMin;
        glm::vec3 domainMax;
    };
    LutBinding colorLut(const ColorGrading& grading);
    // Luz indireta (SceneRendererProbes.cpp).
    struct LightProbeState;
    void createLightProbes();
    void releaseLightProbes();
    void updateLightProbes(const Scene& scene);
    void probeBindings(SDL_GPUTextureSamplerBinding* out) const; // 3 texturas 3D
    void probeUniforms(glm::vec4* out) const;                    // 3 vec4

    void createPipelines(Pipelines& out);
    void releasePipelines(Pipelines& pipelines);
    void createShadowResources();
    void ensureFrameTextures(glm::uvec2 size);
    void releaseFrameTextures();

    void collectDrawItems(const Scene& scene);
    float applyFootIKFor(const Scene& scene, entt::entity e, const GpuModel& model, const AnimatorComponent& animator,
                         const glm::mat4& world, std::vector<JointPose>& pose);
    // Câmera de jogo: o que fica entre ela e o alvo esmaece (alpha.y no shader).
    void fadeOccluders(const CameraData& camera);
    void collectPointLights(const Scene& scene, const CameraData& camera,
                            const glm::mat4& viewProjection);
    glm::mat4 computeLightViewProjection(const Environment& env, const CameraData& camera,
                                         float aspect) const;
    // Mapa do sol cobrindo uma esfera (alinhado à grade de texels).
    glm::mat4 sunMatrixAround(const Environment& env, const glm::vec3& center, float radius) const;
    void renderShadows(SDL_GPUCommandBuffer* cmd, const glm::mat4& lightViewProjection);
    // Mesmas matrizes e mesmos objetos (posição, pose) que no quadro anterior: o mapa do sol
    // e cada ladrilho do atlas são reaproveitados. Chave de cache do que projeta sombra.
    std::uint64_t shadowCastersKey(const glm::mat4& matrix, const Aabb* reach, const glm::vec3* light,
                                   std::vector<std::size_t>* casters) const;
    // Forward+: monta os clusters na CPU e envia luzes, clusters e índices para a GPU.
    void createLightBuffers();
    void uploadLights(SDL_GPUCommandBuffer* cmd, const CameraData& camera, glm::uvec2 size, float aspect);
    // Escolhe quais luzes locais ganham sombra (as mais próximas da câmera, até encher o
    // atlas) e desenha os ladrilhos delas.
    void assignShadowTiles(const Environment& env, const CameraData& camera);
    void renderLocalShadows(SDL_GPUCommandBuffer* cmd);
    // Vértices, índices e (com skin) as matrizes das juntas de um item.
    void bindGeometry(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, const DrawItem& item);
    void renderScene(SDL_GPUCommandBuffer* cmd, const Environment& env, const CameraData& camera,
                     const glm::mat4& viewProjection, const glm::mat4& lightViewProjection,
                     bool shadowsEnabled);
    void renderVolumetrics(SDL_GPUCommandBuffer* cmd, const Environment& env, const CameraData& camera,
                           const glm::mat4& viewProjection, const glm::mat4& lightViewProjection,
                           bool sunShadows);
    void renderTemporalAA(SDL_GPUCommandBuffer* cmd);
    void renderDepthOfField(SDL_GPUCommandBuffer* cmd, const Environment& env);
    void renderBloom(SDL_GPUCommandBuffer* cmd);
    void renderComposite(SDL_GPUCommandBuffer* cmd, RenderTarget& target, const Environment& env);
    void drawFullscreen(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* output,
                        SDL_GPUGraphicsPipeline* pipeline, SDL_GPUTexture* const* inputs,
                        std::uint32_t inputCount, const void* uniforms,
                        std::uint32_t uniformSize, bool clear);

    RenderDevice& device_;

    Pipelines pipelines_;

    SDL_GPUSampler* linearSampler_ = nullptr;
    SDL_GPUSampler* shadowSampler_ = nullptr;
    SDL_GPUSampler* materialSampler_ = nullptr;
    SDL_GPUSampler* nearestSampler_ = nullptr; // profundidade da cena (sem filtro)
    bool volumetricSupported_ = false; // GPU lê a profundidade e renderiza RGBA16F
    bool depthOfFieldSupported_ = false; // HDR com alfa (RGBA16F) para levar o desfoque
    bool temporalSupported_ = false;     // TAA: lê a profundidade, RGBA16F e vetores de movimento
    std::uint32_t velocityFormat_ = 0;
    SDL_GPUTexture* shadowMap_ = nullptr;
    SDL_GPUTexture* localShadowAtlas_ = nullptr;
    std::vector<glm::mat4> shadowTiles_; // mundo -> clip de cada ladrilho (shadows::kMaxTiles)
    std::vector<glm::vec4> shadowTileSpheres_; // luz de cada ladrilho: xyz posição, w alcance
    std::vector<char> tileUsed_;               // ladrilho ocupado neste quadro
    std::vector<std::uint64_t> tileKeys_;      // chave do que está desenhado em cada ladrilho
    // Onde cada luz ficou no atlas (primeiro ladrilho, quantidade): mantido entre quadros
    // para o cache valer.
    std::unordered_map<entt::entity, std::pair<int, int>> shadowTileOwners_;
    std::uint64_t sunShadowKey_ = 0;
    std::vector<std::uint64_t> paletteHashes_; // paralelo a palettes_
    // Forward+.
    SDL_GPUBuffer* lightBuffer_ = nullptr;
    SDL_GPUBuffer* clusterBuffer_ = nullptr;
    SDL_GPUBuffer* lightIndexBuffer_ = nullptr;
    SDL_GPUTransferBuffer* lightTransfer_ = nullptr;
    glm::vec4 clusterParams_{0.0f}; // x, y: blocos, z: fatias, w: luzes
    glm::vec4 clusterDepth_{0.0f};  // x: início, y: escala log, zw: pixels por bloco
    bool clusterOverflow_ = false;

    std::uint32_t hdrFormat_ = 0;
    std::uint32_t shadowFormat_ = 0;
    FrameTextures frame_;
    std::vector<DrawItem> items_;
    std::unordered_map<entt::entity, float> fades_; // esmaecimento atual de quem tapa o alvo
    std::chrono::steady_clock::time_point fadeClock_{};
    struct FootIK {
        FootIKState state;
        std::chrono::steady_clock::time_point clock{};
        std::uint64_t seen = 0;
    };
    std::unordered_map<entt::entity, FootIK> footIK_; // suavização do IK de pés por entidade
    std::uint64_t frameCounter_ = 0;
    // Matrizes de skinning de cada entidade animada no quadro (sempre kMaxJoints, para o
    // bloco de uniforms do shader ter o tamanho certo).
    std::vector<std::vector<glm::mat4>> palettes_;
    std::size_t paletteCount_ = 0;
    // Quadro anterior, para o TAA: matrizes do mundo e de skinning de cada entidade, a
    // view-projeção sem deslocamento e a câmera (para detectar cortes).
    std::unordered_map<entt::entity, glm::mat4> previousWorld_;
    std::unordered_map<entt::entity, std::vector<glm::mat4>> previousJoints_;
    std::vector<std::vector<glm::mat4>> previousPalettes_; // paralelo a palettes_
    glm::mat4 motionViewProjection_{1.0f};   // quadro atual, sem deslocamento
    glm::mat4 previousViewProjection_{1.0f}; // quadro anterior, sem deslocamento
    std::optional<CameraData> previousCamera_;
    bool historyValid_ = false;
    int historyIndex_ = 0; // history[historyIndex_] recebe o quadro atual
    std::vector<PointLight> lights_;
    RenderStats stats_;
    bool gpuTiming_ = false;
    EnvironmentLighting* environment_ = nullptr; // dono (criado e apagado em SceneRendererEnvironment.cpp)
    LightProbeState* probes_ = nullptr;          // dono (SceneRendererProbes.cpp)
    FrameTextures captureFrame_;                 // texturas das faces ao assar sondas
    bool capturing_ = false;                     // dentro de captureLightProbes
};

} // namespace izi
