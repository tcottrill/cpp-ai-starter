#!/usr/bin/env bash
# Builds window_fieldtest INSIDE org.freedesktop.Sdk//26.08 (so it links against
# the runtime's libraries) and packages it as dist/WindowFieldTest-x86_64.flatpak
# on the org.freedesktop.Platform 26.08 runtime, branch "testing".
#
# Run it with bash (files on /mnt/c are not executable):
#   bash tests/fieldtest/build-flatpak.sh
#
# Nothing is downloaded or bundled. If the SDK lacks something the build needs
# (wayland-scanner, wayland-protocols, xkbcommon, X11 or GL headers) the cmake
# step fails and says what; this script stops there.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
WINDOW="$(cd "$HERE/../.." && pwd)"          # .../shared/window
SHARED="$(cd "$WINDOW/.." && pwd)"           # .../shared  (window and native_window)
ID=io.github.tcottrill.WindowFieldTest
BRANCH=testing
RT=26.08
WORK="${FIELDTEST_FLATPAK_WORK:-$HOME/build/window_fieldtest_flatpak}"
OUT="$WINDOW/dist"

case "$WORK" in /mnt/*) echo "work dir must not be under /mnt: $WORK" >&2; exit 1;; esac
mkdir -p "$WORK" "$OUT"

# 1. Build in the SDK. The source tree is read-only; the work dir is writable.
rm -rf "$WORK/build"
flatpak run --filesystem="$SHARED":ro --filesystem="$WORK" --command=bash org.freedesktop.Sdk//$RT -c \
  "cmake -S '$WINDOW' -B '$WORK/build' -G Ninja -DCMAKE_BUILD_TYPE=Release -DSHARED_WINDOW_BUILD_TESTS=OFF -DSHARED_WINDOW_BUILD_FIELDTEST=ON && cmake --build '$WORK/build' --target window_fieldtest"
BIN="$WORK/build/window_fieldtest"
test -x "$BIN" || { echo "build did not produce $BIN" >&2; exit 1; }

# 2. Stage the application.
STAGE="$(mktemp -d "$WORK/stage-XXXXXX")"
flatpak build-init "$STAGE" "$ID" org.freedesktop.Sdk org.freedesktop.Platform $RT
install -Dm755 "$BIN" "$STAGE/files/bin/window_fieldtest"
install -Dm644 "$HERE/$ID.desktop" "$STAGE/files/share/applications/$ID.desktop"
install -Dm644 "$HERE/$ID.metainfo.xml" "$STAGE/files/share/metainfo/$ID.metainfo.xml"
install -Dm644 "$HERE/$ID.svg" "$STAGE/files/share/icons/hicolor/scalable/apps/$ID.svg"

# 3. Permissions. Plain x11 (not fallback-x11): the X11 backend must be reachable
# in a Wayland session for the -x11 run, and under gamescope. No network.
flatpak build-finish --command=window_fieldtest --share=ipc --socket=x11 --socket=wayland --device=dri \
  --filesystem=~/WindowFieldTest:create "$STAGE"

# 4. Export and bundle.
rm -rf "$WORK/repo"
flatpak build-export "$WORK/repo" "$STAGE" $BRANCH
flatpak build-bundle --runtime-repo=https://flathub.org/repo/flathub.flatpakrepo "$WORK/repo" "$OUT/WindowFieldTest-x86_64.flatpak.new" "$ID" $BRANCH
mv "$OUT/WindowFieldTest-x86_64.flatpak.new" "$OUT/WindowFieldTest-x86_64.flatpak"
(cd "$OUT" && sha256sum WindowFieldTest-x86_64.flatpak > WindowFieldTest-x86_64.flatpak.sha256)
echo "staged build kept at: $STAGE"
echo "Flatpak: $OUT/WindowFieldTest-x86_64.flatpak"
