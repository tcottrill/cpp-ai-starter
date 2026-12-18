#!/bin/sh
# SPDX-License-Identifier: MIT
# Builds and runs the texture module's tests with g++ (or CXX=clang++). The
# module's own files are built with -Wall -Wextra -Werror; the modules beside it
# (png_loader, jpeg_loader, webp_loader, zip_reader, vk_core) from their folders.
#
#   texture_tests      no GPU: decoding, files, zip entries, inventory
#   texture.cpp        again with TEXTURE_NO_JPEG and TEXTURE_NO_WEBP (compile only)
#   texture_vk_tests   headless Vulkan through vk_core (SKIP without a Vulkan 1.3 device)
#   texture_gl.cpp     compile only, against the system's GL/glcorearb.h (SKIP without it).
#                      It is run on a GPU by the Windows script only.
#
# Usage: sh build_and_run_linux.sh [c++17|c++20]
# Build output goes to ~/build/shared_texture (TEXTURE_BUILD_DIR overrides it),
# never beside the sources.
set -e
cd "$(dirname "$0")"
STD="${1:-c++17}"
CXX="${CXX:-g++}"
R=../..
VKC=$R/vk_core
OUT="${TEXTURE_BUILD_DIR:-$HOME/build/shared_texture}"
mkdir -p "$OUT/dep" "$OUT/vkdep"

INC="-I.. -I$R/png_loader -I$R/jpeg_loader -I$R/webp_loader -I$R/zip_reader -I$R/sys_log"
VKINC="-I$VKC -I$VKC/third_party -I$R/window"
MOD="$CXX -std=$STD -O2 -pthread -Wall -Wextra -Werror"
DEP="$CXX -std=$STD -O2 -pthread -w -c"
RC=0

echo "=== building the modules beside this one"
for f in png_loader/png_loader jpeg_loader/jpeg_loader webp_loader/webp_loader zip_reader/zip_reader; do
    $DEP $INC "$R/$f.cpp" -o "$OUT/dep/$(basename "$f").o"
done
for f in vk_loader vk_device vk_swapchain vk_frame vk_screen_pass vk_memory vk_upload vk_texture vk_pipeline vk_frame_alloc vk_hdr; do
    $DEP $VKINC "$VKC/$f.cpp" -o "$OUT/vkdep/$f.o"
done

echo "=== texture_tests"
if $MOD $INC texture_tests.cpp ../texture.cpp "$OUT"/dep/*.o -o "$OUT/texture_tests"; then
    "$OUT/texture_tests" "$R/jpeg_loader/tests/data" "$R/webp_loader/tests/data" || RC=1
else
    RC=1
fi

echo "=== texture.cpp without the JPEG and WebP decoders"
if $MOD $INC -DTEXTURE_NO_JPEG -DTEXTURE_NO_WEBP -c ../texture.cpp -o "$OUT/texture_nodec.o"; then
    echo "compiles"
else
    RC=1
fi

echo "=== texture_vk_tests"
# vk_core's headers keep { sType } initialisers on purpose; that one warning is off, as in vk_core's own build.
if $MOD -Wno-missing-field-initializers $INC $VKINC texture_vk_tests.cpp ../texture.cpp ../texture_vk.cpp \
        "$OUT"/dep/*.o "$OUT"/vkdep/*.o -ldl -o "$OUT/texture_vk_tests"; then
    "$OUT/texture_vk_tests" || RC=1
else
    RC=1
fi

echo "=== texture_gl.cpp (compile only)"
if printf '#include <GL/glcorearb.h>\n' | $CXX -x c++ -fsyntax-only - 2>/dev/null; then
    if $MOD $INC -Igl_system -c ../texture_gl.cpp -o "$OUT/texture_gl.o"; then
        echo "compiles"
    else
        RC=1
    fi
else
    echo "SKIP: GL/glcorearb.h not found"
fi

if [ "$RC" = 0 ]; then echo "ALL PASSED"; else echo "FAILED"; fi
exit $RC
