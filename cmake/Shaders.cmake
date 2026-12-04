# Compila shaders GLSL para SPIR-V durante o build.
find_program(CLOTH_GLSLC glslc)
find_program(CLOTH_GLSLANG glslangValidator)

if(NOT CLOTH_GLSLC AND NOT CLOTH_GLSLANG)
    message(FATAL_ERROR
        "Nenhum compilador de shader encontrado. Instale 'glslang-tools' (glslangValidator) "
        "ou o Vulkan SDK (glslc).")
endif()

# cloth_compile_shaders(<target> <arquivos .vert/.frag>...)
# Gera <bin>/shaders/<nome>.spv e faz o target depender deles.
function(cloth_compile_shaders target)
    set(out_dir ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/shaders)
    set(outputs)
    foreach(src ${ARGN})
        get_filename_component(name ${src} NAME)
        set(out ${out_dir}/${name}.spv)
        if(CLOTH_GLSLC)
            set(cmd ${CLOTH_GLSLC} ${src} -o ${out})
        else()
            set(cmd ${CLOTH_GLSLANG} -V ${src} -o ${out})
        endif()
        add_custom_command(
            OUTPUT ${out}
            COMMAND ${CMAKE_COMMAND} -E make_directory ${out_dir}
            COMMAND ${cmd}
            DEPENDS ${src}
            COMMENT "Shader ${name}"
            VERBATIM)
        list(APPEND outputs ${out})
    endforeach()
    add_custom_target(${target}_shaders DEPENDS ${outputs})
    add_dependencies(${target} ${target}_shaders)
endfunction()
