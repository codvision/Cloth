#include "izi/core/UUID.h"

#include <charconv>
#include <format>
#include <random>

namespace izi {

namespace {

std::uint64_t randomValue() {
    thread_local std::mt19937_64 engine = [] {
        std::random_device device;
        std::seed_seq seed{device(), device(), device(), device()};
        return std::mt19937_64(seed);
    }();
    std::uint64_t value = 0;
    while (value == 0) {
        value = engine();
    }
    return value;
}

} // namespace

UUID::UUID() : value_(randomValue()) {}

std::string UUID::toString() const {
    return std::format("{:016x}", value_);
}

std::optional<UUID> UUID::parse(std::string_view text) {
    if (text.empty() || text.size() > 16) {
        return std::nullopt;
    }
    std::uint64_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value, 16);
    if (error != std::errc{} || end != text.data() + text.size()) {
        return std::nullopt;
    }
    return UUID(value);
}

} // namespace izi
