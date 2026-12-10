#include <doctest/doctest.h>

#include <izi/render/DepthOfField.h>

#include <glm/gtc/matrix_transform.hpp>

using namespace izi;

TEST_CASE("Profundidade de campo: círculo de confusão") {
    // Dentro da faixa nítida (foco 10 m, faixa 4 m: de 8 a 12 m) não desfoca.
    CHECK(dof::circleOfConfusion(10.0f, 10.0f, 4.0f) == 0.0f);
    CHECK(dof::circleOfConfusion(8.5f, 10.0f, 4.0f) == 0.0f);
    CHECK(dof::circleOfConfusion(11.9f, 10.0f, 4.0f) == 0.0f);
    // À frente é negativo, atrás positivo, e cresce com a distância do foco.
    const float near1 = dof::circleOfConfusion(6.0f, 10.0f, 4.0f);
    const float near2 = dof::circleOfConfusion(3.0f, 10.0f, 4.0f);
    CHECK(near1 < 0.0f);
    CHECK(near2 < near1);
    const float far1 = dof::circleOfConfusion(20.0f, 10.0f, 4.0f);
    const float far2 = dof::circleOfConfusion(80.0f, 10.0f, 4.0f);
    CHECK(far1 > 0.0f);
    CHECK(far2 > far1);
    // Limites: no infinito tende a 1; bem perto da câmera satura em -1.
    CHECK(dof::circleOfConfusion(1e6f, 10.0f, 4.0f) == doctest::Approx(1.0f).epsilon(1e-3));
    CHECK(dof::circleOfConfusion(0.5f, 10.0f, 4.0f) == -1.0f);
}

TEST_CASE("Profundidade de campo: foco automático") {
    DepthOfField settings;
    CameraData camera;
    camera.position = {0.0f, -12.0f, 2.0f};
    camera.view = glm::lookAt(camera.position, glm::vec3(0.0f, 0.0f, 2.0f), glm::vec3(0.0f, 0.0f, 1.0f));

    // Sem alvo: onde o centro da tela cruza o plano de jogo (Y = 0).
    CHECK(dof::focusDistance(settings, camera) == doctest::Approx(12.0f));

    // Com alvo: o centro do personagem.
    camera.hasSubject = true;
    camera.subject = {0.0f, -4.0f, 1.15f};
    camera.subjectHeight = 1.7f;
    CHECK(dof::focusDistance(settings, camera) == doctest::Approx(8.0f));

    // Distância escolhida vence.
    settings.focusDistance = 5.0f;
    CHECK(dof::focusDistance(settings, camera) == 5.0f);

    // Olhando para longe do plano de jogo e sem alvo: distância padrão.
    settings.focusDistance = 0.0f;
    camera.hasSubject = false;
    camera.view = glm::lookAt(camera.position, camera.position - glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.0f, 0.0f, 1.0f));
    CHECK(dof::focusDistance(settings, camera) == dof::kFallbackFocus);
}

TEST_CASE("Profundidade de campo: padrão por camada") {
    const DepthOfField settings;
    CHECK_FALSE(settings.enabled);
    CHECK(settings.blurOf(DepthLayer::Gameplay) == 0.0f); // a ação fica sempre nítida
    CHECK(settings.blurOf(DepthLayer::Foreground) == 1.0f);
    CHECK(settings.blurOf(DepthLayer::Far) == 1.0f);
}
