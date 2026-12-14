#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compile the GUI module's Vulkan shaders into gui_spirv.h, beside this script.

  python gen_gui_spirv.py            compile and rewrite gui_spirv.h
  python gen_gui_spirv.py --check    exit 1 if gui_spirv.h differs from a rebuild

The six sources sit in this folder (ui_renderer_vk.*, ui_sprite_vk.*,
winfont_vk.*; winfont_vk.frag includes winfont_common.glsl). The header holds
each SPIR-V module as a uint32_t array (kGuiSpv_<name>) and its word count
(kGuiSpv_<name>_words). The Vulkan backends build their shader modules from
those arrays; no .spv file is read at run time.

The committed gui_spirv.h is the source of truth. SPIR-V bytes depend on the
compiler version, so a rebuild with another version of the same tool can
differ although no source changed. If --check fails after a tool update and no
shader source changed, keep the committed header. Regenerate only when a shader
source changes, and name the tool versions in the commit message.

Tools, and the versions --check was last run with (it passed: every array was
reproduced byte for byte):
  ui_renderer_vk.*, winfont_vk.*  glslangValidator -V   (Khronos glslang)
                                  glslang 16.6.0, Vulkan SDK 1.4.363.0
  ui_sprite_vk.*                  glslc                 (Google shaderc)
                                  shaderc v2026.4, Vulkan SDK 1.4.363.0
                                  (the shaderc v2023.8 build the engine used
                                  before this module existed gives the same
                                  bytes for these two shaders)
Lookup order for each tool: $GLSLANG_VALIDATOR or $GLSLC, $VULKAN_SDK, PATH,
then the generic SDK install folders. Exit codes: 0 ok, 1 --check found a
difference or a shader failed to compile, 77 a tool was not found (the test
script reports that as a SKIP).
"""
import glob
import os
import shutil
import struct
import subprocess
import sys
import tempfile

SHADER_DIR = os.path.dirname(os.path.abspath(__file__))
HEADER = os.path.join(SHADER_DIR, "gui_spirv.h")

# (array name, source file, compiler)
SHADERS = [
    ("ui_renderer_vert", "ui_renderer_vk.vert", "glslang"),
    ("ui_renderer_frag", "ui_renderer_vk.frag", "glslang"),
    ("ui_sprite_vert",   "ui_sprite_vk.vert",   "glslc"),
    ("ui_sprite_frag",   "ui_sprite_vk.frag",   "glslc"),
    ("winfont_vert",     "winfont_vk.vert",     "glslang"),
    ("winfont_frag",     "winfont_vk.frag",     "glslang"),
]


def find_tool(env_name, exe):
    p = os.environ.get(env_name)
    if p and os.path.isfile(p):
        return p
    sdk = os.environ.get("VULKAN_SDK")
    cands = []
    if sdk:
        cands.append(os.path.join(sdk, "Bin", exe + ".exe"))
        cands.append(os.path.join(sdk, "bin", exe))
    for c in cands:
        if os.path.isfile(c):
            return c
    w = shutil.which(exe)
    if w:
        return w
    for c in sorted(glob.glob("C:/VulkanSDK/*/Bin/" + exe + ".exe"), reverse=True):
        return c
    sys.stderr.write("gen_gui_spirv: cannot find " + exe + " (set " + env_name + ")\n")
    sys.exit(77)


def compile_shader(tool_kind, src, out):
    if tool_kind == "glslang":
        tool = find_tool("GLSLANG_VALIDATOR", "glslangValidator")
        cmd = [tool, "-V", src, "-o", out]
    else:
        tool = find_tool("GLSLC", "glslc")
        cmd = [tool, src, "-o", out]
    r = subprocess.run(cmd, cwd=SHADER_DIR, capture_output=True, text=True)
    if r.returncode != 0:
        sys.stderr.write(r.stdout + r.stderr)
        sys.exit("gen_gui_spirv: compile failed: " + os.path.basename(src))


def build_header():
    lines = [
        "// SPDX-License-Identifier: MIT",
        "// GENERATED FILE - do not edit.",
        "// Written by gen_gui_spirv.py (beside this file) from the GLSL sources in this folder.",
        "// Regenerate: python gen_gui_spirv.py   Verify: python gen_gui_spirv.py --check",
        "#pragma once",
        "#include <cstddef>",
        "#include <cstdint>",
        "",
    ]
    tmp = tempfile.mkdtemp(prefix="gui_spirv_")
    try:
        for name, srcname, kind in SHADERS:
            out = os.path.join(tmp, srcname + ".spv")
            compile_shader(kind, srcname, out)
            data = open(out, "rb").read()
            if len(data) % 4 or len(data) < 20:
                sys.exit("gen_gui_spirv: bad SPIR-V size for " + srcname)
            words = struct.unpack("<%dI" % (len(data) // 4), data)
            if words[0] != 0x07230203:
                sys.exit("gen_gui_spirv: bad SPIR-V magic for " + srcname)
            lines.append("// " + srcname)
            lines.append("inline constexpr uint32_t kGuiSpv_%s[] = {" % name)
            for i in range(0, len(words), 8):
                lines.append("    " + ", ".join("0x%08x" % w for w in words[i:i + 8]) + ",")
            lines.append("};")
            lines.append("inline constexpr size_t kGuiSpv_%s_words = %d;" % (name, len(words)))
            lines.append("")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    return "\n".join(lines).encode("ascii")


def main():
    check = "--check" in sys.argv[1:]
    new = build_header()
    if check:
        try:
            cur = open(HEADER, "rb").read()
        except OSError:
            cur = b""
        if cur.replace(b"\r\n", b"\n") != new:
            print("gui_spirv.h differs from a rebuild with the tools found here.")
            print("The committed header is the source of truth; see this script's header.")
            return 1
        print("gui_spirv.h is up to date")
        return 0
    with open(HEADER, "wb") as f:
        f.write(new)
    print("wrote gui_spirv.h")
    return 0


if __name__ == "__main__":
    sys.exit(main())
