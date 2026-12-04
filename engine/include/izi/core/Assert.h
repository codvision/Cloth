#pragma once

#include <string_view>

namespace izi::detail {
[[noreturn]] void assertionFailed(const char* expression, std::string_view message, const char* file,
                                  int line);
}

// IZI_ASSERT: verifica invariantes internas. Ativo em Debug (ou com IZI_ENABLE_ASSERTS).
// Para erros esperados (arquivo inválido, recurso ausente), retorne erro em vez de assert.
#if defined(NDEBUG) && !defined(IZI_ENABLE_ASSERTS)
#define IZI_ASSERT(condition, message) ((void)sizeof(condition))
#else
#define IZI_ASSERT(condition, message)                                                           \
    do {                                                                                         \
        if (!(condition)) {                                                                      \
            ::izi::detail::assertionFailed(#condition, message, __FILE__, __LINE__);             \
        }                                                                                        \
    } while (false)
#endif
