#include "izi/render/SceneRenderer.h"

#include "izi/core/Profiler.h"

#include "izi/geometry/Occlusion.h"

#include "izi/core/Log.h"
#include "izi/geometry/Frustum.h"
#include "izi/geometry/LightShadows.h"
#include "izi/render/ColorGrading.h"
#include "izi/render/DepthOfField.h"
#include "izi/render/LightClusters.h"
#include "izi/render/TemporalAA.h"
#include "izi/render/EnvironmentMap.h"
#include "izi/render/RenderDevice.h"
#include "izi/render/RenderTarget.h"
#include "izi/scene/Components.h"
#include "izi/scene/Scene.h"

#include <SDL3/SDL.h>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>

namespace izi {

namespace {

// Precisam bater com o layout std140 dos shaders em engine/shaders/.
struct DrawUniforms {
    glm::mat4 viewProjection;
    glm::mat4 model;
    glm::mat4 normalMatrix;
    glm::mat4 motionCurrent;  // view-projeção sem deslocamento * modelo
    glm::mat4 motionPrevious; // o mesmo no quadro anterior
};

struct TaaUniforms {
    glm::mat4 inverseViewProjection;
    glm::mat4 previousViewProjection;
    glm::vec4 params; // xy: 1/tamanho, z: histórico válido, w: peso mínimo do quadro atual
};

struct FrameUniforms {
    glm::vec4 sunDirection;
    glm::vec4 sunColor;
    glm::vec4 skyAmbient;
    glm::vec4 groundAmbient;
    glm::vec4 fogColor;
    glm::vec4 cameraPosition;
    glm::vec4 fogParams;
    glm::vec4 shadowParams;
    glm::vec4 skyZenith;
    glm::vec4 groundRadiance;
    glm::vec4 environmentParams; // x: difusa da imagem, y: último mip dos reflexos, z: força dos reflexos
    glm::vec4 depthOfField;      // x: foco (m), y: faixa nítida (m), z: ligada
    glm::vec4 frameParams;       // x: deslocamento do pontilhado de esmaecimento (TAA)
    glm::vec4 irradiance[9];     // harmônicos esféricos (ibl::Irradiance)
    glm::mat4 lightViewProjection;
    glm::vec4 clusterParams; // x, y: blocos da tela, z: fatias, w: luzes
    glm::vec4 clusterDepth;  // x: início das fatias, y: escala log, zw: pixels por bloco
    glm::vec4 cameraForward;
    glm::vec4 localShadowParams;
    glm::vec4 probeOrigin; // xyz: primeira sonda, w: ligada
    glm::vec4 probeGrid;   // xyz: sondas por eixo, w: 1 / espaçamento
    glm::vec4 probeParams; // x: intensidade, y: oclusão dos reflexos
    glm::mat4 shadowTiles[shadows::kMaxTiles];
};

// Uma luz local no buffer do lit.frag (std430).
struct GpuLight {
    glm::vec4 positionRange;
    glm::vec4 radiance; // w: 1 / (cos interno - cos externo)
    glm::vec4 spot;     // w: cos externo (< -1: pontual)
    glm::vec4 shadow;   // x: primeiro ladrilho, y: texel a 1 m
};

constexpr std::uint32_t kLightBytes = SceneRenderer::kMaxLights * sizeof(GpuLight);
constexpr std::uint32_t kClusterBytes = SceneRenderer::kClusterCount * sizeof(glm::uvec2);
constexpr std::uint32_t kIndexBytes = SceneRenderer::kMaxLightIndices * sizeof(std::uint32_t);

// FNV-1a de 64 bits: chaves do cache de sombras.
struct Hasher {
    std::uint64_t value = 1469598103934665603ull;
    void add(const void* data, std::size_t size) {
        const auto* bytes = static_cast<const unsigned char*>(data);
        for (std::size_t i = 0; i < size; ++i) {
            value = (value ^ bytes[i]) * 1099511628211ull;
        }
    }
    template <typename T>
    void add(const T& v) {
        add(&v, sizeof(T));
    }
};

struct MaterialUniforms {
    glm::vec4 baseColor;
    glm::vec4 emissive;
    glm::vec4 params;
    glm::vec4 alpha;
};

struct SkyUniforms {
    glm::mat4 inverseViewProjection;
    glm::vec4 cameraPosition;
    glm::vec4 zenithColor;
    glm::vec4 horizonColor;
    glm::vec4 sunDirection;
    glm::vec4 sunColor;
    glm::vec4 image; // x: panorama ligado, y: rotação (rad), z: intensidade
};

struct VolumeUniforms {
    glm::mat4 inverseViewProjection;
    glm::mat4 lightViewProjection;
    glm::vec4 cameraPosition;
    glm::vec4 sunDirection;
    glm::vec4 sunColor;
    glm::vec4 ambient;
    glm::vec4 medium;
    glm::vec4 localShadowParams;
    glm::vec4 pointLightCount;
    glm::vec4 pointPositionRange[SceneRenderer::kMaxPointLights];
    glm::vec4 pointRadiance[SceneRenderer::kMaxPointLights];
    glm::vec4 pointSpot[SceneRenderer::kMaxPointLights];
    glm::vec4 pointShadow[SceneRenderer::kMaxPointLights];
    glm::mat4 shadowTiles[shadows::kMaxTiles];
};

struct PostUniforms {
    glm::vec4 params;
    glm::vec4 extra;
};

// Camada que vale para o desenho: a da entidade ou a do ancestral mais próximo que tem uma
// (as peças de um modelo seguem o grupo). Sem nenhuma, área de jogo.
DepthLayer layerOf(const Scene& scene, entt::entity e) {
    const entt::registry& registry = scene.registry();
    for (int guard = 0; e != entt::null && guard < 64; ++guard, e = scene.parentOf(e)) {
        if (const auto* layer = registry.try_get<LayerComponent>(e)) {
            return layer->layer;
        }
    }
    return DepthLayer::Gameplay;
}

glm::vec4 depthOfFieldUniforms(const DepthOfField& d, const CameraData& camera, bool supported) {
    if (!d.enabled || !supported) {
        return glm::vec4(0.0f);
    }
    return {dof::focusDistance(d, camera), std::max(d.focusRange, 0.0f), 1.0f, 0.0f};
}

struct CompositeUniforms {
    glm::vec4 params;
    glm::vec4 extra;
    glm::vec4 whiteBalance[3];
    glm::vec4 grading;
    glm::vec4 shadows;
    glm::vec4 midtones;
    glm::vec4 highlights;
    glm::vec4 lutDomainMin;
    glm::vec4 lutDomainMax;
};

constexpr std::uint32_t kMaxBloomLevels = 6;

[[noreturn]] void fail(const std::string& what) {
    throw std::runtime_error(what + ": " + SDL_GetError());
}

SDL_GPUTextureFormat format(std::uint32_t value) {
    return static_cast<SDL_GPUTextureFormat>(value);
}

SDL_GPUTexture* createTexture(SDL_GPUDevice* device, SDL_GPUTextureFormat textureFormat,
                              SDL_GPUTextureUsageFlags usage, glm::uvec2 size,
                              const char* what) {
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = textureFormat;
    info.usage = usage;
    info.width = size.x;
    info.height = size.y;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    SDL_GPUTexture* texture = SDL_CreateGPUTexture(device, &info);
    if (!texture) {
        fail(std::string("Falha ao criar textura (") + what + ")");
    }
    return texture;
}

void releaseTexture(SDL_GPUDevice* device, SDL_GPUTexture*& texture) {
    if (texture) {
        SDL_ReleaseGPUTexture(device, texture);
        texture = nullptr;
    }
}

} // namespace

// ---------------------------------------------------------------------------
// Criação de recursos
// ---------------------------------------------------------------------------

SceneRenderer::SceneRenderer(RenderDevice& device) : device_(device) {
    SDL_GPUDevice* gpu = device_.handle();

    const auto hdrUsage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    hdrFormat_ = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
    if (!SDL_GPUTextureSupportsFormat(gpu, format(hdrFormat_), SDL_GPU_TEXTURETYPE_2D,
                                      hdrUsage)) {
        hdrFormat_ = SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT;
        log::warn("GPU sem RGBA16F renderizável; usando R11G11B10 para HDR");
    }
    depthOfFieldSupported_ = hdrFormat_ == SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;

    const auto shadowUsage =
        SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    shadowFormat_ = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    if (!SDL_GPUTextureSupportsFormat(gpu, format(shadowFormat_), SDL_GPU_TEXTURETYPE_2D,
                                      shadowUsage)) {
        shadowFormat_ = SDL_GPU_TEXTUREFORMAT_D16_UNORM;
    }

    // Névoa volumétrica: precisa ler a profundidade da cena e de RGBA16F (luz + transmitância).
    volumetricSupported_ =
        SDL_GPUTextureSupportsFormat(gpu, format(device_.depthFormat()), SDL_GPU_TEXTURETYPE_2D,
                                     SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER) &&
        SDL_GPUTextureSupportsFormat(gpu, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, SDL_GPU_TEXTURETYPE_2D, hdrUsage);
    if (!volumetricSupported_) {
        log::warn("GPU sem os formatos da névoa volumétrica; ela fica desligada");
    }
    // TAA: lê a profundidade (como a névoa), acumula em RGBA16F e precisa de um alvo para os
    // vetores de movimento (RG16F; senão RGBA16F).
    velocityFormat_ = SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT;
    if (!SDL_GPUTextureSupportsFormat(gpu, format(velocityFormat_), SDL_GPU_TEXTURETYPE_2D, hdrUsage)) {
        velocityFormat_ = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
    }
    temporalSupported_ = volumetricSupported_ && depthOfFieldSupported_;
    if (!temporalSupported_) {
        log::warn("GPU sem os formatos do antisserrilhado temporal; usando FXAA");
    }

    createShadowResources();
    createLightBuffers();
    createEnvironmentLighting();
    createLightProbes();
    createPipelines(pipelines_);
}

SceneRenderer::~SceneRenderer() {
    SDL_GPUDevice* gpu = device_.handle();
    device_.waitIdle();
    releaseFrameTextures();
    std::swap(frame_, captureFrame_);
    releaseFrameTextures();
    releaseEnvironmentLighting();
    releaseLightProbes();
    releaseTexture(gpu, shadowMap_);
    releaseTexture(gpu, localShadowAtlas_);
    for (SDL_GPUBuffer* buffer : {lightBuffer_, clusterBuffer_, lightIndexBuffer_}) {
        if (buffer) {
            SDL_ReleaseGPUBuffer(gpu, buffer);
        }
    }
    if (lightTransfer_) {
        SDL_ReleaseGPUTransferBuffer(gpu, lightTransfer_);
    }
    releasePipelines(pipelines_);
    for (SDL_GPUSampler* sampler : {linearSampler_, shadowSampler_, materialSampler_, nearestSampler_}) {
        if (sampler) {
            SDL_ReleaseGPUSampler(gpu, sampler);
        }
    }
}

void SceneRenderer::createShadowResources() {
    SDL_GPUDevice* gpu = device_.handle();
    const auto tiles = static_cast<std::size_t>(shadows::kMaxTiles);
    shadowTiles_.assign(tiles, glm::mat4(1.0f));
    shadowTileSpheres_.assign(tiles, glm::vec4(0.0f));
    tileUsed_.assign(tiles, char{0});
    tileKeys_.assign(tiles, 0);
    shadowMap_ = createTexture(
        gpu, format(shadowFormat_),
        SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
        {kShadowMapSize, kShadowMapSize}, "mapa de sombra");
    localShadowAtlas_ = createTexture(
        gpu, format(shadowFormat_),
        SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
        {static_cast<std::uint32_t>(shadows::kAtlasSize), static_cast<std::uint32_t>(shadows::kAtlasSize)},
        "atlas de sombras das luzes");

    SDL_GPUSamplerCreateInfo linear{};
    linear.min_filter = SDL_GPU_FILTER_LINEAR;
    linear.mag_filter = SDL_GPU_FILTER_LINEAR;
    linear.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    linear.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    linear.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    linear.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    linearSampler_ = SDL_CreateGPUSampler(gpu, &linear);

    SDL_GPUSamplerCreateInfo nearest = linear;
    nearest.min_filter = SDL_GPU_FILTER_NEAREST;
    nearest.mag_filter = SDL_GPU_FILTER_NEAREST;
    nearestSampler_ = SDL_CreateGPUSampler(gpu, &nearest);

    SDL_GPUSamplerCreateInfo shadow = linear;
    shadow.enable_compare = true;
    shadow.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
    shadowSampler_ = SDL_CreateGPUSampler(gpu, &shadow);

    SDL_GPUSamplerCreateInfo material{};
    material.min_filter = SDL_GPU_FILTER_LINEAR;
    material.mag_filter = SDL_GPU_FILTER_LINEAR;
    material.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
    material.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    material.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    material.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    material.max_lod = 1000.0f;
    material.enable_anisotropy = true;
    material.max_anisotropy = 8.0f;
    materialSampler_ = SDL_CreateGPUSampler(gpu, &material);
    if (!materialSampler_) {
        material.enable_anisotropy = false; // GPU sem filtragem anisotrópica
        materialSampler_ = SDL_CreateGPUSampler(gpu, &material);
    }

    if (!linearSampler_ || !shadowSampler_ || !materialSampler_ || !nearestSampler_) {
        fail("Falha ao criar samplers");
    }
}

void SceneRenderer::createPipelines(Pipelines& out) {
    SDL_GPUDevice* gpu = device_.handle();

    struct Shaders {
        SDL_GPUShader* vertex;
        SDL_GPUShader* fragment;
    };
    auto load = [&](const char* vs, std::uint32_t vsUniforms, const char* fs,
                    std::uint32_t fsUniforms, std::uint32_t fsSamplers, std::uint32_t fsStorage = 0) {
        SDL_GPUShader* vertex = device_.loadShader(vs, SDL_GPU_SHADERSTAGE_VERTEX, vsUniforms);
        try {
            return Shaders{vertex, device_.loadShader(fs, SDL_GPU_SHADERSTAGE_FRAGMENT, fsUniforms, fsSamplers, fsStorage)};
        } catch (...) {
            SDL_ReleaseGPUShader(gpu, vertex);
            throw;
        }
    };
    auto build = [&](SDL_GPUGraphicsPipelineCreateInfo& info, Shaders shaders,
                     const char* name) {
        info.vertex_shader = shaders.vertex;
        info.fragment_shader = shaders.fragment;
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
        SDL_GPUGraphicsPipeline* pipeline = SDL_CreateGPUGraphicsPipeline(gpu, &info);
        SDL_ReleaseGPUShader(gpu, shaders.vertex);
        SDL_ReleaseGPUShader(gpu, shaders.fragment);
        if (!pipeline) {
            fail(std::string("Falha ao criar o pipeline ") + name);
        }
        return pipeline;
    };

    // Formato de vértice das malhas.
    SDL_GPUVertexBufferDescription vertexBuffer{};
    vertexBuffer.slot = 0;
    vertexBuffer.pitch = sizeof(Vertex);
    vertexBuffer.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;

    std::array<SDL_GPUVertexAttribute, 4> attributes{};
    attributes[0] = {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(Vertex, position)};
    attributes[1] = {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(Vertex, normal)};
    attributes[2] = {2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(Vertex, uv)};
    attributes[3] = {3, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(Vertex, tangent)};

    // Malhas com skin: um segundo buffer com juntas e pesos.
    std::array<SDL_GPUVertexBufferDescription, 2> skinnedBuffers{vertexBuffer, vertexBuffer};
    skinnedBuffers[1].slot = 1;
    skinnedBuffers[1].pitch = sizeof(SkinVertex);
    std::array<SDL_GPUVertexAttribute, 6> skinnedAttributes{};
    std::copy(attributes.begin(), attributes.end(), skinnedAttributes.begin());
    skinnedAttributes[4] = {4, 1, SDL_GPU_VERTEXELEMENTFORMAT_UINT4, offsetof(SkinVertex, joints)};
    skinnedAttributes[5] = {5, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(SkinVertex, weights)};
    const std::array<SDL_GPUVertexAttribute, 3> shadowSkinnedAttributes{
        attributes[0], skinnedAttributes[4], skinnedAttributes[5]};

    // 1. Sombra: só profundidade, sem cull (planos finos também projetam sombra).
    {
        SDL_GPUGraphicsPipelineCreateInfo info{};
        info.vertex_input_state.vertex_buffer_descriptions = &vertexBuffer;
        info.vertex_input_state.num_vertex_buffers = 1;
        info.vertex_input_state.vertex_attributes = attributes.data();
        info.vertex_input_state.num_vertex_attributes = 1;
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.rasterizer_state.enable_depth_bias = true;
        info.rasterizer_state.depth_bias_constant_factor = 1.0f;
        info.rasterizer_state.depth_bias_slope_factor = 1.75f;
        info.depth_stencil_state.enable_depth_test = true;
        info.depth_stencil_state.enable_depth_write = true;
        info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS;
        info.target_info.depth_stencil_format = format(shadowFormat_);
        info.target_info.has_depth_stencil_target = true;
        out.shadow =
            build(info, load("shadow.vert.spv", 1, "shadow.frag.spv", 0, 0), "de sombra");

        info.vertex_input_state.vertex_buffer_descriptions = skinnedBuffers.data();
        info.vertex_input_state.num_vertex_buffers = 2;
        info.vertex_input_state.vertex_attributes = shadowSkinnedAttributes.data();
        info.vertex_input_state.num_vertex_attributes = 3;
        out.shadowSkinned = build(
            info, load("shadow_skinned.vert.spv", 2, "shadow.frag.spv", 0, 0), "de sombra com skin");

        // Apagar um ladrilho do atlas: triângulo de tela cheia em profundidade 1, sempre escrito.
        SDL_GPUGraphicsPipelineCreateInfo clear{};
        clear.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        clear.depth_stencil_state.enable_depth_test = true;
        clear.depth_stencil_state.enable_depth_write = true;
        clear.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_ALWAYS;
        clear.target_info.depth_stencil_format = format(shadowFormat_);
        clear.target_info.has_depth_stencil_target = true;
        out.shadowClear = build(clear, load("fullscreen.vert.spv", 0, "shadow.frag.spv", 0, 0), "de apagar sombra");
    }

    // Cena: cor HDR e (com TAA) o vetor de movimento de cada pixel.
    std::array<SDL_GPUColorTargetDescription, 2> sceneTargets{};
    sceneTargets[0].format = format(hdrFormat_);
    sceneTargets[1].format = format(velocityFormat_);
    const std::uint32_t sceneTargetCount = temporalSupported_ ? 2 : 1;

    // 2. Materiais PBR em HDR (uma face e dupla face).
    for (bool doubleSided : {false, true}) {
        SDL_GPUGraphicsPipelineCreateInfo info{};
        info.vertex_input_state.vertex_buffer_descriptions = &vertexBuffer;
        info.vertex_input_state.num_vertex_buffers = 1;
        info.vertex_input_state.vertex_attributes = attributes.data();
        info.vertex_input_state.num_vertex_attributes = 4;
        info.rasterizer_state.cull_mode =
            doubleSided ? SDL_GPU_CULLMODE_NONE : SDL_GPU_CULLMODE_BACK;
        info.depth_stencil_state.enable_depth_test = true;
        info.depth_stencil_state.enable_depth_write = true;
        info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS;
        info.target_info.color_target_descriptions = sceneTargets.data();
        info.target_info.num_color_targets = sceneTargetCount;
        info.target_info.depth_stencil_format = device_.depthFormat();
        info.target_info.has_depth_stencil_target = true;
        (doubleSided ? out.litDoubleSided : out.lit) =
            build(info, load("lit.vert.spv", 1, "lit.frag.spv", 2, 11, 3), "PBR");

        info.vertex_input_state.vertex_buffer_descriptions = skinnedBuffers.data();
        info.vertex_input_state.num_vertex_buffers = 2;
        info.vertex_input_state.vertex_attributes = skinnedAttributes.data();
        info.vertex_input_state.num_vertex_attributes = 6;
        (doubleSided ? out.litSkinnedDoubleSided : out.litSkinned) =
            build(info, load("lit_skinned.vert.spv", 3, "lit.frag.spv", 2, 11, 3), "PBR com skin");
    }

    // 3. Céu: triângulo de tela cheia no plano distante, onde nada foi desenhado.
    {
        SDL_GPUGraphicsPipelineCreateInfo info{};
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.depth_stencil_state.enable_depth_test = true;
        info.depth_stencil_state.enable_depth_write = false;
        info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
        info.target_info.color_target_descriptions = sceneTargets.data();
        info.target_info.num_color_targets = sceneTargetCount;
        info.target_info.depth_stencil_format = device_.depthFormat();
        info.target_info.has_depth_stencil_target = true;
        out.sky = build(info, load("fullscreen.vert.spv", 0, "sky.frag.spv", 1, 1), "do céu");
    }

    // 4. Pós-processamento: triângulos de tela cheia.
    auto fullscreen = [&](const char* fragment, std::uint32_t samplers,
                          SDL_GPUTextureFormat targetFormat, bool additive, const char* name) {
        SDL_GPUColorTargetDescription target{};
        target.format = targetFormat;
        if (additive) {
            target.blend_state.enable_blend = true;
            target.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            target.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            target.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
            target.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            target.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
            target.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
        }
        SDL_GPUGraphicsPipelineCreateInfo info{};
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.target_info.color_target_descriptions = &target;
        info.target_info.num_color_targets = 1;
        return build(info, load("fullscreen.vert.spv", 0, fragment, 1, samplers), name);
    };
    if (volumetricSupported_) {
        out.volumetric = fullscreen("volumetric.frag.spv", 3, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, false,
                                         "da névoa volumétrica");
        // Sobre a cena: destino * transmitância (alfa da névoa) + luz espalhada.
        SDL_GPUColorTargetDescription target{};
        target.format = format(hdrFormat_);
        target.blend_state.enable_blend = true;
        target.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        target.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
        target.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
        target.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
        target.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        target.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
        SDL_GPUGraphicsPipelineCreateInfo info{};
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.target_info.color_target_descriptions = &target;
        info.target_info.num_color_targets = 1;
        out.volumetricApply = build(info, load("fullscreen.vert.spv", 0, "volumetric_apply.frag.spv", 1, 2),
                                         "de aplicar a névoa volumétrica");
    }
    if (temporalSupported_) {
        out.taa = fullscreen("taa.frag.spv", 4, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, false,
                             "do antisserrilhado temporal");
    }
    if (depthOfFieldSupported_) {
        const SDL_GPUTextureFormat half = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
        out.dofPrepare = fullscreen("dof_prepare.frag.spv", 1, half, false, "da profundidade de campo (redução)");
        out.dofTiles = fullscreen("dof_tiles.frag.spv", 1, half, false, "da profundidade de campo (blocos)");
        out.dofBlur = fullscreen("dof_blur.frag.spv", 2, half, false, "da profundidade de campo (desfoque)");
        // Sobre a cena, pelo alfa do desfoque; o alfa da cena fica como está.
        SDL_GPUColorTargetDescription target{};
        target.format = format(hdrFormat_);
        target.blend_state.enable_blend = true;
        target.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
        target.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        target.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
        target.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
        target.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        target.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
        SDL_GPUGraphicsPipelineCreateInfo info{};
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.target_info.color_target_descriptions = &target;
        info.target_info.num_color_targets = 1;
        out.dofApply = build(info, load("fullscreen.vert.spv", 0, "dof_apply.frag.spv", 1, 1),
                             "de aplicar a profundidade de campo");
    }
    out.bloomDown =
        fullscreen("bloom_down.frag.spv", 1, format(hdrFormat_), false, "de bloom (redução)");
    out.bloomUp =
        fullscreen("bloom_up.frag.spv", 1, format(hdrFormat_), true, "de bloom (ampliação)");
    out.composite =
        fullscreen("composite.frag.spv", 3, device_.colorFormat(), false, "de composição");
    out.fxaa = fullscreen("fxaa.frag.spv", 1, device_.colorFormat(), false, "FXAA");
}

void SceneRenderer::releasePipelines(Pipelines& pipelines) {
    SDL_GPUDevice* gpu = device_.handle();
    for (SDL_GPUGraphicsPipeline** pipeline :
         {&pipelines.shadow, &pipelines.shadowSkinned, &pipelines.shadowClear, &pipelines.litSkinned, &pipelines.litSkinnedDoubleSided, &pipelines.lit, &pipelines.litDoubleSided, &pipelines.sky, &pipelines.volumetric, &pipelines.volumetricApply, &pipelines.taa, &pipelines.dofPrepare, &pipelines.dofTiles, &pipelines.dofBlur, &pipelines.dofApply, &pipelines.bloomDown, &pipelines.bloomUp, &pipelines.composite, &pipelines.fxaa}) {
        if (*pipeline) {
            SDL_ReleaseGPUGraphicsPipeline(gpu, *pipeline);
            *pipeline = nullptr;
        }
    }
}

bool SceneRenderer::reloadPipelines(std::string* error) {
    Pipelines fresh;
    try {
        createPipelines(fresh);
    } catch (const std::exception& e) {
        releasePipelines(fresh); // os que chegaram a ser criados
        if (error) {
            *error = e.what();
        }
        return false;
    }
    device_.waitIdle(); // nenhum quadro em voo usa mais os antigos
    releasePipelines(pipelines_);
    pipelines_ = fresh;
    return true;
}

void SceneRenderer::releaseFrameTextures() {
    SDL_GPUDevice* gpu = device_.handle();
    releaseTexture(gpu, frame_.hdr);
    releaseTexture(gpu, frame_.depth);
    releaseTexture(gpu, frame_.ldr);
    releaseTexture(gpu, frame_.volume);
    releaseTexture(gpu, frame_.velocity);
    releaseTexture(gpu, frame_.history[0]);
    releaseTexture(gpu, frame_.history[1]);
    releaseTexture(gpu, frame_.dofHalf);
    releaseTexture(gpu, frame_.dofBlur);
    releaseTexture(gpu, frame_.dofTiles);
    for (SDL_GPUTexture*& texture : frame_.bloom) {
        releaseTexture(gpu, texture);
    }
    frame_ = {};
}

void SceneRenderer::ensureFrameTextures(glm::uvec2 size) {
    if (frame_.hdr && frame_.size == size) {
        return;
    }
    SDL_GPUDevice* gpu = device_.handle();
    releaseFrameTextures();
    frame_.size = size;

    const auto sampled = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    frame_.hdr = createTexture(gpu, format(hdrFormat_), sampled, size, "HDR");
    frame_.depth = createTexture(gpu, device_.depthFormat(),
                                 SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET |
                                     (volumetricSupported_ ? SDL_GPU_TEXTUREUSAGE_SAMPLER : 0u),
                                 size, "profundidade");
    if (volumetricSupported_) {
        frame_.volumeSize = glm::max(size / 2u, glm::uvec2(1u));
        frame_.volume = createTexture(gpu, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, sampled, frame_.volumeSize,
                                      "névoa volumétrica");
    }
    historyValid_ = false;
    if (temporalSupported_) {
        frame_.velocity = createTexture(gpu, format(velocityFormat_), sampled, size, "movimento");
        for (SDL_GPUTexture*& history : frame_.history) {
            history = createTexture(gpu, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, sampled, size, "histórico do TAA");
        }
    }
    if (depthOfFieldSupported_) {
        const auto half = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
        frame_.dofHalfSize = glm::max(size / 2u, glm::uvec2(1u));
        frame_.dofHalf = createTexture(gpu, half, sampled, frame_.dofHalfSize, "profundidade de campo");
        frame_.dofBlur = createTexture(gpu, half, sampled, frame_.dofHalfSize, "profundidade de campo (desfoque)");
        frame_.dofTiles = createTexture(gpu, half, sampled, (frame_.dofHalfSize + 7u) / 8u,
                                        "profundidade de campo (blocos)");
    }
    frame_.ldr = createTexture(gpu, device_.colorFormat(), sampled, size, "LDR");

    glm::uvec2 level = size / 2u;
    while (frame_.bloom.size() < kMaxBloomLevels && level.x >= 8 && level.y >= 8) {
        frame_.bloom.push_back(createTexture(gpu, format(hdrFormat_), sampled, level, "bloom"));
        frame_.bloomSizes.push_back(level);
        level /= 2u;
    }
}

// ---------------------------------------------------------------------------
// Quadro
// ---------------------------------------------------------------------------

namespace {
bool finiteLight(const glm::vec3& position, float range, float intensity) {
    return std::isfinite(position.x + position.y + position.z + range + intensity);
}
} // namespace

void SceneRenderer::collectPointLights(const Scene& scene, const CameraData& camera,
                                       const glm::mat4& viewProjection) {
    lights_.clear();
    const Frustum frustum = Frustum::fromMatrix(viewProjection);
    for (auto [e, light] : scene.registry().view<const PointLightComponent>().each()) {
        const float range = std::max(light.range, 0.01f);
        if (light.intensity <= 0.0f) {
            continue;
        }
        const glm::vec3 position = scene.worldPosition(e);
        if (!finiteLight(position, range, light.intensity)) {
            continue; // NaN vindo de script: fora da ordenação e dos clusters
        }
        // Só luzes cuja esfera de alcance toca a vista.
        if (!frustum.intersects(Aabb{position - glm::vec3(range), position + glm::vec3(range)})) {
            continue;
        }
        PointLight point{position, range, light.color * light.intensity};
        point.castShadows = light.castShadows;
        point.entity = e;
        lights_.push_back(point);
    }
    for (auto [e, light] : scene.registry().view<const SpotLightComponent>().each()) {
        const float range = std::max(light.range, 0.01f);
        if (light.intensity <= 0.0f) {
            continue;
        }
        const glm::mat4 world = scene.worldMatrix(e);
        const glm::vec3 position(world[3]);
        if (!finiteLight(position, range, light.intensity)) {
            continue;
        }
        if (!frustum.intersects(Aabb{position - glm::vec3(range), position + glm::vec3(range)})) {
            continue;
        }
        float inner = light.innerAngle;
        float outer = light.outerAngle;
        clampSpotAngles(inner, outer);
        PointLight spot{position, range, light.color * light.intensity};
        const glm::vec3 down = glm::vec3(world * glm::vec4(0.0f, 0.0f, -1.0f, 0.0f)); // -Z local
        spot.direction = glm::length(down) > 1e-5f ? glm::normalize(down) : glm::vec3(0.0f, 0.0f, -1.0f);
        spot.cosOuter = std::cos(glm::radians(outer));
        spot.coneScale = 1.0f / std::max(std::cos(glm::radians(inner)) - spot.cosOuter, 1e-4f);
        spot.outerDegrees = outer;
        spot.castShadows = light.castShadows;
        spot.entity = e;
        lights_.push_back(spot);
    }
    // Mais próximas da câmera primeiro (sombras e névoa escolhem pela ordem); acima do
    // limite, as mais distantes ficam de fora.
    const auto score = [&](const PointLight& l) { return glm::distance(l.position, camera.position) - l.range; };
    std::stable_sort(lights_.begin(), lights_.end(),
                     [&](const PointLight& a, const PointLight& b) { return score(a) < score(b); });
    if (lights_.size() > static_cast<std::size_t>(kMaxLights)) {
        lights_.resize(kMaxLights);
    }
    stats_.pointLights = static_cast<std::uint32_t>(lights_.size());
}

void SceneRenderer::assignShadowTiles(const Environment& env, const CameraData& camera) {
    (void)camera; // lights_ já vem ordenada por proximidade da câmera
    std::fill(tileUsed_.begin(), tileUsed_.end(), char{0});
    if (!env.localShadows) {
        shadowTileOwners_.clear();
        return;
    }
    // Quem ganha sombra: perto da câmera primeiro. Um spot ocupa 1 ladrilho; uma pontual, 6.
    const auto needed = [&](const PointLight& light) { return light.cosOuter > -1.5f ? 1 : 6; };
    std::vector<std::size_t> chosen;
    int total = 0;
    for (std::size_t i = 0; i < lights_.size(); ++i) {
        if (!lights_[i].castShadows) {
            continue;
        }
        if (total + needed(lights_[i]) > shadows::kMaxTiles) {
            continue; // atlas cheio: uma spot ainda pode caber depois de uma pontual que não coube
        }
        total += needed(lights_[i]);
        chosen.push_back(i);
    }

    std::unordered_map<entt::entity, std::pair<int, int>> owners;
    const auto free = [&](int first, int count) {
        if (first < 0 || first + count > shadows::kMaxTiles) {
            return false;
        }
        for (int t = first; t < first + count; ++t) {
            if (tileUsed_[static_cast<std::size_t>(t)]) {
                return false;
            }
        }
        return true;
    };
    const auto place = [&](PointLight& light, int first) {
        const int count = needed(light);
        light.firstTile = first;
        if (count == 1) {
            shadowTiles_[static_cast<std::size_t>(first)] =
                shadows::spotMatrix(light.position, light.direction, light.outerDegrees, light.range);
            light.texelAtOneMeter = shadows::texelSizeAtOneMeter(shadows::spotPaddedHalfAngle(light.outerDegrees));
        } else {
            const auto faces = shadows::pointMatrices(light.position, light.range);
            for (int f = 0; f < count; ++f) {
                shadowTiles_[static_cast<std::size_t>(first + f)] = faces[static_cast<std::size_t>(f)];
            }
            light.texelAtOneMeter = shadows::texelSizeAtOneMeter(shadows::paddedHalfAngle(glm::radians(45.0f)));
        }
        for (int t = first; t < first + count; ++t) {
            tileUsed_[static_cast<std::size_t>(t)] = 1;
            shadowTileSpheres_[static_cast<std::size_t>(t)] = glm::vec4(light.position, light.range);
        }
        owners[light.entity] = {first, count};
        ++stats_.shadowedLights;
        stats_.shadowTiles += static_cast<std::uint32_t>(count);
    };

    // Quem já tinha lugar no quadro anterior fica nele (o ladrilho pode vir do cache).
    std::vector<std::size_t> pending;
    for (const std::size_t i : chosen) {
        PointLight& light = lights_[i];
        const auto it = shadowTileOwners_.find(light.entity);
        if (it != shadowTileOwners_.end() && it->second.second == needed(light) && free(it->second.first, it->second.second)) {
            place(light, it->second.first);
        } else {
            pending.push_back(i);
        }
    }
    // As novas ocupam o primeiro trecho livre do tamanho certo.
    for (const std::size_t i : pending) {
        PointLight& light = lights_[i];
        for (int first = 0; first + needed(light) <= shadows::kMaxTiles; ++first) {
            if (free(first, needed(light))) {
                place(light, first);
                break;
            }
        }
    }
    shadowTileOwners_ = std::move(owners);
}

namespace {

// Pose de um modelo animado: clipe atual (e o anterior, durante a transição) do estado do
// animador; fora do modo de jogo, o primeiro quadro do clipe escolhido no componente.
void computePose(const GpuModel& model, const AnimatorComponent* animator,
                 const AnimatorStateComponent* state, std::vector<JointPose>& pose,
                 std::vector<JointPose>& scratch) {
    pose = model.skeleton.restPose();
    const auto sample = [&](const std::string& name, float time, bool loop,
                            std::vector<JointPose>& out) {
        int index = findClip(model.animations, name);
        if (index < 0 && animator) {
            index = findClip(model.animations, animator->idleClip); // clipe que falta: parado
        }
        if (index < 0 && !model.animations.empty()) {
            index = 0;
        }
        if (index < 0) {
            return false;
        }
        const AnimationClip& clip = model.animations[static_cast<std::size_t>(index)];
        float t = std::max(time, 0.0f);
        if (clip.duration > 0.0f) {
            t = loop ? std::fmod(t, clip.duration) : std::min(t, clip.duration);
        }
        sampleClip(clip, t, out);
        return true;
    };
    if (state && !state->clip.empty()) {
        sample(state->clip, state->time, state->loop, pose);
        if (state->blend < 1.0f && !state->previousClip.empty()) {
            scratch = model.skeleton.restPose();
            if (sample(state->previousClip, state->previousTime, state->previousLoop, scratch)) {
                const float t = state->blend * state->blend * (3.0f - 2.0f * state->blend);
                blendPoses(scratch, pose, t, pose);
            }
        }
    } else if (animator) {
        sample(animator->followCharacter ? animator->idleClip : animator->clip, 0.0f, true, pose);
    }
}

} // namespace

// IK de pés de uma entidade animada: pernas pelo nome das juntas, chão pelo raio da física
// e "no chão" pelo personagem (desta entidade ou de um pai). Devolve quanto descer o corpo.
float SceneRenderer::applyFootIKFor(const Scene& scene, entt::entity e, const GpuModel& model,
                                    const AnimatorComponent& animator, const glm::mat4& world,
                                    std::vector<JointPose>& pose) {
    const entt::registry& registry = scene.registry();
    bool grounded = true;
    for (entt::entity current = e; current != entt::null; current = scene.parentOf(current)) {
        if (const auto* character = registry.try_get<CharacterStateComponent>(current)) {
            grounded = character->grounded;
            break;
        }
    }
    const PhysicsWorld& physics = *scene.physics();
    const GroundProbe ground = [&physics](const glm::vec3& from, const glm::vec3& to) -> std::optional<float> {
        const auto hit = physics.raycast(from, to);
        if (!hit || hit->normal.z < 0.5f) {
            return std::nullopt; // parede ou teto: não é chão
        }
        return hit->point.z;
    };
    const auto now = std::chrono::steady_clock::now();
    FootIK& ik = footIK_[e];
    const float dt = ik.clock == std::chrono::steady_clock::time_point{}
                         ? 0.0f
                         : std::min(std::chrono::duration<float>(now - ik.clock).count(), 0.1f);
    ik.clock = now;
    ik.seen = frameCounter_;
    return applyFootIK(model.skeleton, pose, world, findLegChain(model.skeleton, animator.leftFoot, true),
                       findLegChain(model.skeleton, animator.rightFoot, false), animator.footIKMaxStep, grounded,
                       ground, ik.state, dt);
}

void SceneRenderer::collectDrawItems(const Scene& scene) {
    items_.clear();
    ++frameCounter_;
    std::erase_if(footIK_, [this](const auto& entry) { return entry.second.seen + 2 < frameCounter_; });
    paletteCount_ = 0;
    std::vector<JointPose> pose;
    std::vector<JointPose> scratch;
    std::vector<glm::mat4> skinMatrices;
    AssetManager& assets = device_.assets();
    const ModelLibrary& library = assets.library();
    const GpuModel* fallback = library.find("cube");
    auto texture = [](SDL_GPUTexture* t, SDL_GPUTexture* neutral) { return t ? t : neutral; };
    const DepthOfField& dof = scene.environment().depthOfField;
    std::unordered_map<entt::entity, glm::mat4> nextWorld;
    std::unordered_map<entt::entity, std::vector<glm::mat4>> nextJoints;

    for (auto [e, renderer] : scene.registry().view<const MeshRendererComponent>().each()) {
        if (!renderer.visible) {
            continue;
        }
        const GpuModel* model = assets.model(renderer.mesh);
        if (!model) {
            model = fallback; // asset ausente ou com erro: aparece como cubo
        }
        if (!model || renderer.color.a <= 0.0f) {
            continue;
        }
        glm::mat4 world = scene.worldMatrix(e);

        // Modelo com esqueleto: calcula a pose uma vez por entidade.
        int palette = -1;
        if (!model->skeleton.empty()) {
            const entt::registry& registry = scene.registry();
            const auto* animator = registry.try_get<AnimatorComponent>(e);
            computePose(*model, animator, registry.try_get<AnimatorStateComponent>(e), pose, scratch);
            if (animator && animator->footIK && scene.physics() && scene.isPlaying()) {
                world[3].z += applyFootIKFor(scene, e, *model, *animator, world, pose);
            }
            computeSkinMatrices(model->skeleton, pose, skinMatrices);
            if (paletteCount_ == palettes_.size()) {
                palettes_.emplace_back();
            }
            std::vector<glm::mat4>& out = palettes_[paletteCount_];
            out.assign(Skeleton::kMaxJoints, glm::mat4(1.0f));
            std::copy_n(skinMatrices.begin(), std::min(skinMatrices.size(), out.size()), out.begin());
            if (previousPalettes_.size() < palettes_.size()) {
                previousPalettes_.resize(palettes_.size());
            }
            const auto previous = previousJoints_.find(e);
            previousPalettes_[paletteCount_] = previous != previousJoints_.end() ? previous->second : out;
            if (paletteHashes_.size() < palettes_.size()) {
                paletteHashes_.resize(palettes_.size());
            }
            Hasher poseHash;
            poseHash.add(out.data(), out.size() * sizeof(glm::mat4));
            paletteHashes_[paletteCount_] = poseHash.value;
            nextJoints[e] = out;
            palette = static_cast<int>(paletteCount_++);
        }
        const glm::vec3 extraEmissive =
            renderer.emissive * std::max(renderer.emissiveIntensity, 0.0f);
        const float layerBlur = std::max(dof.blurOf(layerOf(scene, e)), 0.0f);
        const auto previousWorld = previousWorld_.find(e);
        nextWorld[e] = world;

        for (const GpuMeshPart& part : model->parts) {
            const GpuMaterial& m = model->materials[part.material];
            DrawItem item{};
            item.part = &part;
            item.model = world;
            item.previousModel = previousWorld != previousWorld_.end() ? previousWorld->second : world;
            item.worldBounds = part.bounds.transformed(world);
            // Os valores do componente multiplicam os do arquivo (num cubo, o arquivo é neutro).
            item.baseColor = renderer.color * m.baseColor;
            item.emissive = glm::vec4(m.emissive + extraEmissive, 0.0f);
            item.params = glm::vec4(renderer.metallic * m.metallic,
                                    renderer.roughness * m.roughness, m.normalScale,
                                    m.occlusionTexture ? m.occlusionStrength : 0.0f);
            item.alpha = glm::vec4(m.alphaMask ? m.alphaCutoff : -1.0f, 0.0f, layerBlur, 0.0f);
            item.textures[0] = texture(m.baseColorTexture, library.whiteTexture());
            item.textures[1] = texture(m.metallicRoughnessTexture, library.whiteTexture());
            item.textures[2] = texture(m.normalTexture, library.flatNormalTexture());
            item.textures[3] = texture(m.occlusionTexture, library.whiteTexture());
            item.textures[4] = texture(m.emissiveTexture, library.whiteTexture());
            item.castShadows = renderer.castShadows;
            item.doubleSided = m.doubleSided;
            item.palette = part.skinBuffer ? palette : -1;
            item.entity = e;
            items_.push_back(item);
        }
    }
    previousWorld_ = std::move(nextWorld);
    previousJoints_ = std::move(nextJoints);
    // Agrupa por pipeline (uma face primeiro) para trocar de estado o mínimo possível.
    std::stable_sort(items_.begin(), items_.end(), [](const DrawItem& a, const DrawItem& b) {
        const int keyA = (a.palette >= 0 ? 2 : 0) + (a.doubleSided ? 1 : 0);
        const int keyB = (b.palette >= 0 ? 2 : 0) + (b.doubleSided ? 1 : 0);
        return keyA < keyB;
    });
}

glm::mat4 SceneRenderer::computeLightViewProjection(const Environment& env,
                                                    const CameraData& camera,
                                                    float aspect) const {
    // Fatia do frustum da câmera que recebe sombra, envolvida por uma esfera: o tamanho
    // do mapa não muda quando a câmera se move, e a sombra não "treme".
    const float shadowFar = std::clamp(env.shadowDistance, camera.nearZ + 1.0f, camera.farZ);
    const glm::mat4 slice =
        glm::perspective(camera.fovYRadians, aspect, camera.nearZ, shadowFar) * camera.view;
    const glm::mat4 inverseSlice = glm::inverse(slice);

    std::array<glm::vec3, 8> corners{};
    glm::vec3 center{0.0f};
    for (int i = 0; i < 8; ++i) {
        const glm::vec4 ndc{(i & 1) ? 1.0f : -1.0f, (i & 2) ? 1.0f : -1.0f, (i & 4) ? 1.0f : 0.0f,
                            1.0f};
        const glm::vec4 world = inverseSlice * ndc;
        corners[static_cast<std::size_t>(i)] = glm::vec3(world) / world.w;
        center += corners[static_cast<std::size_t>(i)];
    }
    center /= 8.0f;
    float radius = 0.0f;
    for (const glm::vec3& corner : corners) {
        radius = std::max(radius, glm::length(corner - center));
    }
    radius = std::ceil(radius * 4.0f) / 4.0f;
    return sunMatrixAround(env, center, radius);
}

glm::mat4 SceneRenderer::sunMatrixAround(const Environment& env, const glm::vec3& center, float radius) const {
    const glm::vec3 dir = glm::normalize(env.sunDirection());
    const glm::vec3 up = std::abs(dir.z) > 0.99f ? glm::vec3(0, 1, 0) : glm::vec3(0, 0, 1);
    const glm::mat4 lightView = glm::lookAt(center - dir * radius, center, up);

    // Profundidade: tudo que projeta sombra dentro da área, mesmo atrás do "olho" da luz.
    float nearZ = 0.0f;
    float farZ = radius * 2.0f;
    for (const DrawItem& item : items_) {
        if (!item.castShadows) {
            continue;
        }
        const Aabb box = item.worldBounds.transformed(lightView);
        if (box.max.x < -radius || box.min.x > radius || box.max.y < -radius ||
            box.min.y > radius) {
            continue;
        }
        nearZ = std::min(nearZ, -box.max.z);
        farZ = std::max(farZ, -box.min.z);
    }

    glm::mat4 projection = glm::ortho(-radius, radius, -radius, radius, nearZ - 1.0f, farZ + 1.0f);

    // Alinha a origem à grade de texels.
    const glm::mat4 lightViewProjection = projection * lightView;
    const float half = static_cast<float>(kShadowMapSize) * 0.5f;
    const glm::vec4 origin = lightViewProjection * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f) * half;
    const glm::vec2 offset = (glm::round(glm::vec2(origin)) - glm::vec2(origin)) / half;
    projection[3][0] += offset.x;
    projection[3][1] += offset.y;
    return projection * lightView;
}

void SceneRenderer::render(SDL_GPUCommandBuffer* cmd, RenderTarget& target, const Scene& scene,
                           const CameraData& camera) {
    stats_ = {};
    if (!target.color() || target.size().x == 0 || target.size().y == 0) {
        return;
    }
    ensureFrameTextures(target.size());

    const Environment& env = scene.environment();
    // TAA: a projeção anda menos de um pixel a cada quadro; o movimento (e a reprojeção)
    // usa as matrizes sem esse deslocamento.
    const bool temporal = env.antialiasing == Antialiasing::Taa && temporalSupported_;
    const glm::mat4 projection = camera.projection(target.aspect());
    motionViewProjection_ = projection * camera.view;
    const glm::mat4 viewProjection =
        temporal ? taa::jitterProjection(projection, taa::jitter(frameCounter_), target.size()) * camera.view
                 : motionViewProjection_;
    if (!temporal || (previousCamera_ && taa::isCameraCut(*previousCamera_, camera))) {
        historyValid_ = false;
    }
    if (!historyValid_) {
        previousViewProjection_ = motionViewProjection_; // sem histórico, a câmera "não andou"
    }

    updateEnvironmentLighting(env);
    updateLightProbes(scene);
    {
        IZI_PROFILE("Coletar objetos e luzes");
        collectDrawItems(scene);
        fadeOccluders(camera);
        collectPointLights(scene, camera, viewProjection);
    }

    // Cada etapa grava no command buffer do quadro. Medindo a GPU, ganha um envio próprio
    // (com fence) e a CPU espera: o tempo da espera é o da etapa na GPU.
    const bool timing = gpuTiming_ && profiler::active();
    if (timing) {
        SDL_WaitForGPUIdle(device_.handle()); // começa com a GPU parada
    }
    const auto stage = [&](const char* name, auto&& record) {
        IZI_PROFILE(name);
        if (!timing) {
            record(cmd);
            return;
        }
        SDL_GPUCommandBuffer* own = SDL_AcquireGPUCommandBuffer(device_.handle());
        if (!own) {
            record(cmd);
            return;
        }
        record(own);
        const auto start = std::chrono::steady_clock::now();
        SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(own);
        if (fence) {
            SDL_WaitForGPUFences(device_.handle(), true, &fence, 1);
            SDL_ReleaseGPUFence(device_.handle(), fence);
            profiler::addGpu(name, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
        }
    };

    const bool sunShadows = env.shadows && env.sunIntensity > 0.0f;
    glm::mat4 lightViewProjection{1.0f};
    if (sunShadows) {
        lightViewProjection = computeLightViewProjection(env, camera, target.aspect());
        stage("Sombras do sol", [&](SDL_GPUCommandBuffer* c) { renderShadows(c, lightViewProjection); });
    }
    assignShadowTiles(env, camera);
    if (stats_.shadowTiles > 0) {
        stage("Sombras das luzes", [&](SDL_GPUCommandBuffer* c) { renderLocalShadows(c); });
    }
    stage("Cena (materiais e céu)", [&](SDL_GPUCommandBuffer* c) {
        uploadLights(c, camera, target.size(), target.aspect());
        renderScene(c, env, camera, viewProjection, lightViewProjection, sunShadows);
    });
    if (env.volumetricFog && volumetricSupported_ && env.volumetricDensity > 0.0f) {
        stage("Névoa volumétrica", [&](SDL_GPUCommandBuffer* c) {
            renderVolumetrics(c, env, camera, viewProjection, lightViewProjection, sunShadows);
        });
    }
    if (temporal) {
        stage("Antisserrilhado temporal", [&](SDL_GPUCommandBuffer* c) { renderTemporalAA(c); });
    }
    if (env.depthOfField.enabled && depthOfFieldSupported_) {
        stage("Profundidade de campo", [&](SDL_GPUCommandBuffer* c) { renderDepthOfField(c, env); });
    }
    stage("Bloom", [&](SDL_GPUCommandBuffer* c) { renderBloom(c); });
    if (target.kind() == RenderTarget::Kind::Offscreen) {
        stage("Composição", [&](SDL_GPUCommandBuffer* c) { renderComposite(c, target, env); });
    } else {
        IZI_PROFILE("Composição");
        renderComposite(cmd, target, env); // a janela pertence ao command buffer do quadro
    }
    previousViewProjection_ = motionViewProjection_;
    previousCamera_ = camera;
    profiler::counter("Objetos desenhados", stats_.drawCalls);
    profiler::counter("Objetos fora da câmera", stats_.culled);
    profiler::counter("Objetos nas sombras", stats_.shadowDrawCalls);
    profiler::counter("Luzes", stats_.pointLights);
    profiler::counter("Ladrilhos de sombra redesenhados", stats_.shadowTilesRedrawn);
}

void SceneRenderer::fadeOccluders(const CameraData& camera) {
    const auto now = std::chrono::steady_clock::now();
    const float dt = fadeClock_ == std::chrono::steady_clock::time_point{}
                         ? 0.0f
                         : std::min(std::chrono::duration<float>(now - fadeClock_).count(), 0.1f);
    fadeClock_ = now;
    const bool active = camera.hasSubject && camera.fadeOccluders;
    if (!active && fades_.empty()) {
        return;
    }
    // Caixa de cada entidade (todas as partes juntas): decide uma vez por entidade.
    std::unordered_map<entt::entity, Aabb> bounds;
    for (const DrawItem& item : items_) {
        bounds[item.entity].expand(item.worldBounds);
    }
    std::unordered_map<entt::entity, float> next;
    for (const auto& [entity, box] : bounds) {
        const bool occluding =
            active && occludesSubject(box, camera.position, camera.subject, camera.subjectHeight);
        const auto it = fades_.find(entity);
        const float fade = stepOccluderFade(it == fades_.end() ? 0.0f : it->second, occluding, dt);
        if (occluding || fade > 0.01f) {
            next[entity] = fade;
        }
    }
    fades_ = std::move(next);
    for (DrawItem& item : items_) {
        if (const auto it = fades_.find(item.entity); it != fades_.end()) {
            item.alpha.y = it->second;
        }
    }
}

void SceneRenderer::bindGeometry(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass,
                                 const DrawItem& item) {
    const SDL_GPUBufferBinding indexBinding{item.part->indexBuffer, 0};
    if (item.palette >= 0) {
        const std::vector<glm::mat4>& joints = palettes_[static_cast<std::size_t>(item.palette)];
        SDL_PushGPUVertexUniformData(cmd, 1, joints.data(),
                                     static_cast<std::uint32_t>(joints.size() * sizeof(glm::mat4)));
        const std::array<SDL_GPUBufferBinding, 2> buffers{
            SDL_GPUBufferBinding{item.part->vertexBuffer, 0}, SDL_GPUBufferBinding{item.part->skinBuffer, 0}};
        SDL_BindGPUVertexBuffers(pass, 0, buffers.data(), 2);
    } else {
        const SDL_GPUBufferBinding vertexBinding{item.part->vertexBuffer, 0};
        SDL_BindGPUVertexBuffers(pass, 0, &vertexBinding, 1);
    }
    SDL_BindGPUIndexBuffer(pass, &indexBinding, SDL_GPU_INDEXELEMENTSIZE_32BIT);
}

std::uint64_t SceneRenderer::shadowCastersKey(const glm::mat4& matrix, const Aabb* reach, const glm::vec3* light,
                                              std::vector<std::size_t>* casters) const {
    Hasher hash;
    hash.add(matrix);
    const Frustum frustum = Frustum::fromMatrix(matrix);
    for (std::size_t i = 0; i < items_.size(); ++i) {
        const DrawItem& item = items_[i];
        if (!item.castShadows || (reach && !item.worldBounds.intersects(*reach)) || !frustum.intersects(item.worldBounds)) {
            continue;
        }
        if (light) {
            // A própria luminária (peça pequena com a luz dentro) não tapa a luz.
            const glm::vec3 size = item.worldBounds.max - item.worldBounds.min;
            if (item.worldBounds.contains(*light) && std::max({size.x, size.y, size.z}) < 1.5f) {
                continue;
            }
        }
        hash.add(item.entity);
        hash.add(item.part);
        hash.add(item.part->vertexBuffer); // modelo recarregado do disco
        hash.add(item.part->indexCount);
        hash.add(item.model);
        if (item.palette >= 0) {
            hash.add(paletteHashes_[static_cast<std::size_t>(item.palette)]);
        }
        if (casters) {
            casters->push_back(i);
        }
    }
    return hash.value;
}

void SceneRenderer::renderShadows(SDL_GPUCommandBuffer* cmd,
                                  const glm::mat4& lightViewProjection) {
    std::vector<std::size_t> casters;
    const std::uint64_t key = shadowCastersKey(lightViewProjection, nullptr, nullptr, &casters);
    if (key == sunShadowKey_) {
        stats_.sunShadowCached = true; // nada mudou: o mapa do quadro anterior serve
        return;
    }
    sunShadowKey_ = key;

    SDL_GPUDepthStencilTargetInfo depth{};
    depth.texture = shadowMap_;
    depth.clear_depth = 1.0f;
    depth.load_op = SDL_GPU_LOADOP_CLEAR;
    depth.store_op = SDL_GPU_STOREOP_STORE;
    depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    depth.cycle = true;

    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, nullptr, 0, &depth);
    SDL_GPUGraphicsPipeline* bound = nullptr;
    for (const std::size_t i : casters) {
        const DrawItem& item = items_[i];
        SDL_GPUGraphicsPipeline* pipeline = item.palette >= 0 ? pipelines_.shadowSkinned : pipelines_.shadow;
        if (pipeline != bound) {
            SDL_BindGPUGraphicsPipeline(pass, pipeline);
            bound = pipeline;
        }
        const glm::mat4 mvp = lightViewProjection * item.model;
        SDL_PushGPUVertexUniformData(cmd, 0, &mvp, sizeof(mvp));
        bindGeometry(cmd, pass, item);
        SDL_DrawGPUIndexedPrimitives(pass, item.part->indexCount, 1, 0, 0, 0);
        ++stats_.shadowDrawCalls;
    }
    SDL_EndGPURenderPass(pass);
}

void SceneRenderer::renderLocalShadows(SDL_GPUCommandBuffer* cmd) {
    // Ladrilhos cuja luz e cujos objetos não mudaram ficam como estão no atlas.
    struct Dirty {
        int tile;
        std::uint64_t key;
        std::vector<std::size_t> casters;
    };
    std::vector<Dirty> dirty;
    for (int t = 0; t < shadows::kMaxTiles; ++t) {
        const auto index = static_cast<std::size_t>(t);
        if (!tileUsed_[index]) {
            tileKeys_[index] = 0;
            continue;
        }
        const glm::vec3 light(shadowTileSpheres_[index]);
        const float range = shadowTileSpheres_[index].w;
        const Aabb reach{light - glm::vec3(range), light + glm::vec3(range)};
        std::vector<std::size_t> casters;
        const std::uint64_t key = shadowCastersKey(shadowTiles_[index], &reach, &light, &casters);
        if (key != tileKeys_[index]) {
            dirty.push_back({t, key, std::move(casters)});
        }
    }
    stats_.shadowTilesRedrawn = static_cast<std::uint32_t>(dirty.size());
    if (dirty.empty()) {
        return;
    }

    SDL_GPUDepthStencilTargetInfo depth{};
    depth.texture = localShadowAtlas_;
    depth.load_op = SDL_GPU_LOADOP_LOAD; // o resto do atlas é o cache
    depth.store_op = SDL_GPU_STOREOP_STORE;
    depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    depth.cycle = false;

    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, nullptr, 0, &depth);
    const float tile = static_cast<float>(shadows::kTileSize);
    for (const Dirty& d : dirty) {
        const int column = d.tile % shadows::kTilesPerRow;
        const int row = d.tile / shadows::kTilesPerRow;
        const SDL_GPUViewport viewport{static_cast<float>(column) * tile, static_cast<float>(row) * tile,
                                       tile, tile, 0.0f, 1.0f};
        const SDL_Rect scissor{column * shadows::kTileSize, row * shadows::kTileSize, shadows::kTileSize,
                               shadows::kTileSize};
        SDL_SetGPUViewport(pass, &viewport);
        SDL_SetGPUScissor(pass, &scissor);

        SDL_BindGPUGraphicsPipeline(pass, pipelines_.shadowClear);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_GPUGraphicsPipeline* bound = nullptr;

        const glm::mat4& matrix = shadowTiles_[static_cast<std::size_t>(d.tile)];
        for (const std::size_t i : d.casters) {
            const DrawItem& item = items_[i];
            SDL_GPUGraphicsPipeline* pipeline = item.palette >= 0 ? pipelines_.shadowSkinned : pipelines_.shadow;
            if (pipeline != bound) {
                SDL_BindGPUGraphicsPipeline(pass, pipeline);
                bound = pipeline;
            }
            const glm::mat4 mvp = matrix * item.model;
            SDL_PushGPUVertexUniformData(cmd, 0, &mvp, sizeof(mvp));
            bindGeometry(cmd, pass, item);
            SDL_DrawGPUIndexedPrimitives(pass, item.part->indexCount, 1, 0, 0, 0);
            ++stats_.shadowDrawCalls;
        }
        tileKeys_[static_cast<std::size_t>(d.tile)] = d.key;
    }
    SDL_EndGPURenderPass(pass);
}

void SceneRenderer::createLightBuffers() {
    SDL_GPUDevice* gpu = device_.handle();
    const auto make = [&](std::uint32_t size, const char* name) {
        SDL_GPUBufferCreateInfo info{};
        info.usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ;
        info.size = size;
        SDL_GPUBuffer* buffer = SDL_CreateGPUBuffer(gpu, &info);
        if (!buffer) {
            fail(std::string("Falha ao criar o buffer de ") + name);
        }
        return buffer;
    };
    lightBuffer_ = make(kLightBytes, "luzes");
    clusterBuffer_ = make(kClusterBytes, "clusters");
    lightIndexBuffer_ = make(kIndexBytes, "índices de luzes");
    SDL_GPUTransferBufferCreateInfo transfer{};
    transfer.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    transfer.size = kLightBytes + kClusterBytes + kIndexBytes;
    lightTransfer_ = SDL_CreateGPUTransferBuffer(gpu, &transfer);
    if (!lightTransfer_) {
        fail("Falha ao criar o buffer de envio das luzes");
    }
}

void SceneRenderer::uploadLights(SDL_GPUCommandBuffer* cmd, const CameraData& camera, glm::uvec2 size, float aspect) {
    clusters::Grid grid;
    grid.tilesX = kClusterTilesX;
    grid.tilesY = kClusterTilesY;
    grid.slices = kClusterSlices;
    grid.nearZ = std::max(camera.nearZ, 0.05f);
    grid.farZ = std::max(camera.farZ, grid.nearZ * 2.0f);

    std::vector<clusters::Sphere> spheres;
    spheres.reserve(lights_.size());
    for (const PointLight& light : lights_) {
        spheres.push_back({light.position, light.range});
    }
    const clusters::Result result =
        clusters::build(grid, camera.view, camera.projection(aspect), spheres, static_cast<std::size_t>(kMaxLightIndices));
    if (result.overflow && !clusterOverflow_) {
        log::warn("Luzes demais na mesma região da tela: algumas foram ignoradas nos clusters");
    }
    clusterOverflow_ = result.overflow;
    clusterParams_ = glm::vec4(static_cast<float>(grid.tilesX), static_cast<float>(grid.tilesY),
                               static_cast<float>(grid.slices), static_cast<float>(lights_.size()));
    clusterDepth_ = glm::vec4(grid.nearZ, clusters::sliceScale(grid),
                              static_cast<float>(std::max(size.x, 1u)) / static_cast<float>(grid.tilesX),
                              static_cast<float>(std::max(size.y, 1u)) / static_cast<float>(grid.tilesY));

    auto* mapped = static_cast<unsigned char*>(SDL_MapGPUTransferBuffer(device_.handle(), lightTransfer_, true));
    if (!mapped) {
        return;
    }
    auto* gpuLights = reinterpret_cast<GpuLight*>(mapped);
    for (std::size_t i = 0; i < lights_.size(); ++i) {
        const PointLight& l = lights_[i];
        gpuLights[i] = {glm::vec4(l.position, l.range), glm::vec4(l.radiance, l.coneScale),
                        glm::vec4(l.direction, l.cosOuter),
                        glm::vec4(static_cast<float>(l.firstTile), l.texelAtOneMeter, 0.0f, 0.0f)};
    }
    // Sem luzes a lista de índices fica vazia e data() pode ser nulo: memcpy com nulo é UB mesmo com 0 bytes.
    if (!result.clusters.empty()) {
        std::memcpy(mapped + kLightBytes, result.clusters.data(), result.clusters.size() * sizeof(glm::uvec2));
    }
    if (!result.indices.empty()) {
        std::memcpy(mapped + kLightBytes + kClusterBytes, result.indices.data(),
                    result.indices.size() * sizeof(std::uint32_t));
    }
    SDL_UnmapGPUTransferBuffer(device_.handle(), lightTransfer_);

    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    const auto upload = [&](std::uint32_t offset, SDL_GPUBuffer* buffer, std::size_t bytes) {
        if (bytes == 0) {
            return;
        }
        const SDL_GPUTransferBufferLocation source{lightTransfer_, offset};
        const SDL_GPUBufferRegion destination{buffer, 0, static_cast<std::uint32_t>(bytes)};
        SDL_UploadToGPUBuffer(copy, &source, &destination, true);
    };
    upload(0, lightBuffer_, lights_.size() * sizeof(GpuLight));
    upload(kLightBytes, clusterBuffer_, result.clusters.size() * sizeof(glm::uvec2));
    upload(kLightBytes + kClusterBytes, lightIndexBuffer_, result.indices.size() * sizeof(std::uint32_t));
    SDL_EndGPUCopyPass(copy);
}

void SceneRenderer::renderScene(SDL_GPUCommandBuffer* cmd, const Environment& env,
                                const CameraData& camera, const glm::mat4& viewProjection,
                                const glm::mat4& lightViewProjection, bool shadowsEnabled) {
    const bool temporal = env.antialiasing == Antialiasing::Taa && temporalSupported_;
    SDL_GPUColorTargetInfo color{};
    color.texture = frame_.hdr;
    color.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    color.load_op = SDL_GPU_LOADOP_CLEAR;
    color.store_op = SDL_GPU_STOREOP_STORE;
    color.cycle = true;

    SDL_GPUDepthStencilTargetInfo depth{};
    depth.texture = frame_.depth;
    depth.clear_depth = 1.0f;
    depth.load_op = SDL_GPU_LOADOP_CLEAR;
    depth.store_op = volumetricSupported_ ? SDL_GPU_STOREOP_STORE : SDL_GPU_STOREOP_DONT_CARE; // a névoa lê
    depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    depth.cycle = true;

    std::array<SDL_GPUColorTargetInfo, 2> colors{color, {}};
    colors[1].texture = frame_.velocity;
    colors[1].clear_color = {0.0f, 0.0f, 0.0f, 0.0f};
    colors[1].load_op = SDL_GPU_LOADOP_CLEAR;
    colors[1].store_op = SDL_GPU_STOREOP_STORE;
    colors[1].cycle = true;
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, colors.data(), temporalSupported_ ? 2 : 1, &depth);

    const glm::vec3 sunColor = env.sunColor * std::max(env.sunIntensity, 0.0f);
    const float radius = std::max(env.shadowDistance, 1.0f);
    const float texelWorld = 2.0f * radius / static_cast<float>(kShadowMapSize);
    // Chão genérico (albedo ~0.25) iluminado pelo sol e pelo céu: o que metais refletem embaixo.
    const glm::vec3 groundRadiance = ibl::proceduralSkyOf(env).ground;
    const glm::vec3 forward = -glm::vec3(camera.view[0][2], camera.view[1][2], camera.view[2][2]);
    FrameUniforms frame{
        glm::vec4(env.sunDirection(), 0.0f),
        glm::vec4(sunColor, 0.0f),
        glm::vec4(env.skyColor * env.skyIntensity, 0.0f),
        glm::vec4(env.groundColor * env.groundIntensity, 0.0f),
        glm::vec4(env.fogColor, env.fogSunScatter),
        glm::vec4(camera.position, 1.0f),
        glm::vec4(env.fogDensity, env.fogStart, 0.0f, 0.0f),
        glm::vec4(shadowsEnabled ? 1.0f : 0.0f, 1.0f / static_cast<float>(kShadowMapSize),
                  texelWorld * 1.5f, std::max(env.shadowSoftness, 0.0f)),
        glm::vec4(env.skyZenithColor, 0.0f),
        glm::vec4(groundRadiance, 0.0f),
        environmentUniforms(env),
        depthOfFieldUniforms(env.depthOfField, camera, depthOfFieldSupported_),
        glm::vec4(temporal ? std::fmod(static_cast<float>(frameCounter_ % 64) * 0.618034f, 1.0f) : 0.0f,
                  0.0f, 0.0f, 0.0f),
        {},
        lightViewProjection,
        clusterParams_,
        clusterDepth_,
        glm::vec4(forward, 0.0f),
        glm::vec4(static_cast<float>(shadows::kTilesPerRow), 1.0f / static_cast<float>(shadows::kAtlasSize),
                  std::clamp(env.shadowSoftness, 0.25f, 4.0f), 0.0f),
        {},
        {},
        {},
        {},
    };
    probeUniforms(&frame.probeOrigin);
    std::copy(shadowTiles_.begin(), shadowTiles_.end(), frame.shadowTiles);
    const std::array<SDL_GPUBuffer*, 3> lightBuffers{lightBuffer_, clusterBuffer_, lightIndexBuffer_};
    environmentIrradiance(frame.irradiance);

    const Frustum frustum = Frustum::fromMatrix(viewProjection);
    SDL_GPUGraphicsPipeline* bound = nullptr;
    for (const DrawItem& item : items_) {
        if (!frustum.intersects(item.worldBounds)) {
            ++stats_.culled;
            continue;
        }
        SDL_GPUGraphicsPipeline* pipeline =
            item.palette >= 0 ? (item.doubleSided ? pipelines_.litSkinnedDoubleSided : pipelines_.litSkinned)
                              : (item.doubleSided ? pipelines_.litDoubleSided : pipelines_.lit);
        if (pipeline != bound) {
            SDL_BindGPUGraphicsPipeline(pass, pipeline);
            SDL_PushGPUFragmentUniformData(cmd, 0, &frame, sizeof(frame));
            SDL_BindGPUFragmentStorageBuffers(pass, 0, lightBuffers.data(), 3);
            bound = pipeline;
        }
        std::array<SDL_GPUTextureSamplerBinding, 11> samplers{};
        samplers[0] = {shadowMap_, shadowSampler_};
        for (std::size_t t = 0; t < 5; ++t) {
            samplers[t + 1] = {item.textures[t], materialSampler_};
        }
        samplers[6] = {localShadowAtlas_, shadowSampler_};
        samplers[7] = environmentCubeBinding();
        probeBindings(&samplers[8]);
        SDL_BindGPUFragmentSamplers(pass, 0, samplers.data(), static_cast<std::uint32_t>(samplers.size()));

        const DrawUniforms draw{viewProjection, item.model, glm::inverseTranspose(item.model),
                                motionViewProjection_ * item.model, previousViewProjection_ * item.previousModel};
        const MaterialUniforms material{item.baseColor, item.emissive, item.params, item.alpha};
        SDL_PushGPUVertexUniformData(cmd, 0, &draw, sizeof(draw));
        SDL_PushGPUFragmentUniformData(cmd, 1, &material, sizeof(material));

        bindGeometry(cmd, pass, item);
        if (item.palette >= 0) {
            const std::vector<glm::mat4>& previous = previousPalettes_[static_cast<std::size_t>(item.palette)];
            SDL_PushGPUVertexUniformData(cmd, 2, previous.data(),
                                         static_cast<std::uint32_t>(previous.size() * sizeof(glm::mat4)));
        }
        SDL_DrawGPUIndexedPrimitives(pass, item.part->indexCount, 1, 0, 0, 0);
        ++stats_.drawCalls;
    }

    // Céu por último: só aparece onde a profundidade ficou no plano distante.
    SkyUniforms sky{
        glm::inverse(viewProjection),
        glm::vec4(camera.position, 1.0f),
        glm::vec4(env.skyZenithColor, 0.0f),
        glm::vec4(env.fogColor, env.fogSunScatter),
        glm::vec4(env.sunDirection(), 0.0f),
        glm::vec4(sunColor, 0.0f),
        skyImageUniforms(env),
    };
    if (env.depthOfField.enabled && depthOfFieldSupported_) {
        sky.image.w = std::max(env.depthOfField.blurOf(DepthLayer::Far), 0.0f); // o céu está no infinito
    }
    SDL_BindGPUGraphicsPipeline(pass, pipelines_.sky);
    const SDL_GPUTextureSamplerBinding panorama = skyImageBinding();
    SDL_BindGPUFragmentSamplers(pass, 0, &panorama, 1);
    SDL_PushGPUFragmentUniformData(cmd, 0, &sky, sizeof(sky));
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);

    SDL_EndGPURenderPass(pass);
}

void SceneRenderer::drawFullscreen(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* output,
                                   SDL_GPUGraphicsPipeline* pipeline,
                                   SDL_GPUTexture* const* inputs, std::uint32_t inputCount,
                                   const void* uniforms, std::uint32_t uniformSize, bool clear) {
    SDL_GPUColorTargetInfo color{};
    color.texture = output;
    color.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    color.load_op = clear ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
    color.store_op = SDL_GPU_STOREOP_STORE;

    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &color, 1, nullptr);
    SDL_BindGPUGraphicsPipeline(pass, pipeline);
    std::array<SDL_GPUTextureSamplerBinding, 4> bindings{};
    for (std::uint32_t i = 0; i < inputCount; ++i) {
        bindings[i] = {inputs[i], linearSampler_};
    }
    SDL_BindGPUFragmentSamplers(pass, 0, bindings.data(), inputCount);
    SDL_PushGPUFragmentUniformData(cmd, 0, uniforms, uniformSize);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
}

void SceneRenderer::renderVolumetrics(SDL_GPUCommandBuffer* cmd, const Environment& env, const CameraData& camera,
                                      const glm::mat4& viewProjection, const glm::mat4& lightViewProjection,
                                      bool sunShadows) {
    const glm::vec3 sunColor = env.sunColor * std::max(env.sunIntensity, 0.0f);
    // Luz ambiente no ar: média do céu e do chão (ou do panorama).
    const glm::vec3 ambient = averageAmbient(env);
    VolumeUniforms u{};
    u.inverseViewProjection = glm::inverse(viewProjection);
    u.lightViewProjection = lightViewProjection;
    u.cameraPosition = glm::vec4(camera.position, std::clamp(env.volumetricDistance, 1.0f, camera.farZ));
    u.sunDirection = glm::vec4(env.sunDirection(), sunShadows ? 1.0f : 0.0f);
    u.sunColor = glm::vec4(sunColor, std::clamp(env.volumetricAnisotropy, -0.9f, 0.95f));
    u.ambient = glm::vec4(ambient, std::max(env.volumetricIntensity, 0.0f));
    u.medium = glm::vec4(std::max(env.volumetricDensity, 0.0f), std::max(env.volumetricHeightFalloff, 0.0f),
                         env.volumetricBaseHeight, static_cast<float>(kVolumetricSteps));
    u.localShadowParams = glm::vec4(static_cast<float>(shadows::kTilesPerRow),
                                    1.0f / static_cast<float>(shadows::kAtlasSize), 0.0f, 0.0f);
    // Na névoa, só as mais próximas (lights_ vem ordenada por proximidade).
    const std::size_t fogLights = std::min(lights_.size(), static_cast<std::size_t>(kMaxPointLights));
    u.pointLightCount = glm::vec4(static_cast<float>(fogLights), 0.0f, 0.0f, 0.0f);
    for (std::size_t i = 0; i < fogLights; ++i) {
        u.pointPositionRange[i] = glm::vec4(lights_[i].position, lights_[i].range);
        u.pointRadiance[i] = glm::vec4(lights_[i].radiance, lights_[i].coneScale);
        u.pointSpot[i] = glm::vec4(lights_[i].direction, lights_[i].cosOuter);
        u.pointShadow[i] = glm::vec4(static_cast<float>(lights_[i].firstTile), lights_[i].texelAtOneMeter, 0.0f, 0.0f);
    }
    std::copy(shadowTiles_.begin(), shadowTiles_.end(), u.shadowTiles);

    // 1. Marcha em meia resolução.
    {
        SDL_GPUColorTargetInfo color{};
        color.texture = frame_.volume;
        color.load_op = SDL_GPU_LOADOP_DONT_CARE;
        color.store_op = SDL_GPU_STOREOP_STORE;
        color.cycle = true;
        SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &color, 1, nullptr);
        SDL_BindGPUGraphicsPipeline(pass, pipelines_.volumetric);
        const std::array<SDL_GPUTextureSamplerBinding, 3> inputs{
            SDL_GPUTextureSamplerBinding{frame_.depth, nearestSampler_},
            SDL_GPUTextureSamplerBinding{shadowMap_, shadowSampler_},
            SDL_GPUTextureSamplerBinding{localShadowAtlas_, shadowSampler_}};
        SDL_BindGPUFragmentSamplers(pass, 0, inputs.data(), 3);
        SDL_PushGPUFragmentUniformData(cmd, 0, &u, sizeof(u));
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
    }
    // 2. Ampliação atenta à profundidade, misturada sobre a cena em HDR.
    {
        SDL_GPUColorTargetInfo color{};
        color.texture = frame_.hdr;
        color.load_op = SDL_GPU_LOADOP_LOAD;
        color.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &color, 1, nullptr);
        SDL_BindGPUGraphicsPipeline(pass, pipelines_.volumetricApply);
        const std::array<SDL_GPUTextureSamplerBinding, 2> inputs{
            SDL_GPUTextureSamplerBinding{frame_.volume, nearestSampler_},
            SDL_GPUTextureSamplerBinding{frame_.depth, nearestSampler_}};
        SDL_BindGPUFragmentSamplers(pass, 0, inputs.data(), 2);
        const glm::vec4 params(glm::vec2(frame_.volumeSize), camera.nearZ, camera.farZ);
        SDL_PushGPUFragmentUniformData(cmd, 0, &params, sizeof(params));
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
    }
}

void SceneRenderer::renderTemporalAA(SDL_GPUCommandBuffer* cmd) {
    SDL_GPUTexture* output = frame_.history[historyIndex_];
    SDL_GPUTexture* previous = frame_.history[1 - historyIndex_];
    const TaaUniforms uniforms{glm::inverse(motionViewProjection_), previousViewProjection_,
                               glm::vec4(1.0f / glm::vec2(frame_.size), historyValid_ ? 1.0f : 0.0f, 0.1f)};
    SDL_GPUTexture* inputs[4] = {frame_.hdr, previous, frame_.depth, frame_.velocity};
    drawFullscreen(cmd, output, pipelines_.taa, inputs, 4, &uniforms, sizeof(uniforms), true);

    // O resultado volta para o HDR (o resto do quadro segue dele) e fica como histórico.
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureLocation source{};
    source.texture = output;
    SDL_GPUTextureLocation destination{};
    destination.texture = frame_.hdr;
    SDL_CopyGPUTextureToTexture(copy, &source, &destination, frame_.size.x, frame_.size.y, 1, false);
    SDL_EndGPUCopyPass(copy);

    historyIndex_ = 1 - historyIndex_;
    historyValid_ = true;
}

void SceneRenderer::renderDepthOfField(SDL_GPUCommandBuffer* cmd, const Environment& env) {
    const DepthOfField& d = env.depthOfField;
    // Raios do painel estão em pixels de uma tela de 1080 linhas; aqui, da meia resolução.
    const float scale = static_cast<float>(frame_.size.y) / 1080.0f * 0.5f;
    const float nearRadius = std::clamp(d.nearBlur, 0.0f, dof::kMaxRadius) * scale;
    const float farRadius = std::clamp(d.farBlur, 0.0f, dof::kMaxRadius) * scale;
    const glm::vec2 halfTexel = 1.0f / glm::vec2(frame_.dofHalfSize);

    const PostUniforms prepare{glm::vec4(1.0f / glm::vec2(frame_.size), nearRadius, farRadius), glm::vec4(0.0f)};
    drawFullscreen(cmd, frame_.dofHalf, pipelines_.dofPrepare, &frame_.hdr, 1, &prepare, sizeof(prepare), true);

    const PostUniforms tiles{glm::vec4(0.0f), glm::vec4(0.0f)};
    drawFullscreen(cmd, frame_.dofTiles, pipelines_.dofTiles, &frame_.dofHalf, 1, &tiles, sizeof(tiles), true);

    const PostUniforms blur{glm::vec4(halfTexel, dof::kMaxRadius * scale, 0.0f), glm::vec4(0.0f)};
    SDL_GPUTexture* blurInputs[2] = {frame_.dofHalf, frame_.dofTiles};
    drawFullscreen(cmd, frame_.dofBlur, pipelines_.dofBlur, blurInputs, 2, &blur, sizeof(blur), true);

    const PostUniforms apply{glm::vec4(halfTexel, 0.0f, 0.0f), glm::vec4(0.0f)};
    drawFullscreen(cmd, frame_.hdr, pipelines_.dofApply, &frame_.dofBlur, 1, &apply, sizeof(apply), false);
}

void SceneRenderer::renderBloom(SDL_GPUCommandBuffer* cmd) {
    if (frame_.bloom.empty()) {
        return;
    }
    // Reduções: HDR -> nível 0 -> nível 1 -> ...
    glm::uvec2 sourceSize = frame_.size;
    SDL_GPUTexture* source = frame_.hdr;
    for (std::size_t i = 0; i < frame_.bloom.size(); ++i) {
        const PostUniforms uniforms{
            glm::vec4(1.0f / glm::vec2(sourceSize), i == 0 ? 1.0f : 0.0f, 0.0f), glm::vec4(0.0f)};
        drawFullscreen(cmd, frame_.bloom[i], pipelines_.bloomDown, &source, 1, &uniforms,
                       sizeof(uniforms), true);
        source = frame_.bloom[i];
        sourceSize = frame_.bloomSizes[i];
    }
    // Ampliações: soma cada nível no nível maior seguinte.
    for (std::size_t i = frame_.bloom.size() - 1; i > 0; --i) {
        const PostUniforms uniforms{glm::vec4(1.0f / glm::vec2(frame_.bloomSizes[i]), 1.0f, 0.0f),
                                    glm::vec4(0.0f)};
        drawFullscreen(cmd, frame_.bloom[i - 1], pipelines_.bloomUp, &frame_.bloom[i], 1, &uniforms,
                       sizeof(uniforms), false);
    }
}

void SceneRenderer::renderComposite(SDL_GPUCommandBuffer* cmd, RenderTarget& target,
                                    const Environment& env) {
    const bool fxaa = env.antialiasing == Antialiasing::Fxaa ||
                      (env.antialiasing == Antialiasing::Taa && !temporalSupported_);
    SDL_GPUTexture* output = fxaa ? frame_.ldr : target.color();

    const float bloomLevels = static_cast<float>(std::max<std::size_t>(frame_.bloom.size(), 1));
    const ColorGrading& g = env.grading;
    const glm::mat3 balance = grading::whiteBalance(g.temperature, g.tint);
    const LutBinding lut = colorLut(g);
    CompositeUniforms composite{};
    composite.params = glm::vec4(std::max(env.exposure, 0.0f),
                                 frame_.bloom.empty() ? 0.0f : std::clamp(env.bloomIntensity, 0.0f, 1.0f),
                                 std::clamp(env.vignette, 0.0f, 1.0f), target.aspect());
    composite.extra = glm::vec4(1.0f / bloomLevels, 0.0f, 0.0f, 0.0f);
    for (int i = 0; i < 3; ++i) {
        composite.whiteBalance[i] = glm::vec4(balance[i], 0.0f);
    }
    composite.grading = glm::vec4(std::max(g.contrast, 0.0f), std::max(g.saturation, 0.0f),
                                  lut.size > 1 ? std::clamp(g.lutStrength, 0.0f, 1.0f) : 0.0f,
                                  static_cast<float>(std::max(lut.size, 2)));
    composite.shadows = glm::vec4(glm::max(g.shadows, glm::vec3(0.0f)), 0.0f);
    composite.midtones = glm::vec4(glm::max(g.midtones, glm::vec3(0.0f)), 0.0f);
    composite.highlights = glm::vec4(glm::max(g.highlights, glm::vec3(0.0f)), 0.0f);
    composite.lutDomainMin = glm::vec4(lut.domainMin, 0.0f);
    composite.lutDomainMax = glm::vec4(lut.domainMax, 1.0f);
    SDL_GPUTexture* inputs[3] = {frame_.hdr, frame_.bloom.empty() ? frame_.hdr : frame_.bloom[0], lut.texture};
    drawFullscreen(cmd, output, pipelines_.composite, inputs, 3, &composite, sizeof(composite),
                   true);

    if (fxaa) {
        const PostUniforms uniforms{glm::vec4(1.0f / glm::vec2(frame_.size), 0.0f, 0.0f),
                                    glm::vec4(0.0f)};
        drawFullscreen(cmd, target.color(), pipelines_.fxaa, &frame_.ldr, 1, &uniforms,
                       sizeof(uniforms), true);
    }
}

} // namespace izi
