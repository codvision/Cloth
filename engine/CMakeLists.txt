add_library(cloth_engine STATIC
    src/core/Application.cpp
    src/core/Input.cpp
    src/core/Log.cpp
    src/platform/Window.cpp
    src/render/Primitives.cpp
    src/render/Renderer.cpp
    src/scene/SideCamera.cpp
)
add_library(cloth::engine ALIAS cloth_engine)

target_include_directories(cloth_engine PUBLIC include)
target_link_libraries(cloth_engine PUBLIC SDL3::SDL3 glm::glm)

# Profundidade em [0, 1] (convenção Vulkan/D3D), usada pela API de GPU do SDL.
target_compile_definitions(cloth_engine PUBLIC GLM_FORCE_DEPTH_ZERO_TO_ONE)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(cloth_engine PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion)
endif()

cloth_compile_shaders(cloth_engine
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/lit.vert
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/lit.frag)
