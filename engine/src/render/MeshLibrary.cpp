#include "izi/render/MeshLibrary.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <stdexcept>

namespace izi {

MeshLibrary::MeshLibrary(SDL_GPUDevice* device) : device_(device) {}

MeshLibrary::~MeshLibrary() {
    for (auto& [name, mesh] : meshes_) {
        release(mesh);
    }
}

void MeshLibrary::release(GpuMesh& mesh) {
    if (mesh.vertexBuffer) {
        SDL_ReleaseGPUBuffer(device_, mesh.vertexBuffer);
    }
    if (mesh.indexBuffer) {
        SDL_ReleaseGPUBuffer(device_, mesh.indexBuffer);
    }
    mesh = {};
}

void MeshLibrary::add(const std::string& name, const MeshData& data) {
    const auto vertexBytes = static_cast<Uint32>(data.vertices.size() * sizeof(Vertex));
    const auto indexBytes = static_cast<Uint32>(data.indices.size() * sizeof(std::uint32_t));
    if (vertexBytes == 0 || indexBytes == 0) {
        throw std::invalid_argument("Malha vazia: " + name);
    }

    GpuMesh mesh;
    mesh.indexCount = static_cast<std::uint32_t>(data.indices.size());
    mesh.bounds = data.bounds();

    SDL_GPUBufferCreateInfo bufferInfo{};
    bufferInfo.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    bufferInfo.size = vertexBytes;
    mesh.vertexBuffer = SDL_CreateGPUBuffer(device_, &bufferInfo);
    bufferInfo.usage = SDL_GPU_BUFFERUSAGE_INDEX;
    bufferInfo.size = indexBytes;
    mesh.indexBuffer = SDL_CreateGPUBuffer(device_, &bufferInfo);

    SDL_GPUTransferBufferCreateInfo transferInfo{};
    transferInfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    transferInfo.size = vertexBytes + indexBytes;
    SDL_GPUTransferBuffer* transfer = SDL_CreateGPUTransferBuffer(device_, &transferInfo);

    if (!mesh.vertexBuffer || !mesh.indexBuffer || !transfer) {
        release(mesh);
        if (transfer) {
            SDL_ReleaseGPUTransferBuffer(device_, transfer);
        }
        throw std::runtime_error(std::string("Falha ao criar buffers da malha: ") + SDL_GetError());
    }

    // Vértices e índices vão num único buffer de transferência.
    auto* mapped = static_cast<std::byte*>(SDL_MapGPUTransferBuffer(device_, transfer, false));
    std::memcpy(mapped, data.vertices.data(), vertexBytes);
    std::memcpy(mapped + vertexBytes, data.indices.data(), indexBytes);
    SDL_UnmapGPUTransferBuffer(device_, transfer);

    SDL_GPUCommandBuffer* commandBuffer = SDL_AcquireGPUCommandBuffer(device_);
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(commandBuffer);
    SDL_GPUTransferBufferLocation source{transfer, 0};
    SDL_GPUBufferRegion destination{mesh.vertexBuffer, 0, vertexBytes};
    SDL_UploadToGPUBuffer(copy, &source, &destination, false);
    source.offset = vertexBytes;
    destination = {mesh.indexBuffer, 0, indexBytes};
    SDL_UploadToGPUBuffer(copy, &source, &destination, false);
    SDL_EndGPUCopyPass(copy);
    SDL_SubmitGPUCommandBuffer(commandBuffer);
    SDL_ReleaseGPUTransferBuffer(device_, transfer);

    if (auto it = meshes_.find(name); it != meshes_.end()) {
        release(it->second);
        it->second = mesh;
    } else {
        meshes_.emplace(name, mesh);
    }
}

const GpuMesh* MeshLibrary::find(std::string_view name) const {
    const auto it = meshes_.find(name);
    return it == meshes_.end() ? nullptr : &it->second;
}

std::vector<std::string> MeshLibrary::names() const {
    std::vector<std::string> result;
    result.reserve(meshes_.size());
    for (const auto& [name, mesh] : meshes_) {
        result.push_back(name);
    }
    std::sort(result.begin(), result.end());
    return result;
}

} // namespace izi
