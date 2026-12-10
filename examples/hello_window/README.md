# hello_window

The smallest Windows program that uses four modules together. It is the worked example for the "Windows game or engine" combination in `AGENTS.md`.

| Module | What the example does with it |
|---|---|
| `window` | Opens a 960 x 540 window, runs the event loop, handles Alt+Enter and the command-line flags |
| `sys_log` | Writes `hello_window.log` and receives the other modules' log lines through their callbacks |
| `audio` | Starts the mixer, loads a WAV built in memory, plays it |
| `input` | Polls gamepads every frame and shows how many are connected in the title |

Controls: Space or button 1 on any pad plays a beep. Escape quits.

The window is blank because the example has no renderer. To add one, follow step 6 of "How to integrate" in the `window` section of `AGENTS.md` (Vulkan through `CreateVkSurface`, or OpenGL with a loader from `glgen`).

## Build

MSVC (Visual Studio 2022 or later with the C++ x64 tools), from any command prompt:

```
build.bat            build only
build.bat run        build, then start it
build.bat selftest   build, run 30 frames, check the exit code
```

`build.bat` is also the list of what to compile and link for each module. Copy those lines into your own build.

## Linux

`window\tests\linux_example_main.cpp` is the Linux counterpart for the window alone. Add `audio` and `input` to it with the Linux file lists in their sections of `AGENTS.md`.
