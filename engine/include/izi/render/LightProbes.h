#pragma once

#include <glm/vec3.hpp>

#include <array>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

// Luz indireta (GI) assada em sondas de luz: uma grade regular de pontos dentro de uma
// caixa, cada um guardando a luz que chega de todas as direções em harmônicos esféricos
// de ordem 1 (4 coeficientes por cor). O renderer interpola as 8 sondas em volta de cada
// pixel (trilinear, direto no hardware) e usa o resultado no lugar da luz difusa do céu:
// cantos e interiores ficam escuros, e a luz do sol rebate nas paredes e no chão.
//
// Assar: para cada sonda, o renderer desenha a cena nas 6 direções (faces de 90°), e a
// imagem vira harmônicos aqui (addFace). Cada rebatida a mais usa as sondas da anterior.
namespace izi::probes {

// Irradiância em harmônicos esféricos de ordem 1, já dividida por π (como ibl::Irradiance):
// evaluate(n) = c0 + c1·n.y + c2·n.z + c3·n.x é a luz que uma superfície branca e fosca
// com normal n devolve.
struct ShL1 {
    std::array<glm::vec3, 4> c{};
    glm::vec3 evaluate(const glm::vec3& n) const; // nunca negativa
    bool operator==(const ShL1&) const = default;
};

// Projeção do brilho de várias direções; finish() normaliza pelo ângulo sólido somado
// (corrige o erro da discretização) e aplica a convolução com o cosseno.
struct ShAccumulator {
    std::array<glm::vec3, 4> l{};
    float weight = 0.0f;
    void add(const glm::vec3& direction, const glm::vec3& radiance, float solidAngle);
    ShL1 finish() const;
};

// Direção da câmera de cada face (0..5: +X, -X, +Y, -Y, +Z, -Z) e o "para cima" dela.
void faceBasis(int face, glm::vec3& forward, glm::vec3& up);

// Uma face quadrada de 90° desenhada pela câmera (forward, up): `rgba` tem size² pixels
// de 4 floats, linha 0 no topo da imagem.
void addFace(ShAccumulator& accumulator, const float* rgba, int size, const glm::vec3& forward,
             const glm::vec3& up);

struct ProbeGrid {
    glm::vec3 origin{0.0f}; // posição da primeira sonda (canto mínimo)
    float spacing = 2.0f;   // metros entre sondas vizinhas
    glm::ivec3 counts{0};
    std::vector<ShL1> probes; // x varia mais rápido, depois y, depois z

    bool valid() const;
    std::size_t count() const;
    std::size_t index(int x, int y, int z) const;
    glm::vec3 position(int x, int y, int z) const;
    glm::vec3 position(std::size_t index) const;
    // Interpolação trilinear entre as 8 sondas em volta (fora da grade, a borda).
    ShL1 sample(const glm::vec3& point) const;
    glm::vec3 evaluate(const glm::vec3& point, const glm::vec3& normal) const;
};

inline constexpr int kMaxCountPerAxis = 64;
inline constexpr float kMinSpacing = 0.25f;

// Quantas sondas cabem numa caixa de `size` metros (pelo menos 2 por eixo).
glm::ivec3 countsFor(const glm::vec3& size, float spacing);
// Grade (sem dados) centrada em `center` cobrindo `size`.
ProbeGrid gridFor(const glm::vec3& center, const glm::vec3& size, float spacing);

// Arquivo .izgi (binário): cabeçalho, a grade e os coeficientes em float.
bool save(const std::filesystem::path& path, const ProbeGrid& grid, std::string* error = nullptr);
std::optional<ProbeGrid> load(const std::filesystem::path& path, std::string* error = nullptr);
bool isProbeFile(const std::filesystem::path& path);

} // namespace izi::probes
