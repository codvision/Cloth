#pragma once

#include "izi/asset/ModelData.h"
#include "izi/geometry/Aabb.h"

#include <glm/vec3.hpp>
#include <glm/ext/vector_uint4.hpp>
#include <glm/vec4.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

struct SDL_GPUBuffer;
struct SDL_GPUDevice;
struct SDL_GPUTexture;

namespace izi {

struct GpuMaterial {
    glm::vec4 baseColor{1.0f};
    glm::vec3 emissive{0.0f};
    float metallic = 1.0f;
    float roughness = 1.0f;
    float normalScale = 1.0f;
    float occlusionStrength = 1.0f;
    float alphaCutoff = 0.5f;
    bool alphaMask = false;
    bool doubleSided = false;
    // nullptr = textura neutra (branca, ou normal "reta").
    SDL_GPUTexture* baseColorTexture = nullptr;
    SDL_GPUTexture* metallicRoughnessTexture = nullptr;
    SDL_GPUTexture* normalTexture = nullptr;
    SDL_GPUTexture* occlusionTexture = nullptr;
    SDL_GPUTexture* emissiveTexture = nullptr;
};

struct GpuMeshPart {
    SDL_GPUBuffer* vertexBuffer = nullptr;
    SDL_GPUBuffer* indexBuffer = nullptr; // índices de 32 bits
    std::uint32_t indexCount = 0;
    std::uint32_t material = 0;
    Aabb bounds; // em espaço local
    // Com skin: juntas (uvec4) e pesos (vec4) por vértice, num segundo buffer.
    SDL_GPUBuffer* skinBuffer = nullptr;
};

// Dados de skin por vértice, como o shader lê (location 4 e 5).
struct SkinVertex {
    glm::uvec4 joints;
    glm::vec4 weights;
};

// Modelo na GPU: partes (malha + material) e as texturas que elas usam.
struct GpuModel {
    std::vector<GpuMeshPart> parts;
    std::vector<GpuMaterial> materials;
    std::vector<SDL_GPUTexture*> textures;
    Aabb bounds;
    std::size_t triangles = 0;
    // Animação (CPU): o renderizador calcula a pose de cada entidade a partir daqui.
    Skeleton skeleton;
    std::vector<AnimationClip> animations;
};

// Modelos na GPU, acessados por nome ("cube", "modelos/caixote.glb"...).
class ModelLibrary {
public:
    explicit ModelLibrary(SDL_GPUDevice* device);
    ~ModelLibrary();

    ModelLibrary(const ModelLibrary&) = delete;
    ModelLibrary& operator=(const ModelLibrary&) = delete;

    // Envia o modelo para a GPU (substitui se o nome já existir). Lança em caso de erro.
    const GpuModel& add(const std::string& name, const ModelData& data);
    void remove(std::string_view name);
    const GpuModel* find(std::string_view name) const;
    std::vector<std::string> names() const; // em ordem alfabética

    SDL_GPUTexture* whiteTexture() const { return white_; }
    SDL_GPUTexture* flatNormalTexture() const { return flatNormal_; }

private:
    struct StringHash {
        using is_transparent = void;
        std::size_t operator()(std::string_view text) const noexcept {
            return std::hash<std::string_view>{}(text);
        }
    };

    void release(GpuModel& model);

    SDL_GPUDevice* device_;
    SDL_GPUTexture* white_ = nullptr;
    SDL_GPUTexture* flatNormal_ = nullptr;
    std::unordered_map<std::string, std::unique_ptr<GpuModel>, StringHash, std::equal_to<>>
        models_;
};

} // namespace izi
