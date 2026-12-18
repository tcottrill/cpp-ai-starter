# C++ starter modules for AI-assisted projects

Reusable C and C++ modules for games, emulators and desktop programs on Windows and Linux: a window layer, a Vulkan 1.3 core, audio mixer, gamepad and keyboard input, logging, config files, PNG/JPEG/WebP loaders, zip, and 6502, 68000 and Game Boy (LR35902) CPU cores. No SDL, no GLFW, no package manager. Most modules are two files with no dependencies outside the standard library and the operating system.

The repository is written to be read by an AI coding agent. Point your agent at it and it can pick the right module, copy it into your project and wire it up, instead of spending time and tokens writing a window procedure or a PNG decoder again.

## Use it with an AI agent

Tell your agent:

```
Read AGENTS.md in https://github.com/tcottrill/cpp-ai-starter (clone it next to this project).
Use those modules for the window, input, audio, logging and file formats in this project.
Copy the files each module's section lists into this project, keep them unchanged, and copy the licence notices.
```

- `AGENTS.md` is the full instruction file: a table of what each module is for, how to integrate each one, how to run its tests, which modules go together, and the rules.
- `CLAUDE.md` imports `AGENTS.md`, so Claude Code reads the same file.
- `llms.txt` is a short index with a link to every module's README.

## Use it by hand

Each module folder has a `README.md` with its API, the files to compile and the test command. `examples/hello_window` is a complete Windows program (window, log, sound, gamepads) with a one-file build script:

```
examples\hello_window\build.bat run
```

## Modules

| Module | What it gives you | Platforms |
|---|---|---|
| [arm7tdmi](arm7tdmi/README.md) | ARM7TDMI (ARMv4T, ARM and Thumb) CPU core, every bus cycle given to the host with its access type, checked against the SingleStepTests suite | any (C++17) |
| [arm946e](arm946e/README.md) | ARM946E-S (ARMv5TE) CPU core built from `arm7tdmi`: CP15, instruction and data TCMs, high vectors | any (C++17) |
| [audio](audio/README.md) | Mixer (samples, streams, groups), XAudio2 and WASAPI backends, ALSA/PipeWire backend, WAV capture, optional OGG and MP3 decode | Windows, Linux |
| [frame_limiter](frame_limiter/README.md) | Frame limiter: a drift-free schedule, sleep plus a short yield loop, no catch-up burst after a stall | Windows, Linux |
| [gb_psg](gb_psg/README.md) | Game Boy sound channels (2 pulse, wave, noise) with registers and frame sequencer, for the DMG, CGB and GBA; the host mixes | any (C++17) |
| [glgen](glgen/README.md) | Python generator for a minimal OpenGL/WGL loader that holds only the names your program uses | Windows, Linux |
| [gui](gui/README.md) | C++ GUI toolkit: immediate-mode `UIContext` (windows, menus, text fields, lists, tabs), retained widgets, themes, draw list, UI documents, the `winfont` text system, OpenGL 4.5 and Vulkan renderers with PNG texture loaders, Win32 and Linux platform files | Windows (GPU-run); Linux: core, font and tests pass with g++, and the example `hello_gui` ran on a CPU driver (Mesa llvmpipe) on X11 and Wayland, never on a real Linux GPU |
| [inifile](inifile/README.md) | Ini reader and writer with batching and atomic save | Windows, Linux |
| [input](input/README.md) | Gamepads and joysticks (XInput, DirectInput, WinMM, evdev), Linux keyboard and mouse, an action mapper and a rebinding-menu model | Windows, Linux |
| [jpeg_loader](jpeg_loader/README.md) | JPEG decoder (baseline and progressive) | Windows, Linux |
| [layered_settings](layered_settings/README.md) | Ini store where the first section in a chain wins; unknown keys survive a save | any (C++17) |
| [lr35902](lr35902/README.md) | Sharp LR35902 (Game Boy / Game Boy Color) CPU core, timed per M-cycle through a tick callback, tested opcode by opcode | any (C++17) |
| [m68000](m68000/README.md) | Motorola MC68000 core with documented cycle timing, any number of instances, trace and address-error exceptions | any (C++17) |
| [math](math/README.md) | Header-only 2D math in namespace `aae::math`: vectors, matrices, `ortho`, `Rect2D`, sRGB colour helpers | any (C++17) |
| [monitor_select](monitor_select/README.md) | Monitor selection that stays stable when the driver re-enumerates displays | Windows |
| [native_window](native_window/README.md) | Wayland window and input library with an EGL binding | Linux |
| [physics2d](physics2d/README.md) | 2D collision tests (boxes, circles, segments, capsules, convex polygons, rays) with contacts, raycasts and swept movers; deterministic trig, random numbers and state hash | any (C++17) |
| [png_loader](png_loader/README.md) | PNG decoder and encoder | Windows, Linux |
| [rawinput](rawinput/README.md) | Raw Input keyboards and mice, several devices at once, device names | Windows |
| [ref6502](ref6502/README.md) | NMOS 6502 interpreter with callback memory, tested with Klaus Dormann's functional test | any (C11) |
| [sprite_anim](sprite_anim/README.md) | Aseprite-style sprite animation: frame tags (forward, reverse, ping-pong), per-frame durations, events, slices, play with followup, Aseprite JSON loader; no renderer | any (C++17) |
| [steam](steam/README.md) | Steam layer behind a Valve-free header: init, overlay state, achievements and stats, cloud files; no-Steam backend today, the Steamworks SDK backend is not written yet | Windows, Linux |
| [stick_shape](stick_shape/README.md) | Joystick math: dead zone, saturation, calibration, curves, 4-way gate | any (C++17) |
| [sys_log](sys_log/README.md) | Asynchronous logger with `LOG_INFO` style macros | Windows, Linux |
| [texture](texture/README.md) | PNG, JPEG and WebP files (file, zip entry or memory) to RGBA8 textures for OpenGL 4.5 and Vulkan, with the same options and row order on both, and a list of live textures | Windows, Linux |
| [utf8conv](utf8conv/README.md) | UTF-8, UTF-16, UTF-32 and wide-string conversion in one header | Windows, Linux |
| [vk_core](vk_core/README.md) | Vulkan 1.3 device, swapchain and frame loop, buffers and textures through VMA, uploads, pipeline cache, per-frame helpers, HDR10 output; needs no Vulkan SDK | Windows, Linux |
| [vk_pipeline_variants](vk_pipeline_variants/README.md) | Pipeline-per-attachment-format helpers over `vk_core`'s `VkFormatPipelines`: build from one create info, look up for the open pass, lazy build, failed-key memory; one header | Windows, Linux |
| [webp_loader](webp_loader/README.md) | WebP decoder for stills, lossy and lossless | Windows, Linux |
| [window](window/README.md) | Window layer with Win32, X11 and Wayland backends behind one header; OpenGL and Vulkan surfaces (for Vulkan rendering, hand the surface to `vk_core`) | Windows, Linux |
| [zip_reader](zip_reader/README.md) | Zip reader and writer, raw DEFLATE, CRC-32 | Windows, Linux |

## What has been tested, and what has not

- Every module has tests that run from a script in its folder. The Windows scripts use MSVC. The portable modules also have a `g++` command in their README.
- The Linux backends of `window` and `native_window` pass their automated tests under WSLg and have been field-tested by hand on SteamOS: Game Mode (gamescope) and Desktop Mode (Plasma, native Wayland and XWayland). GNOME and multi-monitor setups have not been checked yet. The results are in `window/linux/LESSONS.md`, "Field results".
- The WASAPI audio backend has only been run on Windows 11.
- `vk_core` has run on Windows 11 with one NVIDIA GPU, and on Linux only with lavapipe (a CPU Vulkan driver) under WSLg. A real HDR10 display, a real device loss and real Linux GPU drivers have not been tested; `vk_core/README.md` lists what has and has not run.

## Licence

MIT, see `LICENSE`. A few files come from other authors or carry other terms; `THIRD_PARTY.md` lists each one. In particular, three files in `rawinput` still say GPL-3.0-or-later in their headers.

## Changing or adding a module

`AGENTS.md` has the rules: change the module here, run its tests, then copy it to the programs that use it. The section "Adding a module" lists what a new module needs. `python tools/check_index.py` checks that every module is in the indexes.
