#!/bin/sh
# Builds and runs every Linux-capable test and smoke program of the input
# library with g++. Run from anywhere, e.g. from WSL:
#   wsl -e sh /path/to/shared/input/tests/build_and_run_linux.sh
# Needs g++ and the Linux kernel headers (linux/input.h). Returns nonzero on any
# failure. Output goes to tests/build_linux (removed at the end).
# Optional argument: the C++ standard, default c++17.

STD="${1:-c++17}"
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
OUT="$HERE/build_linux"
mkdir -p "$OUT" || exit 1
cd "$ROOT" || exit 1

# shared\rawinput supplies sys_input.h; shared\stick_shape supplies stick_shape.h.
INC="-I. -Ilinux -I../rawinput -I../stick_shape -Itests"
FLAGS="-std=$STD -Wall -Wextra $INC"
FAILED=0

LIB_NEUTRAL="joy_log.cpp joy_shape_pass.cpp device_class.cpp pad_db.cpp pad_map.cpp ../stick_shape/stick_shape.cpp"
LIB_JOY="linux/evdev_device.cpp linux/evdev_joystick.cpp"
LIB_KBM="linux/evdev_input.cpp linux/evdev_keymap.cpp"

build() {
    name="$1"; shift
    echo "--- building $name"
    if ! g++ $FLAGS "$@" -o "$OUT/$name"; then
        echo "BUILD FAILED: $name"
        FAILED=1
        return 1
    fi
    return 0
}

run() {
    name="$1"
    [ -x "$OUT/$name" ] || return
    echo "--- running $name"
    "$OUT/$name" || { echo "RUN FAILED: $name"; FAILED=1; }
}

echo "=== Syntax check of every Linux source ==="
for f in $LIB_NEUTRAL $LIB_JOY $LIB_KBM; do
    g++ $FLAGS -fsyntax-only "$f" || { echo "SYNTAX CHECK FAILED: $f"; FAILED=1; }
done

echo "=== Building ==="
build test_device_class tests/test_device_class.cpp device_class.cpp
build test_joy_shape_pass tests/test_joy_shape_pass.cpp joy_shape_pass.cpp ../stick_shape/stick_shape.cpp
build pad_map_tests tests/pad_map_tests.cpp pad_map.cpp
build test_joy_log tests/test_joy_log.cpp joy_log.cpp
build joystick_smoke_linux tests/joystick_smoke.cpp $LIB_JOY $LIB_NEUTRAL
build linux_input_smoke tests/linux_input_smoke.cpp $LIB_KBM $LIB_JOY $LIB_NEUTRAL

echo "=== Running ==="
for t in test_device_class test_joy_shape_pass pad_map_tests test_joy_log joystick_smoke_linux linux_input_smoke; do
    run "$t"
done

rm -rf "$OUT"
if [ "$FAILED" = "0" ]; then echo "ALL PASSED"; else echo "FAILED"; fi
exit "$FAILED"
