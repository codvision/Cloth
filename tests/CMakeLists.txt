# Testes do núcleo: rodam sem janela nem GPU (inclusive no CI).
add_executable(izi_tests
    main.cpp
    test_uuid.cpp
    test_scene.cpp
    test_serializer.cpp
    test_character.cpp
    test_camera.cpp
    test_text.cpp
    test_geometry.cpp
    test_model.cpp
    test_hierarchy.cpp
    test_animation.cpp
    test_audio.cpp
    test_physics.cpp
    test_joints.cpp
    test_profiler.cpp
    test_shaders.cpp
    test_ibl.cpp
    test_grading.cpp
    test_depth_of_field.cpp
    test_temporal_aa.cpp
    test_light_clusters.cpp
    test_light_probes.cpp
    test_script.cpp
    test_package.cpp
    test_demo.cpp
    test_project_files.cpp
    test_light_shadows.cpp
    test_code_editor.cpp
    test_prefab_links.cpp
    test_input_map.cpp
    test_gameplay.cpp
)
target_link_libraries(izi_tests PRIVATE izi::core doctest::doctest)
izi_set_warnings(izi_tests)
izi_configure_executable(izi_tests)
target_compile_definitions(izi_tests PRIVATE IZI_SAMPLES_DIR="${PROJECT_SOURCE_DIR}/exemplos"
                                             IZI_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
add_test(NAME izi_tests COMMAND izi_tests)

# Testes da engine que usam o SDL mas não abrem janela nem GPU (entrada, por exemplo).
add_executable(izi_engine_tests
    main.cpp
    test_input.cpp
    test_shader_reload.cpp
)
target_link_libraries(izi_engine_tests PRIVATE izi::engine doctest::doctest)
izi_set_warnings(izi_engine_tests)
izi_configure_executable(izi_engine_tests)
add_test(NAME izi_engine_tests COMMAND izi_engine_tests)

# Modelo das janelas de gameplay do editor (sem janela nem GPU).
if(TARGET izi_editor_gameplay)
    add_executable(izi_editor_tests
        main.cpp
        test_editor_gameplay.cpp
    )
    target_link_libraries(izi_editor_tests PRIVATE izi_editor_gameplay doctest::doctest)
    izi_set_warnings(izi_editor_tests)
    izi_configure_executable(izi_editor_tests)
    add_test(NAME izi_editor_tests COMMAND izi_editor_tests)
endif()
