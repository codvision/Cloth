#pragma once

#include <glm/mat3x3.hpp>
#include <glm/vec3.hpp>

#include <vector>

// Curvas que passam pelos pontos de controle (Catmull-Rom centrípeta): sem laços nem
// pontas, mesmo com pontos desiguais. Usadas nos trilhos de câmera.
namespace izi::spline {

// Ponto entre p1 e p2 (t em 0..1), com p0 e p3 dando a direção nas pontas.
glm::vec3 catmullRom(const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, const glm::vec3& p3, float t);

// Linha quebrada que segue a curva: passa por todos os pontos, `perSpan` pedaços entre
// cada par. Um ponto só devolve ele mesmo; nenhum, vazio.
std::vector<glm::vec3> sample(const std::vector<glm::vec3>& points, int perSpan = 16);

float length(const std::vector<glm::vec3>& polyline);

struct Closest {
    glm::vec3 point{0.0f};
    float along = 0.0f; // m desde o início da linha
};
// Ponto da linha mais perto de `p`.
Closest closest(const std::vector<glm::vec3>& polyline, const glm::vec3& p);
// Igual, mas medindo a distância depois de `metric` (para pesar uns eixos mais que outros).
Closest closest(const std::vector<glm::vec3>& polyline, const glm::vec3& p, const glm::mat3& metric);
// Ponto a `along` metros do início (limitado às pontas).
glm::vec3 at(const std::vector<glm::vec3>& polyline, float along);

} // namespace izi::spline
