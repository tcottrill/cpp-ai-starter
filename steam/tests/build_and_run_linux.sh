#!/bin/sh
# SPDX-License-Identifier: MIT
# Builds and runs the steam module tests with g++. No Steamworks SDK and no
# Steam client are needed. Run from anywhere; output goes to a temporary
# folder, never beside the sources.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
cd "$here/.."

g++ -std=c++17 -O2 -Wall -Wextra -I. -Itests tests/steam_null_tests.cpp steam.cpp \
    steam_driver_null.cpp -o "$out/null_tests"
"$out/null_tests"

g++ -std=c++17 -O2 -Wall -Wextra -I. -Itests tests/steam_logic_tests.cpp steam.cpp \
    -o "$out/logic_tests"
"$out/logic_tests"

echo "SKIP: real backend (phase 2, needs STEAMWORKS_SDK_DIR)"
