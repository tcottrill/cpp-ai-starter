#!/usr/bin/env python3
"""glgen: generate a program's own OpenGL / WGL loader from the Khronos registry.

Master copy: shared\\glgen (a program may vendor glgen.py next to its
glgen.json and keep it byte-identical with the master).

Reads registry/gl.xml and wgl.xml (next to this script, or --registry DIR), scans the
program's sources for the gl*/GL_*/wgl*/WGL_* names they use (plus an optional extra-names
file), and writes aae_gl.h, aae_gl.c, aae_wgl.h, aae_wgl.c. File names and symbol prefixes
(aaegl_, aaewgl_, AAEGL_) are fixed for every program; only the program name in banners
and comments comes from the config.

The settings come from a JSON file (--config, default glgen.json next to this script):

    program      word used in generated text and messages, e.g. "AAE"
    scan         list of folders to scan
    skip_dirs    directory names skipped during the scan, e.g. ["3rdparty"]
    out_dir      folder the four files are written to
    extra_names  optional file of names always emitted
    root         optional; base folder for the relative paths above
                 (default: the config file's folder; a relative root is relative to that folder)

    python glgen.py                       write the four files
    python glgen.py --config PATH         use another config file
    python glgen.py --list                show what would be emitted, and what was dropped
    python glgen.py --check               compare with the files in the output folder, write nothing
    python glgen.py --out-dir DIR         write to DIR instead of the config's out_dir
    python glgen.py --registry DIR        registry folder (gl.xml, wgl.xml, REGISTRY_VERSION.txt)

Output is deterministic (registry order, LF line endings, no timestamps).
Standard library only, Python 3.8+.
"""
import argparse
import json
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

HERE = Path(__file__).resolve().parent
PROGRAM = "AAE"       # replaced by the config's "program" in main()
OUT_NAMES = ("aae_gl.h", "aae_gl.c", "aae_wgl.h", "aae_wgl.c")
SRC_EXT = {".c", ".cpp", ".h", ".hpp", ".inl"}
MAX_GL = (4, 6)       # newest GL feature level we accept
DIRECT_MAX = (1, 1)   # GL 1.0/1.1: plain prototypes, linked from opengl32/libGL.
                      # In wgl.xml the same rule means "WGL 1.0 core, comes from <windows.h>".
EXT_VER = (99, 0)     # sort key for "only required by an extension"

# Names the loaders themselves use; generation fails if they are not selected.
NEEDED = ["glGetString", "glGetIntegerv", "glGetStringi", "glGetError", "GL_VERSION",
          "GL_EXTENSIONS", "GL_NUM_EXTENSIONS", "GL_NO_ERROR",
          "wglGetExtensionsStringARB", "wglGetExtensionsStringEXT"]

# khrplatform.h types are replaced by plain C types so aae_gl.h does not need KHR/khrplatform.h.
KHRONOS = {"khronos_int8_t": "int8_t", "khronos_uint8_t": "uint8_t",
           "khronos_int16_t": "int16_t", "khronos_uint16_t": "uint16_t",
           "khronos_int32_t": "int32_t", "khronos_int64_t": "int64_t",
           "khronos_uint64_t": "uint64_t", "khronos_float_t": "float",
           "khronos_intptr_t": "intptr_t", "khronos_ssize_t": "ptrdiff_t",
           "khronos_uintptr_t": "uintptr_t", "khronos_usize_t": "size_t"}

# Include guards of every other GL header; aae_gl.h refuses to follow them and defines
# them all so a later <GL/gl.h>, <GL/glext.h> or <GL/glx.h> turns into a no-op.
GUARDS = ["__gl_h_", "__gl2_h_", "__GL_H__", "_GL_H", "__gl_gl_h_", "__X_GL_H", "__gltypes_h_",
          "__REGAL_H__", "__glext_h_", "__GLEXT_H_", "__gl_glext_h_", "__glcorearb_h_", "__gl_ATI_h_"]


def ver_tuple(s):
    """'4.6' -> (4, 6). Versions are compared as int tuples, never as strings or floats."""
    return tuple(int(x) for x in s.split("."))


def split_decl(elem):
    """Split a <proto>/<param>/<type> element into (text before <name>, name, text after).

    The registry mixes plain text, <ptype> and <name>; <apientry/> (calling convention
    placeholder inside function-pointer types) becomes AAEGL_APIENTRY. The 'before' part is the
    C type, the 'after' part is an array suffix such as [4].
    """
    before, after, name = [elem.text or ""], [], None
    cur = before
    for ch in elem:
        if ch.tag == "name":
            name = ch.text
            cur = after
        elif ch.tag == "apientry":
            cur.append("AAEGL_APIENTRY")
        else:                      # <ptype>
            cur.append(ch.text or "")
        cur.append(ch.tail or "")
    return "".join(before), name, "".join(after)


def squash(s):
    return " ".join(s.split())


class Registry:
    """One parsed registry file (gl.xml or wgl.xml), reduced to what the program may need."""

    def __init__(self, path, api):
        self.api = api
        root = ET.parse(str(path)).getroot()
        self.types = self._read_types(root)
        self.enums = {}       # name -> (value, suffix), first definition wins, registry order
        self.commands = {}    # name -> (return type, [param types])
        self.cmd_ver = {}     # name -> lowest feature version requiring it (EXT_VER = extension only)
        self.enum_req = set()
        for enums in root.findall("enums"):
            for e in enums.findall("enum"):
                # <enum api="gles2"> duplicates exist; take api-less or ours.
                if self._api_ok(e) and e.get("name") not in self.enums:
                    # type="u"/"ull" means the value needs a C integer suffix.
                    self.enums[e.get("name")] = (e.get("value"), e.get("type") or "")
        for cmd in root.find("commands").findall("command"):
            proto = split_decl(cmd.find("proto"))
            params = []
            for p in cmd.findall("param"):
                if self._api_ok(p):
                    b, _, a = split_decl(p)
                    params.append(squash(b + a))
            self.commands[proto[1]] = (squash(proto[0]), params)
        self._read_requirements(root)

    def _api_ok(self, e):
        return e.get("api") in (None, self.api)

    def _read_types(self, root):
        out = []
        for t in root.find("types").findall("type"):
            if not self._api_ok(t) or t.get("name") == "khrplatform":
                continue
            if not (t.text or "").strip() and len(t) == 0:
                continue            # placeholder such as <type name="BOOL"/> (comes from windows.h)
            before, name, after = split_decl(t)
            text = before + (name or "") + after
            text = re.sub(r"\bkhronos_\w+", lambda m: KHRONOS[m.group(0)], text)
            out.append(text.strip())
        return out

    def _read_requirements(self, root):
        """Collect names required by <feature api=gl, number<=4.6> and <extension supported=gl|glcore>.

        The compatibility profile is wanted (AAE uses glBegin and friends), so <remove> blocks
        are ignored. A <require api="gles2"> inside an extension is skipped.
        """
        for feat in root.findall("feature"):
            if feat.get("api") != self.api:
                continue
            ver = ver_tuple(feat.get("number"))
            if self.api == "gl" and ver > MAX_GL:
                continue
            self._take(feat, ver)
        for ext in root.iter("extension"):
            supported = ext.get("supported", "").split("|")
            if self.api in supported or (self.api == "gl" and "glcore" in supported):
                self._take(ext, EXT_VER)

    def _take(self, block, ver):
        for req in block.findall("require"):
            if not self._api_ok(req):
                continue
            for c in req.findall("command"):
                n = c.get("name")
                self.cmd_ver[n] = min(self.cmd_ver.get(n, EXT_VER), ver)
            for e in req.findall("enum"):
                self.enum_req.add(e.get("name"))


def scan_sources(roots, skip_dirs):
    """Return every gl*/GL_*/wgl*/WGL_* token in the program's sources (comments and strings
    included: an extra name costs one line, a missing one costs a compile error)."""
    token = re.compile(r"\b(?:gl[A-Z]\w*|GL_\w+|wgl[A-Z]\w*|WGL_\w+)")
    found = set()
    for base in roots:
        for p in base.rglob("*"):
            if p.suffix not in SRC_EXT or any(d in p.parts for d in skip_dirs) or p.name in OUT_NAMES:
                continue
            found.update(token.findall(p.read_bytes().decode("latin-1")))
    return found


def read_extra(path):
    names = set()
    for line in path.read_text(encoding="utf-8").splitlines():
        line = line.split("#", 1)[0].strip()
        if line:
            names.add(line)
    return names


class Selection:
    """What to emit from one registry, in registry order."""

    def __init__(self, reg, wanted):
        self.reg = reg
        self.direct = [n for n in reg.commands if n in wanted and n in reg.cmd_ver
                       and reg.cmd_ver[n] <= DIRECT_MAX]
        self.pointers = [n for n in reg.commands if n in wanted and n in reg.cmd_ver
                         and reg.cmd_ver[n] > DIRECT_MAX]
        self.enums = [n for n in reg.enums if n in wanted and n in reg.enum_req]
        picked = set(self.direct) | set(self.pointers) | set(self.enums)
        ours = lambda n: (n.startswith("wgl") or n.startswith("WGL_")) == (reg.api == "wgl")
        self.dropped = sorted(n for n in wanted if ours(n) and n not in picked)

    def reason(self, name):
        r = self.reg
        return "in registry, not for this api" if (name in r.commands or name in r.enums) \
            else "not in registry"


def pfn(name):
    return "PFN" + name.upper() + "PROC"


# ----------------------------------------------------------------------------- emitters

def banner(what, version_text):
    prov = "\n".join(" * " + l for l in version_text.strip().splitlines())
    return ("/* GENERATED by tools/glgen/glgen.py - do not edit. Re-run the script instead.\n"
            " * " + what + "\n *\n"
            " * Generated from the Khronos OpenGL Registry (Apache-2.0):\n" + prov + "\n */\n")


def enum_lines(sel, guard):
    out = []
    for n in sel.enums:
        value, kind = sel.reg.enums[n]
        value += kind                  # "u" / "ull" suffix
        if guard:                      # windows.h already defines a few WGL_ tokens
            out += ["#ifndef %s" % n, "#define %s %s" % (n, value), "#endif"]
        else:
            out.append("#define %s %s" % (n, value))
    return out


def pointer_decls(sel, prefix):
    out = []
    for n in sel.pointers:
        ret, params = sel.reg.commands[n]
        out.append("typedef %s (AAEGL_APIENTRY *%s)(%s);"
                   % (ret, pfn(n), ", ".join(params) or "void"))
    out.append("")
    for n in sel.pointers:
        out.append("extern %s %s%s;" % (pfn(n), prefix, n))
    out.append("")
    for n in sel.pointers:
        out.append("#define %s %s%s" % (n, prefix, n))
    return out


def gen_gl_h(sel, vtext):
    L = [banner("OpenGL declarations used by %s. Include this BEFORE any other GL header." % PROGRAM, vtext)]
    L += ["#ifndef AAE_GL_H_", "#define AAE_GL_H_", ""]
    L += ["#if " + " || \\\n    ".join("defined(%s)" % g for g in GUARDS),
          '#error "include aae_gl.h before any other OpenGL header (gl.h, glext.h, glew.h)"',
          "#endif", ""]
    L += ["#define %s" % g for g in GUARDS]
    L += ["", "#include <stddef.h>", "#include <stdint.h>", ""]
    L += ["/* Private calling-convention macros: APIENTRY/WINGDIAPI are not defined globally, so",
          "   <windows.h> can come before or after this header without redefinition warnings. */",
          "#ifdef _WIN32",
          "#  define AAEGL_APIENTRY __stdcall",
          "#  define AAEGL_API extern __declspec(dllimport)",
          "#else",
          "#  define AAEGL_APIENTRY",
          "#  define AAEGL_API extern",
          "#  ifndef APIENTRY",
          "#    define APIENTRY",
          "#  endif",
          "#  ifndef GLAPI",
          "#    define GLAPI extern",
          "#  endif",
          "#  ifndef GLAPIENTRY",
          "#    define GLAPIENTRY",
          "#  endif",
          "#endif", "",
          "#ifdef __cplusplus", 'extern "C" {', "#endif", ""]
    L += sel.reg.types + [""]
    L += enum_lines(sel, False) + [""]
    L += ["/* GL 1.0/1.1: linked directly against opengl32 / libGL. */"]
    for n in sel.direct:
        ret, params = sel.reg.commands[n]
        L.append("AAEGL_API %s AAEGL_APIENTRY %s(%s);" % (ret, n, ", ".join(params) or "void"))
    L += ["", "/* Everything newer: function pointers filled in by aaegl_load(). The macros hide the",
          "   aaegl_ prefix so calls read as usual and never collide with a libGL export. */"]
    L += pointer_decls(sel, "aaegl_")
    L += ["", LOADER_H,
          "#ifdef __cplusplus", "}", "#endif", "",
          "/* GLU (gluBuild2DMipmaps). On Windows glu.h needs APIENTRY, WINGDIAPI and CALLBACK;",
          "   define them only for the duration of the include if <windows.h> was not there. */",
          "#ifndef AAEGL_NO_GLU", "#ifdef _WIN32",
          "#ifndef APIENTRY", "#define AAEGL_APIENTRY_DEFINED", "#define APIENTRY __stdcall", "#endif",
          "#ifndef WINGDIAPI", "#define AAEGL_WINGDIAPI_DEFINED", "#define WINGDIAPI __declspec(dllimport)", "#endif",
          "#ifndef CALLBACK", "#define AAEGL_CALLBACK_DEFINED", "#define CALLBACK __stdcall", "#endif",
          "#endif", "#include <GL/glu.h>", "#ifdef _WIN32",
          "#ifdef AAEGL_APIENTRY_DEFINED", "#undef APIENTRY", "#undef AAEGL_APIENTRY_DEFINED", "#endif",
          "#ifdef AAEGL_WINGDIAPI_DEFINED", "#undef WINGDIAPI", "#undef AAEGL_WINGDIAPI_DEFINED", "#endif",
          "#ifdef AAEGL_CALLBACK_DEFINED", "#undef CALLBACK", "#undef AAEGL_CALLBACK_DEFINED", "#endif",
          "#endif", "#endif", "", "#endif /* AAE_GL_H_ */", ""]
    return "\n".join(L)


def gen_gl_c(sel, vtext):
    zero = "\n".join("    aaegl_%s = 0;" % n for n in sel.pointers)
    load = "\n".join('    AAEGL_LOAD(aaegl_%s, "%s");' % (n, n) for n in sel.pointers)
    body = LOADER_C.replace("@ZERO@", zero).replace("@LOAD@", load)
    return banner("OpenGL loader.", vtext) + GL_C_HEAD + pointer_defs(sel, "aaegl_") + body


def pointer_defs(sel, prefix):
    return "\n".join("%s %s%s = 0;" % (pfn(n), prefix, n) for n in sel.pointers) + "\n\n"


def gen_wgl_h(sel, vtext):
    L = [banner("WGL extension declarations used by %s (Windows only)." % PROGRAM, vtext)]
    L += ["#ifndef AAE_WGL_H_", "#define AAE_WGL_H_", "", "#ifdef _WIN32", "",
          "#ifndef WIN32_LEAN_AND_MEAN", "#define WIN32_LEAN_AND_MEAN", "#endif",
          "#include <windows.h>", '#include "aae_gl.h"', "",
          "#ifdef __cplusplus", 'extern "C" {', "#endif", ""]
    L += sel.reg.types + [""]
    L += enum_lines(sel, True) + [""]
    L += pointer_decls(sel, "aaewgl_")
    L += ["", "/* Context must be current on dc. Resolves the pointers above and reads the WGL extension",
          "   string (cached: it is per device context, so call again for another DC).",
          "   Returns 0 if no GL context is current. */",
          "int aaewgl_load(HDC dc);",
          "/* Whole-word match against the cached string, e.g. aaewgl_has_extension(\"WGL_EXT_swap_control\"). */",
          "int aaewgl_has_extension(const char* name);", "",
          "#ifdef __cplusplus", "}", "#endif", "", "#endif /* _WIN32 */", "", "#endif /* AAE_WGL_H_ */", ""]
    return "\n".join(L)


def gen_wgl_c(sel, vtext):
    zero = "\n".join("    aaewgl_%s = 0;" % n for n in sel.pointers)
    load = "\n".join('    AAEWGL_LOAD(aaewgl_%s, "%s");' % (n, n) for n in sel.pointers)
    body = WGL_C.replace("@ZERO@", zero).replace("@LOAD@", load)
    return banner("WGL loader.", vtext) + "\n#ifdef _WIN32\n\n" + WGL_C_HEAD \
        + pointer_defs(sel, "aaewgl_") + body + "\n#endif /* _WIN32 */\n"


# ----------------------------------------------------------------------------- fixed text

LOADER_H = """\
/* ---- Loader ---- */
typedef void* (*aaegl_getproc_fn)(const char* name);

extern int aaegl_major, aaegl_minor;    /* version of the current context, 0.0 before a load */
#define AAEGL_AT_LEAST(maj, min) \\
    (aaegl_major > (maj) || (aaegl_major == (maj) && aaegl_minor >= (min)))

/* A context must be current. Zeroes every pointer, then returns 0 if glGetString(GL_VERSION) is
   NULL (no context), else resolves all pointers through getproc (missing ones stay NULL, so
   callers check them), parses the version and returns 1. May be called again for a new context. */
int aaegl_load(aaegl_getproc_fn getproc);

/* aaegl_load with a built-in getproc: wglGetProcAddress on Windows; elsewhere eglGetProcAddress
   (if an EGL context is current) or glXGetProcAddressARB, found with dlsym. Returns 0 if none. */
int aaegl_load_default(void);

/* Asks the current context (glGetStringi on 3.0+, else the GL_EXTENSIONS string). Whole-word
   match, so "GL_EXT_texture" does not match "GL_EXT_texture3D". Needs a current context. */
int aaegl_has_extension(const char* name);
"""

GL_C_HEAD = """
#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#else
#  ifndef _GNU_SOURCE
#    define _GNU_SOURCE   /* RTLD_DEFAULT */
#  endif
#  include <dlfcn.h>
#endif
#include <string.h>
#include "aae_gl.h"

int aaegl_major = 0, aaegl_minor = 0;

"""

LOADER_C = """\
/* Stores getproc(name) into a function-pointer slot. memcpy avoids the object-to-function pointer
   cast that -pedantic and MSVC /W4 (C4054) complain about. Small values are the "not available"
   answers some wglGetProcAddress implementations give (0, 1, 2, 3, -1). */
static void aaegl_resolve(aaegl_getproc_fn getproc, const char* name, void* slot, size_t size)
{
    void* p = getproc(name);
    uintptr_t v = (uintptr_t)p;
    if (v < 4 || v == (uintptr_t)-1)
        p = 0;
    memcpy(slot, &p, size);
}
#define AAEGL_LOAD(sym, name) aaegl_resolve(getproc, name, &(sym), sizeof(sym))

int aaegl_load(aaegl_getproc_fn getproc)
{
    const char* ver;
    int i;

@ZERO@
    aaegl_major = 0;
    aaegl_minor = 0;
    if (!getproc)
        return 0;
    ver = (const char*)glGetString(GL_VERSION);
    if (!ver)
        return 0;

@LOAD@

    /* "4.6.0 NVIDIA ...", "3.3 (Core Profile) Mesa ...": skip to the first digit. */
    while (*ver && (*ver < '0' || *ver > '9'))
        ++ver;
    while (*ver >= '0' && *ver <= '9')
        aaegl_major = aaegl_major * 10 + (*ver++ - '0');
    if (*ver == '.')
    {
        ++ver;
        while (*ver >= '0' && *ver <= '9')
            aaegl_minor = aaegl_minor * 10 + (*ver++ - '0');
    }

    for (i = 0; i < 32 && glGetError() != GL_NO_ERROR; ++i)   /* drop errors from before/during load */
        ;
    return 1;
}

/* Whole-word search in a space separated list. */
static int aaegl_word_in(const char* list, const char* name)
{
    size_t len = strlen(name);
    const char* p = list;
    if (!list)
        return 0;
    while ((p = strstr(p, name)) != 0)
    {
        if ((p == list || p[-1] == ' ') && (p[len] == ' ' || p[len] == 0))
            return 1;
        ++p;
    }
    return 0;
}

int aaegl_has_extension(const char* name)
{
    if (!name || !*name)
        return 0;
    /* Core profiles have no GL_EXTENSIONS string; if glGetStringi is missing on 3.0+ fall back. */
    if (AAEGL_AT_LEAST(3, 0) && glGetStringi)
    {
        GLint n = 0, i;
        glGetIntegerv(GL_NUM_EXTENSIONS, &n);
        for (i = 0; i < n; ++i)
        {
            const char* e = (const char*)glGetStringi(GL_EXTENSIONS, (GLuint)i);
            if (e && strcmp(e, name) == 0)
                return 1;
        }
        return 0;
    }
    return aaegl_word_in((const char*)glGetString(GL_EXTENSIONS), name);
}

#ifdef _WIN32

static void* aaegl_wgl_getproc(const char* name)
{
    PROC f = wglGetProcAddress(name);
    void* p;
    memcpy(&p, &f, sizeof p);
    return p;
}

int aaegl_load_default(void)
{
    return aaegl_load(aaegl_wgl_getproc);
}

#else

typedef void (*aaegl_voidfn)(void);
typedef aaegl_voidfn (*aaegl_dynproc_fn)(const char*);   /* eglGetProcAddress / glXGetProcAddressARB */
typedef void* (*aaegl_current_fn)(void);                 /* eglGetCurrentContext */

static aaegl_dynproc_fn aaegl_dynproc = 0;

static void* aaegl_dyn_getproc(const char* name)
{
    aaegl_voidfn f;
    void* p;
    if (!aaegl_dynproc)
        return 0;
    f = aaegl_dynproc(name);
    memcpy(&p, &f, sizeof p);
    return p;
}

int aaegl_load_default(void)
{
    aaegl_current_fn current = 0;
    void* sym;

    aaegl_dynproc = 0;
    sym = dlsym(RTLD_DEFAULT, "eglGetCurrentContext");
    if (sym)
        memcpy(&current, &sym, sizeof sym);
    if (current && current())                      /* an EGL context is current: use EGL */
    {
        sym = dlsym(RTLD_DEFAULT, "eglGetProcAddress");
        if (sym)
            memcpy(&aaegl_dynproc, &sym, sizeof sym);
    }
    if (!aaegl_dynproc)
    {
        sym = dlsym(RTLD_DEFAULT, "glXGetProcAddressARB");
        if (sym)
            memcpy(&aaegl_dynproc, &sym, sizeof sym);
    }
    if (!aaegl_dynproc)
        return 0;
    return aaegl_load(aaegl_dyn_getproc);
}

#endif
"""

WGL_C_HEAD = """\
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "aae_wgl.h"

"""

WGL_C = """\
static char* aaewgl_ext_string = 0;   /* copy of the extension string, valid for the DC given to aaewgl_load */

static void aaewgl_resolve(const char* name, void* slot, size_t size)
{
    void* p;
    PROC f = wglGetProcAddress(name);
    uintptr_t v;
    memcpy(&p, &f, sizeof p);
    v = (uintptr_t)p;
    if (v < 4 || v == (uintptr_t)-1)       /* 0, 1, 2, 3, -1 mean "not available" */
        p = 0;
    memcpy(slot, &p, size);
}
#define AAEWGL_LOAD(sym, name) aaewgl_resolve(name, &(sym), sizeof(sym))

int aaewgl_load(HDC dc)
{
    const char* ext = 0;

@ZERO@
    free(aaewgl_ext_string);
    aaewgl_ext_string = 0;
    if (!wglGetCurrentContext())
        return 0;

@LOAD@

    if (wglGetExtensionsStringARB)
        ext = wglGetExtensionsStringARB(dc);
    else if (wglGetExtensionsStringEXT)
        ext = wglGetExtensionsStringEXT();
    if (ext)
    {
        size_t n = strlen(ext) + 1;
        aaewgl_ext_string = (char*)malloc(n);
        if (aaewgl_ext_string)
            memcpy(aaewgl_ext_string, ext, n);
    }
    return 1;
}

int aaewgl_has_extension(const char* name)
{
    size_t len;
    const char* p = aaewgl_ext_string;
    if (!name || !*name || !p)
        return 0;
    len = strlen(name);
    while ((p = strstr(p, name)) != 0)
    {
        if ((p == aaewgl_ext_string || p[-1] == ' ') && (p[len] == ' ' || p[len] == 0))
            return 1;
        ++p;
    }
    return 0;
}
"""


# ----------------------------------------------------------------------------- main

CONFIG_KEYS = {"program": str, "scan": list, "skip_dirs": list, "out_dir": str,
               "extra_names": str, "root": str}
CONFIG_REQUIRED = ("program", "scan", "skip_dirs", "out_dir")


def fail(msg, code=1):
    print("glgen: " + msg, file=sys.stderr)
    sys.exit(code)


def load_config(path, need_out_dir):
    """Read and validate the JSON config. Returns a dict with resolved Paths."""
    try:
        cfg = json.loads(path.read_text(encoding="utf-8-sig"))
    except OSError as e:
        fail("cannot read config %s: %s" % (path, e))
    except ValueError as e:
        fail("config %s is not valid JSON: %s" % (path, e))
    if not isinstance(cfg, dict):
        fail("config %s: top level must be a JSON object" % path)
    for k in cfg:
        if k not in CONFIG_KEYS:
            fail("config %s: unknown key \"%s\" (allowed: %s)" % (path, k, ", ".join(sorted(CONFIG_KEYS))))
    for k in CONFIG_REQUIRED:
        if k not in cfg:
            fail("config %s: missing key \"%s\"" % (path, k))
    for k, v in cfg.items():
        if not isinstance(v, CONFIG_KEYS[k]):
            fail("config %s: key \"%s\" must be %s" % (path, k, "a list of strings" if CONFIG_KEYS[k] is list
                                                       else "a string"))
        if CONFIG_KEYS[k] is list and not all(isinstance(x, str) for x in v):
            fail("config %s: key \"%s\" must be a list of strings" % (path, k))
    if not cfg["scan"]:
        fail("config %s: key \"scan\" must not be empty" % path)

    base = path.parent
    root = (base / cfg["root"]) if "root" in cfg else base
    root = root.resolve()
    if not root.is_dir():
        fail("config %s: root folder does not exist: %s" % (path, root))

    def rel(s):
        return (root / s).resolve()      # an absolute s replaces root

    cfg["scan_paths"] = [rel(s) for s in cfg["scan"]]
    for s, p in zip(cfg["scan"], cfg["scan_paths"]):
        if not p.is_dir():
            fail("config %s: scan folder does not exist: %s" % (path, p))
    cfg["out_path"] = rel(cfg["out_dir"])
    if need_out_dir and not cfg["out_path"].is_dir():
        fail("config %s: out_dir does not exist: %s" % (path, cfg["out_path"]))
    cfg["extra_path"] = None
    if "extra_names" in cfg:
        cfg["extra_path"] = rel(cfg["extra_names"])
        if not cfg["extra_path"].is_file():
            fail("config %s: extra_names file does not exist: %s" % (path, cfg["extra_path"]))
    return cfg


def main():
    global PROGRAM
    ap = argparse.ArgumentParser(description="Generate a program's OpenGL/WGL loader from the Khronos registry.")
    ap.add_argument("--config", help="JSON config file (default: glgen.json next to this script)")
    ap.add_argument("--registry", help="folder with gl.xml, wgl.xml, REGISTRY_VERSION.txt (default: registry next to this script)")
    ap.add_argument("--out-dir", help="write (or --check against) this folder instead of the config's out_dir")
    ap.add_argument("--list", action="store_true", help="show selected and dropped names, write nothing")
    ap.add_argument("--check", action="store_true",
                    help="compare generated output with the files in the output folder; exit 1 if any differ")
    args = ap.parse_args()

    if args.config:
        cfg_path = Path(args.config).resolve()
    else:
        cfg_path = HERE / "glgen.json"
        if not cfg_path.is_file():
            fail("no config given and %s does not exist; pass --config PATH to a glgen.json "
                 "(see README.md)" % cfg_path, 2)
    cfg = load_config(cfg_path, need_out_dir=not args.out_dir)
    PROGRAM = cfg["program"]

    reg_dir = Path(args.registry).resolve() if args.registry else HERE / "registry"
    for f in ("gl.xml", "wgl.xml", "REGISTRY_VERSION.txt"):
        if not (reg_dir / f).is_file():
            fail("registry file not found: %s" % (reg_dir / f))
    vtext = (reg_dir / "REGISTRY_VERSION.txt").read_text(encoding="utf-8")
    scanned = scan_sources(cfg["scan_paths"], cfg["skip_dirs"])
    wanted = scanned | (read_extra(cfg["extra_path"]) if cfg["extra_path"] else set())

    gl = Selection(Registry(reg_dir / "gl.xml", "gl"), wanted)
    wgl = Selection(Registry(reg_dir / "wgl.xml", "wgl"), wanted)

    for n in NEEDED:
        if n not in gl.direct + gl.pointers + gl.enums + wgl.pointers:
            sys.exit("glgen: loader needs %s but it was not selected (check extra_names.txt)" % n)

    if args.list:
        for title, sel in (("GL", gl), ("WGL", wgl)):
            print("%s: %d direct prototypes%s, %d pointer commands, %d enums"
                  % (title, len(sel.direct), " (WGL 1.0 core, not emitted)" if sel is wgl else "",
                     len(sel.pointers), len(sel.enums)))
            if sel is gl:
                print("  direct:  " + " ".join(sel.direct))
            print("  pointer: " + " ".join(sel.pointers))
            print("  enums:   " + " ".join(sel.enums))
            core = [n for n in wanted if sel is wgl and n in sel.reg.cmd_ver and sel.reg.cmd_ver[n] <= DIRECT_MAX
                    and n in sel.reg.commands]
            if core:
                print("  WGL 1.0 core (from <windows.h>, not emitted): " + " ".join(sorted(core)))
            core = set(core)
            print("  dropped: " + " ".join("%s [%s]" % (n, sel.reason(n)) for n in sel.dropped if n not in core))
        return

    out = Path(args.out_dir).resolve() if args.out_dir else cfg["out_path"]
    files = {"aae_gl.h": gen_gl_h(gl, vtext), "aae_gl.c": gen_gl_c(gl, vtext),
             "aae_wgl.h": gen_wgl_h(wgl, vtext), "aae_wgl.c": gen_wgl_c(wgl, vtext)}
    if args.check:
        bad = []
        for name, text in files.items():
            p = out / name
            if not p.is_file():
                bad.append("%s (missing)" % p)
            elif p.read_bytes() != text.encode("utf-8"):
                bad.append("%s (differs)" % p)
        for b in bad:
            print("glgen: " + b)
        if bad:
            sys.exit(1)
        print("glgen: all four files are up to date in %s" % out)
        return
    out.mkdir(parents=True, exist_ok=True)
    for name, text in files.items():
        (out / name).write_bytes(text.encode("utf-8"))   # bytes: keep LF line endings on Windows
        print("wrote %s (%d lines)" % (out / name, text.count("\n")))


if __name__ == "__main__":
    main()
