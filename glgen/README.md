# glgen: shared OpenGL loader generator

Master location: `shared\glgen`.

`glgen.py` reads the Khronos registry (`registry/gl.xml`, `registry/wgl.xml`) and writes a small
OpenGL/WGL loader containing only the names one program uses:

    aae_gl.h    portable GL declarations + loader API
    aae_gl.c    loader (Windows and Linux, X11/GLX and Wayland/EGL)
    aae_wgl.h   WGL extension declarations (Windows only)
    aae_wgl.c   WGL loader (Windows only)

Standard library only, Python 3.8+. The generator never uses the network.

## Why each program generates its own loader

A loader holds one function pointer and one `#define` per GL name, so a program that links a
generic loader carries hundreds of names it never calls. glgen scans the program's own sources and
emits only the names found there. The generator and the registry are shared, so there is one place
to fix a bug and one place to update the registry; every program just re-runs it and commits its
own output.

The file names and symbol prefixes are the same for every program on purpose: `aae_gl.*`,
`aae_wgl.*`, `aaegl_`, `aaewgl_`, `AAEGL_`, and the include guards (`AAE_GL_H_`). Only the program
name in banners and comments comes from the config.

## Config file (glgen.json)

Keys (JSON has no comments, so they are described here). Unknown keys, missing required keys,
wrong types and folders that do not exist are errors with a one-line message.

| key | required | meaning |
| --- | --- | --- |
| `program` | yes | word used in generated text and messages (banners, comments) |
| `scan` | yes | list of folders to scan for names |
| `skip_dirs` | yes | directory names skipped during the scan (any path component with that exact name); may be `[]` |
| `out_dir` | yes | folder the four files are written to; the four generated file names are excluded from the scan wherever they are |
| `extra_names` | no | file of names always emitted (one per line, `#` comments) |
| `root` | no | base folder for the relative paths above; relative to the config file's folder; default is the config file's folder |

Relative paths in `scan`, `out_dir` and `extra_names` are relative to `root` (an absolute path is
used as is).

Example (config in `tools/glgen/`, paths relative to the repository root):

    {
      "program": "AAE",
      "root": "../..",
      "scan": ["aae/aae", "aae/system"],
      "skip_dirs": ["3rdparty"],
      "out_dir": "aae/system/graphics",
      "extra_names": "tools/glgen/extra_names.txt"
    }

This is `examples/aae/glgen.json`; `examples/aae/extra_names.txt` is AAE's extra-names file.

## Command line

    python glgen.py [--config PATH] [--registry DIR] [--out-dir DIR] [--list] [--check]

- `--config PATH`: the JSON file. Default: `glgen.json` next to the script. If it does not exist the
  script says so and exits with code 2.
- `--registry DIR`: folder holding `gl.xml`, `wgl.xml`, `REGISTRY_VERSION.txt`. Default: `registry`
  next to the script.
- `--out-dir DIR`: write to (or `--check` against) this folder instead of the config's `out_dir`. The
  scan is unchanged, so generating into a temp folder scans exactly the same sources.
- `--list`: show what is selected and what was dropped; writes nothing.
- `--check`: generate in memory, compare with the files in the output folder, print which differ or
  are missing, exit 1 if any, 0 otherwise; writes nothing. Useful in CI or a pre-commit step.

Output is deterministic: registry order, LF line endings, no timestamps. Re-running with unchanged
sources must leave `git diff` empty.

## Two ways to use it

1. Run the shared copy with `--config`:

       python shared\glgen\glgen.py --config C:\path\to\program\tools\glgen\glgen.json

   The registry used is the shared one.
2. Vendor it: copy `glgen.py` and `registry/` into the program's `tools/glgen/`, put `glgen.json`
   next to it, and run `python tools/glgen/glgen.py` with no arguments. Keep `glgen.py` (and the
   registry) byte-identical with the master; fix bugs in the master first and copy it over.

Re-run it whenever the program starts using a new `gl*`, `GL_*`, `wgl*` or `WGL_*` name (otherwise
the build fails with an undeclared identifier), then commit the regenerated files.

`tests\check_aae.bat <AAE repo path>` runs the shared script against the AAE repo into a temp
folder and compares the four files byte for byte with the ones committed there (PASS/FAIL per
file, nonzero exit on any FAIL). It writes nothing into the repo.

## How names are chosen

1. Every `gl[A-Z]*`, `GL_*`, `wgl[A-Z]*`, `WGL_*` token in the `scan` folders (`.c .cpp .h .hpp
   .inl`, skipping `skip_dirs` and the generated files) is collected. Comments and strings are not
   stripped on purpose.
2. Names in the `extra_names` file are added (the loaders' own needs, names used only through
   macros). The loaders need `glGetString`, `glGetIntegerv`, `glGetStringi`, `glGetError`,
   `GL_VERSION`, `GL_EXTENSIONS`, `GL_NUM_EXTENSIONS`, `GL_NO_ERROR`, `wglGetExtensionsStringARB` and
   `wglGetExtensionsStringEXT`; generation fails if any of them is not selected, so a program's extra
   file must list them (see `examples/aae/extra_names.txt`).
3. A name is kept if the registry requires it in a `gl` feature up to 4.6 (compatibility profile,
   `<remove>` is ignored) or in an extension supported by `gl`/`glcore`. WGL: any wgl feature or
   extension. WGL 1.0 core calls (`wglCreateContext`, ...) come from `<windows.h>` and are not emitted.
4. GL 1.0/1.1 commands are plain prototypes (linked from opengl32 / libGL). Everything newer is a
   function pointer `aaegl_glXxx` with a `#define glXxx aaegl_glXxx`. WGL pointers use `aaewgl_`.

`--list` prints the dropped names too: extension name strings, GLX calls and non-GL words such as
`glPrint` are expected there; anything else is probably a typo.

## Using the generated code

- Include `aae_gl.h` before any other GL header (it errors otherwise). It includes `<GL/glu.h>`
  unless `AAEGL_NO_GLU` is defined. `aae_wgl.h` includes `<windows.h>` and `aae_gl.h` itself.
- With a context current: `aaegl_load(getproc)` or `aaegl_load_default()`, then on Windows
  `aaewgl_load(hdc)`. Missing pointers stay NULL, so check the ones that matter.
  `aaegl_major`/`aaegl_minor` and `AAEGL_AT_LEAST(maj, min)` give the context version;
  `aaegl_has_extension("GL_...")` and `aaewgl_has_extension("WGL_...")` test extensions.
- The loader logs nothing; callers log which getproc they used.
- Linux: `aae_gl.c` uses `dlsym`; link with `-ldl` on glibc older than 2.34, plus libGL for the
  GL 1.0/1.1 calls.

## Updating the registry

Download the two files from
`https://raw.githubusercontent.com/KhronosGroup/OpenGL-Registry/main/xml/` into `registry/`, update
`registry/REGISTRY_VERSION.txt` (URLs, commit sha, dates; it is copied into the generated banners),
run the generator for every program that uses it, and review each diff. Programs that vendor a
copy of the registry must copy the new files over.

## Registry quirks the script handles

- `api="gles1|gles2"` attributes on enums, params and require blocks are skipped; `api="gl"` or none is kept.
- `<apientry/>` inside types (GLDEBUGPROC) becomes `AAEGL_APIENTRY` (`__stdcall` on Windows).
- `khronos_*` types become `<stdint.h>`/`<stddef.h>` types; `KHR/khrplatform.h` is not needed.
- Enum `type="u"` / `"ull"` becomes a `u` / `ull` literal suffix.
- Feature numbers are compared as int tuples, never as floats or strings.
- Prototypes and `PFN...PROC` typedefs are emitted without parameter names.

## License note

The registry is Apache-2.0 licensed (SPDX-License-Identifier: Apache-2.0); the generated files
carry that note in their banner.

The generated banner text reads "GENERATED by tools/glgen/glgen.py"; that path is fixed in the
script so the output stays byte-identical across programs, so keep the script at that path in a
vendored copy.
