# Compilação dos shaders GLSL para SPIR-V.
#
# Usa o glslc ou o glslangValidator instalado (Vulkan SDK, glslang-tools). Se não houver
# nenhum, como num Windows sem o Vulkan SDK, o glslang é baixado e compilado junto com a
# engine. IZI_BUILD_GLSLANG=ON força esse caminho.
option(IZI_BUILD_GLSLANG "Compila o glslang junto com a engine em vez de usar o instalado" OFF)

if(NOT IZI_BUILD_GLSLANG)
    set(_izi_shader_hints)
    if(DEFINED ENV{VULKAN_SDK})
        list(APPEND _izi_shader_hints "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin")
    endif()
    find_program(IZI_GLSLC glslc HINTS ${_izi_shader_hints})
    find_program(IZI_GLSLANG glslangValidator HINTS ${_izi_shader_hints})
endif()

if(IZI_BUILD_GLSLANG OR (NOT IZI_GLSLC AND NOT IZI_GLSLANG))
    message(STATUS "Compilador de shader não encontrado: o glslang será compilado junto")
    set(ENABLE_OPT OFF CACHE BOOL "" FORCE)
    set(ENABLE_HLSL OFF CACHE BOOL "" FORCE)
    set(ENABLE_SPVREMAPPER OFF CACHE BOOL "" FORCE)
    set(ENABLE_GLSLANG_BINARIES ON CACHE BOOL "" FORCE)
    set(ENABLE_CTEST OFF CACHE BOOL "" FORCE)
    set(GLSLANG_TESTS OFF CACHE BOOL "" FORCE)
    set(GLSLANG_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
    set(BUILD_EXTERNAL OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(glslang
        GIT_REPOSITORY https://github.com/KhronosGroup/glslang.git
        GIT_TAG 16.7.0
        GIT_SHALLOW TRUE
        SYSTEM)
    FetchContent_MakeAvailable(glslang)
    set(_izi_shader_compiler $<TARGET_FILE:glslang-standalone>)
    set(_izi_shader_style glslang)
    set(_izi_shader_depends glslang-standalone)
elseif(IZI_GLSLC)
    set(_izi_shader_compiler ${IZI_GLSLC})
    set(_izi_shader_style glslc)
    set(_izi_shader_depends)
else()
    set(_izi_shader_compiler ${IZI_GLSLANG})
    set(_izi_shader_style glslang)
    set(_izi_shader_depends)
endif()

function(izi_compile_shaders target)
    set(out_dir ${IZI_BIN_DIR}/shaders)
    set(outputs)
    foreach(src ${ARGN})
        get_filename_component(name ${src} NAME)
        get_filename_component(dir ${src} DIRECTORY)
        file(GLOB includes CONFIGURE_DEPENDS ${dir}/*.glsl)
        set(out ${out_dir}/${name}.spv)
        if(_izi_shader_style STREQUAL "glslc")
            set(cmd ${_izi_shader_compiler} ${src} -o ${out})
        else()
            set(cmd ${_izi_shader_compiler} -V ${src} -o ${out})
        endif()
        add_custom_command(
            OUTPUT ${out}
            COMMAND ${CMAKE_COMMAND} -E make_directory ${out_dir}
            COMMAND ${cmd}
            DEPENDS ${src} ${includes} ${_izi_shader_depends}
            COMMENT "Shader ${name}"
            VERBATIM)
        list(APPEND outputs ${out})
    endforeach()
    add_custom_target(${target}_shaders DEPENDS ${outputs})
    add_dependencies(${target} ${target}_shaders)
endfunction()
