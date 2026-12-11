#!/bin/bash
# SPDX-License-Identifier: MIT
# Builds and runs the vk_core tests on Linux, the counterpart of
# build_and_run.bat: the README example (compile only), cpu_tests (no GPU),
# the shader checks, headless_tests
# (GPU, no window; SKIP when there is no Vulkan 1.3 device) and every
# windowed smoke scenario (each in its own process) once per window backend
# (SHARED_WINDOW_BACKEND=x11, then =wayland), then headless_tests and every
# scenario again with --validation. Ends with one PASS/FAIL/SKIP line per run
# and a total; exit code 1 on any FAIL.
#
# Usage: bash tests/build_and_run_linux.sh [c++17|c++20] [novalidation]
# novalidation leaves out the validation half: validation changes timing and
# can hide frame races, so the plain runs are worth repeating alone.
# Build output goes to ~/build/vk_core (VK_CORE_BUILD_DIR overrides it), never
# beside the sources. The smoke test opens small windows for a moment each.
#
# Run it with "bash": the executable bit does not survive every checkout
# (a Windows drive mounted in WSL keeps none).
set -u

STD="c++17"
VALRUNS=("" "--validation")
for a in "$@"; do
    case "$a" in
        c++17|c++20) STD="$a" ;;
        novalidation) VALRUNS=("") ;;
        *) echo "usage: bash tests/build_and_run_linux.sh [c++17|c++20] [novalidation]"; exit 2 ;;
    esac
done

SRC="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD="${VK_CORE_BUILD_DIR:-$HOME/build/vk_core}"
mkdir -p "$BUILD" || exit 1
cmake -S "$SRC" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release -DVK_CORE_BUILD_TESTS=ON \
    -DVK_CORE_CXX_STANDARD="${STD#c++}" || exit 1
cmake --build "$BUILD" || exit 1

BIN="$BUILD"
SUMMARY="$BUILD/summary.txt"
OUT="$BUILD/last_run.txt"
: > "$SUMMARY"
# A hung test must not hang the run; a timeout is a FAIL.
TMO=180

# The line of $OUT that contains $1 (last one), or nothing.
last_line_with() { grep -F -- "$1" "$OUT" | tail -n 1; }

echo "without validation:" >> "$SUMMARY"

# The README's frame-loop example: compiled only (warnings are errors), never
# linked or run. A failure here means the README no longer matches vk_core.h.
if cmake --build "$BUILD" --target vk_core_readme_example > "$OUT" 2>&1; then
    echo "PASS readme_example: compiles" >> "$SUMMARY"
else
    cat "$OUT"
    echo "FAIL readme_example: does not compile cleanly (see above)" >> "$SUMMARY"
fi

# cpu_tests: microtest. PASS needs exit code 0 AND the final "N checks, 0
# failures" line: a crash before the summary must not read as a pass.
timeout "$TMO" "$BIN/vk_core_cpu_tests" > "$OUT" 2>&1
RC=$?
cat "$OUT"
DETAIL="$(last_line_with " checks, ")"
if [ "$RC" = 0 ] && echo "$DETAIL" | grep -Eq '^[0-9]+ checks, 0 failures$'; then
    echo "PASS cpu_tests: $DETAIL" >> "$SUMMARY"
else
    echo "FAIL cpu_tests: exit code $RC; ${DETAIL:-no summary line}" >> "$SUMMARY"
fi

# The scenario list comes from the program itself, so a new scenario is never
# left out of the run. A failing or empty --list is a FAIL of the run, and the
# smoke scenarios are then not run.
SCENARIOS="$(timeout "$TMO" "$BIN/vk_core_smoke" --list)"
RC=$?
if [ "$RC" != 0 ] || [ -z "$SCENARIOS" ]; then
    echo "FAIL smoke --list: exit code $RC, $(echo "$SCENARIOS" | wc -w) scenario(s); no smoke scenario was run" >> "$SUMMARY"
    SCENARIOS=""
fi

# The shader folders against their committed .spv.inc files. Exactly 77 =
# glslc not on PATH (a skip; the committed files are then not re-checked).
# Any other non-zero code is a failure, python3 missing (127) included.
for d in shaders tests/smoke_shaders; do
    (cd "$SRC" && python3 tools/compile_shaders.py "$d" --check)
    RC=$?
    if [ "$RC" = 0 ]; then
        echo "PASS shader check $d" >> "$SUMMARY"
    elif [ "$RC" = 77 ]; then
        echo "SKIP shader check $d: glslc not on PATH" >> "$SUMMARY"
    else
        echo "FAIL shader check $d: exit code $RC" >> "$SUMMARY"
    fi
done

# headless_tests and every smoke scenario per backend, first without
# validation, then with it. headless_tests prints a "SKIP: <reason>" line and
# exits 0 when there is no Vulkan 1.3 device, or 77 under --validation when
# the layer is not installed; otherwise its detail is the "N checks, M
# failures" line and, with --validation, its tally. smoke exits 0 PASS, 77
# SKIP (the layer missing under --validation included), anything else FAIL,
# and prints its own result line at column 0 (with the validation tally under
# --validation); that line goes into the summary with the backend after the
# verdict. A run with no result line (a crash) is a FAIL.
for V in "${VALRUNS[@]}"; do
    if [ -n "$V" ]; then
        echo "with validation:" >> "$SUMMARY"
        echo
        echo "with validation:"
    fi
    timeout "$TMO" "$BIN/vk_core_headless_tests" $V > "$OUT" 2>&1
    RC=$?
    cat "$OUT"
    ST="PASS"
    DETAIL="$(last_line_with " checks, ")"
    # PASS needs the final "N checks, 0 failures" line as well as exit 0.
    echo "$DETAIL" | grep -Eq '^[0-9]+ checks, 0 failures$' || ST="FAIL"
    [ -z "$DETAIL" ] && DETAIL="no summary line"
    VLINE="$(grep -E '^validation' "$OUT" | tail -n 1)"
    [ -n "$VLINE" ] && DETAIL="$DETAIL; $VLINE"
    SKIPLINE="$(grep -E '^SKIP:' "$OUT" | tail -n 1)"
    if [ -n "$SKIPLINE" ]; then
        ST="SKIP"
        DETAIL="$SKIPLINE"
    fi
    # A SKIP line goes with exit code 0 or 77; anything else is a FAIL.
    if [ "$RC" != 0 ] && ! { [ "$ST" = SKIP ] && [ "$RC" = 77 ]; }; then
        ST="FAIL"
        DETAIL="exit code $RC; $DETAIL"
    fi
    echo "$ST headless_tests${V:+ $V}: $DETAIL" >> "$SUMMARY"

    # With no Wayland compositor reachable (or a window module built without
    # Wayland) the window falls back to X11, and every scenario of the wayland
    # pass SKIPs with that reason (smoke_support.cpp, BackendAsRequested).
    for B in x11 wayland; do
        echo
        echo "smoke scenarios $B $V:"
        for S in $SCENARIOS; do
            SHARED_WINDOW_BACKEND="$B" timeout "$TMO" "$BIN/vk_core_smoke" "$S" $V > "$OUT" 2>&1
            RC=$?
            cat "$OUT"
            LINE="$(grep -E '^(PASS|FAIL|SKIP) ' "$OUT" | tail -n 1)"
            # The verdict must agree with the exit code: PASS only with 0,
            # SKIP only with 77. Anything else is a FAIL that keeps the line.
            if [ -z "$LINE" ]; then
                if [ "$RC" = 124 ]; then
                    LINE="FAIL $S: timed out after ${TMO} s"
                else
                    LINE="FAIL $S: no result line, exit code $RC"
                fi
            elif [ "${LINE:0:5}" = "PASS " ] && [ "$RC" != 0 ]; then
                LINE="FAIL $S: exit code $RC with a PASS line; $LINE"
            elif [ "${LINE:0:5}" = "SKIP " ] && [ "$RC" != 77 ]; then
                LINE="FAIL $S: exit code $RC with a SKIP line; $LINE"
            fi
            # "PASS clear" -> "PASS x11 clear": the backend names the run.
            echo "${LINE:0:5}$B ${LINE:5}" >> "$SUMMARY"
        done
    done
done

# The summary: every result line again, then the totals counted from it.
PASSN="$(grep -c '^PASS ' "$SUMMARY")"
FAILN="$(grep -c '^FAIL ' "$SUMMARY")"
SKIPN="$(grep -c '^SKIP ' "$SUMMARY")"
echo
echo "===== vk_core test summary ($STD, Linux) ====="
cat "$SUMMARY"
echo "total: $PASSN passed, $FAILN failed, $SKIPN skipped"
if [ "$FAILN" != 0 ]; then
    echo "SOME TESTS FAILED"
    exit 1
fi
echo "All vk_core tests passed."
exit 0
