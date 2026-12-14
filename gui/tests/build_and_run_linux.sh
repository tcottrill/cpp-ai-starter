#!/bin/bash
# SPDX-License-Identifier: MIT
# Builds and runs the gui module's native tests with g++ on Linux, the
# counterpart of build_and_run.bat. Steps, each printed with its result; exit
# code 0 only if all pass:
#   1. check_standalone.py: no engine, OS or renderer include in the wrong
#      file, every include resolves under the include-path contract.
#   2. gen_gui_spirv.py --check: gui_spirv.h against a rebuild with
#      glslangValidator and glslc (SKIP when they are not installed).
#   3. run_suites.py (g++ mode): the same suite list the Windows script runs,
#      then the mutation / removal proofs, plus compile-only checks (object
#      files, never linked or run) of the OpenGL and Vulkan backends, the
#      Linux platform file and the input adapter.
#
# Usage: bash tests/build_and_run_linux.sh [c++17|c++20] [noproof]
# Needs: g++ (C++17), python3, the system OpenGL headers (GL/glcorearb.h) for
# the compile-only check of the GL backends, and a TrueType font: a DejaVu
# font is found with fc-match or in the usual folders, or set GUI_TEST_FONT to
# a .ttf file. No GPU and no window are used. Build output goes to ~/build/gui
# (GUI_BUILD_DIR overrides it), never beside the sources.
#
# Run it with "bash": the executable bit does not survive every checkout
# (a Windows drive mounted in WSL keeps none).
set -u

STD="c++17"
PROOF=""
for a in "$@"; do
    case "$a" in
        c++17|c++20) STD="$a" ;;
        noproof) PROOF="--no-proof" ;;
        *) echo "usage: bash tests/build_and_run_linux.sh [c++17|c++20] [noproof]"; exit 2 ;;
    esac
done

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$HERE" || exit 1

echo "===== check_standalone.py ====="
if ! python3 check_standalone.py; then
    echo "FAIL check_standalone"
    exit 1
fi

echo
echo "===== gen_gui_spirv.py --check ====="
python3 ../shaders/gen_gui_spirv.py --check
RC=$?
SHADER_SKIPPED=0
if [ "$RC" = 77 ]; then
    SHADER_SKIPPED=1
    echo "SKIP shader check: glslangValidator or glslc not found"
elif [ "$RC" != 0 ]; then
    echo "FAIL shader check: exit code $RC"
    exit 1
fi

echo
echo "===== native suites ($STD, g++) ====="
if ! python3 run_suites.py --gcc "$STD" $PROOF; then
    echo "SOME GUI TESTS FAILED"
    exit 1
fi
if [ "$SHADER_SKIPPED" = 1 ]; then
    echo "All gui tests passed (shader check skipped: no shader compiler found)."
else
    echo "All gui tests passed."
fi
exit 0
