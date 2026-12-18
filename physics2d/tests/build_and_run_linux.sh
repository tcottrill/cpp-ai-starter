#!/bin/sh
# SPDX-License-Identifier: MIT
# Builds and runs physics2d's tests with g++ (or CXX=clang++): -Wall -Wextra -Werror,
# strict floating point (-ffp-contract=off, no fast maths).
# Then, on a CPU with FMA, runs them again built with -mfma (results must not change),
# checks that a build allowed to fuse multiply-add is caught, and checks that
# fast-maths and x87 builds are refused at compile time.
# Usage: sh build_and_run_linux.sh [test_name]   (default: every test_*.cpp in this folder)
set -e
cd "$(dirname "$0")"
CXX="${CXX:-g++}"
FLAGS="-pthread -std=c++17 -O2 -Wall -Wextra -Werror -ffp-contract=off -I.. -I../../math"
mkdir -p build/linux

if [ -n "$1" ]; then
    TESTS="$1"
else
    TESTS=$(for f in test_*.cpp; do basename "$f" .cpp; done)
fi

RC=0

# $1 = suffix for the binaries, $2 = extra flags
run_tests() {
    for t in $TESTS; do
        echo "=== $t$1"
        if "$CXX" $FLAGS $2 "$t.cpp" ../*.cpp -o "build/linux/$t$1"; then
            "./build/linux/$t$1" || RC=1
        else
            RC=1
        fi
    done
}

# $1 = flags, $2 = source file; the compile must fail
expect_refused() {
    if "$CXX" -std=c++17 -I.. -I../../math $1 -c "$2" -o build/linux/refused.o 2>/dev/null; then
        echo "FAIL: $2 compiled with $1; it must be refused"
        RC=1
    else
        echo "refused as required: $2 with $1"
    fi
}

run_tests "" ""

if grep -qw fma /proc/cpuinfo 2>/dev/null; then
    # The CPU can fuse: -ffp-contract=off must still give the stored results.
    run_tests "_fma" "-mfma"

    # Allowed to fuse, the contraction check must notice.
    echo "=== contraction detection"
    if "$CXX" $FLAGS -mfma -ffp-contract=fast test_det.cpp ../*.cpp -o build/linux/test_det_contract \
        && ./build/linux/test_det_contract >/dev/null; then
        echo "FAIL: a build that fuses multiply-add passed test_det"
        RC=1
    else
        echo "fused multiply-add detected as required"
    fi
else
    echo "(no FMA on this CPU: fused multiply-add checks skipped)"
fi

echo "=== strict floating-point guard"
for src in ../det.cpp ../collision2d.cpp guard_probe.cpp; do
    expect_refused "-ffast-math" "$src"
    expect_refused "-mfpmath=387" "$src"
done

exit $RC
