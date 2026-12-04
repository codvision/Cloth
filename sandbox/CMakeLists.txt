add_executable(sandbox src/main.cpp)
target_link_libraries(sandbox PRIVATE cloth::engine)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(sandbox PRIVATE -Wall -Wextra -Wpedantic -Wshadow)
endif()
