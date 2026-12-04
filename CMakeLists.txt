cmake_minimum_required(VERSION 3.25)

project(Cloth
    VERSION 0.1.0
    DESCRIPTION "Engine 3D realista para jogos de câmera lateral (codinome Cloth)"
    LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "" FORCE)
endif()

# Todos os executáveis ficam na mesma pasta, junto com os shaders compilados.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

option(CLOTH_BUILD_SANDBOX "Compila o jogo de teste (sandbox)" ON)

include(cmake/Dependencies.cmake)
include(cmake/Shaders.cmake)

add_subdirectory(engine)

if(CLOTH_BUILD_SANDBOX)
    add_subdirectory(sandbox)
endif()
