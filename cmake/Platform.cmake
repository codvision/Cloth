# Ajustes por plataforma e compilador. Alvos: Linux (GCC/Clang) e Windows 10/11 (MSVC).

if(MSVC)
    # Runtime do C++ embutido no executável (/MT): o jogo e o editor abrem num Windows
    # limpo, sem pedir o "Visual C++ Redistributable". Vale para as dependências também.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    # Fontes em UTF-8 (textos da interface em português) e __cplusplus correto.
    add_compile_options(/utf-8 /Zc:__cplusplus /Zc:preprocessor /MP)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
endif()

# izi_configure_executable(<target> [GUI] [DESCRIPTION <texto>])
#   Windows: embute o manifesto (UTF-8, DPI, Windows 10/11), o ícone e a versão
#   (Propriedades → Detalhes no Explorer). Defina OUTPUT_NAME antes de chamar.
#   GUI: aplicativo de janela (sem console). O main() vem do SDL_main.h.
function(izi_configure_executable target)
    cmake_parse_arguments(ARG "GUI" "DESCRIPTION" "" ${ARGN})
    if(NOT WIN32)
        return()
    endif()
    set(dir ${PROJECT_SOURCE_DIR}/cmake/windows)
    if(MSVC)
        target_sources(${target} PRIVATE ${dir}/iziengine.manifest)
    else()
        target_sources(${target} PRIVATE ${dir}/manifest.rc)
    endif()

    get_target_property(IZI_RC_NAME ${target} OUTPUT_NAME)
    if(NOT IZI_RC_NAME)
        set(IZI_RC_NAME ${target})
    endif()
    set(IZI_RC_FILE "${IZI_RC_NAME}.exe")
    set(IZI_RC_ICON "${dir}/iziengine.ico")
    set(IZI_RC_DESCRIPTION "${ARG_DESCRIPTION}")
    if(NOT IZI_RC_DESCRIPTION)
        set(IZI_RC_DESCRIPTION "IziEngine")
    endif()
    configure_file(${dir}/app.rc.in ${CMAKE_CURRENT_BINARY_DIR}/${target}.rc @ONLY)
    target_sources(${target} PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/${target}.rc)
    if(ARG_GUI)
        set_target_properties(${target} PROPERTIES WIN32_EXECUTABLE TRUE)
    endif()
endfunction()
