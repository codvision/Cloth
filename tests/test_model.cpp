#include "izi/asset/ModelLoader.h"
#include "izi/asset/Project.h"

#include <doctest/doctest.h>
#include <glm/geometric.hpp>

#include <filesystem>
#include <fstream>

using namespace izi;

namespace {
const std::filesystem::path kDemo = IZI_SAMPLES_DIR "/demo";
}

TEST_CASE("carrega o caixote de exemplo (.glb com texturas)") {
    std::string error;
    const auto model = loadModel(kDemo / "modelos/caixote.glb", &error);
    REQUIRE_MESSAGE(model, error);
    CHECK(model->parts.size() == 1);
    CHECK(model->triangleCount() == 12);
    REQUIRE(model->materials.size() == 1);
    const MaterialData& material = model->materials[0];
    CHECK(material.name == "Madeira");
    CHECK(material.metallic == doctest::Approx(0.0f));
    REQUIRE(material.baseColorTexture >= 0);
    REQUIRE(material.normalTexture >= 0);
    CHECK(model->images[static_cast<std::size_t>(material.baseColorTexture)].srgb);
    CHECK_FALSE(model->images[static_cast<std::size_t>(material.normalTexture)].srgb);
    CHECK(model->images[0].width == 256);
    CHECK(model->bounds().max.x == doctest::Approx(0.5f));

    // Tangentes calculadas (o arquivo não as traz) perpendiculares à normal.
    for (const Vertex& v : model->parts[0].mesh.vertices) {
        CHECK(std::abs(glm::dot(glm::vec3(v.tangent), v.normal)) < 1e-4f);
    }
}

TEST_CASE("pedra de exemplo: faces para fora") {
    const auto model = loadModel(kDemo / "modelos/pedra.glb");
    REQUIRE(model);
    const MeshData& mesh = model->parts[0].mesh;
    int outward = 0;
    const std::size_t triangles = mesh.indices.size() / 3;
    for (std::size_t i = 0; i < mesh.indices.size(); i += 3) {
        const glm::vec3& a = mesh.vertices[mesh.indices[i]].position;
        const glm::vec3& b = mesh.vertices[mesh.indices[i + 1]].position;
        const glm::vec3& c = mesh.vertices[mesh.indices[i + 2]].position;
        outward += glm::dot(glm::cross(b - a, c - a), a + b + c) > 0.0f ? 1 : 0;
    }
    CHECK(static_cast<std::size_t>(outward) == triangles);
}

TEST_CASE("erros de modelo são claros e não derrubam nada") {
    std::string error;
    CHECK_FALSE(loadModel("nao/existe.glb", &error));
    CHECK(error == "arquivo não encontrado");
    CHECK_FALSE(loadModel("modelo.obj", &error));
    CHECK(error.find("não suportado") != std::string::npos);

    const auto path = std::filesystem::temp_directory_path() / "izi_teste_invalido.gltf";
    std::ofstream(path) << "{ isto não é json";
    CHECK_FALSE(loadModel(path, &error));
    CHECK_FALSE(error.empty());
    std::filesystem::remove(path);
}

TEST_CASE("glTF com nós aninhados aplica as transformações") {
    // Triângulo num nó filho deslocado em +10 X, dentro de um pai escalado 2x.
    const auto path = std::filesystem::temp_directory_path() / "izi_teste_nos.gltf";
    std::ofstream(path) << R"({
      "asset": {"version": "2.0"},
      "scene": 0, "scenes": [{"nodes": [0]}],
      "nodes": [{"scale": [2, 2, 2], "children": [1]}, {"translation": [10, 0, 0], "mesh": 0}],
      "meshes": [{"primitives": [{"attributes": {"POSITION": 0}}]}],
      "accessors": [{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3",
                     "min": [0, 0, 0], "max": [1, 1, 0]}],
      "bufferViews": [{"buffer": 0, "byteLength": 36}],
      "buffers": [{"byteLength": 36,
        "uri": "data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA"}]
    })";
    std::string error;
    const auto model = loadModel(path, &error);
    std::filesystem::remove(path);
    REQUIRE_MESSAGE(model, error);
    const Aabb box = model->bounds();
    CHECK(box.min.x == doctest::Approx(20.0f));
    CHECK(box.max.x == doctest::Approx(22.0f));
    // Y do glTF vira Z (altura) na engine; +Z do glTF (para a câmera) vira -Y.
    CHECK(box.max.z == doctest::Approx(2.0f));
    CHECK(box.max.y == doctest::Approx(0.0f));
    // Sem NORMAL no arquivo: normais calculadas (+Z do glTF -> -Y).
    CHECK(model->parts[0].mesh.vertices[0].normal.y == doctest::Approx(-1.0f));
}

TEST_CASE("projeto: raiz e caminhos relativos") {
    const auto root = std::filesystem::temp_directory_path() / "izi_teste_projeto";
    std::filesystem::remove_all(root);
    REQUIRE(project::create(root, "Teste"));
    CHECK(std::filesystem::exists(root / "modelos"));
    CHECK(project::open(root)->name == "Teste");
    CHECK(project::findRoot(root / "cenas" / "fase1.izscene") == root);
    CHECK(project::relativeAssetPath(root, root / "modelos" / "a.glb") == "modelos/a.glb");
    CHECK(project::relativeAssetPath(root, root.parent_path() / "fora.glb").empty());
    std::filesystem::remove_all(root);
}
