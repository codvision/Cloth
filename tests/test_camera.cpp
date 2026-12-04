#include <doctest/doctest.h>

#include <izi/scene/SideCamera.h>

using namespace izi;

TEST_CASE("Câmera lateral alcança o alvo parado") {
    SideCamera camera;
    camera.snapTo({0, 0, 0});
    for (int i = 0; i < 600; ++i) {
        camera.update({10, 2, 0}, {0, 0, 0}, 1.0f / 60.0f);
    }
    const CameraData data = camera.data();
    CHECK(data.position.x == doctest::Approx(10.0f + camera.settings().lookAhead).epsilon(0.01));
    CHECK(data.position.y == doctest::Approx(2.0f + camera.settings().height).epsilon(0.01));
    CHECK(data.position.z == doctest::Approx(camera.settings().distance));
}

TEST_CASE("Câmera antecipa na direção do movimento") {
    SideCamera camera;
    camera.snapTo({0, 0, 0});
    for (int i = 0; i < 600; ++i) {
        camera.update({0, 0, 0}, {-5, 0, 0}, 1.0f / 60.0f);
    }
    CHECK(camera.data().position.x < -1.0f);
}
