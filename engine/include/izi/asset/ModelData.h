#pragma once

#include "izi/asset/Animation.h"
#include "izi/geometry/MeshData.h"

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace izi {

// Imagem RGBA8 na memória da CPU.
struct ImageData {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> pixels; // width * height * 4
    bool srgb = false;                // cor (sRGB) ou dado linear (normal, rugosidade...)
};

enum class AlphaMode { Opaque, Mask, Blend };

// Material PBR no padrão do glTF (metallic/roughness). Texturas indexam ModelData::images.
struct MaterialData {
    std::string name;
    glm::vec4 baseColor{1.0f};
    float metallic = 1.0f;
    float roughness = 1.0f;
    glm::vec3 emissive{0.0f};
    float normalScale = 1.0f;
    float occlusionStrength = 1.0f;
    AlphaMode alphaMode = AlphaMode::Opaque;
    float alphaCutoff = 0.5f;
    bool doubleSided = false;

    int baseColorTexture = -1;
    int metallicRoughnessTexture = -1; // G: rugosidade, B: metálico
    int normalTexture = -1;
    int occlusionTexture = -1;         // R
    int emissiveTexture = -1;
};

struct ModelPart {
    MeshData mesh;
    int material = -1; // -1 = material padrão

    // Skinning (vazio = malha estática). Um par por vértice: até 4 juntas e seus pesos
    // (somam 1). Numa malha com skin, os vértices ficam no espaço da pose de ligação.
    std::vector<glm::uvec4> joints;
    std::vector<glm::vec4> weights;
    Aabb skinnedBounds; // caixa na pose de descanso, com folga para a animação

    bool skinned() const { return !joints.empty(); }
    Aabb bounds() const { return skinned() ? skinnedBounds : mesh.bounds(); }
};

// Modelo carregado de um arquivo: partes (malha + material), materiais e imagens.
struct ModelData {
    std::vector<ModelPart> parts;
    std::vector<MaterialData> materials;
    std::vector<ImageData> images;
    Skeleton skeleton;                     // vazio se o modelo não tem skin
    std::vector<AnimationClip> animations; // clipes que animam o esqueleto

    Aabb bounds() const {
        Aabb box;
        for (const ModelPart& part : parts) {
            box.expand(part.bounds());
        }
        return box;
    }

    std::size_t triangleCount() const {
        std::size_t count = 0;
        for (const ModelPart& part : parts) {
            count += part.mesh.indices.size() / 3;
        }
        return count;
    }
};

} // namespace izi
