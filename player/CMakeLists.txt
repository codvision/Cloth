add_executable(iziengine-player src/main.cpp src/GameMenu.cpp)
target_link_libraries(iziengine-player PRIVATE izi::engine izi_imgui)
izi_set_warnings(iziengine-player)
izi_configure_executable(iziengine-player GUI DESCRIPTION "IziEngine Player")

# Fonte do menu de pausa (Roboto, licença Apache 2.0, distribuída com o Dear ImGui). A
# exportação do jogo copia esta pasta para junto do executável.
add_custom_command(TARGET iziengine-player POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:iziengine-player>/resources/fonts
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${IZI_IMGUI_FONTS_DIR}/Roboto-Medium.ttf
        $<TARGET_FILE_DIR:iziengine-player>/resources/fonts/
    VERBATIM)
