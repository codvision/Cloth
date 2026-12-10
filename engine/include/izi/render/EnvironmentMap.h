#pragma once

#include <glm/vec3.hpp>

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// Iluminação por imagem (IBL): o céu da cena, procedural ou uma foto panorâmica HDR,
// vira a luz ambiente.
//   - Difusa: harmônicos esféricos de ordem 2 (9 coeficientes), a irradiância do céu
//     inteiro em qualquer direção da normal.
//   - Especular: um cubemap pré-filtrado com GGX, um nível de mip por rugosidade (mip 0 =
//     espelho, o último = rugosidade 1).
// Tudo em CPU (testável e sem shaders de computação); o SceneRenderer calcula numa
// thread separada e só envia para a GPU quando termina.
namespace izi {
struct Environment;
}

namespace izi::ibl {

// Faces na ordem do hardware: +X, -X, +Y, -Y, +Z, -Z. As coordenadas (u, v) de cada face
// seguem a convenção de cubemaps do Vulkan/OpenGL/D3D: (0, 0) é o primeiro texel da
// imagem enviada. Assim, procurar a direção do mundo no shader acha o texel certo.
glm::vec3 faceDirection(int face, float u, float v); // normalizada
void directionToFace(const glm::vec3& dir, int& face, float& u, float& v);

struct Cube {
    int size = 0;
    std::array<std::vector<glm::vec3>, 6> faces;

    explicit Cube(int s = 0);
    glm::vec3& at(int face, int x, int y) { return faces[static_cast<std::size_t>(face)][static_cast<std::size_t>(y * size + x)]; }
    const glm::vec3& at(int face, int x, int y) const {
        return faces[static_cast<std::size_t>(face)][static_cast<std::size_t>(y * size + x)];
    }
    // Bilinear dentro da face (nas bordas, segura o texel da borda).
    glm::vec3 sample(const glm::vec3& dir) const;
};

// Ângulo sólido de um texel (somando todos os de um cubo dá 4π).
float texelSolidAngle(int size, int x, int y);

// Cubo de `size` com o brilho de cada direção (média de `supersample`² amostras por texel).
Cube cubeFrom(const std::function<glm::vec3(const glm::vec3&)>& radiance, int size, int supersample = 1);
// Metade do tamanho, média de 2x2.
Cube downsample(const Cube& cube);

// Imagem equirretangular (panorama 2:1) em espaço linear. O centro da imagem fica para
// +Y (para dentro da cena, o que a câmera lateral vê atrás do cenário), a direita da
// imagem para +X e o topo para +Z.
struct Panorama {
    int width = 0;
    int height = 0;
    std::vector<glm::vec3> pixels;

    glm::vec3 texel(int x, int y) const;
    // `rotation` em radianos, em torno do eixo vertical (Z): gira o panorama inteiro.
    glm::vec3 sample(const glm::vec3& dir, float rotation = 0.0f) const;
};
// (u, v) do panorama para uma direção (u em 0..1 dá a volta; v = 0 é o zênite).
void panoramaUv(const glm::vec3& dir, float rotation, float& u, float& v);

// .hdr (Radiance) já é linear; .png/.jpg/.tga/.bmp são convertidos de sRGB. Imagens
// mais largas que `maxWidth` são reduzidas (média de caixas).
std::optional<Panorama> loadPanorama(const std::filesystem::path& path, std::string* error = nullptr,
                                     int maxWidth = 4096);
bool isPanoramaFile(const std::filesystem::path& path);

// Irradiância em harmônicos esféricos, já dividida por π: para uma superfície branca e
// fosca, `evaluate(n)` é a luz que ela devolve (a mesma escala do ambiente hemisférico).
// Os coeficientes já vêm multiplicados pelas constantes da base e pela convolução com o
// cosseno, então o shader só faz c0 + c1·y + c2·z + c3·x + c4·xy + c5·yz + c6·(3z²−1) +
// c7·xz + c8·(x²−y²).
struct Irradiance {
    std::array<glm::vec3, 9> c{};
    glm::vec3 evaluate(const glm::vec3& n) const;
};
Irradiance projectIrradiance(const Cube& cube);

// Cubemap especular: mips[0] é o próprio céu, mips[i] o céu borrado por GGX com
// rugosidade i / (níveis − 1). `samples` amostras por texel, com amostragem por
// importância filtrada (lê um mip mais borrado da fonte conforme a densidade da amostra:
// pouco ruído mesmo com sóis fortes).
std::vector<Cube> prefilterSpecular(const Cube& source, int levels, int samples = 64);

// O que a engine precisa do ambiente de uma cena.
struct Baked {
    std::vector<Cube> specular; // mip 0 primeiro
    Irradiance irradiance;
    std::shared_ptr<const Panorama> panorama; // nulo = céu procedural
};

// Céu procedural da engine (igual ao sky.frag e à névoa), sem o disco do sol (o sol
// direto já tem o próprio brilho especular). Embaixo do horizonte, um chão genérico
// iluminado: o que metais refletem para baixo.
struct ProceduralSky {
    glm::vec3 zenith{0.22f, 0.38f, 0.70f};
    glm::vec3 horizon{0.34f, 0.40f, 0.50f};
    glm::vec3 ground{0.2f};
    glm::vec3 towardSun{0.0f, 0.0f, 1.0f};
    glm::vec3 sunColor{1.0f};
    float sunScatter = 0.6f;
    glm::vec3 radiance(const glm::vec3& dir) const;
};

// O céu procedural de uma cena (cores, sol e o chão genérico iluminado).
ProceduralSky proceduralSkyOf(const izi::Environment& env);

struct BakeSettings {
    int size = 128;   // lado do cubo especular (mip 0)
    int levels = 6;   // 128, 64, 32, 16, 8, 4
    int samples = 64;
    // Brilho máximo considerado na luz ambiente: o sol de uma foto HDR pode valer milhares
    // e viraria pontos brilhantes nos reflexos borrados; o sol da cena já ilumina direto.
    float clampRadiance = 50.0f;
};

Baked bakeProcedural(const ProceduralSky& sky, const BakeSettings& settings = {});
Baked bakePanorama(std::shared_ptr<const Panorama> panorama, float rotation, float intensity,
                   const BakeSettings& settings = {});

// Meio float (IEEE 754 binary16), para enviar RGBA16F.
std::uint16_t toHalf(float value);

} // namespace izi::ibl
