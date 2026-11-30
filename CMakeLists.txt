cmake_minimum_required(VERSION 3.21)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

project(spam-buffer-combined VERSION 0.1.0)

if (DEFINED ENV{GEODE_SDK})
	# Geode mod build (in-game mod for Windows/Android), used by CI and the
	# GD modding environment. Hooks and menu need the SDK to compile.
	add_library(${PROJECT_NAME} SHARED
		src/engine.cpp
		src/menu_model.cpp
		src/hooks.cpp
		src/menu.cpp
	)

	if (NOT DEFINED ENV{GEODE_SDK})
		message(FATAL_ERROR "Unable to find Geode SDK!")
	else()
		message(STATUS "Found Geode: $ENV{GEODE_SDK}")
	endif()

	add_subdirectory($ENV{GEODE_SDK} ${CMAKE_CURRENT_BINARY_DIR}/geode)
	setup_geode_mod(${PROJECT_NAME})
else()
	# Off-platform test build: pure decision core only.
	add_library(sb_core STATIC src/engine.cpp src/menu_model.cpp)
	target_include_directories(sb_core PUBLIC src)

	enable_testing()
	add_executable(sb_tests tests/test_engine.cpp)
	target_link_libraries(sb_tests PRIVATE sb_core)
	add_test(NAME engine COMMAND sb_tests)
	add_executable(sb_menu_tests tests/test_menu.cpp)
	target_link_libraries(sb_menu_tests PRIVATE sb_core)
	add_test(NAME menu COMMAND sb_menu_tests)
endif()
