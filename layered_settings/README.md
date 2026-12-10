# layered_settings

Portable, dependency-free ini store for layered settings. Two files
(`layered_settings.h`, `layered_settings.cpp`), plain C++17, standard library
only. No globals, no platform code. Namespace `layset`. Not thread safe: use it
from one thread.

## What it does

Loads an ini file into memory, lets a program read and change values, and
writes the file back without losing anything it did not understand. Its main
use is layered settings: ask for a key across a chain of sections and the first
section that has it wins (for example game section, then device section).

## API

```cpp
layset::Store s;
s.Load(path);                                  // missing file: true, empty store
s.Set("device X", "deadzone", "20");           // new sections and keys append
int dz = s.GetInt("device X", "deadzone", 10); // bad number -> default
std::string v;
if (s.Resolve("deadzone", {"game g gamepad", "device X"}, &v)) { ... }  // first wins
std::vector<std::string> ks = s.Keys("device X");   // keys of one section, file order
s.Save(path);                                  // writes path.tmp, then renames over path
```

Also: `HasSection`, `Has`, `GetString`, `GetFloat`, `SetInt`, `Erase`,
`EraseSection`, `Sections`, `MalformedLines`, `Empty`.

## File format rules

* `[name]` runs from the first `[` to the LAST `]` on the line, so names may
  contain spaces and brackets.
* `key=value` splits at the first `=`; keys and values are trimmed of spaces
  and tabs.
* Whole-line comments (`;` or `#` first) are kept and written back. There are
  no inline comments.
* Order is file order. Unknown sections and keys survive a Save, so a newer
  build's keys are kept by an older one.
* Lines over 4096 bytes and lines that are neither `[..]` nor `key=value` are
  skipped and counted in `MalformedLines()`.
* `Set` cannot forge lines: control characters become spaces, `=` in a key
  becomes `_`, a key starting with `;`, `#` or `[` gets a `_` prefix, and an
  empty section or key does nothing.
* `Load` of a missing file succeeds with an empty store; it fails only when an
  existing file cannot be read. `Save` is atomic (temp file then rename) and
  leaves the old file untouched on any failure.

## Vendoring and sync rule

Programs vendor a byte-identical copy of `layered_settings.h` and
`layered_settings.cpp` and keep it in sync with this master copy in
`shared\layered_settings`. Never edit the vendored copy alone:
change the master, run its test, then copy. Check with `fc /b`. AAE vendors it
as `aae/system/util/layered_settings.h/.cpp` (used for `input_devices.ini`).

## Test

`tests\build.bat` builds and runs `tests\test_layered_settings.exe`, then
deletes the build output. The test source is the AAE one with a single changed
line: it includes `microtest.h`, a copy of AAE's
`aae/system/audio/tests/microtest.h` kept in `tests\`, instead of the
AAE-relative path.
