#include "izi/geometry/Frustum.h"
#include "izi/geometry/Occlusion.h"
#include "izi/geometry/Primitives.h"

#include <doctest/doctest.h>
#include <glm/gtc/matrix_transform.hpp>

using namespace izi;

namespace {

// Toda face de uma primitiva convexa centrada na origem deve apontar para fora,
// e a normal geométrica deve concordar com a normal dos vértices.
void checkOutwardWinding(const MeshData& mesh) {
    REQUIRE(mesh.indices.size() % 3 == 0);
    for (std::size_t i = 0; i < mesh.indices.size(); i += 3) {
        const Vertex& a = mesh.vertices[mesh.indices[i]];
        const Vertex& b = mesh.vertices[mesh.indices[i + 1]];
        const Vertex& c = mesh.vertices[mesh.indices[i + 2]];
        const glm::vec3 faceNormal = glm::cross(b.position - a.position, c.position - a.position);
        const glm::vec3 centroid = (a.position + b.position + c.position) / 3.0f;
        CHECK(glm::dot(faceNormal, centroid) > 0.0f);
        CHECK(glm::dot(faceNormal, a.normal + b.normal + c.normal) > 0.0f);
    }
}

} // namespace

TEST_CASE("primitivas: faces para fora e tamanho unitário") {
    for (const MeshData& mesh : {primitives::cube(), primitives::sphere(), primitives::cylinder()}) {
        checkOutwardWinding(mesh);
        const Aabb box = mesh.bounds();
        CHECK(box.min.x == doctest::Approx(-0.5f));
        CHECK(box.max.y == doctest::Approx(0.5f));
        CHECK(box.max.z == doctest::Approx(0.5f));
    }
    const MeshData plane = primitives::plane();
    CHECK(plane.indices.size() == 6);
    const Vertex& a = plane.vertices[plane.indices[0]];
    const Vertex& b = plane.vertices[plane.indices[1]];
    const Vertex& c = plane.vertices[plane.indices[2]];
    // Chão: virado para cima (+Z).
    CHECK(glm::cross(b.position - a.position, c.position - a.position).z > 0.0f);
    // Cilindro em pé: a altura (1) fica no eixo Z.
    const Aabb cylinder = primitives::cylinder().bounds();
    CHECK(cylinder.max.z == doctest::Approx(0.5f));
}

TEST_CASE("Aabb transformada envolve a caixa girada") {
    const Aabb unit{glm::vec3(-0.5f), glm::vec3(0.5f)};
    const glm::mat4 m = glm::rotate(glm::translate(glm::mat4(1.0f), {10, 0, 0}),
                                    glm::radians(45.0f), {0, 0, 1});
    const Aabb box = unit.transformed(m);
    CHECK(box.center().x == doctest::Approx(10.0f));
    CHECK(box.extents().x == doctest::Approx(0.7071f).epsilon(0.001));
    CHECK(box.extents().z == doctest::Approx(0.5f));
}

TEST_CASE("frustum: caixa na frente é visível, atrás e ao lado não") {
    const glm::mat4 view = glm::lookAt(glm::vec3(0, 0, 10), glm::vec3(0), glm::vec3(0, 1, 0));
    const glm::mat4 proj = glm::perspective(glm::radians(60.0f), 1.0f, 0.1f, 100.0f);
    const Frustum frustum = Frustum::fromMatrix(proj * view);

    CHECK(frustum.intersects({glm::vec3(-1), glm::vec3(1)}));
    CHECK_FALSE(frustum.intersects({glm::vec3(-1, -1, 20), glm::vec3(1, 1, 22)}));   // atrás
    CHECK_FALSE(frustum.intersects({glm::vec3(50, -1, -1), glm::vec3(52, 1, 1)}));   // ao lado
    CHECK_FALSE(frustum.intersects({glm::vec3(-1, -1, -200), glm::vec3(1, 1, -150)})); // longe
    CHECK(frustum.intersects({glm::vec3(-100, -1, -1), glm::vec3(100, 1, 1)}));      // atravessa
}

TEST_CASE("Oclusão: o que fica entre a câmera e o alvo, e o que não conta") {
    const glm::vec3 eye{0, -8, 2};
    const glm::vec3 feet{0, 0, 0};
    // Coluna na frente do alvo.
    CHECK(occludesSubject(Aabb{{-0.5f, -4.5f, 0}, {0.5f, -3.5f, 5}}, eye, feet, 1.7f));
    // Coluna ao lado: não tapa.
    CHECK_FALSE(occludesSubject(Aabb{{3, -4.5f, 0}, {4, -3.5f, 5}}, eye, feet, 1.7f));
    // Atrás do alvo (fundo): não tapa.
    CHECK_FALSE(occludesSubject(Aabb{{-5, 2, 0}, {5, 3, 10}}, eye, feet, 1.7f));
    // Chão em que ele pisa e o próprio corpo: não contam.
    CHECK_FALSE(occludesSubject(Aabb{{-50, -50, -1}, {50, 50, 0}}, eye, feet, 1.7f));
    CHECK_FALSE(occludesSubject(Aabb{{-0.4f, -0.4f, 0}, {0.4f, 0.4f, 1.8f}}, eye, feet, 1.7f));
    // Mureta baixa na frente: tapa as canelas.
    CHECK(occludesSubject(Aabb{{-3, -2, 0}, {3, -1.5f, 0.9f}}, eye, feet, 1.7f));

    CHECK(segmentHitsBox(Aabb{{-1, -1, -1}, {1, 1, 1}}, {-5, 0, 0}, {5, 0, 0}));
    CHECK_FALSE(segmentHitsBox(Aabb{{-1, -1, -1}, {1, 1, 1}}, {-5, 0, 0}, {-2, 0, 0}));
    CHECK_FALSE(segmentHitsBox(Aabb{{-1, -1, -1}, {1, 1, 1}}, {-5, 2, 0}, {5, 2, 0}));

    // Esmaece rápido e volta devagar.
    float fade = 0.0f;
    for (int i = 0; i < 30; ++i) {
        fade = stepOccluderFade(fade, true, 1.0f / 60.0f);
    }
    CHECK(fade == doctest::Approx(kOccluderFade).epsilon(0.02));
    const float back = stepOccluderFade(fade, false, 1.0f / 60.0f);
    CHECK(back < fade);
    CHECK(back > fade * 0.85f);
}
