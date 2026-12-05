# Ajustes por plataforma e compilador. Alvos: Linux (GCC/Clang) e Windows 10/11 (MSVC).

if(MSVC)
    # Fontes em UTF-8 (textos da interface em português) e __cplusplus correto.
    add_compile_options(/utf-8 /Zc:__cplusplus /Zc:preprocessor /MP)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
endif()

# izi_configure_executable(<target> [GUI])
#   Windows: embute o manifesto (UTF-8, DPI, Windows 10/11).
#   GUI: aplicativo de janela (sem console). O main() vem do SDL_main.h.
function(izi_configure_executable target)
    cmake_parse_arguments(ARG "GUI" "" "" ${ARGN})
    if(NOT WIN32)
        return()
    endif()
    set(dir ${PROJECT_SOURCE_DIR}/cmake/windows)
    if(MSVC)
        target_sources(${target} PRIVATE ${dir}/iziengine.manifest)
    else()
        target_sources(${target} PRIVATE ${dir}/manifest.rc)
    endif()
    if(ARG_GUI)
        set_target_properties(${target} PROPERTIES WIN32_EXECUTABLE TRUE)
    endif()
endfunction()
