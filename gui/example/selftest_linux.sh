#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# The scripted checks of hello_gui on Linux: resize, minimize, input and scale on both
# graphics backends and on each window backend that starts (X11, and native
# Wayland where there is a Wayland session). Ends with one summary line and
# exits 1 if any run failed.
#
# A run passes with exit code 0, is a SKIP with exit code 77 (the program says
# which script it could not run, and why), and fails with anything else: a
# failed check (1), a crash (the shell reports a signal-killed child as 128
# plus the signal number), a timeout (124, or 137 when the child ignored SIGTERM and was
# killed ten seconds later by timeout -k), bad arguments (2). A SKIP is named
# in the summary and is never counted as a pass.
#
# Usage: bash selftest_linux.sh [path to hello_gui [log folder]]
#   build_linux.sh selftest runs this on the program it just built; the Flatpak
#   bundle installs it as hello_gui_selftest.
# The log of every run is <log folder>/<run name>.txt; the summary is also
# written to <log folder>/selftest-summary.txt. The default log folder is
# $HELLO_GUI_DIR, else $HOME/HelloGui, plus /selftest-logs.
#
# Run it with "bash": the executable bit does not survive every checkout.
set -u

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
EXE="${1:-$HERE/hello_gui}"
LOGS="${2:-${HELLO_GUI_DIR:-$HOME/HelloGui}/selftest-logs}"
if [ ! -x "$EXE" ]; then
    echo "selftest: no program at $EXE" >&2
    exit 2
fi
rm -rf "$LOGS"
mkdir -p "$LOGS" || exit 1
export HELLO_GUI_DIR="$LOGS"
SUMMARY="$LOGS/selftest-summary.txt"
: > "$SUMMARY"
TMO=120                      # a hung run must not hang the selftest; a timeout is a failure

PASSN=0; FAILN=0; SKIPN=0
PASSSKIPRUNS=0; SKIPPEDCHECKS=0   # passing runs that skipped some of their checks, and how many checks
SKIPS=""

note() {   # status name detail
    echo "$1 $2: $3" | tee -a "$SUMMARY"
    case "$1" in
        PASS) PASSN=$((PASSN + 1)) ;;
        FAIL) FAILN=$((FAILN + 1)) ;;
        SKIP) SKIPN=$((SKIPN + 1)); SKIPS="$SKIPS $2" ;;
    esac
}

describe_rc() {
    local rc="$1"
    if [ "$rc" = 124 ]; then echo "timed out after ${TMO} s"
    elif [ "$rc" -gt 128 ] 2>/dev/null; then echo "killed by signal $((rc - 128))"
    else echo "exit code $rc"
    fi
}

VKVAL="--validation"
VKNOTE="Vulkan validation active"

# run_case <window flag, may be empty> <name> <program arguments...>
run_case() {
    local winflag="$1" name="$2"; shift 2
    local out="$LOGS/$name.txt"
    timeout -k 10 "$TMO" "$EXE" $winflag "$@" > "$out" 2>&1 < /dev/null
    local rc=$?
    local sys
    sys="$(grep -o 'window system: [A-Za-z0-9]* backend' "$out" | head -n 1)"
    LAST_RC=$rc
    LAST_SYS="${sys:-no window system line}"
    if [ "$rc" = 3 ] && [ -n "$VKVAL" ] && [[ " $* " == *" --validation "* ]]; then
        return   # the validation layer is not installed: the caller tries again without it
    elif [ "$rc" = 0 ] && [ "$winflag" = "-wayland" ] && [[ "$LAST_SYS" != *Wayland* ]]; then
        # -wayland falls back to X11 when no compositor can be reached: that run proved nothing about Wayland.
        note SKIP "$name" "Wayland was requested and did not start ($LAST_SYS was used)"
    elif [ "$rc" = 0 ]; then
        local line
        line="$(grep -E 'script [a-z]+: ' "$out" | tail -n 1 | sed 's/^.*script /script /')"
        local nskip
        nskip="$(echo "$line" | sed -n 's/.*PASS with \([0-9]*\) check.*/\1/p')"
        if [ -n "$nskip" ]; then
            PASSSKIPRUNS=$((PASSSKIPRUNS + 1)); SKIPPEDCHECKS=$((SKIPPEDCHECKS + nskip))
        fi
        note PASS "$name" "${line:-ran}; $LAST_SYS"
    elif [ "$rc" = 77 ]; then
        note SKIP "$name" "$(grep -E 'script [a-z]+: SKIP' "$out" | tail -n 1 | sed 's/^.*script /script /'); $LAST_SYS"
    else
        note FAIL "$name" "$(describe_rc "$rc"); see $out"
    fi
}

for WIN in x11 wayland; do
    FLAG="-$WIN"
    if [ "$WIN" = wayland ] && [ -z "${WAYLAND_DISPLAY:-}" ]; then
        note SKIP "wayland" "no WAYLAND_DISPLAY: there is no Wayland session to try"
        continue
    fi
    if [ "$WIN" = x11 ] && [ -z "${DISPLAY:-}" ]; then
        note SKIP "x11" "no DISPLAY: there is no X server to try"
        continue
    fi
    for BACKEND in vk gl; do
        for SCRIPT in resize minimize input scale; do
            NAME="${WIN}_${BACKEND}_${SCRIPT}"
            if [ "$BACKEND" = vk ]; then
                run_case "$FLAG" "$NAME" --backend=vk $VKVAL --script="$SCRIPT"
                # Exactly 3: the validation layer is not installed. Say so once and run
                # the Vulkan scripts without it, as build.bat does. Anything else stays
                # what it was (a crash is a failure).
                if [ "$LAST_RC" = 3 ] && [ -n "$VKVAL" ]; then
                    VKVAL=""
                    VKNOTE="Vulkan validation SKIPPED: the layer is not installed"
                    echo "Vulkan validation skipped because the validation layer is not installed; running the Vulkan scripts without it." | tee -a "$SUMMARY"
                    run_case "$FLAG" "$NAME" --backend=vk --script="$SCRIPT"
                fi
            else
                run_case "$FLAG" "$NAME" --backend=gl --script="$SCRIPT"
            fi
        done
    done
done

echo | tee -a "$SUMMARY"
COUNTS="$PASSN passed ($PASSSKIPRUNS of them with skipped checks, $SKIPPEDCHECKS checks skipped), $SKIPN skipped, $FAILN failed"
if [ "$FAILN" = 0 ]; then
    echo "Selftest passed: $COUNTS (${VKNOTE})${SKIPS:+; skipped runs:$SKIPS, reasons above}." | tee -a "$SUMMARY"
    exit 0
fi
echo "SELFTEST FAILED: $COUNTS (${VKNOTE})${SKIPS:+; skipped runs:$SKIPS}." | tee -a "$SUMMARY"
exit 1
