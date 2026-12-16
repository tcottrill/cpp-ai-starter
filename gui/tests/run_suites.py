#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Builds and runs the gui module's native test suites with MSVC or g++.

    python run_suites.py [c++17|c++20] [--no-proof] [--only=a,b] [--list] [--msvc|--gcc]

Normally started by build_and_run.bat (MSVC; it puts cl.exe on PATH with
vcvars64) or by build_and_run_linux.sh (g++). The compiler is g++ on every
system except Windows, or when --gcc is given; --msvc forces MSVC. The suite
list below is the one list both compilers use.
Every suite is built from the module sources and the sibling modules in this
repository only; output goes to build\\<suite>\\ beside this script (g++: the
folder GUI_BUILD_DIR, default ~/build/gui, never beside the sources). A suite
passes when its program exits 0. After the plain runs, the mutation / removal
proofs run unless --no-proof: each one disables one behaviour in a copy of one
source and requires the named assertion to fail. Exit code 0 only when every
suite and every proof passed. With g++ the GPU backends and the Linux platform
file are also compiled (compile only, see compile_checks).

Suites needing a TrueType font use arial.ttf from the Windows font folder (g++:
a DejaVu font found at run time), or the file named by the environment
variable GUI_TEST_FONT.
"""
import concurrent.futures
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
MODULE = HERE.parent
SHARED = MODULE.parent

STD = 'c++17'
for _a in sys.argv[1:]:
    if _a in ('c++14', 'c++17', 'c++20', 'c++latest'):
        STD = _a
NO_PROOF = '--no-proof' in sys.argv
ONLY = next((a.split('=', 1)[1].split(',') for a in sys.argv if a.startswith('--only=')), None)
GCC = ('--gcc' in sys.argv) or (not sys.platform.startswith('win') and '--msvc' not in sys.argv)
EXE = '' if GCC else '.exe'
OBJ = '.o' if GCC else '.obj'
BUILD = Path(os.environ.get('GUI_BUILD_DIR') or (Path.home() / 'build' / 'gui')) if GCC else HERE / 'build'

# g++ finds a TrueType font like this when GUI_TEST_FONT is not set: fc-match
# for DejaVu Sans, else the first of these that exists.
GCC_FONT_PATHS = ['/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf',
                  '/usr/share/fonts/TTF/DejaVuSans.ttf',
                  '/usr/share/fonts/dejavu/DejaVuSans.ttf',
                  '/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf',
                  '/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf']


def font_path():
    env = os.environ.get('GUI_TEST_FONT')
    if env:
        return env
    if GCC:
        if shutil.which('fc-match'):
            r = subprocess.run(['fc-match', '-f', '%{file}', 'DejaVu Sans:fontformat=TrueType'], capture_output=True,
                               text=True, errors='replace')
            found = r.stdout.strip()
            if r.returncode == 0 and found.lower().endswith('.ttf') and Path(found).is_file():
                return found
        return next((p for p in GCC_FONT_PATHS if Path(p).is_file()), GCC_FONT_PATHS[0])
    windir = os.environ.get('WINDIR') or os.environ.get('SystemRoot') or ''
    return str(Path(windir) / 'Fonts' / 'arial.ttf')


FONT = font_path()

# The include-path contract (README.md) plus what the tests themselves use:
# joystick.h and input_mapper.h (input), window_keys.h (window), vk_present_policy.h
# (vk_core), zip_reader.h (png_loader.cpp needs it) and the test fixtures.
CONTRACT = ['MODULE', 'MODULE/core', 'MODULE/font', 'MODULE/backends', 'MODULE/third_party',
            'math', 'sys_log', 'utf8conv', 'png_loader', 'vk_core', 'vk_core/third_party', 'vk_pipeline_variants']
TEST_ONLY = ['input', 'inifile', 'window', 'zip_reader', 'MODULE/tests/fixtures']


def inc_dirs(names):
    out = []
    for n in names:
        out.append(MODULE / n[len('MODULE/'):] if n.startswith('MODULE/') else
                   (MODULE if n == 'MODULE' else SHARED / n))
    return out


DEFAULT_INCLUDES = inc_dirs(CONTRACT + TEST_ONLY)
CORE_ONLY_INCLUDES = inc_dirs(['MODULE/core'])

LOG = 'sys_log/sys_log.cpp'
INI = 'inifile/iniFile.cpp'
MAPPER = ['input/input_mapper.cpp', 'input/input_names.cpp']
ADAPTER = 'gui/backends/ui_input_mapper_adapter.cpp'


def core(*names):
    return ['gui/core/' + n for n in names]


def T(name):
    return 'gui/tests/' + name


CONTEXT_SOURCES = core('ui_context.cpp', 'ui_inspector.cpp', 'ui_context_widgets.cpp', 'ui_context_windows.cpp',
                       'atomic_file.cpp', 'ui_draw_order.cpp', 'ui_text_input_events.cpp', 'ui_element.cpp',
                       'ui_platform.cpp', 'ui_tooltip.cpp', 'ui_context_core_widgets.cpp') + MAPPER + [INI, LOG]

DOC_MODEL = core('ui_document.cpp', 'ui_document_style.cpp', 'ui_theme_fields.cpp', 'atomic_file.cpp')
DOC_HISTORY = DOC_MODEL + core('ui_document_history.cpp')

# name -> description of one suite. keys:
#   sources  files relative to the shared repository root (the first is the test)
#   args     program arguments ('FONT' is replaced by the font path, 'FIXTURES' by the fixture folder,
#            'README' by the path of gui/README.md)
#   libs     libraries to link (default user32.lib)
#   warn     extra cl flags
#   includes include folders (default DEFAULT_INCLUDES)
#   proof    name of the proof function to run after the plain run
SUITES = {
    'action_nav': dict(
        sources=[T('ui_action_nav_test.cpp')] + core('ui_context.cpp', 'ui_inspector.cpp', 'ui_context_widgets.cpp',
            'ui_context_windows.cpp', 'atomic_file.cpp', 'ui_draw_order.cpp', 'ui_text_input_events.cpp',
            'ui_element.cpp', 'ui_focus_group.cpp') + MAPPER + [INI, LOG] +
            core('ui_platform.cpp', 'ui_tooltip.cpp', 'ui_context_core_widgets.cpp') + [ADAPTER],
        args=['FONT']),
    'atlas': dict(
        sources=[T('ui_atlas_cache_test.cpp')] + core('ui_atlas_cache.cpp') + [LOG], libs=[]),
    'behavior': dict(
        sources=[T('ui_behavior_test.cpp')] + core('ui_element.cpp', 'ui_text_input_events.cpp', 'ui_button.cpp',
            'ui_checkbox.cpp', 'ui_slider.cpp', 'ui_focus_group.cpp', 'ui_scroll_box.cpp', 'ui_box.cpp',
            'confirm_dialog.cpp', 'ui_retained_host.cpp', 'screen_theme.cpp') + MAPPER + [LOG, INI] +
            core('ui_platform.cpp') + [ADAPTER]),
    'context': dict(
        sources=[T('ui_context_test.cpp'), T('ui_context_widgets_test.cpp')] + CONTEXT_SOURCES + [ADAPTER],
        args=['FONT'], proof='proof_context'),
    'core_widgets': dict(
        sources=[T('ui_context_core_widgets_test.cpp')] + core('ui_context.cpp', 'ui_inspector.cpp',
            'ui_context_widgets.cpp', 'ui_context_windows.cpp', 'atomic_file.cpp', 'ui_draw_order.cpp',
            'ui_tooltip.cpp', 'ui_text_input_events.cpp', 'ui_element.cpp') + MAPPER + [INI, LOG] +
            core('ui_context_core_widgets.cpp', 'ui_platform.cpp'),
        args=['FONT'], proof='proof_core_widgets'),
    'document_model': dict(sources=[T('ui_document_test.cpp')] + DOC_MODEL, args=['FONT']),
    'document_layout': dict(
        sources=[T('ui_document_layout_test.cpp')] + DOC_MODEL + core('ui_document_layout.cpp',
            'ui_document_theme.cpp', 'screen_theme.cpp') + [LOG], args=['FONT']),
    'document_history': dict(sources=[T('ui_document_history_test.cpp')] + DOC_HISTORY, args=['FONT']),
    'document_workflow': dict(
        sources=[T('ui_document_workflow_test.cpp')] + DOC_HISTORY + core('ui_document_workflow.cpp'),
        args=['FONT']),
    'document_templates': dict(sources=[T('ui_document_templates_test.cpp')] + DOC_MODEL, args=['FIXTURES']),
    'document_runtime': dict(
        sources=[T('ui_document_runtime_test.cpp')] + DOC_MODEL + CONTEXT_SOURCES + core('ui_document_layout.cpp',
            'ui_document_theme.cpp', 'ui_document_runtime.cpp', 'ui_document_view.cpp', 'ui_style_editor.cpp'),
        args=['FONT']),
    'draw_batch': dict(
        sources=[T('ui_draw_batch_test.cpp')] + core('ui_draw_order.cpp') + [LOG], libs=[]),
    'draw_order': dict(
        sources=[T('ui_draw_order_test.cpp')] + core('ui_draw_order.cpp') + [LOG], libs=[]),
    'file_picker': dict(
        sources=[T('ui_file_picker_test.cpp')] + core('ui_file_picker.cpp', 'sys_dir.cpp') + [LOG] +
            core('ui_platform.cpp'), libs=[], warn=['/W4']),
    'font_backend': dict(
        sources=[T('ui_font_backend_test.cpp')] + [LOG], args=['FONT'], proof='proof_font_backend'),
    'inspector_style': dict(
        sources=[T('ui_inspector_style_test.cpp')] + core('ui_context.cpp', 'ui_context_widgets.cpp',
            'ui_context_core_widgets.cpp', 'ui_context_windows.cpp', 'ui_inspector.cpp', 'ui_style_editor.cpp', 'ui_theme_fields.cpp',
            'ui_draw_order.cpp', 'ui_tooltip.cpp', 'ui_text_input_events.cpp', 'ui_element.cpp',
            'ui_platform.cpp') + MAPPER + ['input/input_settings_menu.cpp', INI, LOG] + core('atomic_file.cpp',
            'ui_skin_file.cpp', 'ui_atlas_cache.cpp', 'screen_theme.cpp'),
        args=['FONT'], proof='proof_inspector_style'),
    'nine_slice': dict(
        sources=[T('ui_nine_slice_test.cpp')] + core('ui_atlas_cache.cpp') + [LOG], libs=[], proof='proof_nine_slice'),
    'platform': dict(
        sources=[T('ui_platform_test.cpp')] + core('ui_platform.cpp', 'ui_input.cpp', 'ui_text_input_events.cpp'),
        libs=[], includes=CORE_ONLY_INCLUDES, warn=[], proof='proof_platform'),
    'texture_decode': dict(
        sources=[T('ui_texture_decode_test.cpp'), 'png_loader/png_loader.cpp', 'zip_reader/zip_reader.cpp'] +
            ['gui/backends/ui_platform_linux.cpp'] + core('ui_platform.cpp'), libs=[]),
    'text_editing': dict(
        sources=[T('ui_text_editing_test.cpp')] + core('ui_text_input_events.cpp', 'ui_element.cpp') + [LOG] +
            core('ui_platform.cpp'), args=['FONT'], proof='proof_text_editing'),
    'text_events': dict(
        sources=[T('ui_text_events_test.cpp')] + core('ui_text_input_events.cpp', 'ui_element.cpp') + [LOG] +
            core('ui_platform.cpp'), args=['FONT']),
    'text_wrap': dict(
        sources=[T('ui_text_wrap_test.cpp')] + core('ui_element.cpp') + [LOG] + core('ui_platform.cpp'),
        args=['FONT']),
    'skin_file': dict(
        sources=[T('ui_skin_file_test.cpp')] + core('ui_skin_file.cpp', 'ui_theme_fields.cpp', 'screen_theme.cpp',
            'ui_atlas_cache.cpp', 'atomic_file.cpp') + [LOG], libs=[], args=['README'], proof='proof_skin_file'),
    'theme_fields': dict(
        sources=[T('ui_theme_fields_test.cpp')] + core('ui_theme_fields.cpp', 'screen_theme.cpp') + [LOG], libs=[]),
    'window_art': dict(
        sources=[T('ui_window_art_test.cpp')] + core('ui_context.cpp', 'ui_context_widgets.cpp',
            'ui_context_core_widgets.cpp', 'ui_context_windows.cpp', 'ui_inspector.cpp', 'ui_style_editor.cpp', 'ui_theme_fields.cpp',
            'ui_draw_order.cpp', 'ui_tooltip.cpp', 'ui_text_input_events.cpp', 'ui_element.cpp',
            'ui_platform.cpp') + MAPPER + ['input/input_settings_menu.cpp', INI, LOG] + core('atomic_file.cpp',
            'ui_skin_file.cpp', 'ui_atlas_cache.cpp', 'screen_theme.cpp'),
        args=['FONT']),
    'windows': dict(
        sources=[T('ui_context_windows_test.cpp')] + core('ui_context.cpp', 'ui_inspector.cpp',
            'ui_context_widgets.cpp', 'ui_draw_order.cpp', 'ui_tooltip.cpp', 'ui_text_input_events.cpp',
            'ui_element.cpp') + MAPPER + [INI, LOG] + core('ui_platform.cpp', 'ui_context_core_widgets.cpp',
            'atomic_file.cpp', 'ui_style_editor.cpp', 'ui_theme_fields.cpp', 'ui_context_windows.cpp'),
        args=['FONT'], proof='proof_windows'),
}

BASE_FLAGS = ['/nologo', '/EHsc', '/std:' + STD, '/MD', '/O2', '/Gy', '/MP', '/DNOMINMAX', '/DVK_NO_PROTOTYPES',
              '/D_CRT_SECURE_NO_WARNINGS', '/utf-8']
if STD != 'c++17':
    # The sources store u8"" literals and path::u8string() results in std::string: that is C++17.
    # From C++20 on, char8_t must stay a plain alias for them to compile.
    BASE_FLAGS.append('/Zc:char8_t-')


# g++: the same switches in g++ spelling. No -Werror and no warning is switched
# off: the build logs keep every warning, and the summary counts them by kind.
# (/W4 in a suite's 'warn' has no g++ counterpart: -Wall -Wextra is on for all.)
GCC_FLAGS = ['-std=' + STD, '-O2', '-Wall', '-Wextra', '-pthread', '-DNOMINMAX', '-DVK_NO_PROTOTYPES']
if STD != 'c++17':
    GCC_FLAGS.append('-fno-char8_t')    # same reason as /Zc:char8_t- above


class Failure(Exception):
    pass


def need_compiler():
    if GCC:
        if shutil.which('g++') is None:
            raise SystemExit('g++ is not on PATH.')
    elif shutil.which('cl.exe') is None:
        raise SystemExit('cl.exe is not on PATH. Run build_and_run.bat, which sets up the MSVC environment.')
    if not Path(FONT).is_file():
        raise SystemExit('Test font not found: ' + FONT + ' (set GUI_TEST_FONT to a .ttf file)')


def flags_for(suite):
    includes = suite.get('includes', DEFAULT_INCLUDES)
    return BASE_FLAGS + suite.get('warn', []) + ['/I"%s"' % p for p in includes]


def gcc_flags_for(suite, pre_includes=()):
    includes = suite.get('includes', DEFAULT_INCLUDES)
    return GCC_FLAGS + ['-I' + str(p) for p in list(pre_includes) + list(includes)]


def gcc_compile(flags, sources, outdir, log):
    """Compiles each source to outdir/<stem>.o, all at once on every core. Returns the objects."""
    outdir.mkdir(parents=True, exist_ok=True)
    jobs = []
    for src in dict.fromkeys(str(s) for s in sources):
        jobs.append((src, outdir / (Path(src).stem + '.o')))

    def one(job):
        src, obj = job
        r = subprocess.run(['g++'] + flags + ['-c', src, '-o', str(obj)], capture_output=True, text=True,
                           errors='replace')
        return r.returncode, r.stdout + r.stderr

    ok = True
    with concurrent.futures.ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as pool, \
            log.open('a', encoding='utf-8') as out:
        for rc, text in pool.map(one, jobs):
            out.write(text)
            ok = ok and rc == 0
    if not ok:
        raise Failure('compile failed (see %s)' % log)
    return [o for _, o in jobs]


def gcc_link(objects, exe, log):
    r = subprocess.run(['g++', '-pthread'] + [str(o) for o in objects] + ['-o', str(exe)], capture_output=True,
                       text=True, errors='replace')
    with log.open('a', encoding='utf-8') as out:
        out.write(r.stdout + r.stderr)
    if r.returncode != 0:
        raise Failure('link failed (see %s)' % log)


def gcc_compile_only(name, flags, sources, workdir, failmsg):
    """g++ -c of the sources into workdir, never linked or run. Returns the result note."""
    log = workdir / 'build.log'
    log.write_text('', encoding='utf-8')
    try:
        gcc_compile(flags, sources, workdir, log)
    except Failure:
        print('\n'.join(log.read_text(encoding='utf-8').splitlines()[-30:]))
        raise Failure('%s: %s (see %s)' % (name, failmsg, log))
    return 'compiles (compile only, %d file(s))' % len(set(map(str, sources)))


def sh(path):
    return '"%s"' % (SHARED / path)


def build_suite(name, suite, workdir, pre_includes=()):
    workdir.mkdir(parents=True, exist_ok=True)
    if GCC:
        log = workdir / 'build.log'
        log.write_text('', encoding='utf-8')
        try:
            objs = gcc_compile(gcc_flags_for(suite, pre_includes), [SHARED / s for s in suite['sources']], workdir,
                               log)
            gcc_link(objs, workdir / name, log)
        except Failure:
            print('\n'.join(log.read_text(encoding='utf-8').splitlines()[-30:]))
            raise Failure('%s: compile or link failed (see %s)' % (name, log))
        return
    rsp = workdir / 'tests.rsp'
    link = ['/link', '/OPT:REF'] + suite.get('libs', ['user32.lib'])
    rsp.write_text('\n'.join(flags_for(suite) + [sh(s) for s in dict.fromkeys(suite['sources'])] +
                             ['/Fe:%s.exe' % name]), encoding='utf-8')
    r = subprocess.run('cl.exe @"%s" %s' % (rsp, ' '.join(link)), shell=True, cwd=workdir,
                       capture_output=True, text=True, errors='replace')
    (workdir / 'build.log').write_text(r.stdout + r.stderr, encoding='utf-8')
    if r.returncode != 0:
        print('\n'.join((r.stdout + r.stderr).splitlines()[-30:]))
        raise Failure('%s: compile or link failed (see %s)' % (name, workdir / 'build.log'))


def program_args(suite):
    out = []
    for a in suite.get('args', []):
        out.append(FONT if a == 'FONT' else str(MODULE / 'tests' / 'fixtures') if a == 'FIXTURES' else str(MODULE / 'README.md') if a == 'README' else a)
    return out


def run_exe(exe, args, cwd, timeout=300):
    r = subprocess.run([str(exe)] + args, cwd=cwd, capture_output=True, text=True, errors='replace',
                       timeout=timeout)
    return r


def last_line(text):
    lines = [l for l in text.splitlines() if l.strip()]
    return lines[-1] if lines else '(no output)'


def run_suite(name, suite):
    workdir = BUILD / name
    if workdir.exists():
        shutil.rmtree(workdir, ignore_errors=True)
    build_suite(name, suite, workdir)
    r = run_exe(workdir / (name + EXE), program_args(suite), workdir)
    (workdir / 'run.log').write_text(r.stdout + r.stderr, encoding='utf-8')
    if r.returncode != 0:
        print('\n'.join((r.stdout + r.stderr).splitlines()[-30:]))
        raise Failure('%s: exit code %d' % (name, r.returncode))
    return last_line(r.stdout)


def compile_readme_example():
    """readme_example.cpp holds the README's frame-loop sketches: compile only, warnings are errors.
    Only the include-path contract is on the path, plus a stand-in for the host's GL loader header."""
    workdir = BUILD / 'readme_example'
    if workdir.exists():
        shutil.rmtree(workdir, ignore_errors=True)
    workdir.mkdir(parents=True, exist_ok=True)
    if GCC:
        return gcc_compile_only('readme_example', GCC_FLAGS + ['-I' + str(HERE / 'readme_stub')] +
                                ['-I' + str(p) for p in inc_dirs(CONTRACT)], [HERE / 'readme_example.cpp'], workdir,
                                'the README sketch does not compile')
    rsp = workdir / 'compile.rsp'
    rsp.write_text('\n'.join(['/nologo', '/EHsc', '/std:' + STD, '/W3', '/WX', '/utf-8', '/DNOMINMAX'] + (['/Zc:char8_t-'] if STD != 'c++17' else []) + [
                              '/DVK_NO_PROTOTYPES', '/c', '/I"%s"' % (HERE / 'readme_stub')] +
                             ['/I"%s"' % p for p in inc_dirs(CONTRACT)] + ['"%s"' % (HERE / 'readme_example.cpp')]),
                   encoding='utf-8')
    r = subprocess.run('cl.exe @"%s"' % rsp, shell=True, cwd=workdir, capture_output=True, text=True,
                       errors='replace')
    (workdir / 'build.log').write_text(r.stdout + r.stderr, encoding='utf-8')
    if r.returncode != 0:
        print(r.stdout + r.stderr)
        raise Failure('readme_example: the README sketch does not compile')
    return 'compiles (compile only)'


def compile_texture_vk():
    """ui_texture_vk.cpp needs a Vulkan device to run: compile only, warnings are errors.
    (The OpenGL twin, ui_texture_gl.cpp, needs the host's GL loader header and is not compiled here.)"""
    workdir = BUILD / 'texture_vk_compile'
    if workdir.exists():
        shutil.rmtree(workdir, ignore_errors=True)
    workdir.mkdir(parents=True, exist_ok=True)
    if GCC:
        return gcc_compile_only('texture_vk_compile', GCC_FLAGS + ['-I' + str(p) for p in inc_dirs(CONTRACT)],
                                [MODULE / 'backends' / 'ui_texture_vk.cpp'], workdir,
                                'ui_texture_vk.cpp does not compile')
    rsp = workdir / 'compile.rsp'
    rsp.write_text('\n'.join(['/nologo', '/EHsc', '/std:' + STD, '/W3', '/WX', '/utf-8', '/DNOMINMAX'] +
                             (['/Zc:char8_t-'] if STD != 'c++17' else []) +
                             ['/DVK_NO_PROTOTYPES', '/c'] + ['/I"%s"' % p for p in inc_dirs(CONTRACT)] +
                             ['"%s"' % (MODULE / 'backends' / 'ui_texture_vk.cpp')]), encoding='utf-8')
    r = subprocess.run('cl.exe @"%s"' % rsp, shell=True, cwd=workdir, capture_output=True, text=True,
                       errors='replace')
    (workdir / 'build.log').write_text(r.stdout + r.stderr, encoding='utf-8')
    if r.returncode != 0:
        print(r.stdout + r.stderr)
        raise Failure('texture_vk_compile: ui_texture_vk.cpp does not compile')
    return 'compiles (compile only, no device)'


def compile_group(name, extra_flags, sources, loader_dir=None, failmsg='does not compile'):
    """One compile-only group (g++ only): fresh folder, object files, nothing linked."""
    workdir = BUILD / name
    if workdir.exists():
        shutil.rmtree(workdir, ignore_errors=True)
    workdir.mkdir(parents=True, exist_ok=True)
    flags = GCC_FLAGS + extra_flags + ['-I' + str(p) for p in ([loader_dir] if loader_dir else []) +
                                       DEFAULT_INCLUDES]
    if loader_dir:
        # The throwaway host loader header: the system's core-profile GL header, with prototypes.
        Path(loader_dir).mkdir(parents=True, exist_ok=True)
        (Path(loader_dir) / 'gui_gl_loader.h').write_text(
            '// Generated by run_suites.py for the compile-only check; not a real loader.\n'
            '#pragma once\n#define GL_GLEXT_PROTOTYPES 1\n#include <GL/glcorearb.h>\n', encoding='utf-8')
    return gcc_compile_only(name, flags, [MODULE / s for s in sources], workdir, failmsg)


def compile_gl_backends():
    return compile_group('gl_backends_compile', [], ['backends/ui_renderer_gl.cpp', 'font/winfont_backend_gl.cpp',
                                                     'font/winfont_gl4_impl.cpp', 'backends/ui_texture_gl.cpp'],
                         BUILD / 'gl_backends_compile' / 'loader', 'a GL backend does not compile')


def compile_vk_backends():
    return compile_group('vk_backends_compile', [], ['backends/ui_renderer_vk.cpp', 'font/winfont_backend_vk.cpp'],
                         None, 'a Vulkan backend does not compile')


def compile_linux_platform():
    return compile_group('linux_platform_compile', [], ['backends/ui_platform_linux.cpp',
                                                        'backends/ui_input_mapper_adapter.cpp'],
                         None, 'the Linux platform file or the input adapter does not compile')


# Compile-only checks run first, after the standalone-include check; g++ only
# (on Windows the same backends are built by the hosts and the example).
COMPILE_ONLY = [('readme_example', compile_readme_example), ('texture_vk_compile', compile_texture_vk)]
GCC_ONLY_COMPILE = [('gl_backends_compile', compile_gl_backends), ('vk_backends_compile', compile_vk_backends),
                    ('linux_platform_compile', compile_linux_platform)]


def warning_tally():
    """Warning kinds across every build log, for the summary: {kind: count}. A warning in a header that
    several sources include is counted once (by file, line and kind)."""
    seen = set()
    for log in BUILD.glob('**/build.log'):
        if 'mutations' in log.parts:
            continue
        text = log.read_text(encoding='utf-8', errors='replace')
        seen.update(re.findall(r'^(\S+?:\d+(?::\d+)?): warning: .*\[(-W[a-z0-9+-]+)\]', text, re.M))
    kinds = {}
    for _, kind in seen:
        kinds[kind] = kinds.get(kind, 0) + 1
    return kinds


# ----------------------------------------------------------------------------
# Mutation / removal proofs. Each one rebuilds a copy of one source with one
# behaviour disabled and requires the named assertion to fail.
# ----------------------------------------------------------------------------

def read(rel):
    return (SHARED / rel).read_text(encoding='utf-8')


def compile_mutant(suite, workdir, mutdir, copied, stems, extra_includes=()):
    """Compile copied sources, link them with the suite's other objects."""
    if GCC:
        log = mutdir / 'build.log'
        log.write_text('', encoding='utf-8')
        exe = mutdir / ('mutant' + EXE)
        try:
            mutated = gcc_compile(gcc_flags_for(suite, extra_includes), copied, mutdir, log)
            gcc_link([p for p in workdir.glob('*.o') if p.stem not in stems] + mutated, exe, log)
        except Failure:
            raise Failure('mutant did not build: see %s' % log)
        return exe
    flags = [f for f in flags_for(suite) if f != '/MP']
    rsp = mutdir / 'compile.rsp'
    rsp.write_text('\n'.join(list(extra_includes) + flags + ['/c'] + ['"%s"' % c for c in copied]), encoding='utf-8')
    objects = [p for p in workdir.glob('*.obj') if p.stem not in stems]
    exe = mutdir / ('mutant' + EXE)
    link_rsp = mutdir / 'link.rsp'
    mutated_objs = [mutdir / (Path(c).stem + '.obj') for c in copied]
    libs = suite.get('libs', ['user32.lib'])
    link_rsp.write_text('\n'.join(['/nologo', '/OPT:REF', '/OUT:"%s"' % exe] + ['"%s"' % p for p in objects] +
                                  ['"%s"' % p for p in mutated_objs] + libs), encoding='utf-8')
    with (mutdir / 'build.log').open('w', encoding='utf-8') as log:
        r = subprocess.run('cl.exe @"%s" /Fo"%s/" && link.exe @"%s"' % (rsp, mutdir.as_posix(), link_rsp), shell=True,
                           cwd=mutdir, stdout=log, stderr=subprocess.STDOUT)
    if r.returncode != 0:
        raise Failure('mutant did not build: see %s' % (mutdir / 'build.log'))
    return exe


def prove(name, suite, workdir, rel, before, after, expected, stems=None, require_unique=False):
    """One source mutation; the mutated object replaces the suite's own."""
    original = read(rel)
    if require_unique:
        if original.count(before) != 1:
            raise Failure('%s: mutation must identify exactly one source expression' % name)
    elif before not in original:
        raise Failure('%s: source target missing' % name)
    mutdir = workdir / 'mutations' / name
    mutdir.mkdir(parents=True, exist_ok=True)
    stem = Path(rel).stem
    source = mutdir / (stem + Path(rel).suffix)
    source.write_text(original.replace(before, after), encoding='utf-8')
    exe = compile_mutant(suite, workdir, mutdir, [source], stems or [stem])
    result = run_exe(exe, program_args(suite), mutdir, timeout=60)
    (mutdir / 'test.log').write_text(result.stdout + result.stderr, encoding='utf-8')
    if result.returncode == 0 or ('FAIL: ' + expected) not in result.stdout:
        raise Failure('%s: expected assertion did not fail: %s' % (name, expected))
    print('RED PROVED: ' + name, flush=True)


def proof_context(name, suite, workdir):
    """Tooltip state scope removed: independent contexts must lose their own dwell."""
    rel = 'gui/core/ui_tooltip.cpp'
    original = read(rel)
    before = 'TooltipStateScope scope(impl_->state);'
    if before not in original:
        raise Failure('context: tooltip mutation target missing')
    mutdir = workdir / 'mutations' / 'tooltip'
    mutdir.mkdir(parents=True, exist_ok=True)
    source = mutdir / 'ui_tooltip.cpp'
    source.write_text(original.replace(before, '// Feature disabled for regression proof.'), encoding='utf-8')
    exe = compile_mutant(suite, workdir, mutdir, [source], ['ui_tooltip'])
    result = run_exe(exe, program_args(suite), mutdir, timeout=60)
    (mutdir / 'test.log').write_text(result.stdout + result.stderr, encoding='utf-8')
    if result.returncode == 0 or 'FAIL: independent contexts preserve their own tooltip dwell' not in result.stdout:
        raise Failure('context: tooltip proof did not fail the expected assertion')
    print('PROVEN RED: independent tooltip contexts', flush=True)
    return 1


def proof_core_widgets(name, suite, workdir):
    mutations = {
        'header': ('state.open = !state.open;', 'state.open = state.open;'),
        'combo': ('index = i;', 'index = index;'),
        'multiselect': ('if (clicked || shiftedArrow)', 'if (false)'),
        'radio': ('value = buttonValue;', 'value = value;'),
        'tabs': ('state.selected = state.previous[index].id;', 'state.selected = state.selected;'),
        'tab-column': ('layout.x = frame.strip.x;\n        layout.y = layout.rowBottom = frame.contentY;',
                       'layout.x = layout.bounds.x + layout.indent;\n        layout.y = layout.rowBottom = frame.contentY;'),
        'combo-anchor': ('c.last = anchor;', 'c.last = c.last;'),
        'tooltip': ('c.tooltip.ForRect(c.last, text);', '(void)text;'),
        'multiselect-scroll': ('multi.pending = candidate;', 'multi.pending = -1;'),
        'progress': ('rect.width * fraction, rect.height)', 'rect.width * 0.f, rect.height)'),
        'image': ('c.draw.AddSpriteRect(rect, texture, uv, tint);', '(void)texture;'),
        'image-button': ('return clicked;', 'return false;'),
    }
    rel = 'gui/core/ui_context_core_widgets.cpp'
    original = read(rel)
    for mname, (before, after) in mutations.items():
        if original.count(before) != 1:
            raise Failure('%s: mutation must identify exactly one source expression' % mname)
        mutdir = workdir / 'mutations' / mname
        mutdir.mkdir(parents=True, exist_ok=True)
        source = mutdir / 'core_widgets_mutant.cpp'
        source.write_text(original.replace(before, after), encoding='utf-8')
        exe = compile_mutant(suite, workdir, mutdir, [source], ['ui_context_core_widgets'])
        result = run_exe(exe, program_args(suite), mutdir, timeout=60)
        (mutdir / 'test.log').write_text(result.stdout + result.stderr, encoding='utf-8')
        if result.returncode == 0 or 'FAIL:' not in result.stdout:
            raise Failure('%s: disabled feature did not produce an assertion failure' % mname)
        print('RED PROVED: ' + mname, flush=True)
    return len(mutations)


INSPECTOR_MUTATIONS = {
    'order': ('gui/core/ui_inspector.cpp', 'const size_t position = order.PositionOf(index);', 'const size_t position = index;', 'retained pick follows final scope order rather than emission'),
    'clip': ('gui/core/ui_inspector.cpp', 'if (!Contains(clip, x, y))\n                    continue;', 'if (false) continue;', 'clipped command cannot win outside effective clip'),
    'freeze': ('gui/core/ui_inspector.cpp', 'if (!frozen_)\n', 'if (true)\n', 'freeze owns selected snapshot'),
    'metadata': ('gui/core/ui_context_internal.h', 'if (!enabled) return;\n            UIInspectionItem item;', 'return;\n            UIInspectionItem item;', 'inspector picks context identity'),
    'chrome-metadata': ('gui/core/ui_context_internal.h', 'inspector->Record(std::move(item), &draw);', '(void)item;', 'window chrome reports window identity and geometry'),
    'menu-shortcut': ('gui/core/ui_context.cpp', 'bool UIContext::MenuItem(const char* label,const char* shortcut,bool checked)\n{\n    UIContextImpl::InspectionScope inspection(*impl_, label);', 'bool UIContext::MenuItem(const char* label,const char* shortcut,bool checked)\n{', 'menu shortcut retains composite item identity window nav and state metadata'),
    'child-scrollbar': ('gui/core/ui_context.cpp', 'p.InspectChrome(label, childId, sb.trackRect, inspectStart, p.currentWindow, childId);', '(void)label;', 'window child scrollbar retains child identity state window and nav metadata'),
    'highlight-clip': ('gui/core/ui_inspector.cpp', 'if (selected_.clipped)\n', 'if (false)\n', 'hover highlight preserves original rect and obeys selected effective clip'),
    'readable-overlay': ('gui/core/ui_inspector.cpp', 'style.role = UITextRole::Body;', 'style.role = UITextRole::Debug;', 'inspector panel uses readable body text with wrapping clipping and adequate height'),
    'passive': ('gui/core/ui_inspector.cpp', 'const size_t commands = draw.Size();', 'const size_t commands = draw.Size();\n    const_cast<UIInputState&>(input).inputConsumed = true;', 'inspector is passive'),
    'popup-discard': ('gui/core/ui_inspector.cpp', 'const uintptr_t identity = reinterpret_cast<uintptr_t>(source);', 'return;\n    const uintptr_t identity = reinterpret_cast<uintptr_t>(source);', 'hidden measuring popup discards metadata before source index reuse'),
    'command-tags': ('gui/core/ui_inspector.cpp', 'source->MarkInspection(item.first, item.end, item.tag);', '(void)source;', 'command ownership survives copied lists shifted source indices and multiple contexts'),
    'text-measure': ('gui/core/ui_context_widgets.cpp', 'text.c_str(), theme->textScale)', 'text.c_str(), 1.f)', 'text scale measurement and drawing agree'),
    'text-draw': ('gui/core/ui_context_widgets.cpp', 'UITextAlign::Center, UITextVAlign::Middle, c.theme->textScale, UI_TEXT_CLIP)', 'UITextAlign::Center, UITextVAlign::Middle, 1.f, UI_TEXT_CLIP)', 'text scale measurement and drawing agree'),
    'radius': ('gui/core/ui_context_widgets.cpp', 'theme->button.cornerRadii.topLeft)', '0.f)', 'radius affects context fallback chrome'),
    'style-load': ('gui/core/ui_style_editor.cpp', 'Write(edited_, *control, (float)std::clamp(value, (double)control->minimum, (double)control->maximum));', '(void)value;', 'style override round trip'),
    'style-save': ('gui/core/ui_style_editor.cpp', 'return AtomicFile::Write(path_, document.dump(2) + "\\n", error);', 'return true;', 'style override round trip'),
    'style-changed-only': ('gui/core/ui_style_editor.cpp', 'auto changed = UIThemeFields_Diff(edited_, defaults_);', 'auto changed = UIThemeFields_Dump(edited_);', 'save writes only changed fields'),
    'style-keep-themes': ('gui/core/ui_style_editor.cpp', '    auto document = ReadDocument(path_);', '    auto document = nlohmann::json::object();', 'saving current theme preserves other themes'),
    'style-revert': ('gui/core/ui_style_editor.cpp', 'edited_ = defaults_;', '(void)defaults_;', 'revert restores code defaults'),
    'style-exact-defaults': ('gui/core/ui_style_editor.cpp', 'edited_ = defaults_;', 'edited_ = defaults_; edited_.colors.button.padding.left = std::clamp(edited_.colors.button.padding.left, 0.f, 48.f);', 'revert restores code defaults outside curated ranges exactly'),
    'style-emit': ('gui/core/ui_style_editor.cpp', 'if (!open)\n        return;', 'return;', 'style editor emits its reusable window on caller context'),
    'editor-passive-defaults': ('gui/core/ui_style_editor.cpp', 'float value = std::clamp(Read(edited_, control), control.minimum, control.maximum);', 'float value = Read(edited_, control);', 'opening style editor does not normalize code defaults'),
    'skin-overwrite-refusal': ('gui/core/ui_style_editor.cpp', 'if (!overwrite && WouldOverwrite(path))', 'if (false)', 'saving onto an existing unrelated file is refused, naming the file'),
    'skin-overwrite-own-file': ('gui/core/ui_style_editor.cpp', 'if (fs::equivalent(fs::path(path), fs::path(source.file), same) && !same)', 'if (false)', 'the file the skin was loaded from is not an overwrite however the path is spelled; another existing file is'),
    'skin-overwrite-offer': ('gui/core/ui_style_editor.cpp', 'if (!overwrite && WouldOverwrite(target.path))', 'if (false)', 'pressing it again is refused: the message is shown, the file is untouched and an Overwrite button is offered'),
    'skin-art-blank': ('gui/core/ui_style_editor.cpp', 'view_.message = "The region \'" + skin.regionName + "\' of the atlas \'"', 'std::string ignored = "The region \'" + skin.regionName + "\' of the atlas \'"', 'a region with no size shows a message in the panel, not a blank'),
    'disabled': ('gui/core/ui_inspector.cpp', 'enabled_ = enabled;', 'enabled_ = true;', 'disabled inspector collects nothing'),
    'freeze-reopen': ('gui/core/ui_inspector.cpp', 'frozen_ = false;', '// Reopen remains frozen.', 'reopening a disabled frozen inspector starts live'),
    'stats': ('gui/core/ui_inspector.cpp', 'stats_ = { UIDrawGPUStats::LastRender(), commands, popups, states };', 'stats_ = {};', 'stats snapshot precedes inspector commands and uses actual previous draw count'),
    'deferred-stats': ('gui/core/ui_context.cpp', 'p.inspector->SetContextStats(p.popups.size(), states_.size());', 'p.inspector->SetContextStats(0, 0);', 'deferred context stats accumulate before final capture'),
    'style-defaults': ('gui/core/ui_style_editor.cpp', 'defaults_ = defaults;', 'defaults_ = edited_;', 'theme switch revert uses original code defaults'),
    'style-clamp': ('gui/core/ui_style_editor.cpp', 'value = std::clamp(value, control.minimum, control.maximum);', '(void)control;', 'style values clamp to curated range'),
    'settings-hidden': ('input/input_settings_menu.cpp', 'return std::find(hidden_.begin(), hidden_.end(), work_.GetActionName(h)) == hidden_.end();', 'return true;', 'hidden tool actions preserve existing settings rows'),
}


def proof_inspector_style(name, suite, workdir):
    proved = 0
    for mname, (relative, before, after, expected) in INSPECTOR_MUTATIONS.items():
        directory = workdir / 'mutations' / mname
        directory.mkdir(parents=True, exist_ok=True)
        original = read(relative)
        if before not in original:
            raise Failure('%s: source target missing' % mname)
        if relative.endswith('.h'):
            # A header mutation: the four context sources are copied beside the
            # mutated header so the quoted include finds it first.
            (directory / 'ui_context_internal.h').write_text(original.replace(before, after), encoding='utf-8')
            stems = ['ui_context', 'ui_context_widgets', 'ui_context_core_widgets', 'ui_context_windows']
            copied = []
            for stem in stems:
                path = directory / (stem + '.cpp')
                path.write_text(read('gui/core/' + stem + '.cpp'), encoding='utf-8')
                copied.append(path)
        else:
            stems = [Path(relative).stem]
            path = directory / Path(relative).name
            path.write_text(original.replace(before, after), encoding='utf-8')
            copied = [path]
        exe = compile_mutant(suite, workdir, directory, copied, stems)
        result = run_exe(exe, program_args(suite), directory, timeout=60)
        (directory / 'test.log').write_text(result.stdout + result.stderr, encoding='utf-8')
        if result.returncode != 1 or ('FAIL: ' + expected) not in result.stdout:
            raise Failure('%s: expected named assertion did not fail: %s' % (mname, expected))
        print('RED PROVED: ' + mname, flush=True)
        proved += 1
    return proved


def proof_platform(name, suite, workdir):
    """Each mutation is built from a private copy of the sources and headers it needs."""
    mutations = [
        ('AltGr shortcut classification', 'core/ui_key_mods.h', ' && (modifiers & UI_KEYMOD_ALT) == 0', ''),
        ('clipboard', 'core/ui_platform.cpp', 'utf8 = clipboard;', 'utf8.clear();'),
        ('double-click', 'core/ui_double_click.h', 'return twice;', 'return false;'),
        ('modifiers', 'core/ui_text_input_events.cpp', 'EventType::EditKey, vk, modifiers', 'EventType::EditKey, vk, 0'),
        ('current modifiers', 'core/ui_input.cpp', 'keyMods = ms.focused ? ms.keyMods : 0;', 'keyMods = 0;'),
        ('cursor frame reset', 'core/ui_input.cpp', 'UIPlatform_Get()->SetMouseCursor(UIMouseCursor::Arrow);', ''),
    ]
    sources = ['core/ui_platform.cpp', 'core/ui_input.cpp', 'core/ui_text_input_events.cpp']
    headers = ['core/ui_platform.h', 'core/ui_double_click.h', 'core/ui_key_mods.h', 'core/ui_edit_keys.h',
               'core/ui_text_input_events.h', 'core/ui_navigation_events.h', 'core/ui_navigation_win32.h',
               'core/ui_input.h', 'core/ui_coordinates.h']
    for mname, path, before, after in mutations:
        with tempfile.TemporaryDirectory(dir=workdir) as temp:
            mutant = Path(temp)
            for relative in sources + headers:
                target = mutant / relative
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(MODULE / relative, target)
            target = mutant / path
            text = target.read_text(encoding='utf-8')
            assert before in text, mname
            target.write_text(text.replace(before, after), encoding='utf-8')
            test = mutant / 'ui_platform_test.cpp'
            shutil.copyfile(HERE / 'ui_platform_test.cpp', test)
            if GCC:
                log = mutant / 'build.log'
                log.write_text('', encoding='utf-8')
                try:
                    objs = gcc_compile(GCC_FLAGS + ['-I' + str(mutant / 'core')],
                                       [test] + [mutant / s for s in sources], mutant / 'obj', log)
                    gcc_link(objs, mutant / 'ui_platform_tests', log)
                except Failure:
                    raise Failure('platform mutant "%s" did not compile:\n%s' % (mname, log.read_text(encoding='utf-8')))
            else:
                rsp = mutant / 'tests.rsp'
                rsp.write_text('\n'.join(['/nologo', '/EHsc', '/std:' + STD, '/MD', '/O2', '/utf-8'] +
                                         [f for f in BASE_FLAGS if f.startswith('/Zc:')] +
                                         ['/I"%s"' % (mutant / 'core'), '"%s"' % test] +
                                         ['"%s"' % (mutant / s) for s in sources] + ['/Fe:ui_platform_tests.exe']),
                               encoding='utf-8')
                c = subprocess.run('cl.exe @"%s"' % rsp, shell=True, cwd=mutant, capture_output=True, text=True,
                                   errors='replace')
                if c.returncode != 0:
                    raise Failure('platform mutant "%s" did not compile:\n%s' % (mname, c.stdout + c.stderr))
            r = subprocess.run([str(mutant / ('ui_platform_tests' + EXE))], cwd=mutant, capture_output=True,
                               timeout=30)
            if r.returncode == 0:
                raise Failure('platform regression escaped the tests: ' + mname)
            print('expected failure verified: ' + mname, flush=True)
    return len(mutations)


def proof_text_editing(name, suite, workdir):
    """Isolated copies of ui_text_input.h with one behaviour disabled, put first on the include path."""
    header = read('gui/core/ui_text_input.h')
    mutations = [
        ('selection', 'const bool shift = (modifiers & UI_KEYMOD_SHIFT) != 0;',
         'const bool shift = false;', 'shift left selects one complete UTF-8 codepoint'),
        ('clipboard', "if (vk == 'V')", "if (vk == 0xFFFFFFFFu)", 'paste inserts clipboard contents'),
        ('undo', 'if (source.empty())', 'if (true)', 'undo restores text and selection'),
        ('coalescing', 'const bool coalesce = typing && state.typingGroup &&',
         'const bool coalesce = false && typing && state.typingGroup &&',
         'consecutive typing coalesces into one undo step'),
        ('resync', 'if (state.observed && state.observedText != state.text)', 'if (false)',
         'external bound value clears history and selection'),
        ('double-click', 'if (ui.mouse.leftDoubleClicked && !state.text.empty())', 'if (false)',
         'double click selects word under pointer'),
        ('highlight', 'if (selectedEnd > selectedStart || selectedBreak)', 'if (false)',
         'multiline selection highlights every selected visual line'),
        ('cursor', 'if (ui.IsMouseOver(uiRect))', 'if (false)', 'hovered retained field requests text cursor'),
    ]
    mutation_dir = workdir / 'mutations'
    mutation_dir.mkdir(exist_ok=True)
    if not GCC:
        original_rsp = (workdir / 'tests.rsp').read_text(encoding='utf-8')
        mutation_rsp = mutation_dir / 'mutation.rsp'
        mutation_rsp.write_text('/I"%s"\n' % mutation_dir + original_rsp, encoding='utf-8')
    for mname, before, after, assertion in mutations:
        if before not in header:
            raise Failure('Mutation target missing: ' + mname)
        (mutation_dir / 'ui_text_input.h').write_text(header.replace(before, after), encoding='utf-8')
        if GCC:
            # The whole suite is rebuilt in its own folder with the mutated header first on the path.
            built = mutation_dir / 'build'
            if built.exists():
                shutil.rmtree(built, ignore_errors=True)
            build_suite(name, suite, built, pre_includes=[mutation_dir])
            r = run_exe(built / name, program_args(suite), built)
        else:
            c = subprocess.run('cl.exe @"%s" /link /OPT:REF user32.lib' % mutation_rsp, shell=True, cwd=workdir,
                               capture_output=True, text=True, errors='replace')
            if c.returncode:
                raise Failure(c.stdout + c.stderr)
            r = run_exe(workdir / (name + EXE), program_args(suite), workdir)
        if r.returncode == 0 or ('FAIL: ' + assertion) not in r.stdout:
            raise Failure('Mutation survived: %s\n%s' % (mname, r.stdout))
        print('PROVEN RED: %s: %s' % (mname, assertion), flush=True)
    return len(mutations)


WINDOWS_MUTATIONS = {
    'move': ('ui_context_windows', 'r.x += dx;', '(void)dx;', 'title drag moves window'),
    'resize': ('ui_context_windows', 'r.width = std::max(minimum.x, dragRect.width + dx);',
               'r.width = dragRect.width;', 'edge/corner resize changes expected axes'),
    'minimum': ('ui_context_windows', 'window.minimum = nextWindowMin;', '(void)nextWindowMin;', 'resize minimum persists'),
    'title-minimum': ('ui_context_windows', 'window.titleWidth = flags & UIWindow_NoTitleBar ? 0.f : Measure(UIContext::VisibleLabel(label)).x + toggleWidth + 12.f;',
                      'window.titleWidth = 0.f;', 'minimum includes measured title and toggle width'),
    'clamp': ('ui_context_windows', 'rect.y = std::clamp(rect.y, 0.f, std::max(0.f,canvasHeight - std::max(24.f, TitleHeight(window, theme))));',
              '// Removed canvas clamp.', 'title remains reachable after clamp'),
    'collapse': ('ui_context_windows', 'window->collapsed = !window->collapsed;',
                 'window->collapsed = window->collapsed;', 'collapse returns false and retains collapsed state'),
    'autosize': ('ui_context_windows', 'body.naturalRight - body.bounds.x', '300.f', 'auto size measures body'),
    'canvas-restore': ('ui_context_windows', 'window.rect = window.wanted;', '(void)window.wanted;', 'the window gets its rectangle back when the canvas grows'),
    'one-shot': ('ui_context_windows', 'window.rect = window.wanted = nextWindowRect;', '(void)nextWindowRect;', 'one shot rect overrides state'),
    'legacy-override': ('ui_context', 'const Rect2D rect = useOverride ? next : initialRect;',
                        'const Rect2D rect = initialRect;', 'explicit rect override applies to flags zero window'),
    'saved-load': ('ui_context_windows', 'window.rect = saved->second.rect;', '// Saved rect disabled.', 'saved layout round trip'),
    'finite-load': ('ui_context_windows', 'if (!Finite(rect) || rect.width <= 0.f || rect.height <= 0.f)',
                    'if (false)', 'nonfinite layout entry ignored safely'),
    'no-saved-load': ('ui_context_windows', 'if (!(flags & UIWindow_NoSavedLayout) && saved != savedWindows.end())',
                      'if (saved != savedWindows.end())', 'NoSavedLayout skips existing saved geometry'),
    'no-saved-write': ('ui_context_windows', 'if (window->flags & UIWindow_NoSavedLayout)', 'if (false)',
                       'NoSavedLayout entry omitted when sibling triggers save'),
    'conditional-save': ('ui_context_windows', 'auto saved = c.savedWindows;',
                         'std::unordered_map<UIId, UIContextImpl::SavedWindow> saved;',
                         'save retains loaded conditional windows not submitted this run'),
    'atomic-write': ('ui_context_windows', 'if (!AtomicFile::Write(c.layoutPath, data.dump(2) + "\\n", c.layoutError))',
                     'if (false)', 'atomic write failure is reported without losing dirty layout'),
    'pointer': ('ui_context_windows', 'return pointerWindow == currentWindow;', 'return true;',
                'covered legacy slider cannot mutate on overlapping press'),
    'stack-rank': ('ui_context_windows', 'draw.PushStack(UIDrawLayer::Content, window.rank);',
                   'draw.PushStack(UIDrawLayer::Content);', 'click to front overrides submission order'),
    'cursor-move': ('ui_context_windows', 'SetMouseCursor(UIMouseCursor::Move);', 'SetMouseCursor(UIMouseCursor::Arrow);',
                    'title cursor request'),
    'corner-cursor': ('ui_context_windows', 'if (horizontal && (edges & 12))', 'if (false)', 'diagonal cursor at the bottom right and top left corners'),
    'cursor-resize': ('ui_context_windows', 'SetMouseCursor(horizontal ? UIMouseCursor::ResizeH : UIMouseCursor::ResizeV);',
                      'SetMouseCursor(UIMouseCursor::Arrow);', 'horizontal resize cursor request'),
    'no-title': ('ui_context_windows', 'return window.flags & UIWindow_NoTitleBar ? 0.f : theme.panel.titleHeight;',
                 'return theme.panel.titleHeight;', 'NoTitleBar emits no title text'),
    'collapse-optout': ('ui_context_windows', 'if ((flags & UIWindow_NoTitleBar) || !(flags & UIWindow_Collapsible))',
                        'if (flags & UIWindow_NoTitleBar)', 'removing Collapsible clears inaccessible collapse state'),
    'debounce': ('ui_context', 'if (p.layoutIdle >= .5f)', 'if (false)', 'idle layout changes automatically flush after debounce'),
    'shutdown': ('ui_context', 'UIContext::~UIContext() { FlushLayout();', 'UIContext::~UIContext() {',
                 'shutdown flush saves pending changes'),
    'persistent': ('ui_context', '!it->second.persistent && frame_-it->second.touched>=2',
                   'frame_-it->second.touched>=2', 'window state survives absent frames'),
    'navigation': ('ui_context', 'popups.empty() && focusedWindow ? i.window == focusedWindow : i.scope == navScope',
                   'i.scope == navScope', 'navigation remains window scoped across child scopes'),
    'focus-click': ('ui_context', 'focusedWindow = currentWindow;', 'focusedWindow = focusedWindow;',
                    'clicking legacy control transfers window navigation ownership'),
    'focus-set': ('ui_context', 'p.focusedWindow = item != p.previous.end() ? item->window : p.currentWindow;',
                  '// Explicit focus owner disabled.', 'SetFocus transfers navigation owner back to legacy controls'),
    'focus-keyboard': ('ui_context', 'focusedWindow = current->window;', '(void)current;',
                       'keyboard-only focus adopts window owner and visits nested child'),
    'popup-stack': ('ui_context', 'draw.PushStack(UIDrawLayer::Overlay);', 'draw.PushStack(UIDrawLayer::Content);',
                    'popup remains above ranked window stacking scopes'),
    'scroll': ('ui_context', 'sb.contentHeight=state.height;', 'sb.contentHeight=0;', 'window body uses shared wheel scrolling'),
    'clip': ('ui_context', 'p.input->hitClips.push_back({(int)l.bounds.x,(int)l.bounds.y,(int)l.bounds.width,(int)l.bounds.height});',
             'p.input->hitClips.push_back({0,0,1920,1080});', 'scrolled content cannot take press through title clip'),
}


def proof_windows(name, suite, workdir):
    proved = 0
    for mname, (stem, before, after, expected) in WINDOWS_MUTATIONS.items():
        rel = 'gui/core/%s.cpp' % stem
        original = read(rel)
        if original.count(before) != 1:
            raise Failure('%s: mutation must identify exactly one source expression' % mname)
        mutdir = workdir / 'mutations' / mname
        mutdir.mkdir(parents=True, exist_ok=True)
        source = mutdir / (stem + '_mutant.cpp')
        source.write_text(original.replace(before, after), encoding='utf-8')
        exe = compile_mutant(suite, workdir, mutdir, [source], [stem])
        result = run_exe(exe, program_args(suite), mutdir, timeout=60)
        (mutdir / 'test.log').write_text(result.stdout + result.stderr, encoding='utf-8')
        if result.returncode == 0 or ('FAIL: ' + expected) not in result.stdout:
            raise Failure('%s: disabled feature did not fail expected assertion: %s' % (mname, expected))
        print('RED PROVED: ' + mname, flush=True)
        proved += 1
    return proved


def proof_font_backend(name, suite, workdir):
    """Three mutations of InitFromTTF: the opening restore of the bound backend removed; the four restores after the
    failure-path Destroy() calls removed; and the not-a-font guard (the offset check) made inert, which must stop the
    process before the first not-a-font case is answered (a crash), with the earlier lines still printed. Each must
    fail its named assertion.
    The test source is copied beside a mutated winfont.h, so its quoted include finds that header first."""
    before, after = 'backend = boundBackend;', '(void)boundBackend;'
    original = read('gui/font/winfont.h')
    # One opening restore plus four failure-path restores (the not-a-font guard, the stb_truetype rejection,
    # the pack failure, the refused atlas); the first occurrence is the opening one.
    guard = 'if (fontOffset < 0)'
    if original.count(before) != 5 or original.count(guard) != 1:
        raise Failure('font_backend: mutation must identify exactly five restores and one guard')
    opening_end = original.index(before) + len(before)
    mutations = [
        ('restore', original.replace(before, after, 1),
         'FAIL: the font still reports the bound backend after baking'),
        ('restore_on_failure', original[:opening_end] + original[opening_end:].replace(before, after),
         'FAIL: after a not-a-font failure the bound backend is still bound'),
        ('guard', original.replace(guard, 'if (false)'),
         'PASS: the font file can be read for the not-a-font cases'),
    ]
    proved = 0
    for mname, mutated, expected in mutations:
        mutdir = workdir / 'mutations' / mname
        mutdir.mkdir(parents=True, exist_ok=True)
        (mutdir / 'winfont.h').write_text(mutated, encoding='utf-8')
        test = mutdir / 'ui_font_backend_test.cpp'
        shutil.copyfile(HERE / 'ui_font_backend_test.cpp', test)
        exe = compile_mutant(suite, workdir, mutdir, [test], ['ui_font_backend_test'])
        result = run_exe(exe, program_args(suite), mutdir, timeout=60)
        (mutdir / 'test.log').write_text(result.stdout + result.stderr, encoding='utf-8')
        if result.returncode == 0 or expected not in result.stdout:
            raise Failure('font_backend: mutation %s did not fail the expected assertion' % mname)
        if mname == 'guard' and 'PASS: 64 bytes of 0x55: init returns false (bound backend)' in result.stdout:
            raise Failure('font_backend: mutation guard still answered the first not-a-font case')
        print('RED PROVED: ' + mname + ' (' + ('the not-a-font guard' if mname == 'guard' else
              'restore of the bound backend') + ')', flush=True)
        proved += 1
    return proved


SKIN_FILE_MUTATIONS = {
    'all-or-nothing': ('return errors == 0;', 'return true;', 'skin version 2'),
    'base-cycle': ('if (cur == d.name)', 'if (false)', 'a reload that would make a cycle of bases is refused'),
    'last-good': ('if (!read) continue;', 'if (false) continue;', 'a broken file reports its error and the last good values stay'),
    'atlas-prefix': ('UIAtlas_SetPath(prefix);', '(void)prefix;', "the atlas cache's path prefix is restored"),
    'save-verify': ('if (!UIThemeFields_Apply(reloaded, reread["style"], &errors))',
                    'UIThemeFields_Apply(reloaded, reread["style"], &errors);\n        if (false)',
                    "a number outside its field's range is refused, naming text.scale"),
    'load-is-reload': ('const bool replacing = Skins().count(d.name) != 0;', 'const bool replacing = false;',
                       'B, based on A, was rebuilt on the new A'),
    'atlas-shared': ('(live || owner->second.queued))\n        return AtlasResult::Left;', 'false)\n        return AtlasResult::Left;',
                    'the same atlas named by a second skin is loaded once'),
    'atlas-path-absolute': ("if (text[0] == '/' || text[0] == '\\\\')", "if (false)",
                            'an absolute image path is refused'),
    'art-reload': ('if (imageTime == owner.imageTime && regionsTime == owner.regionsTime) return false;', 'return false;',
                   'a changed regions file: the atlas is registered again, the border is the new one, both skins that use it count'),
    'save-atlas-relative': ('const std::string problem = RelativePathProblem(*p);', 'const std::string problem;',
                            'saving an absolute atlas path is refused with a message, nothing written'),
}


def proof_skin_file(name, suite, workdir):
    """Skin loading: a mistake still registers, a base cycle is accepted, a broken reload replaces good values."""
    for mname, (before, after, expected) in SKIN_FILE_MUTATIONS.items():
        prove('skin_file_' + mname, suite, workdir, 'gui/core/ui_skin_file.cpp', before, after, expected, require_unique=True)
    return len(SKIN_FILE_MUTATIONS)


NINE_SLICE_MUTATIONS = {
    'inset-region-border': ('UIChrome_NineSliceBorder(skin, base, edge);',
                            'for (int i = 0; i < 4; ++i) edge[i] = skin.border[i];',
                            'text inset, cornerScale 1, region border 10 at native size: 10 + 4'),
    'inset-scale': ('return (float)border * UIChrome_CornerDrawScale(skin, base.pxWidth, base.pxHeight, rect);',
                    'return (float)border;',
                    'text inset, cornerScale 1 into 300x32: the drawn corner (6) + 4'),
}


def proof_nine_slice(name, suite, workdir):
    """The text inset of a skinned field uses the border the nine-slice draws: the region's own border
    ignored, or the corner scale ignored, must fail a named check. The test source is copied beside a
    mutated ui_widgets.h, so its quoted include finds that header first."""
    original = read('gui/core/ui_widgets.h')
    for mname, (before, after, expected) in NINE_SLICE_MUTATIONS.items():
        if original.count(before) != 1:
            raise Failure('nine_slice_%s: mutation must identify exactly one source expression' % mname)
        mutdir = workdir / 'mutations' / mname
        mutdir.mkdir(parents=True, exist_ok=True)
        (mutdir / 'ui_widgets.h').write_text(original.replace(before, after), encoding='utf-8')
        test = mutdir / 'ui_nine_slice_test.cpp'
        shutil.copyfile(HERE / 'ui_nine_slice_test.cpp', test)
        exe = compile_mutant(suite, workdir, mutdir, [test], ['ui_nine_slice_test'])
        result = run_exe(exe, program_args(suite), mutdir, timeout=60)
        (mutdir / 'test.log').write_text(result.stdout + result.stderr, encoding='utf-8')
        if result.returncode == 0 or ('FAIL: ' + expected) not in result.stdout:
            raise Failure('nine_slice_%s: expected assertion did not fail: %s' % (mname, expected))
        print('RED PROVED: nine_slice_' + mname, flush=True)
    return len(NINE_SLICE_MUTATIONS)


PROOFS = {'proof_nine_slice': proof_nine_slice, 'proof_skin_file': proof_skin_file, 'proof_context': proof_context, 'proof_font_backend': proof_font_backend, 'proof_core_widgets': proof_core_widgets,
          'proof_inspector_style': proof_inspector_style, 'proof_platform': proof_platform,
          'proof_text_editing': proof_text_editing, 'proof_windows': proof_windows}


def main():
    if '--list' in sys.argv:
        for n in SUITES:
            print(n)
        return 0
    need_compiler()
    BUILD.mkdir(parents=True, exist_ok=True)
    names = [n for n in SUITES if ONLY is None or n in ONLY]
    results = []
    failed = False
    start = time.time()
    if ONLY is None:
        for cname, cfn in COMPILE_ONLY + (GCC_ONLY_COMPILE if GCC else []):
            try:
                note = cfn()
                results.append(('PASS', cname, note, ''))
                print('PASS %s: %s' % (cname, note), flush=True)
            except Failure as f:
                failed = True
                results.append(('FAIL', cname, str(f), ''))
                print('FAIL %s: %s' % (cname, f), flush=True)
    for n in names:
        t0 = time.time()
        try:
            last = run_suite(n, SUITES[n])
            results.append(('PASS', n, last, '%.0fs' % (time.time() - t0)))
            print('PASS %s: %s' % (n, last), flush=True)
        except Failure as f:
            failed = True
            results.append(('FAIL', n, str(f), ''))
            print('FAIL %s: %s' % (n, f), flush=True)
    if not NO_PROOF:
        for n in names:
            proof = SUITES[n].get('proof')
            if not proof or not any(r[1] == n and r[0] == 'PASS' for r in results):
                continue
            try:
                count = PROOFS[proof](n, SUITES[n], BUILD / n)
                results.append(('PASS', n + ' proofs', '%s disabled behaviours detected' % (count or 'all'), ''))
                print('PASS %s proofs: %s detected' % (n, count), flush=True)
            except (Failure, AssertionError, subprocess.TimeoutExpired) as f:
                failed = True
                results.append(('FAIL', n + ' proofs', str(f), ''))
                print('FAIL %s proofs: %s' % (n, f), flush=True)
    print('\n===== gui native test summary (%s) =====' % STD)
    for status, n, detail, took in results:
        print('%s %s: %s %s' % (status, n, detail, took))
    if GCC:
        kinds = warning_tally()
        print('g++ warnings (every build log, each file:line counted once): ' +
              (', '.join('%s %d' % (k, kinds[k]) for k in sorted(kinds)) or 'none'))
    print('total: %d passed, %d failed in %.0fs' % (sum(1 for r in results if r[0] == 'PASS'),
                                                  sum(1 for r in results if r[0] == 'FAIL'), time.time() - start))
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
