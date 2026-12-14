# SPDX-License-Identifier: MIT
# steam: the Steam layer as a static library (Linux; on Windows a program adds
# steam.cpp and one driver file to its own build).
#
# A program uses it with add_subdirectory(steam) and links shared_steam.
#
# STEAMWORKS_SDK_DIR empty (the default): the null driver. The program builds
# and runs with no Steam support and needs nothing from Valve.
# STEAMWORKS_SDK_DIR set: reserved for the real backend, which is not written
# yet (phase 2 in DESIGN.md). Configuring stops with an error rather than
# giving a no-Steam build to someone who asked for Steam.
#
# Everything is set per target, nothing at directory scope.
cmake_minimum_required(VERSION 3.20)
project(shared_steam VERSION 0.1.0 LANGUAGES CXX)

set(STEAMWORKS_SDK_DIR "" CACHE PATH
    "The 'sdk' folder of the Steamworks SDK. Empty builds the null driver.")

if(STEAMWORKS_SDK_DIR)
  message(FATAL_ERROR
    "steam: the real backend is not written yet (phase 2). "
    "Unset STEAMWORKS_SDK_DIR to build without Steam.")
endif()

add_library(shared_steam STATIC
  steam.cpp
  steam_driver_null.cpp)
target_include_directories(shared_steam PUBLIC "${CMAKE_CURRENT_LIST_DIR}")
target_compile_features(shared_steam PUBLIC cxx_std_17)
target_compile_options(shared_steam PRIVATE -Wall -Wextra)

if(CMAKE_PROJECT_NAME STREQUAL PROJECT_NAME)
  include(CTest)
endif()

if(BUILD_TESTING AND CMAKE_PROJECT_NAME STREQUAL PROJECT_NAME)
  add_executable(steam_null_tests tests/steam_null_tests.cpp)
  target_link_libraries(steam_null_tests PRIVATE shared_steam)
  target_compile_options(steam_null_tests PRIVATE -Wall -Wextra)
  add_test(NAME steam_null_tests COMMAND steam_null_tests)

  # The logic tests bring their own driver, so they take steam.cpp alone.
  add_executable(steam_logic_tests tests/steam_logic_tests.cpp steam.cpp)
  target_include_directories(steam_logic_tests PRIVATE "${CMAKE_CURRENT_LIST_DIR}")
  target_compile_features(steam_logic_tests PRIVATE cxx_std_17)
  target_compile_options(steam_logic_tests PRIVATE -Wall -Wextra)
  add_test(NAME steam_logic_tests COMMAND steam_logic_tests)
endif()
