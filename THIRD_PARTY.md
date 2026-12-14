# Third-party files and other licences

Everything in this repository is MIT (see `LICENSE`) except the files below. Each of them keeps the notice of its own author. If you copy a module into your program, copy these notices with it.

## Files from other authors

| Files | What | Author | Licence |
|---|---|---|---|
| `audio/stb_vorbis.c`, `audio/stb_vorbis.h` | OGG Vorbis decoder, v1.11 | Sean Barrett | MIT or public domain (your choice; text at the end of the file) |
| `audio/minimp3.h`, `audio/minimp3_ex.h` | MP3 decoder | lieff | CC0 1.0 |
| `native_window/src/stb_truetype.h` | TrueType rasterizer, v1.26 | Sean Barrett | MIT or public domain (text at the end of the file) |
| `gui/third_party/stb_truetype.h` | TrueType rasterizer, v1.26, unmodified (the `winfont` text system bakes its glyph atlas with it) | Sean Barrett, RAD Game Tools (2009-2021, as the file's header says) | MIT or public domain (your choice; text at the end of the file) |
| `gui/third_party/json.hpp` | JSON for Modern C++ (nlohmann/json), version 3.12.0, single header | Niels Lohmann | MIT (the SPDX lines at the top of the file) |
| `input/sdl_gamepad_db_windows.h`, `input/sdl_gamepad_db_linux.h` | Gamepad mapping tables taken from SDL's `SDL_gamepad_db.h`. Altered source: only one platform's section is kept and the array is renamed | Sam Lantinga and the SDL contributors | zlib |
| `glgen/registry/gl.xml`, `glgen/registry/wgl.xml` | Khronos OpenGL registry (commit in `glgen/registry/REGISTRY_VERSION.txt`) | The Khronos Group | Apache-2.0 |
| `native_window/protocols/*.xml` | Wayland protocol descriptions, wayland-protocols 1.47 | The authors named in each file | MIT-style; the full text is in each file |
| `vk_core/third_party/vk_mem_alloc.h` | Vulkan Memory Allocator (VMA), release 3.5.0 | Advanced Micro Devices, Inc. | MIT (text in `vk_core/third_party/VMA_LICENSE.txt`) |
| `math/MathUtils.h` | Vector and matrix maths in namespace `aae::math`. Started from Erin Catto's math header (2006-2007); the file's own header says it was modified in 2018 and 2019 and radically changed in 11/2025 by the repository author to add GLM replacement functions | Erin Catto | The permissive notice at the top of the file: use, copy, modify, distribute and sell for any purpose without fee, provided the copyright notice appears in all copies. Provided as is, without warranty |
| `vk_core/third_party/vulkan/*.h`, `vk_core/third_party/vk_video/*.h` | Khronos Vulkan-Headers, `VK_HEADER_VERSION` 309 | The Khronos Group | Apache-2.0 (the SPDX line in each header). `vk_core/third_party/vulkan/LICENSE.txt` is the Vulkan-Headers repository's notice: its files fall under Apache-2.0 or MIT |

## Files that are public domain

| Files | Terms |
|---|---|
| `inifile/iniFile.h`, `inifile/iniFile.cpp` | The Unlicense (text in `iniFile.cpp`) |
| `utf8conv/utf8conv.h`, and its copy `vk_core/utf8conv.h` | The Unlicense (text in the header) |

## Files with an earlier author

| Files | Note |
|---|---|
| `rawinput/rawinput.h`, `rawinput/rawinput.cpp`, `rawinput/sys_input.h` | These started as Jay Tennant's Raw Input wrapper and were extended by Tim Cottrill. Their headers still say GPL-3.0-or-later. Read the header of each file for its current terms. |

## Ideas taken from other projects, with no code copied

| File | Source of the idea |
|---|---|
| `input/pad_db.cpp` | The rules for guessing a Linux pad's layout follow SDL's Linux joystick driver (zlib). They are written again in terms of evdev codes. |
| `m68000/cpu_m68000.cpp`, `m68000/tests/m68000_timing_tests.cpp` | Instruction times are from the Motorola M68000 User's Manual. Behaviour the manual leaves open (undefined flags, the address-error frame, clocks before a fault, divide-overflow flags) was checked against the SingleStepTests 68000 data, which is generated from MAME's 68000, and against fx68k. The expected numbers are written into the tests; no data set is included. |
| `rawinput/rawinput.cpp` (`friendlyDeviceName`) | The order in which a device name is chosen follows MAME's `rawinput_device_improve_name`. |

## Not in the repository

| File | Why |
|---|---|
| `ref6502/6502_functional_test.bin` | Klaus Dormann's 6502 functional test image is GPL-3.0. Download it from https://github.com/Klaus2m5/6502_65C02_functional_tests (see `ref6502/README.md`). |
