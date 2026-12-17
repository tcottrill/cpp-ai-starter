cmake_minimum_required(VERSION 3.20)
project(shared_window VERSION 0.1.0 LANGUAGES C CXX)

# The Linux half of the shared window module. The Win32 half is built by
# the program's own project (see tests/build_and_run.bat for the pattern).
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
  message(FATAL_ERROR "shared_window's CMake build is for Linux; the Win32 backend is built with MSVC.")
endif()

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  set(SHARED_WINDOW_IS_TOP_LEVEL ON)
else()
  set(SHARED_WINDOW_IS_TOP_LEVEL OFF)
endif()

option(SHARED_WINDOW_WAYLAND "Build the Wayland backend (turns itself off when its dependencies are missing)" ON)
option(SHARED_WINDOW_BUILD_TESTS "Build and register the unit tests" ${SHARED_WINDOW_IS_TOP_LEVEL})
option(SHARED_WINDOW_BUILD_FIELDTEST "Build window_fieldtest, the guided field test program (tests/fieldtest)" ${SHARED_WINDOW_IS_TOP_LEVEL})

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(PkgConfig REQUIRED)
find_package(Threads REQUIRED)
find_package(X11 REQUIRED)
find_package(OpenGL REQUIRED)

# ---- Wayland: on only when everything it needs is present -------------------
if(SHARED_WINDOW_WAYLAND)
  pkg_check_modules(SW_WAYLAND IMPORTED_TARGET wayland-client>=1.22 wayland-cursor xkbcommon wayland-egl)
  pkg_check_modules(SW_WAYLAND_PROTOCOLS wayland-protocols>=1.32)
  find_program(SW_WAYLAND_SCANNER wayland-scanner)
  if(NOT SW_WAYLAND_FOUND OR NOT SW_WAYLAND_PROTOCOLS_FOUND OR NOT SW_WAYLAND_SCANNER)
    message(STATUS "shared_window: Wayland backend OFF (wayland-client/cursor/egl, xkbcommon, wayland-protocols or wayland-scanner missing)")
    set(SHARED_WINDOW_WAYLAND OFF)
  elseif(NOT EXISTS "${CMAKE_CURRENT_LIST_DIR}/../native_window/CMakeLists.txt")
    message(STATUS "shared_window: Wayland backend OFF (native_window not found at ${CMAKE_CURRENT_LIST_DIR}/../native_window)")
    set(SHARED_WINDOW_WAYLAND OFF)
  endif()
endif()

if(SHARED_WINDOW_WAYLAND)
  message(STATUS "shared_window: Wayland backend ON")
  # native_window with its EGL binding (NATIVE_WINDOW_BUILD_EGL includes its
  # egl.cmake once). Its example is not built and its tests are not
  # registered in this project's ctest.
  set(NATIVE_WINDOW_BUILD_EGL ON CACHE BOOL "" FORCE)
  set(NATIVE_WINDOW_BUILD_EXAMPLE OFF CACHE BOOL "" FORCE)
  set(SW_SAVED_BUILD_TESTING "${BUILD_TESTING}")
  set(BUILD_TESTING OFF)
  add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../native_window" "${CMAKE_CURRENT_BINARY_DIR}/native_window")
  set(BUILD_TESTING "${SW_SAVED_BUILD_TESTING}")
else()
  message(STATUS "shared_window: Wayland backend OFF")
endif()

# ---- The library -------------------------------------------------------------
# Later tasks add the X11 and Wayland sources here, one line each.
set(SHARED_WINDOW_SOURCES
  window_layout.cpp
  window_args.cpp
  linux/linux_backend_choice.cpp
  linux/linux_keys.cpp
  linux/linux_backend.cpp
  linux/x11_libs.cpp
  linux/x11_window.cpp
  linux/x11_present.cpp
  linux/x11_cursor.cpp
  linux/x11_exchange.cpp
  linux/x11_text.cpp
  linux/x11_input.cpp
  linux/linux_system_settings.cpp
  linux/x11_monitors.cpp
  linux/display_refresh_linux.cpp
)
set(SHARED_WINDOW_WAYLAND_SOURCES
  linux/wayland_window.cpp
)

add_library(shared_window STATIC ${SHARED_WINDOW_SOURCES})
target_include_directories(shared_window PUBLIC
  "${CMAKE_CURRENT_LIST_DIR}"
  "${CMAKE_CURRENT_LIST_DIR}/linux")
target_compile_features(shared_window PUBLIC cxx_std_17)
target_compile_options(shared_window PRIVATE -Wall -Wextra)
target_link_libraries(shared_window PUBLIC
  X11::X11 OpenGL::GL ${CMAKE_DL_LIBS} Threads::Threads)

if(SHARED_WINDOW_WAYLAND)
  target_sources(shared_window PRIVATE ${SHARED_WINDOW_WAYLAND_SOURCES})
  target_compile_definitions(shared_window PUBLIC SHARED_WINDOW_HAVE_WAYLAND)
  target_link_libraries(shared_window PUBLIC native_window::egl PkgConfig::SW_WAYLAND)
endif()

# ---- Tests -------------------------------------------------------------------
if(SHARED_WINDOW_BUILD_TESTS)
  enable_testing()

  # sw_add_test(name source [extra sources...]): links shared_window, so the
  # neutral and Linux pieces are all available to every test.
  function(sw_add_test name)
    add_executable(${name} tests/${name}.cpp ${ARGN})
    target_link_libraries(${name} PRIVATE shared_window)
    target_compile_options(${name} PRIVATE -Wall -Wextra)
    add_test(NAME ${name} COMMAND ${name})
  endfunction()

  # Platform-neutral tests, run on Linux too.
  sw_add_test(window_layout_test)
  sw_add_test(window_args_test)
  sw_add_test(sys_window_hygiene_test)

  # Linux pure pieces.
  sw_add_test(linux_backend_choice_test)
  sw_add_test(linux_keys_test)
  sw_add_test(linux_utf_test)
  sw_add_test(linux_monitor_order_test)
  sw_add_test(linux_args_test)

  # Clipboard and dropped files against a second X11 program. It replaces the
  # clipboard of the display it runs on: use xvfb-run.
  sw_add_test(x11_exchange_test)
  set_tests_properties(x11_exchange_test PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)

  # The smallest Linux program on the module (the README points at it): built
  # to prove the pieces fit, never run by ctest.
  add_executable(linux_example tests/linux_example_main.cpp)
  target_link_libraries(linux_example PRIVATE shared_window)
  target_compile_options(linux_example PRIVATE -Wall -Wextra)

  # The self-checking window host. It is not the module: it may use the X
  # extension headers and libraries (the module dlopens them), so it is built
  # only where those are present.
  pkg_check_modules(SW_HOST_XEXT QUIET IMPORTED_TARGET xfixes xtst)
  if(SW_HOST_XEXT_FOUND)
    add_executable(linux_window_host tests/linux_window_host.cpp)
    target_link_libraries(linux_window_host PRIVATE shared_window PkgConfig::SW_HOST_XEXT)
    target_compile_options(linux_window_host PRIVATE -Wall -Wextra)
    foreach(scenario create resize fullscreen close gl vulkan soft-libs
            hidden-at-start hide-show confine clip-not-allowed click-does-not-confine emergency-restore image focus-loss
            monitor-list hints placement placement-monitor2 fullscreen-monitor2 bypass-compositor fullscreen-fixed refresh icon
            keys text pointer relative focus-loss-releases alt-enter)
      add_test(NAME x11_${scenario} COMMAND linux_window_host ${scenario} -x11)
      set_tests_properties(x11_${scenario} PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 30)
    endforeach()
    # The same host on Wayland, under whatever compositor the session has (WSLg:
    # Weston). A build without Wayland, or an environment where no Wayland window
    # can be made, SKIPs (the host says why).
    foreach(scenario create resize fullscreen fullscreen-start close gl vulkan cursor hints)
      add_test(NAME wl_${scenario} COMMAND linux_window_host ${scenario} -wayland)
      set_tests_properties(wl_${scenario} PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 30)
    endforeach()
    # A Wayland preference with no compositor to reach: the X11 window and the
    # "falling back to X11" line. No -wayland flag: the scenario sets everything.
    add_test(NAME x11_wayland-fallback COMMAND linux_window_host wayland-fallback)
    set_tests_properties(x11_wayland-fallback PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 30)
    # The module reads this itself; the host does not parse it.
    set_tests_properties(x11_soft-libs PROPERTIES
      ENVIRONMENT "SHARED_WINDOW_NO_DLOPEN=xfixes,xi,xcursor,xtst,xrandr,xss")
  else()
    message(STATUS "shared_window: linux_window_host NOT built (xfixes/xtst development files missing); the x11_* tests are not registered")
  endif()
endif()

# ---- The guided field test program --------------------------------------------
# A program for a person on a real machine, not a ctest test. Only the two --auto
# smoke runs below are registered; they need the unit-test build (enable_testing).
if(SHARED_WINDOW_BUILD_FIELDTEST)
  add_executable(window_fieldtest
    tests/fieldtest/window_fieldtest.cpp
    tests/fieldtest/ft_log.cpp
    tests/fieldtest/ft_gl_text.cpp
    tests/fieldtest/ft_steps.cpp
    tests/fieldtest/ft_vulkan.cpp)
  target_include_directories(window_fieldtest PRIVATE "${CMAKE_CURRENT_LIST_DIR}/tests/fieldtest")
  target_link_libraries(window_fieldtest PRIVATE shared_window)
  target_compile_options(window_fieldtest PRIVATE -Wall -Wextra)
  if(SHARED_WINDOW_BUILD_TESTS)
    add_test(NAME fieldtest_auto_x11 COMMAND window_fieldtest --auto -x11 "--log-dir=${CMAKE_CURRENT_BINARY_DIR}/fieldtest-logs")
    set_tests_properties(fieldtest_auto_x11 PROPERTIES TIMEOUT 30)
    if(SHARED_WINDOW_WAYLAND)
      add_test(NAME fieldtest_auto_wl COMMAND window_fieldtest --auto -wayland "--log-dir=${CMAKE_CURRENT_BINARY_DIR}/fieldtest-logs")
      set_tests_properties(fieldtest_auto_wl PROPERTIES TIMEOUT 30)
    endif()
  endif()
endif()
