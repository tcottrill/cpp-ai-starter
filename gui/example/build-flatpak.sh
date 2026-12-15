#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Builds hello_gui INSIDE org.freedesktop.Sdk//26.08 (so it links against the
# runtime's libraries) and packages it as dist/HelloGui-x86_64.flatpak on the
# org.freedesktop.Platform 26.08 runtime, branch "testing". The bundle carries
# the program, the atlas, the skins folder, a script that runs the scripted checks
# (hello_gui_selftest), the desktop file, the metainfo and the icon.
#
# Run it with bash (files on /mnt/c are not executable):
#   bash build-flatpak.sh
#
# Nothing is downloaded or bundled from outside this repository. If the SDK
# lacks something the build needs (wayland-scanner, wayland-protocols,
# xkbcommon, X11 or GL headers) the cmake step fails and says what; this script
# stops there. The build folder is under the home directory (HELLO_GUI_FLATPAK_WORK
# overrides it), never under /mnt. dist/ is git-ignored: the bundle is not committed.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"          # .../shared/gui/example
SHARED="$(cd "$HERE/../.." && pwd)"                            # .../shared (gui, window, vk_core, ...)
META="$HERE/flatpak"
ID=io.github.tcottrill.HelloGui
BRANCH=testing
RT=26.08
WORK="${HELLO_GUI_FLATPAK_WORK:-$HOME/build/hello_gui_flatpak}"
OUT="$HERE/dist"

case "$WORK" in /mnt/*) echo "work dir must not be under /mnt: $WORK" >&2; exit 1;; esac
mkdir -p "$WORK" "$OUT"

# 1. Build in the SDK. The source tree is read-only; the work dir is writable.
rm -rf "$WORK/build"
flatpak run --filesystem="$SHARED":ro --filesystem="$WORK" --command=bash org.freedesktop.Sdk//$RT -c \
  "cmake -S '$HERE' -B '$WORK/build' -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build '$WORK/build' --target hello_gui"
BIN="$WORK/build/hello_gui"
test -x "$BIN" || { echo "build did not produce $BIN" >&2; exit 1; }

# 2. Stage the application.
STAGE="$(mktemp -d "$WORK/stage-XXXXXX")"
flatpak build-init "$STAGE" "$ID" org.freedesktop.Sdk org.freedesktop.Platform $RT
install -Dm755 "$BIN" "$STAGE/files/bin/hello_gui"
install -Dm755 "$HERE/selftest_linux.sh" "$STAGE/files/bin/hello_gui_selftest"
install -Dm644 "$HERE/hello_atlas.png" "$STAGE/files/share/hello_gui/hello_atlas.png"
install -Dm644 "$HERE/hello_atlas.json" "$STAGE/files/share/hello_gui/hello_atlas.json"
# The skins folder goes beside the atlas (the skin files name it as ../hello_atlas.png).
for skin in "$HERE"/skins/*.skin.json; do
  install -Dm644 "$skin" "$STAGE/files/share/hello_gui/skins/$(basename "$skin")"
done
install -Dm644 "$META/$ID.desktop" "$STAGE/files/share/applications/$ID.desktop"
install -Dm644 "$META/$ID.metainfo.xml" "$STAGE/files/share/metainfo/$ID.metainfo.xml"
install -Dm644 "$META/$ID.svg" "$STAGE/files/share/icons/hicolor/scalable/apps/$ID.svg"

# 3. Permissions. Plain x11 (not fallback-x11): the X11 backend must be reachable
# in a Wayland session for the -x11 run, and under gamescope. No network. The log,
# the screenshots and the self-test logs go to ~/HelloGui.
flatpak build-finish --command=hello_gui --share=ipc --socket=x11 --socket=wayland --device=dri \
  --filesystem=~/HelloGui:create "$STAGE"

# 4. Export and bundle.
rm -rf "$WORK/repo"
flatpak build-export "$WORK/repo" "$STAGE" $BRANCH
flatpak build-bundle --runtime-repo=https://flathub.org/repo/flathub.flatpakrepo "$WORK/repo" "$OUT/HelloGui-x86_64.flatpak.new" "$ID" $BRANCH
mv "$OUT/HelloGui-x86_64.flatpak.new" "$OUT/HelloGui-x86_64.flatpak"
(cd "$OUT" && sha256sum HelloGui-x86_64.flatpak > HelloGui-x86_64.flatpak.sha256)
echo "staged build kept at: $STAGE"
echo "Flatpak: $OUT/HelloGui-x86_64.flatpak"
