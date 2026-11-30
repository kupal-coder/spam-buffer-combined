cmake_minimum_required(VERSION 3.21)
project(spam-buffer-combined CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Off-platform test target: pure decision core only. The Geode mod target
# itself is built by geode-sdk's CMakePresets inside a GD modding environment.
add_library(sb_core STATIC src/engine.cpp src/menu_model.cpp)
target_include_directories(sb_core PUBLIC src)

enable_testing()
add_executable(sb_tests tests/test_engine.cpp)
target_link_libraries(sb_tests PRIVATE sb_core)
add_test(NAME engine COMMAND sb_tests)
add_executable(sb_menu_tests tests/test_menu.cpp)
target_link_libraries(sb_menu_tests PRIVATE sb_core)
add_test(NAME menu COMMAND sb_menu_tests)
