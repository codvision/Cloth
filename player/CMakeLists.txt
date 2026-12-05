add_executable(iziengine-player src/main.cpp)
target_link_libraries(iziengine-player PRIVATE izi::engine)
izi_set_warnings(iziengine-player)
izi_configure_executable(iziengine-player GUI DESCRIPTION "IziEngine Player")
