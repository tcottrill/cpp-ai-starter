# SPDX-License-Identifier: MIT
# vk_core: the shared Vulkan 1.3 foundation as a static library.
#
# A program uses it with add_subdirectory(vk_core) and links shared_vk_core.
# The module's .cpp files include sys_window.h (IPresentSurface,
# DisplayHdrInfo) from the window module's folder, which sits beside this one
# (VK_CORE_WINDOW_DIR); vk_core.h itself only forward-declares those types,
# so that folder is a private include path. Nothing else is needed at build
# time: the Vulkan loader is opened with dlopen at run time, so no Vulkan SDK
# or -lvulkan is involved.
#
# Everything is set per target, nothing at directory scope, so no setting
# reaches the window module or the program that adds this folder.
#
# On Windows the tests are built by tests/build_and_run.bat (MSVC); the test
# targets here are the Linux half and pull in the window module's CMake build,
# which is Linux-only.
cmake_minimum_required(VERSION 3.20)
project(shared_vk_core VERSION 0.1.0 LANGUAGES C CXX)

option(VK_CORE_BUILD_TESTS "Build vk_core_cpu_tests, vk_core_headless_tests and vk_core_smoke (Linux; adds the window module)" OFF)
set(VK_CORE_WINDOW_DIR "${CMAKE_CURRENT_LIST_DIR}/../window" CACHE PATH
    "Folder of the window module (for sys_window.h, and for the smoke test's shared_window)")
# Empty: the library builds with the program's standard (C++17 at least) and
# the tests with C++17. 17 or 20: both use it (the test scripts' c++20 run).
set(VK_CORE_CXX_STANDARD "" CACHE STRING "C++ standard for vk_core and its tests (empty, 17 or 20)")

if(NOT EXISTS "${VK_CORE_WINDOW_DIR}/sys_window.h")
  message(FATAL_ERROR
    "vk_core: sys_window.h not found in '${VK_CORE_WINDOW_DIR}'.\n"
    "vk_core needs the window module of the same repository: copy the 'window' "
    "folder beside the 'vk_core' folder (as ../window), or set "
    "-DVK_CORE_WINDOW_DIR=<folder that holds sys_window.h>.")
endif()

# The module's own warning set. Structures are written as { sType } aggregate
# initialisers on purpose (every other member value-initialised to zero), and
# -Wextra's -Wmissing-field-initializers reports each one; that one warning
# is switched off for the module and its tests, every other warning is fixed.
set(VK_CORE_WARNINGS)
set(VK_CORE_WERROR)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  set(VK_CORE_WARNINGS -Wall -Wextra -Wno-missing-field-initializers)
  set(VK_CORE_WERROR -Werror)
elseif(MSVC)
  set(VK_CORE_WARNINGS /W4)
  set(VK_CORE_WERROR /WX)
endif()

# vk_core_set_standard(target [default]): C++17 floor, no GNU extensions, and
# VK_CORE_CXX_STANDARD (or the default) when one is given.
function(vk_core_set_standard target)
  target_compile_features(${target} PUBLIC cxx_std_17)
  set_target_properties(${target} PROPERTIES CXX_EXTENSIONS OFF)
  set(std "${VK_CORE_CXX_STANDARD}")
  if(std STREQUAL "" AND ARGC GREATER 1)
    set(std "${ARGV1}")
  endif()
  if(NOT std STREQUAL "")
    set_target_properties(${target} PROPERTIES CXX_STANDARD ${std} CXX_STANDARD_REQUIRED ON)
  endif()
endfunction()

add_library(shared_vk_core STATIC
  vk_loader.cpp
  vk_device.cpp
  vk_swapchain.cpp
  vk_frame.cpp
  vk_screen_pass.cpp
  vk_memory.cpp
  vk_upload.cpp
  vk_texture.cpp
  vk_pipeline.cpp
  vk_frame_alloc.cpp
  vk_hdr.cpp
)
target_include_directories(shared_vk_core PUBLIC "${CMAKE_CURRENT_LIST_DIR}")
target_include_directories(shared_vk_core PRIVATE "${VK_CORE_WINDOW_DIR}")
# The Vulkan, video and VMA headers are not ours: as SYSTEM their warnings do
# not reach a program that puts them on its own include path this way.
target_include_directories(shared_vk_core SYSTEM PUBLIC
  "${CMAKE_CURRENT_LIST_DIR}/third_party")
vk_core_set_standard(shared_vk_core)
target_compile_options(shared_vk_core PRIVATE ${VK_CORE_WARNINGS})
if(WIN32)
  target_compile_definitions(shared_vk_core PRIVATE NOMINMAX _CRT_SECURE_NO_WARNINGS)
endif()
target_link_libraries(shared_vk_core PUBLIC ${CMAKE_DL_LIBS})

# ---- Tests -------------------------------------------------------------------
if(VK_CORE_BUILD_TESTS)
  if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "vk_core: VK_CORE_BUILD_TESTS is the Linux test build; on Windows run tests/build_and_run.bat")
  endif()

  # The window module, unless the including project already added it. Its own
  # tests and field-test program stay off (they default to on only when the
  # window folder is the top-level project).
  if(NOT TARGET shared_window)
    add_subdirectory("${VK_CORE_WINDOW_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/shared_window")
  endif()
  find_package(X11 REQUIRED)

  # vk_core_cpu_tests: no GPU and no Vulkan runtime. The header-only pieces,
  # and VK_CmdImageBarrier recorded into a capture function.
  add_executable(vk_core_cpu_tests tests/cpu_tests.cpp)
  target_include_directories(vk_core_cpu_tests PRIVATE "${CMAKE_CURRENT_LIST_DIR}/tests")
  target_link_libraries(vk_core_cpu_tests PRIVATE shared_vk_core)
  target_compile_options(vk_core_cpu_tests PRIVATE ${VK_CORE_WARNINGS})
  vk_core_set_standard(vk_core_cpu_tests 17)

  # vk_core_headless_tests: the module, a device, no window sources.
  add_executable(vk_core_headless_tests tests/headless_tests.cpp tests/headless_device_tests.cpp)
  target_include_directories(vk_core_headless_tests PRIVATE "${CMAKE_CURRENT_LIST_DIR}/tests")
  target_link_libraries(vk_core_headless_tests PRIVATE shared_vk_core)
  target_compile_options(vk_core_headless_tests PRIVATE ${VK_CORE_WARNINGS})
  vk_core_set_standard(vk_core_headless_tests 17)

  # vk_core_smoke: one windowed scenario per run, on the window module. Only
  # the test links Xlib (smoke_x11.cpp: iconify and restore for the
  # minimized scenario); the module makes no X call.
  add_executable(vk_core_smoke tests/smoke_main.cpp tests/smoke_scenarios_port.cpp tests/smoke_support.cpp
                 tests/smoke_x11.cpp)
  target_include_directories(vk_core_smoke PRIVATE "${CMAKE_CURRENT_LIST_DIR}/tests")
  target_link_libraries(vk_core_smoke PRIVATE shared_vk_core shared_window X11::X11)
  target_compile_options(vk_core_smoke PRIVATE ${VK_CORE_WARNINGS})
  vk_core_set_standard(vk_core_smoke 17)

  # The README's frame-loop example, compiled (never linked or run) with
  # warnings as errors. Not part of the default build: the test script builds
  # it as its own step and reports it as one result line.
  add_library(vk_core_readme_example OBJECT EXCLUDE_FROM_ALL tests/readme_example.cpp)
  target_link_libraries(vk_core_readme_example PRIVATE shared_vk_core shared_window)
  target_compile_options(vk_core_readme_example PRIVATE ${VK_CORE_WARNINGS} ${VK_CORE_WERROR})
  vk_core_set_standard(vk_core_readme_example 17)
endif()
