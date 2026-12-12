# ---------------------------------------------------------------------------
# izi::core: núcleo sem dependência de janela/GPU.
#   Log, UUID, matemática de mundo, cena (ECS), sistemas de jogo, serialização.
#   Pode ser testado sem tela e reaproveitado por ferramentas de linha de comando.
# ---------------------------------------------------------------------------
add_library(izi_core STATIC
    src/core/Log.cpp
    src/core/UUID.cpp
    src/core/Text.cpp
    src/core/Profiler.cpp
    src/audio/AudioClip.cpp
    src/audio/AudioStream.cpp
    src/audio/Mixer.cpp
    src/audio/Reverb.cpp
    src/audio/SceneAudio.cpp
    src/world/DepthLayer.cpp
    src/geometry/MeshData.cpp
    src/geometry/Primitives.cpp
    src/geometry/LightShadows.cpp
    src/geometry/Spline.cpp
    src/asset/Animation.cpp
    src/asset/GamePackage.cpp
    src/asset/ModelLoader.cpp
    src/asset/Project.cpp
    src/asset/ProjectFiles.cpp
    src/physics/PhysicsWorld.cpp
    src/script/ScriptRuntime.cpp
    src/script/ScriptBindings.cpp
    src/script/CodeDocument.cpp
    src/script/LuaSyntax.cpp
    src/gameplay/Actor.cpp
    src/gameplay/ActorTypes.cpp
    src/gameplay/GameWorld.cpp
    src/scene/Scene.cpp
    src/scene/SceneSerializer.cpp
    src/scene/SceneTemplates.cpp
    src/scene/InputMap.cpp
    src/scene/AnimationGraph.cpp
    src/scene/CameraRig.cpp
    src/scene/AssetReferences.cpp
    src/scene/systems/AnimationSystem.cpp
    src/scene/systems/CameraSystem.cpp
    src/scene/systems/CharacterSystem.cpp
    src/scene/systems/TriggerSystem.cpp
    src/render/ShaderSources.cpp
    src/render/EnvironmentMap.cpp
    src/render/ColorGrading.cpp
    src/render/DepthOfField.cpp
    src/render/TemporalAA.cpp
    src/render/LightClusters.cpp
    src/render/LightProbes.cpp
)
add_library(izi::core ALIAS izi_core)
target_include_directories(izi_core PUBLIC include)
target_link_libraries(izi_core PUBLIC glm::glm EnTT::EnTT nlohmann_json::nlohmann_json
                               PRIVATE izi_thirdparty Jolt izi_lua)
if(WIN32)
    target_link_libraries(izi_core PRIVATE shell32) # Lixeira do Windows (ProjectFiles)
endif()
# Profundidade em [0, 1] (convenção Vulkan/D3D12) em toda a engine.
target_compile_definitions(izi_core PUBLIC GLM_FORCE_DEPTH_ZERO_TO_ONE GLM_ENABLE_EXPERIMENTAL)
izi_set_warnings(izi_core STRICT)

# ---------------------------------------------------------------------------
# izi::engine: runtime com janela, input, GPU e loop da aplicação.
# ---------------------------------------------------------------------------
add_library(izi_engine STATIC
    src/app/Application.cpp
    src/app/Input.cpp
    src/app/Layer.cpp
    src/audio/AudioDevice.cpp
    src/platform/Window.cpp
    src/render/AssetManager.cpp
    src/render/ModelLibrary.cpp
    src/render/RenderDevice.cpp
    src/render/RenderTarget.cpp
    src/render/SceneRenderer.cpp
    src/render/SceneRendererEnvironment.cpp
    src/render/SceneRendererProbes.cpp
    src/render/ShaderReloader.cpp
)
add_library(izi::engine ALIAS izi_engine)
target_include_directories(izi_engine PUBLIC include)
target_link_libraries(izi_engine PUBLIC izi::core SDL3::SDL3)
izi_set_warnings(izi_engine STRICT)

izi_compile_shaders(izi_engine
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/fullscreen.vert
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/lit.vert
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/lit_skinned.vert
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/lit.frag
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/shadow.vert
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/shadow_skinned.vert
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/shadow.frag
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/sky.frag
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/volumetric.frag
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/volumetric_apply.frag
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/taa.frag
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/dof_prepare.frag
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/dof_tiles.frag
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/dof_blur.frag
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/dof_apply.frag
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/bloom_down.frag
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/bloom_up.frag
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/composite.frag
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/fxaa.frag)

# Recarga de shaders (ShaderReloader): onde estão os fontes e qual compilador usar.
# Numa cópia da engine sem esses caminhos (o jogo exportado), a recarga fica desligada.
set(_izi_glslc 0)
if(_izi_shader_style STREQUAL "glslc")
    set(_izi_glslc 1)
endif()
target_compile_definitions(izi_engine PRIVATE
    IZI_SHADER_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/shaders"
    IZI_SHADER_COMPILER="${_izi_shader_compiler}"
    IZI_SHADER_GLSLC=${_izi_glslc})
