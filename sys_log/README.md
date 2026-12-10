# sys_log

A small asynchronous logging library for C++17 programs. Two files
(`sys_log.h`, `sys_log.cpp`), standard library only (plus `<windows.h>` on
Windows for the console and file sharing). It replaces the per-program copies
of `sys_log`.

## Threading model

* Callers format the message into one finished line and push it on a queue.
* One writer thread owns all file and console I/O; callers never block on it.
* The writer swaps the whole queue out under the queue mutex, writes the batch
  with the lock released, and calls `fflush` once per batch.
* A lifecycle mutex serializes `open`, `close` and `flush` and is held through
  the writer's join. The `running` flag changes only under the queue mutex.
* All state lives in one heap object that is never freed, so there is no
  static-destruction-order hazard and no joinable thread destroyed at exit.

## API

```cpp
bool  Log::open(const std::string& utf8Path);   // truncates; false if it cannot be opened
void  Log::close();                              // drains, flushes, closes; idempotent
void  Log::flush();                              // returns once everything accepted so far is on disk
void  Log::write(Level, file, function, line, format, ...);   // use the macros
void  Log::setLevel(Level);   Level Log::getLevel();           // default Debug
void  Log::setConsoleOutputEnabled(bool);        // default on, plain text
void  Log::setTimestampsEnabled(bool);           // default off
void  Log::setMaxQueuedMessages(size_t);         // backlog cap, default 65536, 0 means 1

LogOpen(f)  LogClose()  LOG_DEBUG(...)  LOG_INFO(...)  LOG_WARN(...)  LOG_ERROR(...)
```

`Level` is `Debug`, `Info`, `Warn`, `Error`, `Off`. `Off` suppresses everything.
`open()` on a running logger drains the old file, closes it, then opens the new
one. `Log::close` is registered with `std::atexit` by the first successful
`open()`, so a program that returns from `main` without closing still writes
everything.

## Line format

```
LEVEL (file.cpp:123 function) - message
```

Level strings are `DEBUG`, `INFO `, `WARN `, `ERROR` (five characters, so
`INFO ` is followed by two spaces before the parenthesis). `file` is the base
name of `__FILE__` (both `/` and `\` are recognized). Every line ends with `\n`
(CRLF on Windows, text mode). With timestamps on, the line starts with
`[YYYY-MM-DD HH:MM:SS.mmm] ` in local time, taken on the calling thread when
`LOG_*` is called.

## Queueing and drop notices

* Before `open()`, after `close()`, or after a failed `open()`, messages wait in
  the queue, at most 4096. Further ones are counted. When a file opens, the
  notice `WARN  (sys_log) - <N> earlier message(s) dropped while no log file was open`
  is written after the kept messages.
* While a writer is running the queue holds at most `setMaxQueuedMessages()`
  entries (default 65536). Further messages are dropped and counted, never
  blocking the caller. Before the writer next writes anything it emits
  `WARN  (sys_log) - <N> message(s) dropped: log queue full`.
* The notices carry no timestamp.

## Message size

Messages are formatted into a 1 KB stack buffer. A longer message is formatted
again into a heap buffer of the exact size, up to 64 KB; beyond that it is cut
and ends with ` ...[truncated]`. A bad format yields `(sys_log: format error)`.
A null format string is ignored; a null file or function name counts as empty.
`Log::write` never throws and preserves the caller's `errno` (and
`GetLastError()` on Windows), so a program can log right after a failing call
and read the error code afterwards.

## Console and colors

* Mirroring to stdout is on by default, as plain text, written by the writer
  thread in file order and flushed once per batch.
* `setConsoleOutputEnabled(true)` turns mirroring on and colors on if stdout is a
  terminal (grey debug, bright white info, bright yellow warn, bright red
  error). Output that is redirected to a file or pipe never gets escape codes.
* `setConsoleOutputEnabled(false)` turns mirroring and colors off.
* Windows: the first `setConsoleOutputEnabled(true)` allocates a console if the
  process has none (a GUI-subsystem program), reopens stdout/stderr to it, and
  enables ANSI processing. If that fails, colors stay off.

## Timestamps

Off by default; `setTimestampsEnabled(true)` switches them at run time. A build
that compiles `sys_log.cpp` with `-DLOG_WITH_TIMESTAMP` starts with them on.
The old "define `LOG_WITH_TIMESTAMP` before including the header" never worked,
because only `sys_log.cpp` reads the macro.

## Paths

The path is UTF-8. On Windows, a path that is not well-formed UTF-8 is read as
an ANSI-code-page string, because older callers pass `path::string()`. The file
is opened with `_wfsopen` and `_SH_DENYWR`, so other programs can read the log
while it is open.

## Differences from the older per-program copies

* One `fflush` per drained batch instead of one per message. After a hard crash
  or `abort()` the newest messages can be missing. Call `Log::flush()` before a
  deliberate abort, `_exit`, or in a crash handler.
* Messages up to 64 KB are kept whole (the old copies silently cut at 2 KB).
* Timestamps are a run-time switch with millisecond resolution.
* A backlog cap while running, with a drop notice.
* `errno` and `GetLastError()` are preserved across `Log::write`.
* Colors only when stdout is a terminal.
* Reopening a running logger is safe, and so is exiting without `close()`.
* The `running` flag is always changed under the queue mutex (the old copy set
  it outside, which could lose a wakeup and hang in `join`).
* New: `flush()`, `getLevel()`, `setTimestampsEnabled()`, `setMaxQueuedMessages()`.
* Windows file sharing: the log can be read while open.

## Unit tests that do not link sys_log.cpp

`sys_log.h` has no inline code that calls other `Log` functions, so a test can
link without `sys_log.cpp` and supply a stub with exactly this signature:

```cpp
void Log::write(Level, const char*, const char*, int, const char*, ...) {}
```

## Tests

`tests\build_and_run.bat [c++17|c++20]` builds `tests\build\sys_log_tests.exe`
with MSVC (`/W4`) and runs it; the exit code is nonzero if any check fails. On
Linux:

```
g++ -std=c++17 -Wall -Wextra -pthread -I. tests/sys_log_tests.cpp sys_log.cpp -o /tmp/t && /tmp/t
```

Add `-fsanitize=thread -g` to look for data races. The test program also
launches itself with `--child <path>` for the exit-without-close case.

## Vendoring

Programs vendor a copy of `sys_log.h` and `sys_log.cpp` and must keep it in sync
with this master copy in `shared\sys_log`.
