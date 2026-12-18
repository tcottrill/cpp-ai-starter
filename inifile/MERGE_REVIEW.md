# iniFile + layered_settings: review list

Status: ON HOLD. Nothing here is to be built until the owner has reviewed it
and said go. Started 2026-12-06; last updated 2026-12-07.

## The parked proposal

Merge `shared\layered_settings` (`layset::Store`, from AAE's
input settings work) and this library into one.

- The owner likes the `layset::Store` design: one object per file, with a key
  looked up across a chain of sections. So the `Store`-style class would be the
  engine.
- The existing `get_config_*` / `set_config_*` functions would become thin
  wrappers over one global `Store`, so no caller in any program changes.
- Owner's concern (2026-12-06): "not sure if I want to make the ini file code
  that heavy yet", with other work ahead of it.

## Behavior differences to settle first

The two parsers disagree today, and AAE's input code depends on the `Store`
behavior, so its callers need checking before either is chosen.

1. **Lines that cannot be parsed.** `layered_settings` drops them on save;
   `iniFile` keeps them verbatim. Keeping them is safer.
2. **Bad or empty values.** `layered_settings` returns the caller's default for
   a non-numeric value and silently rewrites odd keys; `iniFile` returns 0 and
   rejects the write. Allegro goes further and treats an empty value (`key=`)
   as missing, which is friendlier for hand-edited files but means an empty
   string can never be stored on purpose.

## Ideas from Allegro 4's config.c (added 2026-12-07)

Read from `C:\allegro4r6\allegro-4.4.3.1\allegro\src\config.c`. Ideas only; no
code is to be copied.

1. **A file stack, or several files open at once**
   (`push_config_state` / `pop_config_state`). Switch to another config file
   and return to the previous one without reloading it. AAE does this by hand:
   it calls `SetIniFile` to hop between `aae.ini`, `video.ini` and the game
   ini, and every call re-reads the file from disk. This is the strongest
   argument for the `Store` design.
2. **Loading from memory** (`set_config_data`). Parse a config from a block of
   text instead of a file. Lets a program ship built-in defaults as a string,
   and lets tests run without touching the disk.
3. **An override layer** (`override_config_file`). Lookups check an override
   config first, then the main one. The same idea as `Store::Resolve`, but
   across files instead of across sections: a command-line or per-game file
   wins over the main ini.
4. **Number parsing with base detection.** `get_config_int` accepts `0x1F` as
   well as decimal, and there is a separate hex getter. Ours reads decimal
   only. Useful for DIP switch and address values.

## From Allegro, deliberately NOT wanted

- `#` ending a key name or starting a comment mid-line (the bug that truncated
  device paths here).
- Saving in place by truncating the real file.
- Returning pointers into internal storage.
- Fixed limits (256-character section names, four stack slots) and file-scope
  global state.
- Section hooks (callbacks that take over a whole section).

## Also waiting on this library

- **One other program** keeps its own ini copy. It needs case-insensitive names (now
  available: `ini_set_case_insensitive`) and quote unwrapping
  (`"C:\My Dir"` read back without the quotes), which this library does not
  have. Proposed as an off-by-default switch; not approved.
