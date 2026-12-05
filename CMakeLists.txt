cmake_minimum_required(VERSION 3.25)

project(IziEngine
    VERSION 0.2.0
    DESCRIPTION "IziEngine: engine 3D realista para jogos de câmera lateral"
    LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "" FORCE)
endif()

# Executáveis, shaders e recursos ficam juntos em build/<preset>/bin. O "$<0:>" impede
# que geradores multiconfiguração (Visual Studio) criem bin/Debug, bin/Release: assim os
# shaders ficam sempre ao lado do executável.
set(IZI_BIN_DIR ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${IZI_BIN_DIR}$<0:>)

option(IZI_BUILD_EDITOR "Compila o editor (iziengine-editor)" ON)
option(IZI_BUILD_PLAYER "Compila o player de jogos (iziengine-player)" ON)
option(IZI_BUILD_TESTS "Compila os testes automatizados" ON)
option(IZI_WARNINGS_AS_ERRORS "Trata avisos do compilador como erros" OFF)

include(cmake/Platform.cmake)
include(cmake/Warnings.cmake)
include(cmake/Dependencies.cmake)
include(cmake/Shaders.cmake)

add_subdirectory(engine)

if(IZI_BUILD_PLAYER)
    add_subdirectory(player)
endif()

if(IZI_BUILD_EDITOR)
    add_subdirectory(editor)
endif()

if(IZI_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

# ---------------------------------------------------------------------------
# Pacote para distribuir a engine:
#   cmake --install build/release --component IziEngine --prefix <pasta>
#   <pasta>/IziEngine.exe (Windows) ou iziengine-editor, iziengine-player, shaders/,
#   resources/, exemplos/demo/ e LEIA-ME.txt. Tudo junto: abre de qualquer lugar.
# ---------------------------------------------------------------------------
set(IZI_INSTALL_TARGETS)
if(IZI_BUILD_EDITOR)
    list(APPEND IZI_INSTALL_TARGETS iziengine-editor)
endif()
if(IZI_BUILD_PLAYER)
    list(APPEND IZI_INSTALL_TARGETS iziengine-player)
endif()
if(IZI_INSTALL_TARGETS)
    install(TARGETS ${IZI_INSTALL_TARGETS} RUNTIME DESTINATION . COMPONENT IziEngine)
    install(DIRECTORY ${IZI_BIN_DIR}/shaders DESTINATION . COMPONENT IziEngine)
    if(IZI_BUILD_EDITOR)
        install(DIRECTORY ${IZI_BIN_DIR}/resources DESTINATION . COMPONENT IziEngine)
    endif()
    install(DIRECTORY exemplos/demo DESTINATION exemplos COMPONENT IziEngine
            PATTERN "exportar" EXCLUDE
            PATTERN ".*" EXCLUDE)
    configure_file(cmake/dist/LEIA-ME.txt ${CMAKE_BINARY_DIR}/LEIA-ME.txt @ONLY)
    install(FILES ${CMAKE_BINARY_DIR}/LEIA-ME.txt DESTINATION . COMPONENT IziEngine)
endif()
