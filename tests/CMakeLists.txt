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
)
target_link_libraries(izi_tests PRIVATE izi::core doctest::doctest)
izi_set_warnings(izi_tests)
add_test(NAME izi_tests COMMAND izi_tests)
