#!/bin/sh
# SPDX-License-Identifier: MIT
# Builds and runs sprite_anim's tests with g++ (CXX names another compiler): -Wall -Wextra -Werror.
# Usage: sh build_and_run_linux.sh [c++17|c++20]
#   test_sprite_anim        : the module against the real sys_log
#   test_sprite_anim_nolog  : sprite_anim_manager.cpp under SPRITE_ANIM_NO_LOG,
#                             with no sys_log on the include path or in the link
# Output goes to a temporary folder, never beside the sources.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
cd "$here"

CXX="${CXX:-g++}"
STD="${1:-c++17}"
FLAGS="-pthread -std=$STD -O2 -Wall -Wextra -Werror -I.. -I../../math -I../../gui/third_party"
RC=0

echo "=== test_sprite_anim $STD (sys_log)"
mkdir -p "$out/log"
if "$CXX" $FLAGS -I../../sys_log -DSPRITE_ANIM_TEST_SYS_LOG test_sprite_anim.cpp \
    ../sprite_anim_manager.cpp ../../sys_log/sys_log.cpp -o "$out/log/test_sprite_anim"; then
    "$out/log/test_sprite_anim" "$out/log" || RC=1
else
    RC=1
fi

echo "=== test_sprite_anim_nolog $STD (SPRITE_ANIM_NO_LOG)"
mkdir -p "$out/nolog"
if "$CXX" $FLAGS -DSPRITE_ANIM_NO_LOG test_sprite_anim.cpp \
    ../sprite_anim_manager.cpp -o "$out/nolog/test_sprite_anim_nolog"; then
    "$out/nolog/test_sprite_anim_nolog" "$out/nolog" || RC=1
else
    RC=1
fi

exit $RC
