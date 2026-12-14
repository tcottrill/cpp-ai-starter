#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Seam check: every #include in the gui module's own files must be allowed.

    python check_standalone.py          exit 1 if any violation
    python check_standalone.py --list   print violations, exit 0

Output lines are `file:line: header`. Scanned: core/, font/, backends/ (*.h,
*.cpp) and shaders/*.h. An include is allowed when it is

  - a C++ standard header or a C standard header,
  - a file of the module itself (by bare name, or shaders/gui_spirv.h),
  - a header of a sibling module the README lists (math, sys_log, utf8conv) or
    one of the two third-party files (json.hpp, stb_truetype.h),
  - an OS, Vulkan, GL or input-module header, but only in the files that are
    meant to use it (SCOPED below).

The two copies of winfont_common.glsl (font/ and shaders/) must be identical.
Every quoted include must also resolve under the include-path contract in
README.md (the module folders plus the sibling modules), except
gui_gl_loader.h, which the host provides. Standard library only.
"""
from pathlib import Path
import fnmatch
import re
import sys

MODULE = Path(__file__).resolve().parents[1]
SHARED = MODULE.parent

GUI_GLOBS = ['core/*.h', 'core/*.cpp', 'font/*.h', 'font/*.cpp',
             'backends/*.h', 'backends/*.cpp', 'shaders/*.h']

# The include-path contract (README.md "Include paths"), as folders.
CONTRACT_DIRS = [MODULE, MODULE / 'core', MODULE / 'font', MODULE / 'backends',
                 MODULE / 'third_party', SHARED / 'math', SHARED / 'sys_log',
                 SHARED / 'utf8conv', SHARED / 'png_loader', SHARED / 'vk_core', SHARED / 'vk_core' / 'third_party',
                 SHARED / 'vk_pipeline_variants', SHARED / 'input']
HOST_PROVIDED = {'gui_gl_loader.h'}

STD_C = {
    'assert.h', 'ctype.h', 'errno.h', 'float.h', 'inttypes.h', 'limits.h', 'locale.h', 'math.h',
    'setjmp.h', 'signal.h', 'stdarg.h', 'stdbool.h', 'stddef.h', 'stdint.h', 'stdio.h',
    'stdlib.h', 'string.h', 'time.h', 'wchar.h', 'wctype.h', 'complex.h', 'fenv.h',
    'iso646.h', 'stdalign.h', 'stdatomic.h', 'stdnoreturn.h', 'tgmath.h', 'threads.h', 'uchar.h',
}
ALWAYS = {'rect2d.h', 'MathUtils.h', 'color_srgb.h', 'sys_log.h', 'json.hpp', 'stb_truetype.h',
          'utf8conv.h', 'shaders/gui_spirv.h'}
# header -> filename patterns it may appear in
SCOPED = {
    'vk_core.h': ['*_vk.*'], 'vk_frame_alloc.h': ['*_vk.*'], 'vk_pipeline_variants.h': ['*_vk.*'],
    'gui_gl_loader.h': ['*_gl.*'],
    'input_mapper.h': ['ui_input_mapper_adapter.*'],
    'png_loader.h': ['ui_texture_*'],
    'Windows.h': ['ui_platform_win32.*', 'atomic_file.cpp', 'sys_dir.cpp'],
    'fcntl.h': ['atomic_file.cpp'], 'unistd.h': ['atomic_file.cpp'],
}
INCLUDE = re.compile(r'^\s*#\s*include\s*([<"])([^>"]+)[>"]')


def gui_files():
    found = {}
    for pattern in GUI_GLOBS:
        for path in MODULE.glob(pattern):
            found[path.relative_to(MODULE).as_posix()] = path
    return dict(sorted(found.items()))


def allowed(header, bracket, rel, names, rels):
    norm = header.replace('\\', '/')
    while norm.startswith('../'):
        norm = norm[3:]
    base = norm.rsplit('/', 1)[-1]
    if '/' not in norm and '.' not in norm:
        return True                      # <vector>, <string> ...
    if norm in STD_C:
        return True
    if bracket == '<' and norm.startswith('sys/'):
        return False
    if norm in rels or (('/' not in norm) and base in names):
        return True                      # inside the module
    if norm in ALWAYS:
        return True
    name = rel.rsplit('/', 1)[-1]
    if norm in SCOPED:
        return any(fnmatch.fnmatch(name, p) for p in SCOPED[norm])
    return False


def resolves(header, path):
    """True when a quoted include is found beside the file or in a contract folder."""
    if header in HOST_PROVIDED:
        return True
    candidates = [path.parent] + CONTRACT_DIRS
    return any((d / header).is_file() for d in candidates)


def violations():
    files = gui_files()
    rels = set(files)
    names = {r.rsplit('/', 1)[-1] for r in files}
    out = []
    for rel, path in files.items():
        text = path.read_text(encoding='utf-8', errors='replace')
        for number, line in enumerate(text.splitlines(), 1):
            m = INCLUDE.match(line)
            if not m:
                continue
            bracket, header = m.group(1), m.group(2)
            if not allowed(header, bracket, rel, names, rels):
                out.append((rel, number, header))
            elif bracket == '"' and not resolves(header, path):
                out.append((rel, number, header + '  (does not resolve under the include-path contract)'))
    return out


# Files that exist twice in the module and must stay identical.
TWINS = [('font/winfont_common.glsl', 'shaders/winfont_common.glsl')]


def twin_differences():
    out = []
    for a, b in TWINS:
        if (MODULE / a).read_bytes() != (MODULE / b).read_bytes():
            out.append((a, 0, f'differs from {b}; the two copies must stay identical'))
    return out


def main():
    found = violations() + twin_differences()
    for rel, number, header in found:
        print(f'{rel}:{number}: {header}')
    print(f'{len(found)} violation(s) in {len(gui_files())} gui files')
    return 0 if '--list' in sys.argv or not found else 1


if __name__ == '__main__':
    sys.exit(main())
