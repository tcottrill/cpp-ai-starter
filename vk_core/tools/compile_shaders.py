#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compiles every .vert and .frag in a folder to a C array include.

    python tools/compile_shaders.py <dir> [--check] [--glslc PATH]

For each <name>.<stage> in <dir> it runs glslc and writes <name>_<stage>.spv.inc
beside it, holding `static const uint32_t <name>_<stage>_spv[] = {...};`.
The .spv.inc files are committed, so nobody needs glslc to build; this script
is only for regenerating them after a shader changes.

--check   compile and compare with the committed files; write nothing.
          Exit 1 when any file differs or is missing.
--glslc   the glslc executable to use. Without it glslc is looked up on PATH.

Exit codes: 0 done (or all equal), 1 a difference or a compile error,
2 bad arguments, 77 glslc not found (a SKIP for test scripts).
Standard library only.
"""
import argparse
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

STAGES = (".vert", ".frag")
WORDS_PER_LINE = 8


def find_glslc(explicit):
    if explicit:
        return explicit if Path(explicit).is_file() else None
    return shutil.which("glslc")


def array_name(src):
    # test_trivial.vert -> test_trivial_vert_spv
    base = f"{src.stem}_{src.suffix[1:]}_spv"
    return re.sub(r"[^A-Za-z0-9_]", "_", base)


def render(src, words):
    lines = [
        "// SPDX-License-Identifier: MIT",
        f"// Generated from {src.name} with glslc (SPIR-V, {len(words)} words). Do not edit.",
        f"static const uint32_t {array_name(src)}[] = {{",
    ]
    for i in range(0, len(words), WORDS_PER_LINE):
        chunk = words[i:i + WORDS_PER_LINE]
        lines.append("    " + " ".join(f"0x{w:08x}," for w in chunk))
    lines.append("};")
    return "\n".join(lines) + "\n"


def compile_one(glslc, src):
    """SPIR-V words of one shader, or None after printing glslc's error."""
    fd, tmp = tempfile.mkstemp(suffix=".spv")
    os.close(fd)
    try:
        r = subprocess.run([glslc, str(src), "-o", tmp], capture_output=True, text=True)
        if r.returncode != 0:
            sys.stdout.write(f"FAIL: glslc {src.name}\n{r.stdout}{r.stderr}")
            return None
        data = Path(tmp).read_bytes()
    finally:
        try:
            os.remove(tmp)
        except OSError:
            pass
    if len(data) % 4 != 0 or len(data) < 20:
        print(f"FAIL: {src.name}: glslc output is not a SPIR-V module")
        return None
    return list(struct.unpack(f"<{len(data) // 4}I", data))


def main():
    ap = argparse.ArgumentParser(description="GLSL -> .spv.inc (C arrays)")
    ap.add_argument("dir")
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--glslc")
    args = ap.parse_args()

    folder = Path(args.dir)
    if not folder.is_dir():
        print(f"error: {folder} is not a folder")
        return 2
    glslc = find_glslc(args.glslc)
    if not glslc:
        print("SKIP: glslc not found (put it on PATH or pass --glslc PATH)")
        return 77

    sources = sorted(p for p in folder.iterdir() if p.is_file() and p.suffix in STAGES)
    status = 0
    for src in sources:
        words = compile_one(glslc, src)
        if words is None:
            status = 1
            continue
        text = render(src, words)
        out = src.with_name(f"{src.stem}_{src.suffix[1:]}.spv.inc")
        old = out.read_bytes().decode("utf-8") if out.is_file() else None
        if args.check:
            if old != text:
                print(f"DIFFERS: {out.name}" if old is not None else f"MISSING: {out.name}")
                status = 1
        elif old != text:
            out.write_bytes(text.encode("utf-8"))   # bytes: LF on every OS
            print(f"wrote {out.name} ({len(words)} words)")
    if args.check and status == 0:
        print(f"{len(sources)} shader includes match")
    return status


if __name__ == "__main__":
    sys.exit(main())
