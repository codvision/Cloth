#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest/doctest.h>

#include <izi/core/Log.h>

int main(int argc, char** argv) {
    izi::log::setMinLevel(izi::log::Level::Error); // saída limpa nos testes
    doctest::Context context(argc, argv);
    return context.run();
}
