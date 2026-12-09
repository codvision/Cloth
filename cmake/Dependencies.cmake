# Dependências externas, baixadas na configuração (nada precisa ser instalado no sistema).
# Versões fixas para que todos do estúdio compilem exatamente o mesmo código.
include(FetchContent)
set(FETCHCONTENT_QUIET OFF)

# --- SDL3: janela, input e API de GPU (Vulkan no Linux, D3D12 no Windows)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON  CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
FetchContent_Declare(SDL3
    URL https://github.com/libsdl-org/SDL/releases/download/release-3.4.8/SDL3-3.4.8.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SYSTEM)

# --- GLM: matemática
set(GLM_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLM_BUILD_LIBRARY OFF CACHE BOOL "" FORCE)
FetchContent_Declare(glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG 1.0.3
    GIT_SHALLOW TRUE
    SYSTEM)

# --- EnTT: ECS (entidades e componentes)
FetchContent_Declare(EnTT
    GIT_REPOSITORY https://github.com/skypjack/entt.git
    GIT_TAG v3.16.0
    GIT_SHALLOW TRUE
    SYSTEM)

# --- nlohmann/json: arquivos de cena
set(JSON_BuildTests OFF CACHE INTERNAL "")
FetchContent_Declare(nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.12.0
    GIT_SHALLOW TRUE
    SYSTEM)

# --- cgltf: leitura de modelos glTF 2.0 (.gltf/.glb)
FetchContent_Declare(cgltf
    GIT_REPOSITORY https://github.com/jkuhlmann/cgltf.git
    GIT_TAG v1.15
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR _sem_cmake)

# --- stb_image: leitura de imagens (PNG, JPEG, ...)
FetchContent_Declare(stb
    GIT_REPOSITORY https://github.com/nothings/stb.git
    GIT_TAG 6b5799bae8a1fe3792691ef4b72ae26434c3e799
    SOURCE_SUBDIR _sem_cmake)

# --- Jolt Physics: física 3D (corpos rígidos, colisores, personagem com rampas e degraus)
# Só SSE4.2 (sem AVX): o jogo abre em CPUs AMD e Intel mais antigas também.
set(TARGET_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(TARGET_HELLO_WORLD OFF CACHE BOOL "" FORCE)
set(TARGET_PERFORMANCE_TEST OFF CACHE BOOL "" FORCE)
set(TARGET_SAMPLES OFF CACHE BOOL "" FORCE)
set(TARGET_VIEWER OFF CACHE BOOL "" FORCE)
set(ENABLE_ALL_WARNINGS OFF CACHE BOOL "" FORCE)
set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE BOOL "" FORCE)
set(GENERATE_DEBUG_SYMBOLS OFF CACHE BOOL "" FORCE)
set(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "" FORCE)
set(PROFILER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "" FORCE)
set(FLOATING_POINT_EXCEPTIONS_ENABLED OFF CACHE BOOL "" FORCE)
set(USE_STATIC_MSVC_RUNTIME_LIBRARY ON CACHE BOOL "" FORCE) # igual ao /MT da engine
set(USE_SSE4_1 ON CACHE BOOL "" FORCE)
set(USE_SSE4_2 ON CACHE BOOL "" FORCE)
foreach(_izi_jolt_isa USE_AVX USE_AVX2 USE_AVX512 USE_LZCNT USE_TZCNT USE_F16C USE_FMADD)
    set(${_izi_jolt_isa} OFF CACHE BOOL "" FORCE)
endforeach()
FetchContent_Declare(JoltPhysics
    GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git
    GIT_TAG v5.4.0
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR Build
    SYSTEM)

# Lua 5.4: linguagem dos scripts de jogo. O repositório oficial não tem CMake; montamos a
# biblioteca aqui, compilada como C++ para que erros do Lua virem exceções (os destrutores
# do C++ rodam ao sair de uma função da API com erro).
FetchContent_Declare(lua
    GIT_REPOSITORY https://github.com/lua/lua.git
    GIT_TAG v5.4.7
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR _sem_cmake)

FetchContent_MakeAvailable(SDL3 glm EnTT nlohmann_json cgltf stb JoltPhysics lua)

set(_izi_lua_sources lapi lauxlib lbaselib lcode lcorolib lctype ldblib ldebug ldo ldump
    lfunc lgc linit liolib llex lmathlib lmem loadlib lobject lopcodes loslib lparser
    lstate lstring lstrlib ltable ltablib ltm lundump lutf8lib lvm lzio)
list(TRANSFORM _izi_lua_sources PREPEND ${lua_SOURCE_DIR}/)
list(TRANSFORM _izi_lua_sources APPEND .c)
add_library(izi_lua STATIC ${_izi_lua_sources})
set_source_files_properties(${_izi_lua_sources} PROPERTIES LANGUAGE CXX)
target_include_directories(izi_lua SYSTEM PUBLIC ${lua_SOURCE_DIR})
set_target_properties(izi_lua PROPERTIES POSITION_INDEPENDENT_CODE ON LINKER_LANGUAGE CXX)
if(MSVC)
    target_compile_options(izi_lua PRIVATE /W0 /TP)
else()
    target_compile_options(izi_lua PRIVATE -w)
    if(UNIX)
        target_compile_definitions(izi_lua PRIVATE LUA_USE_POSIX)
    endif()
endif()

# Implementações das bibliotecas de um cabeçalho só, compiladas uma vez, sem nossos avisos.
add_library(izi_thirdparty STATIC ${CMAKE_CURRENT_LIST_DIR}/thirdparty.c)
target_include_directories(izi_thirdparty SYSTEM PUBLIC ${cgltf_SOURCE_DIR} ${stb_SOURCE_DIR})
set_target_properties(izi_thirdparty PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(IZI_BUILD_EDITOR OR IZI_BUILD_PLAYER)
    # --- Dear ImGui (branch docking) + ImGuizmo: interface do editor e menu de pausa do jogo
    FetchContent_Declare(imgui
        GIT_REPOSITORY https://github.com/ocornut/imgui.git
        GIT_TAG v1.93.1-docking
        GIT_SHALLOW TRUE)
    FetchContent_Declare(imguizmo
        GIT_REPOSITORY https://github.com/CedricGuillemet/ImGuizmo.git
        GIT_TAG 5b473bc30438dc128520b90b688745bca85c4a91
        SOURCE_SUBDIR _sem_cmake) # só queremos os fontes, não o CMakeLists deles
    FetchContent_MakeAvailable(imgui imguizmo)

    add_library(izi_imgui STATIC
        ${imgui_SOURCE_DIR}/imgui.cpp
        ${imgui_SOURCE_DIR}/imgui_demo.cpp
        ${imgui_SOURCE_DIR}/imgui_draw.cpp
        ${imgui_SOURCE_DIR}/imgui_tables.cpp
        ${imgui_SOURCE_DIR}/imgui_widgets.cpp
        ${imgui_SOURCE_DIR}/misc/cpp/imgui_stdlib.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlgpu3.cpp
        ${imguizmo_SOURCE_DIR}/src/ImGuizmo.cpp)
    target_include_directories(izi_imgui SYSTEM PUBLIC
        ${imgui_SOURCE_DIR}
        ${imgui_SOURCE_DIR}/backends
        ${imgui_SOURCE_DIR}/misc/cpp
        ${imguizmo_SOURCE_DIR}/src)
    target_compile_definitions(izi_imgui PUBLIC IMGUI_DEFINE_MATH_OPERATORS)
    target_link_libraries(izi_imgui PUBLIC SDL3::SDL3)
    set(IZI_IMGUI_FONTS_DIR ${imgui_SOURCE_DIR}/misc/fonts CACHE INTERNAL "")
endif()

if(IZI_BUILD_TESTS)
    FetchContent_Declare(doctest
        GIT_REPOSITORY https://github.com/doctest/doctest.git
        GIT_TAG v2.4.12
        GIT_SHALLOW TRUE
        SYSTEM)
    FetchContent_MakeAvailable(doctest)
endif()
