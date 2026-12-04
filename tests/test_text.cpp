#include "izi/core/Text.h"

#include <doctest/doctest.h>

using namespace izi;

TEST_CASE("busca ignora maiúsculas e acentos") {
    CHECK(text::foldForSearch("Esfera Metálica") == "esfera metalica");
    CHECK(text::foldForSearch("CÂMERA Ção ü") == "camera cao u");
    CHECK(text::containsFolded("Lâmpada 2", "lampada"));
    CHECK(text::containsFolded("Prédio 01", "PREDIO"));
    CHECK(text::containsFolded("qualquer", ""));
    CHECK_FALSE(text::containsFolded("Chão", "teto"));
}
