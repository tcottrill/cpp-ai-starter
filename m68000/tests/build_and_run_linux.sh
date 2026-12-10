#!/bin/sh
# Builds and runs the m68000 tests with g++. Run from anywhere; output goes to a
# temporary folder, never beside the sources.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
cd "$here/.."

g++ -std=c++17 -O2 -Wall -Wextra -I. tests/m68000_timing_tests.cpp -o "$out/timing"
"$out/timing"

g++ -std=c++17 -O2 -Wall -Wextra -pthread -I. -I../sys_log tests/m68000_log_build.cpp \
    cpu_m68000.cpp ../sys_log/sys_log.cpp -o "$out/logbuild"
"$out/logbuild"
