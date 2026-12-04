#pragma once

#include <compare>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace izi {

// Identificador estável de 64 bits. É gravado nos arquivos de cena e sobrevive a
// desfazer/refazer, duplicação e à cópia da cena para o modo de jogo.
class UUID {
public:
    UUID(); // gera um novo valor aleatório (nunca nulo)
    constexpr explicit UUID(std::uint64_t value) : value_(value) {}

    static constexpr UUID null() { return UUID(std::uint64_t{0}); }

    constexpr std::uint64_t value() const { return value_; }
    constexpr bool isNull() const { return value_ == 0; }

    std::string toString() const; // 16 dígitos hexadecimais
    static std::optional<UUID> parse(std::string_view text);

    constexpr bool operator==(const UUID&) const = default;
    constexpr auto operator<=>(const UUID&) const = default;

private:
    std::uint64_t value_;
};

} // namespace izi

template <>
struct std::hash<izi::UUID> {
    std::size_t operator()(izi::UUID id) const noexcept {
        return std::hash<std::uint64_t>{}(id.value());
    }
};
