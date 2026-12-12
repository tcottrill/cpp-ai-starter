#!/bin/sh
# Builds and runs the lr35902 tests with g++. Run from anywhere; output goes to a
# temporary folder, never beside the sources.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
cd "$here/.."

g++ -std=c++17 -O2 -Wall -Wextra -I. tests/lr35902_tests.cpp -o "$out/tests"
"$out/tests"

g++ -std=c++17 -O2 -Wall -Wextra -pthread -I. -I../sys_log tests/lr35902_log_build.cpp \
    cpu_lr35902.cpp ../sys_log/sys_log.cpp -o "$out/logbuild"
"$out/logbuild"
