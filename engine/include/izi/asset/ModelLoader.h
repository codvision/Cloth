#pragma once

#include "izi/asset/ModelData.h"

#include <filesystem>
#include <optional>
#include <span>
#include <string>

namespace izi {

// Extensões de modelo aceitas (minúsculas, com ponto).
bool isModelFile(const std::filesystem::path& path);
bool isImageFile(const std::filesystem::path& path);

// Carrega um glTF 2.0 (.gltf com arquivos ao lado, ou .glb). Os nós da cena são
// "achatados": cada primitiva vira uma parte já na posição final do modelo.
std::optional<ModelData> loadModel(const std::filesystem::path& path, std::string* error = nullptr);

// Decodifica PNG, JPEG, TGA, BMP... para RGBA8.
std::optional<ImageData> decodeImage(std::span<const std::uint8_t> bytes,
                                     std::string* error = nullptr);

} // namespace izi
