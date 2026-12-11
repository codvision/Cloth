// Luz do céu do SceneRenderer (IBL): decide quando recalcular, roda o cálculo
// (ibl::bakeProcedural / bakePanorama) numa thread separada e envia o resultado à GPU.
#include "izi/render/SceneRenderer.h"

#include "izi/core/Log.h"
#include "izi/core/Profiler.h"
#include "izi/render/AssetManager.h"
#include "izi/render/ColorGrading.h"
#include "izi/render/EnvironmentMap.h"
#include "izi/render/RenderDevice.h"
#include "izi/scene/Environment.h"

#include <SDL3/SDL.h>
#include <glm/trigonometric.hpp>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <future>
#include <optional>
#include <stdexcept>
#include <vector>

namespace izi {

namespace {

// Hash FNV-1a dos valores que mudam a luz do céu.
class KeyBuilder {
public:
    template <class T>
    KeyBuilder& add(const T& value) {
        unsigned char bytes[sizeof(T)];
        std::memcpy(bytes, &value, sizeof(T));
        for (const unsigned char b : bytes) {
            hash_ = (hash_ ^ b) * 1099511628211ull;
        }
        return *this;
    }
    KeyBuilder& add(const std::string& text) {
        for (const char c : text) {
            hash_ = (hash_ ^ static_cast<unsigned char>(c)) * 1099511628211ull;
        }
        return add(text.size());
    }
    std::uint64_t value() const { return hash_ == 0 ? 1 : hash_; }

private:
    std::uint64_t hash_ = 1469598103934665603ull;
};

constexpr std::uint32_t kUploadAlignment = 512; // offsets alinhados para todas as APIs

std::uint32_t alignUpload(std::size_t value) {
    const std::size_t aligned = (value + kUploadAlignment - 1) / kUploadAlignment * kUploadAlignment;
    if (aligned > 0x7FFFFFFFu) {
        throw std::runtime_error("Céu grande demais para a GPU");
    }
    return static_cast<std::uint32_t>(aligned);
}

void appendHalfs(std::vector<std::uint16_t>& out, const std::vector<glm::vec3>& pixels) {
    for (const glm::vec3& p : pixels) {
        out.push_back(ibl::toHalf(p.x));
        out.push_back(ibl::toHalf(p.y));
        out.push_back(ibl::toHalf(p.z));
        out.push_back(0x3C00); // alfa 1
    }
}

struct BakeRequest {
    std::uint64_t key = 0;
    bool image = false;
    std::filesystem::path imagePath;
    std::string panoramaKey;                             // caminho + data do arquivo
    std::shared_ptr<const ibl::Panorama> cachedPanorama; // reaproveitado se a chave bater
    std::string cachedPanoramaKey;
    float rotation = 0.0f;
    float intensity = 1.0f;
    ibl::ProceduralSky sky;
};

struct BakeResult {
    std::uint64_t key = 0;
    float intensity = 1.0f; // brilho usado no panorama
    ibl::Baked baked;
    std::string panoramaKey; // vazio = céu procedural
    std::string error;
};

BakeResult runBake(const BakeRequest& request) {
    BakeResult result;
    result.key = request.key;
    if (request.image) {
        std::shared_ptr<const ibl::Panorama> panorama;
        if (request.cachedPanorama && request.cachedPanoramaKey == request.panoramaKey) {
            panorama = request.cachedPanorama;
        } else {
            std::string error;
            if (auto loaded = ibl::loadPanorama(request.imagePath, &error)) {
                panorama = std::make_shared<const ibl::Panorama>(std::move(*loaded));
            } else {
                result.error = std::move(error);
            }
        }
        if (panorama) {
            result.intensity = request.intensity;
            result.baked = ibl::bakePanorama(std::move(panorama), request.rotation, request.intensity);
            result.panoramaKey = request.panoramaKey;
            return result;
        }
    }
    // Sem imagem (ou ela não abriu): o céu procedural ilumina.
    result.baked = ibl::bakeProcedural(request.sky);
    return result;
}

} // namespace

struct SceneRenderer::EnvironmentLighting {
    std::future<BakeResult> job;
    std::uint64_t runningKey = 0;
    std::uint64_t currentKey = 0;

    // Arquivo do panorama: verificado no máximo a cada segundo (recarrega se mudar).
    std::chrono::steady_clock::time_point nextFileCheck{};
    std::string checkedName;
    std::string checkedKey; // caminho + data; vazio = arquivo não existe

    std::shared_ptr<const ibl::Panorama> panorama; // o que está na GPU
    std::string panoramaKey;

    std::string error;
    std::string reportedError;
    ibl::Irradiance irradiance;
    bool fromImage = false;
    float bakedIntensity = 1.0f;
    std::string bakedImage; // skyImage do panorama em uso
    float maxLod = 0.0f;

    SDL_GPUTexture* cube = nullptr;
    SDL_GPUTexture* panoramaTexture = nullptr;
    SDL_GPUTexture* blank = nullptr; // 1x1, quando o céu é procedural
    SDL_GPUSampler* cubeSampler = nullptr;
    SDL_GPUSampler* panoramaSampler = nullptr;

    // LUT da correção de cor.
    SDL_GPUTexture* lut = nullptr;     // nulo = sem LUT
    SDL_GPUTexture* neutralLut = nullptr; // 2x2x2, para o shader sempre ter o que ler
    int lutSize = 0;
    glm::vec3 lutDomainMin{0.0f};
    glm::vec3 lutDomainMax{1.0f};
    std::string lutKey; // caminho + data do arquivo carregado (ou tentado)
    std::string lutName;
    std::chrono::steady_clock::time_point nextLutCheck{};
    std::string lutError;
};

namespace {

// Cria uma textura 3D RGBA16F e envia as cores (nulo se a GPU recusar).
SDL_GPUTexture* uploadLut(SDL_GPUDevice* gpu, const grading::Lut3D& lut) {
    const auto n = static_cast<std::uint32_t>(lut.size);
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_3D;
    info.format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = n;
    info.height = n;
    info.layer_count_or_depth = n;
    info.num_levels = 1;
    SDL_GPUTexture* texture = SDL_CreateGPUTexture(gpu, &info);
    if (!texture) {
        return nullptr;
    }
    std::vector<std::uint16_t> halfs;
    halfs.reserve(lut.data.size() * 4);
    appendHalfs(halfs, lut.data);
    SDL_GPUTransferBufferCreateInfo transferInfo{};
    transferInfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    transferInfo.size = alignUpload(halfs.size() * sizeof(std::uint16_t));
    SDL_GPUTransferBuffer* transfer = SDL_CreateGPUTransferBuffer(gpu, &transferInfo);
    // Copia antes de pegar o command buffer: se o mapeamento falhar, nada fica pela metade.
    void* mapped = transfer ? SDL_MapGPUTransferBuffer(gpu, transfer, false) : nullptr;
    if (mapped) {
        std::memcpy(mapped, halfs.data(), halfs.size() * sizeof(std::uint16_t));
        SDL_UnmapGPUTransferBuffer(gpu, transfer);
    }
    SDL_GPUCommandBuffer* cmd = mapped ? SDL_AcquireGPUCommandBuffer(gpu) : nullptr;
    if (!cmd) {
        if (transfer) {
            SDL_ReleaseGPUTransferBuffer(gpu, transfer);
        }
        SDL_ReleaseGPUTexture(gpu, texture);
        return nullptr;
    }
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureTransferInfo source{};
    source.transfer_buffer = transfer;
    source.pixels_per_row = n;
    source.rows_per_layer = n;
    SDL_GPUTextureRegion destination{};
    destination.texture = texture;
    destination.w = n;
    destination.h = n;
    destination.d = n;
    SDL_UploadToGPUTexture(copy, &source, &destination, false);
    SDL_EndGPUCopyPass(copy);
    SDL_SubmitGPUCommandBuffer(cmd);
    SDL_ReleaseGPUTransferBuffer(gpu, transfer);
    return texture;
}

} // namespace

const std::string& SceneRenderer::colorLutError() const {
    return environment_->lutError;
}

SceneRenderer::LutBinding SceneRenderer::colorLut(const ColorGrading& g) {
    EnvironmentLighting& e = *environment_;
    SDL_GPUDevice* gpu = device_.handle();
    if (g.lut.empty()) {
        e.lutName.clear();
        e.lutError.clear();
    } else {
        const auto now = std::chrono::steady_clock::now();
        if (g.lut != e.lutName || now >= e.nextLutCheck) {
            e.lutName = g.lut;
            e.nextLutCheck = now + std::chrono::seconds(1);
            const std::filesystem::path path = device_.assets().root() / std::filesystem::path(g.lut);
            std::error_code ec;
            const auto time = std::filesystem::last_write_time(path, ec);
            const std::string key = g.lut + "@" + (ec ? std::string("?") : std::to_string(time.time_since_epoch().count()));
            if (key != e.lutKey) {
                e.lutKey = key;
                IZI_PROFILE("Carregar LUT");
                std::string error;
                SDL_GPUTexture* texture = nullptr;
                if (auto lut = grading::loadCube(path, &error)) {
                    texture = uploadLut(gpu, *lut);
                    if (!texture) {
                        error = std::string("a GPU recusou a textura 3D (") + SDL_GetError() + ")";
                    } else {
                        e.lutSize = lut->size;
                        e.lutDomainMin = lut->domainMin;
                        e.lutDomainMax = lut->domainMax;
                    }
                }
                if (texture) {
                    if (e.lut) {
                        SDL_ReleaseGPUTexture(gpu, e.lut);
                    }
                    e.lut = texture;
                    e.lutError.clear();
                } else {
                    if (e.lut) {
                        SDL_ReleaseGPUTexture(gpu, e.lut);
                        e.lut = nullptr;
                    }
                    if (error != e.lutError) {
                        log::warn("LUT '{}': {}", g.lut, error);
                    }
                    e.lutError = std::move(error);
                }
            }
        }
    }
    if (g.lut.empty() || !e.lut) {
        return {e.neutralLut, 0, glm::vec3(0.0f), glm::vec3(1.0f)};
    }
    return {e.lut, e.lutSize, e.lutDomainMin, e.lutDomainMax};
}

const std::string& SceneRenderer::skyImageError() const {
    return environment_->error;
}

bool SceneRenderer::environmentBaking() const {
    return environment_->job.valid();
}

std::optional<float> SceneRenderer::skyImageUpLuminance(const std::string& skyImage) const {
    const EnvironmentLighting& e = *environment_;
    if (!e.fromImage || skyImage.empty() || e.bakedImage != skyImage || e.bakedIntensity <= 0.0f) {
        return std::nullopt;
    }
    const glm::vec3 up = e.irradiance.evaluate({0.0f, 0.0f, 1.0f}) / e.bakedIntensity;
    return glm::dot(up, glm::vec3(0.2126f, 0.7152f, 0.0722f));
}

void SceneRenderer::createEnvironmentLighting() {
    SDL_GPUDevice* gpu = device_.handle();
    environment_ = new EnvironmentLighting();
    EnvironmentLighting& e = *environment_;

    SDL_GPUSamplerCreateInfo cube{};
    cube.min_filter = SDL_GPU_FILTER_LINEAR;
    cube.mag_filter = SDL_GPU_FILTER_LINEAR;
    cube.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
    cube.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    cube.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    cube.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    cube.max_lod = 1000.0f;
    e.cubeSampler = SDL_CreateGPUSampler(gpu, &cube);

    // Panorama: dá a volta na horizontal, segura no polo.
    SDL_GPUSamplerCreateInfo panorama = cube;
    panorama.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    panorama.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    panorama.max_lod = 0.0f;
    e.panoramaSampler = SDL_CreateGPUSampler(gpu, &panorama);
    if (!e.cubeSampler || !e.panoramaSampler) {
        throw std::runtime_error(std::string("Falha ao criar samplers do céu: ") + SDL_GetError());
    }

    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = 1;
    info.height = 1;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    e.blank = SDL_CreateGPUTexture(gpu, &info);
    if (!e.blank) {
        throw std::runtime_error(std::string("Falha ao criar textura do céu: ") + SDL_GetError());
    }
    e.neutralLut = uploadLut(gpu, grading::neutral(2));
    if (!e.neutralLut) {
        throw std::runtime_error(std::string("Falha ao criar a LUT neutra: ") + SDL_GetError());
    }
}

void SceneRenderer::releaseEnvironmentLighting() {
    if (!environment_) {
        return;
    }
    EnvironmentLighting& e = *environment_;
    if (e.job.valid()) {
        e.job.wait(); // a thread não pode sobreviver ao renderer
    }
    SDL_GPUDevice* gpu = device_.handle();
    for (SDL_GPUTexture* texture : {e.cube, e.panoramaTexture, e.blank, e.lut, e.neutralLut}) {
        if (texture) {
            SDL_ReleaseGPUTexture(gpu, texture);
        }
    }
    for (SDL_GPUSampler* sampler : {e.cubeSampler, e.panoramaSampler}) {
        if (sampler) {
            SDL_ReleaseGPUSampler(gpu, sampler);
        }
    }
    delete environment_;
    environment_ = nullptr;
}

void SceneRenderer::updateEnvironmentLighting(const Environment& env) {
    EnvironmentLighting& e = *environment_;
    SDL_GPUDevice* gpu = device_.handle();

    // 1. O pedido de agora.
    BakeRequest request;
    request.sky = ibl::proceduralSkyOf(env);
    KeyBuilder key;
    if (!env.skyImage.empty()) {
        const auto now = std::chrono::steady_clock::now();
        if (env.skyImage != e.checkedName || now >= e.nextFileCheck) {
            e.checkedName = env.skyImage;
            e.nextFileCheck = now + std::chrono::seconds(1);
            const std::filesystem::path path = device_.assets().root() / std::filesystem::path(env.skyImage);
            std::error_code ec;
            const auto time = std::filesystem::last_write_time(path, ec);
            e.checkedKey = ec ? std::string() : env.skyImage + "@" + std::to_string(time.time_since_epoch().count());
        }
        request.image = true;
        request.imagePath = device_.assets().root() / std::filesystem::path(env.skyImage);
        request.panoramaKey = e.checkedKey.empty() ? env.skyImage : e.checkedKey;
        request.rotation = glm::radians(env.skyImageRotation);
        request.intensity = std::max(env.skyImageIntensity, 0.0f);
        key.add(1).add(request.panoramaKey).add(request.rotation).add(request.intensity);
    } else {
        const ibl::ProceduralSky& s = request.sky;
        key.add(0).add(s.zenith).add(s.horizon).add(s.ground).add(s.towardSun).add(s.sunColor).add(s.sunScatter);
    }
    request.key = key.value();

    // 2. Terminou um cálculo? Envia.
    if (e.job.valid() && e.job.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        BakeResult result = e.job.get();
        IZI_PROFILE("Enviar luz do céu");
        // Cubo novo (os níveis podem mudar de tamanho).
        const ibl::Baked& baked = result.baked;
        const auto size = static_cast<std::uint32_t>(baked.specular.front().size);
        const auto levels = static_cast<std::uint32_t>(baked.specular.size());
        SDL_GPUTextureCreateInfo info{};
        info.type = SDL_GPU_TEXTURETYPE_CUBE;
        info.format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
        info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
        info.width = size;
        info.height = size;
        info.layer_count_or_depth = 6;
        info.num_levels = levels;
        SDL_GPUTexture* cube = SDL_CreateGPUTexture(gpu, &info);

        const bool newPanorama = baked.panorama && baked.panorama != e.panorama;
        SDL_GPUTexture* panoramaTexture = nullptr;
        if (newPanorama) {
            SDL_GPUTextureCreateInfo p{};
            p.type = SDL_GPU_TEXTURETYPE_2D;
            p.format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
            p.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
            p.width = static_cast<std::uint32_t>(baked.panorama->width);
            p.height = static_cast<std::uint32_t>(baked.panorama->height);
            p.layer_count_or_depth = 1;
            p.num_levels = 1;
            panoramaTexture = SDL_CreateGPUTexture(gpu, &p);
        }

        if (!cube || (newPanorama && !panoramaTexture)) {
            log::error("Não foi possível criar as texturas do céu: {}", SDL_GetError());
            if (cube) {
                SDL_ReleaseGPUTexture(gpu, cube);
            }
            if (panoramaTexture) {
                SDL_ReleaseGPUTexture(gpu, panoramaTexture);
            }
        } else {
            // Tudo num buffer de transferência, cada pedaço num offset alinhado.
            struct Region {
                std::uint32_t offset;
                SDL_GPUTexture* texture;
                std::uint32_t level, layer, width, height;
            };
            std::vector<Region> regions;
            std::vector<std::uint16_t> halfs;
            for (std::uint32_t level = 0; level < levels; ++level) {
                const ibl::Cube& c = baked.specular[level];
                for (std::uint32_t face = 0; face < 6; ++face) {
                    const std::uint32_t offset = alignUpload(halfs.size() * sizeof(std::uint16_t));
                    halfs.resize(offset / sizeof(std::uint16_t), 0);
                    appendHalfs(halfs, c.faces[face]);
                    regions.push_back({offset, cube, level, face, static_cast<std::uint32_t>(c.size),
                                       static_cast<std::uint32_t>(c.size)});
                }
            }
            if (newPanorama) {
                const std::uint32_t offset = alignUpload(halfs.size() * sizeof(std::uint16_t));
                halfs.resize(offset / sizeof(std::uint16_t), 0);
                appendHalfs(halfs, baked.panorama->pixels);
                regions.push_back({offset, panoramaTexture, 0, 0, static_cast<std::uint32_t>(baked.panorama->width),
                                   static_cast<std::uint32_t>(baked.panorama->height)});
            }

            SDL_GPUTransferBufferCreateInfo transferInfo{};
            transferInfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
            transferInfo.size = alignUpload(halfs.size() * sizeof(std::uint16_t));
            SDL_GPUTransferBuffer* transfer = SDL_CreateGPUTransferBuffer(gpu, &transferInfo);
            void* mapped = transfer ? SDL_MapGPUTransferBuffer(gpu, transfer, false) : nullptr;
            if (mapped) {
                std::memcpy(mapped, halfs.data(), halfs.size() * sizeof(std::uint16_t));
                SDL_UnmapGPUTransferBuffer(gpu, transfer);
            }
            SDL_GPUCommandBuffer* cmd = mapped ? SDL_AcquireGPUCommandBuffer(gpu) : nullptr;
            if (!cmd) {
                log::error("Não foi possível enviar o céu para a GPU: {}", SDL_GetError());
                if (transfer) {
                    SDL_ReleaseGPUTransferBuffer(gpu, transfer);
                }
                SDL_ReleaseGPUTexture(gpu, cube);
                if (panoramaTexture) {
                    SDL_ReleaseGPUTexture(gpu, panoramaTexture);
                }
            } else {
                SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
                for (const Region& r : regions) {
                    SDL_GPUTextureTransferInfo source{};
                    source.transfer_buffer = transfer;
                    source.offset = r.offset;
                    source.pixels_per_row = r.width;
                    source.rows_per_layer = r.height;
                    SDL_GPUTextureRegion destination{};
                    destination.texture = r.texture;
                    destination.mip_level = r.level;
                    destination.layer = r.layer;
                    destination.w = r.width;
                    destination.h = r.height;
                    destination.d = 1;
                    SDL_UploadToGPUTexture(copy, &source, &destination, false);
                }
                SDL_EndGPUCopyPass(copy);
                // Enviado antes do command buffer do quadro: as etapas já leem o céu novo.
                SDL_SubmitGPUCommandBuffer(cmd);
                SDL_ReleaseGPUTransferBuffer(gpu, transfer);

                if (e.cube) {
                    SDL_ReleaseGPUTexture(gpu, e.cube); // o SDL espera a GPU largar
                }
                e.cube = cube;
                if (newPanorama) {
                    if (e.panoramaTexture) {
                        SDL_ReleaseGPUTexture(gpu, e.panoramaTexture);
                    }
                    e.panoramaTexture = panoramaTexture;
                    e.panorama = baked.panorama;
                    e.panoramaKey = result.panoramaKey;
                }
                e.irradiance = baked.irradiance;
                e.fromImage = static_cast<bool>(baked.panorama);
                e.bakedIntensity = result.intensity;
                e.bakedImage = e.fromImage ? env.skyImage : std::string();
                e.maxLod = static_cast<float>(levels - 1);
                e.currentKey = result.key;
            }
        }
        e.error = std::move(result.error);
        if (!e.error.empty() && e.error != e.reportedError) {
            log::warn("Céu '{}': {}", env.skyImage, e.error);
        }
        e.reportedError = e.error;
    }

    // 3. Mudou desde o último cálculo? Começa outro (um por vez; o mais novo vence).
    if (!e.job.valid() && request.key != e.currentKey && request.key != e.runningKey) {
        if (request.image) {
            request.cachedPanorama = e.panorama;
            request.cachedPanoramaKey = e.panoramaKey;
        }
        e.runningKey = request.key;
        if (!e.cube) {
            // Primeiro quadro: espera, para a cena não aparecer sem a luz do céu.
            IZI_PROFILE("Calcular luz do céu");
            std::promise<BakeResult> ready;
            ready.set_value(runBake(request));
            e.job = ready.get_future();
            updateEnvironmentLighting(env); // envia agora
            return;
        }
        e.job = std::async(std::launch::async, [request = std::move(request)] { return runBake(request); });
    } else if (!e.job.valid() && request.key == e.currentKey) {
        e.runningKey = 0;
    }
}

glm::vec4 SceneRenderer::environmentUniforms(const Environment& env) const {
    const EnvironmentLighting& e = *environment_;
    return {e.fromImage ? 1.0f : 0.0f, e.maxLod, std::max(env.reflectionIntensity, 0.0f), 0.0f};
}

void SceneRenderer::environmentIrradiance(glm::vec4* out) const {
    for (std::size_t i = 0; i < 9; ++i) {
        out[i] = glm::vec4(environment_->irradiance.c[i], 0.0f);
    }
}

glm::vec4 SceneRenderer::skyImageUniforms(const Environment& env) const {
    const EnvironmentLighting& e = *environment_;
    // O fundo segue o panorama enviado; rotação e brilho valem na hora (a luz chega depois).
    const bool on = e.panoramaTexture && !env.skyImage.empty() && e.fromImage;
    return {on ? 1.0f : 0.0f, glm::radians(env.skyImageRotation), std::max(env.skyImageIntensity, 0.0f), 0.0f};
}

glm::vec3 SceneRenderer::averageAmbient(const Environment& env) const {
    if (environment_->fromImage) {
        return glm::max(environment_->irradiance.c[0], glm::vec3(0.0f)); // média de todas as direções
    }
    return (env.skyColor * env.skyIntensity + env.groundColor * env.groundIntensity) * 0.5f;
}

SDL_GPUTextureSamplerBinding SceneRenderer::environmentCubeBinding() const {
    return {environment_->cube, environment_->cubeSampler};
}

SDL_GPUTextureSamplerBinding SceneRenderer::skyImageBinding() const {
    const EnvironmentLighting& e = *environment_;
    return {e.panoramaTexture ? e.panoramaTexture : e.blank, e.panoramaSampler};
}

} // namespace izi
