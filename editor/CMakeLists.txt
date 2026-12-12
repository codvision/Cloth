# Modelo das janelas de gameplay: sem ImGui nem janela, testado em izi_editor_tests.
add_library(izi_editor_gameplay STATIC src/gameplay/GameplayModel.cpp)
target_include_directories(izi_editor_gameplay PUBLIC src)
target_link_libraries(izi_editor_gameplay PUBLIC izi::core)
izi_set_warnings(izi_editor_gameplay)

add_executable(iziengine-editor
    src/main.cpp
    src/Editor.cpp
    src/EditorCamera.cpp
    src/GiBaker.cpp
    src/EditorLayer.cpp
    src/PlatformShell.cpp
    src/Settings.cpp
    src/ImGuiSystem.cpp
    src/Theme.cpp
    src/UndoStack.cpp
    src/Widgets.cpp
    src/panels/AssetsPanel.cpp
    src/panels/CodePanel.cpp
    src/panels/ConsolePanel.cpp
    src/panels/ControlsPanel.cpp
    src/panels/AnimationPanel.cpp
    src/panels/ProfilerPanel.cpp
    src/panels/EnvironmentPanel.cpp
    src/panels/HierarchyPanel.cpp
    src/panels/InspectorPanel.cpp
    src/panels/ViewportPanel.cpp
    src/panels/GameplayPanels.cpp
    src/GameplayAutotest.cpp
)
target_include_directories(iziengine-editor PRIVATE src)
target_link_libraries(iziengine-editor PRIVATE izi::engine izi_imgui izi_editor_gameplay)
if(WIN32)
    target_link_libraries(iziengine-editor PRIVATE shell32) # Explorer com o arquivo selecionado
endif()
izi_set_warnings(iziengine-editor)
if(WIN32)
    # No Windows, quem abre a engine procura por "IziEngine.exe".
    set_target_properties(iziengine-editor PROPERTIES OUTPUT_NAME IziEngine)
endif()
izi_configure_executable(iziengine-editor GUI DESCRIPTION "IziEngine Editor")

# Fontes da interface (Roboto e Cousine, licença Apache 2.0, distribuídas com o Dear ImGui).
add_custom_command(TARGET iziengine-editor POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:iziengine-editor>/resources/fonts
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${IZI_IMGUI_FONTS_DIR}/Roboto-Medium.ttf
        ${IZI_IMGUI_FONTS_DIR}/Cousine-Regular.ttf
        $<TARGET_FILE_DIR:iziengine-editor>/resources/fonts/
    VERBATIM)
