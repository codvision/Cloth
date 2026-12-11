// Luz indireta do SceneRenderer: carrega o .izgi do volume de sondas da cena, envia como
// três texturas 3D (uma por cor, 4 coeficientes cada) e captura as sondas ao assar.
#include "izi/render/SceneRenderer.h"

#include "izi/core/Log.h"
#include "izi/core/Profiler.h"
#include "izi/render/AssetManager.h"
#include "izi/render/EnvironmentMap.h"
#include "izi/render/LightProbes.h"
#include "izi/render/RenderDevice.h"
#include "izi/scene/Components.h"
#include "izi/scene/Environment.h"
#include "izi/scene/Scene.h"

#include <SDL3/SDL.h>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <vector>

namespace izi {

struct SceneRenderer::LightProbeState {
    std::array<SDL_GPUTexture*, 3> textures{}; // nulo = sem dados (usa as neutras)
    std::array<SDL_GPUTexture*, 3> neutral{};  // 1x1x1, para o shader sempre ter o que ler
    glm::vec4 origin{0.0f};
    glm::vec4 grid{1.0f};
    glm::vec4 params{0.0f};

    // Arquivo carregado: verificado no máximo a cada segundo (recarrega se mudar).
    std::string name;
    std::string key; // caminho + data
    std::chrono::steady_clock::time_point nextCheck{};
    std::string error;

    // Durante a captura: a rebatida anterior (texturas próprias, para não trocar as da cena).
    std::array<SDL_GPUTexture*, 3> captureTextures{};
    glm::vec4 captureOrigin{0.0f};
    glm::vec4 captureGrid{1.0f};
    std::uint64_t captureKey = 0;
};

namespace {

void releaseAll(SDL_GPUDevice* gpu, std::array<SDL_GPUTexture*, 3>& textures) {
    for (SDL_GPUTexture*& texture : textures) {
        if (texture) {
            SDL_ReleaseGPUTexture(gpu, texture);
            texture = nullptr;
        }
    }
}

float fromHalf(std::uint16_t h) {
    const std::uint32_t sign = (h & 0x8000u) << 16;
    std::uint32_t exponent = (h >> 10) & 0x1Fu;
    std::uint32_t mantissa = h & 0x3FFu;
    std::uint32_t bits = 0;
    if (exponent == 0) {
        if (mantissa != 0) { // subnormal: normaliza
            exponent = 127 - 15 + 1;
            while ((mantissa & 0x400u) == 0) {
                mantissa <<= 1;
                --exponent;
            }
            mantissa &= 0x3FFu;
            bits = sign | (exponent << 23) | (mantissa << 13);
        } else {
            bits = sign;
        }
    } else if (exponent == 31) {
        bits = sign | 0x7F800000u | (mantissa << 13);
    } else {
        bits = sign | ((exponent - 15 + 127) << 23) | (mantissa << 13);
    }
    float value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

// Três texturas 3D RGBA16F: canal c de cada sonda = (c0, c1, c2, c3) daquela cor.
bool uploadGrid(SDL_GPUDevice* gpu, const probes::ProbeGrid& grid, std::array<SDL_GPUTexture*, 3>& out) {
    const glm::uvec3 n(grid.counts);
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_3D;
    info.format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = n.x;
    info.height = n.y;
    info.layer_count_or_depth = n.z;
    info.num_levels = 1;
    std::array<SDL_GPUTexture*, 3> textures{};
    for (SDL_GPUTexture*& texture : textures) {
        texture = SDL_CreateGPUTexture(gpu, &info);
        if (!texture) {
            releaseAll(gpu, textures);
            return false;
        }
    }
    const std::size_t perChannel = grid.count() * 4;
    SDL_GPUTransferBufferCreateInfo transferInfo{};
    transferInfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    transferInfo.size = static_cast<std::uint32_t>(perChannel * 3 * sizeof(std::uint16_t));
    SDL_GPUTransferBuffer* transfer = SDL_CreateGPUTransferBuffer(gpu, &transferInfo);
    SDL_GPUCommandBuffer* cmd = transfer ? SDL_AcquireGPUCommandBuffer(gpu) : nullptr;
    if (!cmd) {
        if (transfer) {
            SDL_ReleaseGPUTransferBuffer(gpu, transfer);
        }
        releaseAll(gpu, textures);
        return false;
    }
    auto* halfs = static_cast<std::uint16_t*>(SDL_MapGPUTransferBuffer(gpu, transfer, false));
    if (!halfs) {
        SDL_CancelGPUCommandBuffer(cmd);
        SDL_ReleaseGPUTransferBuffer(gpu, transfer);
        releaseAll(gpu, textures);
        return false;
    }
    for (std::size_t i = 0; i < grid.count(); ++i) {
        for (int channel = 0; channel < 3; ++channel) {
            std::uint16_t* texel = halfs + static_cast<std::size_t>(channel) * perChannel + i * 4;
            for (std::size_t k = 0; k < 4; ++k) {
                texel[k] = ibl::toHalf(grid.probes[i].c[k][channel]);
            }
        }
    }
    SDL_UnmapGPUTransferBuffer(gpu, transfer);
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    for (std::size_t channel = 0; channel < 3; ++channel) {
        SDL_GPUTextureTransferInfo source{};
        source.transfer_buffer = transfer;
        source.offset = static_cast<std::uint32_t>(channel * perChannel * sizeof(std::uint16_t));
        source.pixels_per_row = n.x;
        source.rows_per_layer = n.y;
        SDL_GPUTextureRegion destination{};
        destination.texture = textures[channel];
        destination.w = n.x;
        destination.h = n.y;
        destination.d = n.z;
        SDL_UploadToGPUTexture(copy, &source, &destination, false);
    }
    SDL_EndGPUCopyPass(copy);
    SDL_SubmitGPUCommandBuffer(cmd);
    SDL_ReleaseGPUTransferBuffer(gpu, transfer);
    out = textures;
    return true;
}

glm::vec4 originOf(const probes::ProbeGrid& grid) {
    return glm::vec4(grid.origin, 1.0f);
}

glm::vec4 gridOf(const probes::ProbeGrid& grid) {
    return glm::vec4(glm::vec3(grid.counts), 1.0f / grid.spacing);
}

bool isAnimated(const Scene& scene, entt::entity e) {
    const entt::registry& registry = scene.registry();
    for (int guard = 0; e != entt::null && guard < 64; ++guard, e = scene.parentOf(e)) {
        if (registry.all_of<CharacterControllerComponent>(e)) {
            return true;
        }
        if (const auto* body = registry.try_get<RigidBodyComponent>(e); body && body->type != BodyType::Static) {
            return true;
        }
    }
    return false;
}

} // namespace

const std::string& SceneRenderer::lightProbeError() const {
    return probes_->error;
}

void SceneRenderer::createLightProbes() {
    SDL_GPUDevice* gpu = device_.handle();
    probes_ = new LightProbeState();
    probes::ProbeGrid empty;
    empty.counts = glm::ivec3(1);
    empty.probes.resize(1);
    if (!uploadGrid(gpu, empty, probes_->neutral)) {
        log::warn("GPU recusou as texturas 3D da luz indireta ({})", SDL_GetError());
    }
}

void SceneRenderer::releaseLightProbes() {
    if (!probes_) {
        return;
    }
    SDL_GPUDevice* gpu = device_.handle();
    releaseAll(gpu, probes_->textures);
    releaseAll(gpu, probes_->neutral);
    releaseAll(gpu, probes_->captureTextures);
    delete probes_;
    probes_ = nullptr;
}

void SceneRenderer::updateLightProbes(const Scene& scene) {
    LightProbeState& p = *probes_;
    SDL_GPUDevice* gpu = device_.handle();
    const LightProbeVolumeComponent* volume = nullptr;
    for (auto [e, candidate] : scene.registry().view<const LightProbeVolumeComponent>().each()) {
        if (!candidate.data.empty()) {
            volume = &candidate;
            break;
        }
    }
    if (!volume) {
        p.name.clear();
        p.key.clear();
        p.error.clear();
        releaseAll(gpu, p.textures);
        p.origin.w = 0.0f;
        return;
    }
    p.params = glm::vec4(std::max(volume->intensity, 0.0f), std::clamp(volume->specularOcclusion, 0.0f, 1.0f),
                         0.0f, 0.0f);
    const auto now = std::chrono::steady_clock::now();
    if (volume->data == p.name && now < p.nextCheck) {
        return;
    }
    p.name = volume->data;
    p.nextCheck = now + std::chrono::seconds(1);
    const std::filesystem::path path = device_.assets().root() / std::filesystem::path(volume->data);
    std::error_code ec;
    const auto time = std::filesystem::last_write_time(path, ec);
    const std::string key = volume->data + "@" + (ec ? std::string("?") : std::to_string(time.time_since_epoch().count()));
    if (key == p.key) {
        return;
    }
    p.key = key;
    IZI_PROFILE("Carregar luz indireta");
    releaseAll(gpu, p.textures);
    p.origin.w = 0.0f;
    std::string error;
    if (ec) {
        error = "arquivo não encontrado (asse a luz de novo)";
    } else if (auto grid = probes::load(path, &error)) {
        if (uploadGrid(gpu, *grid, p.textures)) {
            p.origin = originOf(*grid);
            p.grid = gridOf(*grid);
        } else {
            error = std::string("a GPU recusou as texturas 3D (") + SDL_GetError() + ")";
        }
    }
    if (!error.empty() && error != p.error) {
        log::warn("Luz indireta '{}': {}", volume->data, error);
    }
    p.error = std::move(error);
}

void SceneRenderer::probeBindings(SDL_GPUTextureSamplerBinding* out) const {
    const LightProbeState& p = *probes_;
    const auto& textures = capturing_ ? p.captureTextures : p.textures;
    for (std::size_t i = 0; i < 3; ++i) {
        SDL_GPUTexture* texture = textures[i] ? textures[i] : p.neutral[i];
        out[i] = {texture, linearSampler_};
    }
}

void SceneRenderer::probeUniforms(glm::vec4* out) const {
    const LightProbeState& p = *probes_;
    if (capturing_) {
        const bool on = p.captureTextures[0] != nullptr;
        out[0] = glm::vec4(glm::vec3(p.captureOrigin), on ? 1.0f : 0.0f);
        out[1] = p.captureGrid;
        out[2] = glm::vec4(1.0f, 0.0f, 0.0f, 0.0f); // rebatida crua, sem oclusão dos reflexos
        return;
    }
    const bool on = p.textures[0] != nullptr;
    out[0] = glm::vec4(glm::vec3(p.origin), on ? 1.0f : 0.0f);
    out[1] = p.grid;
    out[2] = p.params;
}

bool SceneRenderer::captureLightProbes(const Scene& scene, std::span<const glm::vec3> positions,
                                       std::span<probes::ShL1> out, const probes::ProbeGrid* indirect,
                                       const glm::vec3& sunCenter, float sunRadius, std::string* error) {
    const auto fail = [&](std::string text) {
        if (error) {
            *error = std::move(text);
        }
        return false;
    };
    if (!lightProbesSupported()) {
        return fail("a GPU não renderiza HDR em RGBA16F");
    }
    if (positions.size() != out.size()) {
        return fail("quantidade de sondas diferente da saída");
    }
    if (positions.empty()) {
        return true;
    }
    IZI_PROFILE("Capturar sondas de luz");
    SDL_GPUDevice* gpu = device_.handle();
    LightProbeState& p = *probes_;

    // Rebatida anterior: envia uma vez (as texturas ficam até a próxima mudar).
    if (indirect && indirect->valid()) {
        std::uint64_t key = 1469598103934665603ull;
        const auto mix = [&](const void* data, std::size_t bytes) {
            const auto* b = static_cast<const unsigned char*>(data);
            for (std::size_t i = 0; i < bytes; ++i) {
                key = (key ^ b[i]) * 1099511628211ull;
            }
        };
        mix(&indirect->origin, sizeof(indirect->origin));
        mix(&indirect->counts, sizeof(indirect->counts));
        mix(indirect->probes.data(), indirect->probes.size() * sizeof(probes::ShL1));
        if (key != p.captureKey || !p.captureTextures[0]) {
            releaseAll(gpu, p.captureTextures);
            if (!uploadGrid(gpu, *indirect, p.captureTextures)) {
                return fail(std::string("a GPU recusou as texturas 3D (") + SDL_GetError() + ")");
            }
            p.captureKey = key;
            p.captureOrigin = originOf(*indirect);
            p.captureGrid = gridOf(*indirect);
        }
    } else {
        releaseAll(gpu, p.captureTextures);
        p.captureKey = 0;
    }

    // Só a luz da cena: sem TAA, desfoque nem névoa volumétrica.
    Environment env = scene.environment();
    env.antialiasing = Antialiasing::None;
    env.depthOfField.enabled = false;
    env.shadowDistance = std::max(sunRadius, 1.0f);
    updateEnvironmentLighting(scene.environment());

    // Estado do quadro normal que a captura mexe (volta no fim).
    const RenderStats savedStats = stats_;
    const std::uint64_t savedFrame = frameCounter_;
    auto savedWorld = std::move(previousWorld_);
    auto savedJoints = std::move(previousJoints_);
    const bool savedHistory = historyValid_;
    const glm::mat4 savedMotion = motionViewProjection_;
    const glm::mat4 savedPrevious = previousViewProjection_;
    std::swap(frame_, captureFrame_);
    capturing_ = true;

    const auto restore = [&] {
        capturing_ = false;
        std::swap(frame_, captureFrame_);
        stats_ = savedStats;
        frameCounter_ = savedFrame;
        previousWorld_ = std::move(savedWorld);
        previousJoints_ = std::move(savedJoints);
        historyValid_ = savedHistory;
        motionViewProjection_ = savedMotion;
        previousViewProjection_ = savedPrevious;
    };

    const glm::uvec2 size(static_cast<std::uint32_t>(kProbeFaceSize));
    ensureFrameTextures(size);
    collectDrawItems(scene);
    std::erase_if(items_, [&](const DrawItem& item) { return item.palette >= 0 || isAnimated(scene, item.entity); });

    const std::size_t faceBytes = static_cast<std::size_t>(kProbeFaceSize) * kProbeFaceSize * 4 * sizeof(std::uint16_t);
    SDL_GPUTransferBufferCreateInfo transferInfo{};
    transferInfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    transferInfo.size = static_cast<std::uint32_t>(faceBytes * 6 * positions.size());
    SDL_GPUTransferBuffer* transfer = SDL_CreateGPUTransferBuffer(gpu, &transferInfo);
    SDL_GPUCommandBuffer* cmd = transfer ? SDL_AcquireGPUCommandBuffer(gpu) : nullptr;
    if (!cmd) {
        if (transfer) {
            SDL_ReleaseGPUTransferBuffer(gpu, transfer);
        }
        restore();
        return fail(std::string("sem memória para ler as sondas (") + SDL_GetError() + ")");
    }

    const bool sunShadows = env.shadows && env.sunIntensity > 0.0f;
    const glm::mat4 sunMatrix = sunMatrixAround(env, sunCenter, std::max(sunRadius, 1.0f));
    if (sunShadows) {
        renderShadows(cmd, sunMatrix);
    }

    CameraData camera;
    camera.fovYRadians = glm::radians(90.0f);
    camera.nearZ = 0.05f;
    camera.farZ = 300.0f;
    const glm::mat4 projection = camera.projection(1.0f);
    for (std::size_t i = 0; i < positions.size(); ++i) {
        const glm::vec3 at = positions[i];
        camera.position = at;
        // Luzes em todas as direções (uma caixa em volta da sonda), mais próximas primeiro.
        const float reach = camera.farZ;
        const glm::mat4 around = glm::ortho(-reach, reach, -reach, reach, -reach, reach) *
                                 glm::translate(glm::mat4(1.0f), -at);
        collectPointLights(scene, camera, around);
        stats_.shadowTiles = 0;
        assignShadowTiles(env, camera);
        if (stats_.shadowTiles > 0) {
            renderLocalShadows(cmd);
        }
        for (int face = 0; face < 6; ++face) {
            glm::vec3 forward;
            glm::vec3 up;
            probes::faceBasis(face, forward, up);
            camera.view = glm::lookAt(at, at + forward, up);
            const glm::mat4 viewProjection = projection * camera.view;
            motionViewProjection_ = viewProjection;
            previousViewProjection_ = viewProjection;
            uploadLights(cmd, camera, size, 1.0f);
            renderScene(cmd, env, camera, viewProjection, sunMatrix, sunShadows);

            SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
            SDL_GPUTextureRegion source{};
            source.texture = frame_.hdr;
            source.w = size.x;
            source.h = size.y;
            source.d = 1;
            SDL_GPUTextureTransferInfo destination{};
            destination.transfer_buffer = transfer;
            destination.offset = static_cast<std::uint32_t>(faceBytes * (i * 6 + static_cast<std::size_t>(face)));
            destination.pixels_per_row = size.x;
            destination.rows_per_layer = size.y;
            SDL_DownloadFromGPUTexture(copy, &source, &destination);
            SDL_EndGPUCopyPass(copy);
        }
    }

    SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    restore();
    if (!fence) {
        SDL_ReleaseGPUTransferBuffer(gpu, transfer);
        return fail(std::string("a GPU não terminou a captura (") + SDL_GetError() + ")");
    }
    SDL_WaitForGPUFences(gpu, true, &fence, 1);
    SDL_ReleaseGPUFence(gpu, fence);

    const auto* halfs = static_cast<const std::uint16_t*>(SDL_MapGPUTransferBuffer(gpu, transfer, false));
    if (!halfs) {
        SDL_ReleaseGPUTransferBuffer(gpu, transfer);
        return fail(std::string("não foi possível ler as sondas (") + SDL_GetError() + ")");
    }
    // O sol de uma foto HDR (ou o disco do céu) vale milhares: o sol já ilumina direto.
    constexpr float kClampRadiance = 50.0f;
    const std::size_t facePixels = static_cast<std::size_t>(kProbeFaceSize) * kProbeFaceSize;
    std::vector<float> pixels(facePixels * 4);
    for (std::size_t i = 0; i < positions.size(); ++i) {
        probes::ShAccumulator acc;
        for (int face = 0; face < 6; ++face) {
            const std::uint16_t* source = halfs + (i * 6 + static_cast<std::size_t>(face)) * facePixels * 4;
            for (std::size_t k = 0; k < facePixels * 4; ++k) {
                pixels[k] = std::min(fromHalf(source[k]), kClampRadiance);
            }
            glm::vec3 forward;
            glm::vec3 up;
            probes::faceBasis(face, forward, up);
            probes::addFace(acc, pixels.data(), kProbeFaceSize, forward, up);
        }
        out[i] = acc.finish();
    }
    SDL_UnmapGPUTransferBuffer(gpu, transfer);
    SDL_ReleaseGPUTransferBuffer(gpu, transfer);
    return true;
}

} // namespace izi
