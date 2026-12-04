# Compila shaders GLSL para SPIR-V durante o build.
find_program(IZI_GLSLC glslc)
find_program(IZI_GLSLANG glslangValidator)

if(NOT IZI_GLSLC AND NOT IZI_GLSLANG)
    message(FATAL_ERROR
        "Nenhum compilador de shader encontrado. Instale 'glslang-tools' (glslangValidator) "
        "ou o Vulkan SDK (glslc).")
endif()

# izi_compile_shaders(<target> <arquivos .vert/.frag>...)
# Gera <bin>/shaders/<nome>.spv e faz o target depender deles.
# Arquivos .glsl da mesma pasta podem ser incluídos (#include) e também são dependências.
function(izi_compile_shaders target)
    set(out_dir ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/shaders)
    set(outputs)
    foreach(src ${ARGN})
        get_filename_component(name ${src} NAME)
        get_filename_component(dir ${src} DIRECTORY)
        file(GLOB includes CONFIGURE_DEPENDS ${dir}/*.glsl)
        set(out ${out_dir}/${name}.spv)
        if(IZI_GLSLC)
            set(cmd ${IZI_GLSLC} ${src} -o ${out})
        else()
            set(cmd ${IZI_GLSLANG} -V ${src} -o ${out})
        endif()
        add_custom_command(
            OUTPUT ${out}
            COMMAND ${CMAKE_COMMAND} -E make_directory ${out_dir}
            COMMAND ${cmd}
            DEPENDS ${src} ${includes}
            COMMENT "Shader ${name}"
            VERBATIM)
        list(APPEND outputs ${out})
    endforeach()
    add_custom_target(${target}_shaders DEPENDS ${outputs})
    add_dependencies(${target} ${target}_shaders)
endfunction()
