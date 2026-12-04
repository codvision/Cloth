#include <doctest/doctest.h>

#include <izi/core/UUID.h>

#include <unordered_set>

TEST_CASE("UUIDs gerados são únicos e nunca nulos") {
    std::unordered_set<izi::UUID> seen;
    for (int i = 0; i < 10000; ++i) {
        const izi::UUID id;
        CHECK_FALSE(id.isNull());
        CHECK(seen.insert(id).second);
    }
}

TEST_CASE("UUID ida e volta em texto") {
    const izi::UUID id;
    const auto parsed = izi::UUID::parse(id.toString());
    REQUIRE(parsed.has_value());
    CHECK(*parsed == id);
    CHECK(id.toString().size() == 16);
}

TEST_CASE("UUID rejeita texto inválido") {
    CHECK_FALSE(izi::UUID::parse("").has_value());
    CHECK_FALSE(izi::UUID::parse("xyz").has_value());
    CHECK_FALSE(izi::UUID::parse("12345678901234567").has_value());
}
