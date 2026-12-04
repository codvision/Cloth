#pragma once

#include "izi/geometry/MeshData.h"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

struct SDL_GPUDevice;
struct SDL_GPUBuffer;

namespace izi {

struct GpuMesh {
    SDL_GPUBuffer* vertexBuffer = nullptr;
    SDL_GPUBuffer* indexBuffer = nullptr;
    std::uint32_t indexCount = 0; // índices de 32 bits
    Aabb bounds;                  // em espaço local
};

// Malhas na GPU, acessadas por nome ("cube", "sphere"...).
class MeshLibrary {
public:
    explicit MeshLibrary(SDL_GPUDevice* device);
    ~MeshLibrary();

    MeshLibrary(const MeshLibrary&) = delete;
    MeshLibrary& operator=(const MeshLibrary&) = delete;

    void add(const std::string& name, const MeshData& data); // substitui se já existir
    const GpuMesh* find(std::string_view name) const;
    std::vector<std::string> names() const; // em ordem alfabética

private:
    struct StringHash {
        using is_transparent = void;
        std::size_t operator()(std::string_view text) const noexcept {
            return std::hash<std::string_view>{}(text);
        }
    };

    void release(GpuMesh& mesh);

    SDL_GPUDevice* device_;
    std::unordered_map<std::string, GpuMesh, StringHash, std::equal_to<>> meshes_;
};

} // namespace izi
