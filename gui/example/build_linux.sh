#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Builds hello_gui on Linux with CMake and Ninja from the modules in this
# repository, the counterpart of build.bat.
#
# Usage: bash build_linux.sh [run|selftest] [program arguments for run]
#   (nothing)  build only
#   run        build, then start the program (extra arguments are passed on)
#   selftest   build, then run selftest_linux.sh on the result: the scripted
#              checks (resize, minimize, input) on both graphics backends and on
#              each window backend that starts. One summary line; exit code 1 if
#              any run failed. A script the platform cannot run (minimize on
#              Wayland, for one) is a SKIP, named with its reason, never a pass.
#
# Build output goes to ~/build/hello_gui (HELLO_GUI_BUILD_DIR overrides it),
# never beside the sources and never under /mnt. The selftest's logs are in
# <build folder>/selftest-logs. Needs: g++ (C++17), cmake, ninja, pkg-config,
# libx11-dev, libgl-dev, libegl-dev, and for the Wayland backend libwayland-dev,
# wayland-protocols, libwayland-bin, libxkbcommon-dev (see
# ../../window/README.md, "Linux dependencies"). No GPU SDK: the Vulkan loader
# is opened at run time.
#
# Run it with "bash": the executable bit does not survive every checkout.
set -u

MODE="${1:-build}"
case "$MODE" in
    build|run|selftest) shift || true ;;
    *) echo "usage: bash build_linux.sh [run|selftest] [program arguments]"; exit 2 ;;
esac

SRC="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD="${HELLO_GUI_BUILD_DIR:-$HOME/build/hello_gui}"
case "$BUILD" in
    /mnt/*) echo "the build folder must not be under /mnt: $BUILD" >&2; exit 1 ;;
esac
mkdir -p "$BUILD" || exit 1

cmake -S "$SRC" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release || { echo "BUILD FAILED (cmake configure)"; exit 1; }
cmake --build "$BUILD" || { echo "BUILD FAILED"; exit 1; }
EXE="$BUILD/hello_gui"
echo "Built $EXE"

if [ "$MODE" = "build" ]; then
    exit 0
fi
if [ "$MODE" = "run" ]; then
    exec "$EXE" "$@"
fi
exec bash "$SRC/selftest_linux.sh" "$EXE" "$BUILD/selftest-logs"
