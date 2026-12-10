# window_fieldtest

A guided field test for the Linux half of the shared window module
(`shared\window\`). It walks a person through what the automated
tests could not check under WSLg (cursor hidden from the first frame, native
Wayland input, X11 confinement, fullscreen on gamescope and Plasma, resize and
DPI, placement, close, crash restore) and writes a log from which someone who
was not there can reconstruct the session.

It uses only the module's public API plus libc/libstdc++. It draws with GL 3.3
core and an embedded 8x8 font; if GL is not available it still runs, with the
instructions on stderr.

## Build

Normal build (WSL or any Linux with the module's dependencies):

    cd /path/to/shared/window
    bash tests/build_and_run_linux.sh        # builds everything and runs ctest
    ~/build/shared_window/window_fieldtest --help

`window_fieldtest` is built when `SHARED_WINDOW_BUILD_FIELDTEST` is ON (the
default at top level). ctest registers only `fieldtest_auto_x11` and
`fieldtest_auto_wl` (the `--auto` smoke run, under 20 s).

## Flatpak (for the SteamOS machine)

    cd /path/to/shared/window
    bash tests/fieldtest/build-flatpak.sh

This builds the program inside `org.freedesktop.Sdk//26.08` and writes
`dist/WindowFieldTest-x86_64.flatpak` and `.sha256` (app id
`io.github.tcottrill.WindowFieldTest`, branch `testing`, runtime
`org.freedesktop.Platform//26.08`). Permissions: ipc, x11, wayland, dri and
`~/WindowFieldTest` (create). No network.

On the SteamOS machine (Desktop Mode, in a terminal):

    flatpak install --user --bundle WindowFieldTest-x86_64.flatpak
    flatpak run io.github.tcottrill.WindowFieldTest

Add it to Steam as a non-Steam game (`flatpak run io.github.tcottrill.WindowFieldTest`)
to run it in Game Mode.

## Run it in the three modes

Run the whole program once in each, and bring back all the log files.

1. **Game Mode (gamescope)**: launch from Steam. Do not touch the mouse until
   asked. The backend is X11 (gamescope is an XWayland session).
2. **Desktop Mode, Plasma on Wayland**: `flatpak run io.github.tcottrill.WindowFieldTest`
   (the native Wayland backend).
3. **Desktop Mode forced to X11**: `flatpak run io.github.tcottrill.WindowFieldTest -x11`.
4. **Game Mode on native Wayland** (optional, untested territory): end the
   non-Steam shortcut's launch options with `-wayland` and launch from Steam.
   Auto picks X11 under gamescope; this asks for gamescope's own Wayland
   socket instead. The first log line says which backend ran, and a fallback
   is logged as `falling back to X11`.

The log file name carries the backend and the session, so the runs do not
overwrite each other. `--screenshot=PATH.bmp` saves one picture per step.

Steps are answered with `Y` / left mouse button (pass), `N` / right button
(fail), `S` / middle button (skip). Steps that test the mouse or confinement
accept keyboard answers only. Some steps detect what you did by themselves.
Every step times out after 90 s (30 s for the first question) and the program
moves on, so it cannot get stuck. The last step crashes the program on purpose
(press `K`; `S` skips): after it, run once more with `--after-crash` and answer
the one question.

## Command line

    -x11 | -wayland        force the backend
    -fullscreen -width N -height N -monitor N ...   generic window flags (window_args.h)
    --auto                 smoke run: questions skipped after 0.3 s, exits 0 by itself
    --steps=a,b,c          only these step ids (table order); --help lists them
    --timeout=N            seconds per step before NO_ANSWER
    --log-dir=PATH         log directory
    --screenshot=PATH      save the screen as 24-bit BMP files: one per step, 0.4 s after the
                           step begins, plus one of the end screen; PATH gets -NN-<step id>
                           inserted before the extension (shot.bmp -> shot-10-keys.bmp).
                           Each file is logged as "[action] screenshot <file>". Handy to attach
                           to the log when the on-screen text needs a second pair of eyes.
                           With --auto each step waits 0.8 s so the shot is taken first.
    --after-crash          the one question after the crash step (separate log)
    --help

## The log

One UTF-8 text file per run, one `write(2)` per line (a crash or a kill loses
nothing), also echoed to stderr. Default directory `$HOME/WindowFieldTest/`
(then `$XDG_STATE_HOME/WindowFieldTest`, then `/tmp`; the log says which).
Name: `fieldtest-<backend>-<mode>-<YYYYMMDD-HHMMSS>.log`, mode `gamescope`, the
lowercased `XDG_CURRENT_DESKTOP`, or `unknown`. Under Flatpak the directory is
the real `~/WindowFieldTest` (the permission above).

Every line starts with `[seconds.millis]` since program start, then a tag:
`[header]` (build, argv, environment, os-release), `[module info|warn|error]`
(every module log line), `[event]` (window callbacks; pointer motion is
summarized every 250 ms), `[action]` (what the program asked the window to do),
`[state]` (every change of `State()`), `[env]`, `[vulkan]`, `[gl]`, `[step]`
(begin, end with result, how it was answered and elapsed time, notes) and at
the end `[summary]` (a table and a count line). `[crash]` marks the crash
handler.

Results: PASS, FAIL, SKIP, NO_ANSWER (timeout), AUTO_SKIP (the program skipped
it and says why, for example resize under gamescope), CRASHED_ON_PURPOSE,
NOT_RUN (the window was closed first).

## Files

| File | Purpose |
|---|---|
| `window_fieldtest.cpp` | main, window events, runner, drawing, log header and summary |
| `ft_steps.h/.cpp` | the step table (data plus small setup / tick / finish functions) |
| `ft_gl_text.h/.cpp` | GL 3.3 renderer and the embedded 8x8 font |
| `ft_log.h/.cpp` | the log file |
| `ft_vulkan.h/.cpp` | the Vulkan surface check (dlopen, local types) |
| `build-flatpak.sh`, `*.desktop`, `*.metainfo.xml`, `*.svg` | Flatpak packaging |
