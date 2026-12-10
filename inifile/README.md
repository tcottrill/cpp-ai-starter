# inifile

A small ini-file library for C++17 programs. Two files (`iniFile.h`,
`iniFile.cpp`), standard library only (plus `<windows.h>` on Windows for the
atomic file replace). It replaces the per-project copies of `iniFile.cpp`.

## File format

* `[section]` headers, `key=value` lines. Section and key names are
  **case-sensitive** by default. `ini_set_case_insensitive(true)` makes them
  case-insensitive (ASCII letters; the spelling in the file is kept, values are
  never folded). Call it once at startup, before `SetIniFile`.
* Comments are **full-line only**: a line whose first non-blank character is
  `;` or `#`. There is no inline comment stripping, so values may contain `;`,
  `#`, `=` and spaces (Windows device paths do).
* Keys must not contain spaces or tabs. A line with such a key, or without `=`,
  is kept verbatim and ignored by lookups.
* A repeated key in a section: the last value wins. A repeated `[section]`
  merges into the first one.
* Paths are **UTF-8** `std::string` / `const char*`, with no length limit.
  There is a single global current file (`SetIniFile`). Not thread-safe.
* A UTF-8 BOM at the start of the file is accepted and not written back. CRLF
  input is fine; output uses the platform's text mode (CRLF on Windows).
* A missing file reads as empty data, not an error.

### Layout rules on save

The file order of sections and lines is kept; new sections go at the end, new
keys go after the last key of their section. On save:

* one blank line before each `[section]`, except directly after a comment line,
  so a comment block above a header stays attached to it (a comment block that
  had a blank line after it keeps one blank line);
* trailing blank lines of a section are dropped (blank lines in the middle stay);
* the file ends with a single newline.

Load, save, load, save gives byte-identical files; they never grow.

The file is written to `<path>.tmp` and then swapped in
(`MoveFileExW` on Windows, `rename` elsewhere), so a crash or full disk never
leaves a half-written config. On failure the temp file is removed and the
existing file is untouched.

## API

```cpp
void SetIniFile(const char* utf8Path);   // saves pending batched changes to the old file first
void ReloadIniFile();                     // same, then re-reads
bool has_config_section(const char* / const std::string&);

int   get_config_int   (section, key, default);
float get_config_float (section, key, default);
bool  get_config_bool  (section, key, default);
char* get_config_string(section, key, default);       // new[]: caller delete[]s
std::string get_config_string(const std::string&, const std::string&, const std::string&);

bool set_config_int / _float / _bool / _string (section, key, value);   // both const char* and std::string forms

void ini_begin_batch();   bool ini_end_batch();       // nestable; IniBatch is the RAII form
void ini_set_log_callback(void (*)(const char* message));
void ini_set_case_insensitive(bool enabled);          // off by default; global
```

* Reads accept null pointers (null section/key is `""`). A missing key returns
  the caller's default exactly. Numbers are parsed locale-independently; the
  longest numeric prefix is used, so `5 ; fast` reads as 5, and non-numeric
  text reads as 0. Bool is true for `true`, `1`, `yes`, `on` in any case; any
  other present value is false.
* Setters return `true` if the value was accepted (and, if a save happened, the
  save worked). A write is rejected (logged, `false`) for an empty key, a key
  starting with `;`, `#` or `[`, a key containing space, tab, `=` or a newline,
  or a value or section containing a newline. Values are stored with leading and
  trailing spaces/tabs trimmed. Writing the value a key already has does
  nothing. Floats are written shortest round-trip in fixed notation
  (`0.5`, `100`, `0.0000001`); bools as `True`/`False`.
* Without a batch every successful change is saved immediately. Between
  `ini_begin_batch()` and the outermost `ini_end_batch()` the setters only change
  memory; the file is written once at the end, and `ini_end_batch()` reports
  whether that worked.
* The library never includes a project header. Messages go to the callback, or
  to stderr if none is set.

```cpp
static void MyLog(const char* msg) { LOG_ERROR("%s", msg); }

ini_set_log_callback(MyLog);
SetIniFile(utf8Path.c_str());
{
    IniBatch batch;                          // one file write for all of these
    set_config_int("video", "width", 1280);
    set_config_bool("video", "vsync", true);
}                                            // written here
```

## Differences from the older per-project copies

* `set_config_*` return `bool` (were `void`); existing callers still compile.
* Paths are UTF-8; new code should pass `path.u8string()` (convert the
  `char8_t` result to `std::string` under C++20). Older callers that pass an
  ANSI `path.string()` keep working on Windows: a path that is not well-formed
  UTF-8 is read as an ANSI-code-page string.
* No `sys_log.h` dependency; use `ini_set_log_callback`.
* Writing an identical value is skipped (no file write).
* `on` is accepted as true.
* Keys containing a tab are rejected on write and not parsed as keys on load.
* Sections keep file order (the old copies sorted them alphabetically), and
  internal helpers are no longer exported as global symbols.
* Numbers no longer depend on the C locale; small floats such as `1e-7` survive.

## Tests

`tests\build_and_run.bat [c++17|c++20]` builds `tests\build\inifile_tests.exe`
with MSVC (`/W4`) and runs it; the exit code is nonzero if any check fails. On
Linux: `g++ -std=c++17 -Wall -Wextra -I. tests/inifile_tests.cpp iniFile.cpp -o /tmp/t && /tmp/t`.

## Vendoring

Programs vendor a copy of `iniFile.h` and `iniFile.cpp` and must keep it in sync
with this master copy in `shared\inifile`.
