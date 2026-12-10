#pragma once

#include <glm/mat3x3.hpp>
#include <glm/vec3.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace izi {

// Correção de cor da imagem final (color grading). A ordem no composite.frag é:
//   HDR × exposição → balanço de branco → contraste (em log, em volta do cinza médio)
//   → saturação → ACES → vinheta → sombras / meios-tons / realces → gama → LUT.
// Os valores padrão não mudam nada.
struct ColorGrading {
    float temperature = 0.0f; // -100 (frio, azulado) a 100 (quente, alaranjado)
    float tint = 0.0f;        // -100 (esverdeado) a 100 (magenta)
    float contrast = 1.0f;    // 1 = sem mudança
    float saturation = 1.0f;  // 0 = preto e branco
    // Multiplicam a cor em cada faixa de brilho (branco = sem mudança).
    glm::vec3 shadows{1.0f};
    glm::vec3 midtones{1.0f};
    glm::vec3 highlights{1.0f};
    // LUT 3D (.cube) do projeto, aplicada por último, sobre a imagem já com gama: o
    // formato que o DaVinci Resolve, o Photoshop e afins exportam.
    std::string lut;
    float lutStrength = 1.0f; // 0 = sem LUT, 1 = LUT inteira

    bool operator==(const ColorGrading&) const = default;
};

namespace grading {

// Matriz de balanço de branco em RGB linear (adaptação no espaço LMS, como nas engines
// comerciais). Temperatura e matiz zero dão a identidade.
glm::mat3 whiteBalance(float temperature, float tint);

// LUT 3D: size³ cores, com o vermelho variando mais rápido, depois o verde e o azul (a
// ordem do .cube).
struct Lut3D {
    int size = 0;
    std::vector<glm::vec3> data;
    glm::vec3 domainMin{0.0f};
    glm::vec3 domainMax{1.0f};

    const glm::vec3& at(int r, int g, int b) const {
        return data[static_cast<std::size_t>((b * size + g) * size + r)];
    }
    // Trilinear, como a GPU.
    glm::vec3 sample(const glm::vec3& color) const;
};

// Formato .cube (Adobe/Resolve). Aceita comentários, TITLE, DOMAIN_MIN/MAX e
// LUT_3D_SIZE de 2 a 128; LUTs 1D não.
std::optional<Lut3D> parseCube(std::string_view text, std::string* error = nullptr);
std::optional<Lut3D> loadCube(const std::filesystem::path& path, std::string* error = nullptr);
// LUT que não muda nada (ponto de partida para corrigir em outro programa).
Lut3D neutral(int size = 33);
std::string writeCube(const Lut3D& lut, std::string_view title);
bool isLutFile(const std::filesystem::path& path);

} // namespace grading

} // namespace izi
