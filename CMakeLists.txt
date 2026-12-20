cmake_minimum_required(VERSION 3.20)

project(aether CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(aether_runtime STATIC
    src/runtime.cpp
)
target_include_directories(aether_runtime PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

enable_testing()
add_executable(aether_runtime_tests
    tests/test_runtime.cpp
)
target_link_libraries(aether_runtime_tests PRIVATE aether_runtime)
add_test(NAME aether_runtime_tests COMMAND aether_runtime_tests)
