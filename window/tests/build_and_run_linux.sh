#!/bin/bash
# Configures, builds and tests the Linux half of the window module.
# Build output goes to ~/build/shared_window, never beside the sources.
# Usage: bash tests/build_and_run_linux.sh [extra cmake args]
set -euo pipefail
SRC="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD="${SHARED_WINDOW_BUILD_DIR:-$HOME/build/shared_window}"
mkdir -p "$BUILD"
cmake -S "$SRC" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release "$@"
cmake --build "$BUILD"
cd "$BUILD"
ctest --output-on-failure
