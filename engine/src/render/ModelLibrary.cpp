#include "izi/render/ModelLibrary.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstring>
#include <stdexcept>

namespace izi {

namespace {

[[noreturn]] void fail(const std::string& what) {
    throw std::runtime_error(what + ": " + SDL_GetError());
}

Uint32 checkedSize(std::size_t bytes) {
    if (bytes > 0x7FFFFFFFu) {
        throw std::runtime_error("Malha ou imagem grande demais para a GPU");
    }
    return static_cast<Uint32>(bytes);
}

// Junta todos os envios de um modelo num só buffer de transferência e numa só cópia.
class Uploader {
public:
    explicit Uploader(SDL_GPUDevice* device) : device_(device) {}

    ~Uploader() {
        if (transfer_) {
            SDL_ReleaseGPUTransferBuffer(device_, transfer_);
        }
    }

    Uint32 stage(const void* data, std::size_t bytes) {
        const Uint32 offset = checkedSize(staging_.size());
        staging_.resize(staging_.size() + bytes);
        if (bytes > 0) {
            std::memcpy(staging_.data() + offset, data, bytes);
        }
        while (staging_.size() % 16) {
            staging_.push_back(std::byte{0});
        }
        return offset;
    }

    void toBuffer(const void* data, std::size_t bytes, SDL_GPUBuffer* buffer) {
        buffers_.push_back({stage(data, bytes), buffer, checkedSize(bytes)});
    }

    void toTexture(const ImageData& image, SDL_GPUTexture* texture, bool mipmaps) {
        textures_.push_back({stage(image.pixels.data(), image.pixels.size()), texture,
                             image.width, image.height, mipmaps});
    }

    void submit() {
        if (staging_.empty()) {
            return;
        }
        SDL_GPUTransferBufferCreateInfo info{};
        info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        info.size = checkedSize(staging_.size());
        transfer_ = SDL_CreateGPUTransferBuffer(device_, &info);
        if (!transfer_) {
            fail("Falha ao criar buffer de transferência");
        }
        void* mapped = SDL_MapGPUTransferBuffer(device_, transfer_, false);
        if (!mapped) {
            fail("Falha ao mapear buffer de transferência");
        }
        std::memcpy(mapped, staging_.data(), staging_.size());
        SDL_UnmapGPUTransferBuffer(device_, transfer_);

        SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
        SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
        for (const BufferJob& job : buffers_) {
            const SDL_GPUTransferBufferLocation source{transfer_, job.offset};
            const SDL_GPUBufferRegion destination{job.buffer, 0, job.size};
            SDL_UploadToGPUBuffer(copy, &source, &destination, false);
        }
        for (const TextureJob& job : textures_) {
            SDL_GPUTextureTransferInfo source{};
            source.transfer_buffer = transfer_;
            source.offset = job.offset;
            SDL_GPUTextureRegion destination{};
            destination.texture = job.texture;
            destination.w = job.width;
            destination.h = job.height;
            destination.d = 1;
            SDL_UploadToGPUTexture(copy, &source, &destination, false);
        }
        SDL_EndGPUCopyPass(copy);
        for (const TextureJob& job : textures_) {
            if (job.mipmaps) {
                SDL_GenerateMipmapsForGPUTexture(cmd, job.texture);
            }
        }
        SDL_SubmitGPUCommandBuffer(cmd);
    }

private:
    struct BufferJob {
        Uint32 offset;
        SDL_GPUBuffer* buffer;
        Uint32 size;
    };
    struct TextureJob {
        Uint32 offset;
        SDL_GPUTexture* texture;
        Uint32 width, height;
        bool mipmaps;
    };

    SDL_GPUDevice* device_;
    SDL_GPUTransferBuffer* transfer_ = nullptr;
    std::vector<std::byte> staging_;
    std::vector<BufferJob> buffers_;
    std::vector<TextureJob> textures_;
};

SDL_GPUTexture* createTexture(SDL_GPUDevice* device, const ImageData& image, bool mipmaps) {
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = image.srgb ? SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB
                             : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    if (mipmaps) {
        info.usage |= SDL_GPU_TEXTUREUSAGE_COLOR_TARGET; // exigido para gerar mipmaps
    }
    info.width = image.width;
    info.height = image.height;
    info.layer_count_or_depth = 1;
    info.num_levels =
        mipmaps ? static_cast<Uint32>(std::bit_width(std::max(image.width, image.height))) : 1;
    SDL_GPUTexture* texture = SDL_CreateGPUTexture(device, &info);
    if (!texture) {
        fail("Falha ao criar textura");
    }
    return texture;
}

ImageData solidImage(std::uint8_t r, std::uint8_t g, std::uint8_t b, bool srgb) {
    ImageData image;
    image.width = 1;
    image.height = 1;
    image.pixels = {r, g, b, 255};
    image.srgb = srgb;
    return image;
}

} // namespace

ModelLibrary::ModelLibrary(SDL_GPUDevice* device) : device_(device) {
    const ImageData white = solidImage(255, 255, 255, false);
    const ImageData flat = solidImage(128, 128, 255, false);
    white_ = createTexture(device_, white, false);
    flatNormal_ = createTexture(device_, flat, false);
    Uploader uploader(device_);
    uploader.toTexture(white, white_, false);
    uploader.toTexture(flat, flatNormal_, false);
    uploader.submit();
}

ModelLibrary::~ModelLibrary() {
    for (auto& [name, model] : models_) {
        release(*model);
    }
    SDL_ReleaseGPUTexture(device_, white_);
    SDL_ReleaseGPUTexture(device_, flatNormal_);
}

void ModelLibrary::release(GpuModel& model) {
    for (GpuMeshPart& part : model.parts) {
        if (part.vertexBuffer) {
            SDL_ReleaseGPUBuffer(device_, part.vertexBuffer);
        }
        if (part.indexBuffer) {
            SDL_ReleaseGPUBuffer(device_, part.indexBuffer);
        }
        if (part.skinBuffer) {
            SDL_ReleaseGPUBuffer(device_, part.skinBuffer);
        }
    }
    for (SDL_GPUTexture* texture : model.textures) {
        if (texture) {
            SDL_ReleaseGPUTexture(device_, texture);
        }
    }
    model = {};
}

const GpuModel& ModelLibrary::add(const std::string& name, const ModelData& data) {
    auto model = std::make_unique<GpuModel>();
    Uploader uploader(device_);
    try {
        for (const ImageData& image : data.images) {
            if (image.width == 0 || image.height == 0 ||
                image.pixels.size() != std::size_t{image.width} * image.height * 4) {
                model->textures.push_back(nullptr);
                continue;
            }
            SDL_GPUTexture* texture = createTexture(device_, image, true);
            model->textures.push_back(texture);
            uploader.toTexture(image, texture, true);
        }
        auto texture = [&](int index) -> SDL_GPUTexture* {
            return index >= 0 && static_cast<std::size_t>(index) < model->textures.size()
                       ? model->textures[static_cast<std::size_t>(index)]
                       : nullptr;
        };
        for (const MaterialData& m : data.materials) {
            GpuMaterial g;
            g.baseColor = m.baseColor;
            g.emissive = m.emissive;
            g.metallic = m.metallic;
            g.roughness = m.roughness;
            g.normalScale = m.normalScale;
            g.occlusionStrength = m.occlusionStrength;
            g.alphaCutoff = m.alphaCutoff;
            g.alphaMask = m.alphaMode == AlphaMode::Mask;
            g.doubleSided = m.doubleSided;
            g.baseColorTexture = texture(m.baseColorTexture);
            g.metallicRoughnessTexture = texture(m.metallicRoughnessTexture);
            g.normalTexture = texture(m.normalTexture);
            g.occlusionTexture = texture(m.occlusionTexture);
            g.emissiveTexture = texture(m.emissiveTexture);
            model->materials.push_back(g);
        }
        // Material padrão (neutro) para partes sem material.
        const auto defaultMaterial = static_cast<std::uint32_t>(model->materials.size());
        model->materials.push_back(GpuMaterial{});

        for (const ModelPart& part : data.parts) {
            const MeshData& mesh = part.mesh;
            if (mesh.vertices.empty() || mesh.indices.empty()) {
                continue;
            }
            GpuMeshPart gpu;
            gpu.indexCount = static_cast<std::uint32_t>(mesh.indices.size());
            gpu.bounds = part.bounds();
            gpu.material = part.material >= 0 &&
                                   static_cast<std::size_t>(part.material) < data.materials.size()
                               ? static_cast<std::uint32_t>(part.material)
                               : defaultMaterial;

            const std::size_t vertexBytes = mesh.vertices.size() * sizeof(Vertex);
            const std::size_t indexBytes = mesh.indices.size() * sizeof(std::uint32_t);
            SDL_GPUBufferCreateInfo info{};
            info.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
            info.size = checkedSize(vertexBytes);
            gpu.vertexBuffer = SDL_CreateGPUBuffer(device_, &info);
            info.usage = SDL_GPU_BUFFERUSAGE_INDEX;
            info.size = checkedSize(indexBytes);
            gpu.indexBuffer = SDL_CreateGPUBuffer(device_, &info);
            std::vector<SkinVertex> skin;
            if (part.skinned() && !data.skeleton.empty() && part.weights.size() == part.joints.size() &&
                part.joints.size() == mesh.vertices.size()) {
                skin.resize(mesh.vertices.size());
                for (std::size_t v = 0; v < skin.size(); ++v) {
                    skin[v] = {part.joints[v], part.weights[v]};
                }
                info.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
                info.size = checkedSize(skin.size() * sizeof(SkinVertex));
                gpu.skinBuffer = SDL_CreateGPUBuffer(device_, &info);
            }
            model->parts.push_back(gpu);
            if (!gpu.vertexBuffer || !gpu.indexBuffer || (!skin.empty() && !gpu.skinBuffer)) {
                fail("Falha ao criar buffers da malha");
            }
            uploader.toBuffer(mesh.vertices.data(), vertexBytes, gpu.vertexBuffer);
            uploader.toBuffer(mesh.indices.data(), indexBytes, gpu.indexBuffer);
            if (!skin.empty()) {
                uploader.toBuffer(skin.data(), skin.size() * sizeof(SkinVertex), gpu.skinBuffer);
            }
            model->bounds.expand(gpu.bounds);
            model->triangles += mesh.indices.size() / 3;
        }
        if (model->parts.empty()) {
            throw std::runtime_error("Modelo vazio: " + name);
        }
        model->skeleton = data.skeleton;
        model->animations = data.animations;
        uploader.submit();
    } catch (...) {
        release(*model);
        throw;
    }

    auto it = models_.find(name);
    if (it != models_.end()) {
        // O modelo antigo pode estar em uso num comando já enviado.
        SDL_WaitForGPUIdle(device_);
        release(*it->second);
        it->second = std::move(model);
    } else {
        it = models_.emplace(name, std::move(model)).first;
    }
    return *it->second;
}

void ModelLibrary::remove(std::string_view name) {
    if (auto it = models_.find(name); it != models_.end()) {
        SDL_WaitForGPUIdle(device_);
        release(*it->second);
        models_.erase(it);
    }
}

const GpuModel* ModelLibrary::find(std::string_view name) const {
    const auto it = models_.find(name);
    return it == models_.end() ? nullptr : it->second.get();
}

std::vector<std::string> ModelLibrary::names() const {
    std::vector<std::string> result;
    result.reserve(models_.size());
    for (const auto& [name, model] : models_) {
        result.push_back(name);
    }
    std::sort(result.begin(), result.end());
    return result;
}

} // namespace izi
