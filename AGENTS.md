# C++ starter modules: instructions for AI agents

This repository holds reusable C and C++ modules for games, emulators and desktop programs on Windows and Linux: a window layer, a Vulkan 1.3 core, audio, input, logging, config files, image loaders, zip, a 6502 core, a 68000 core, a Game Boy CPU core, a GUI toolkit. Each module is small, has no outside dependencies beyond what its section names, and comes with tests. Read the table below before you write any window layer, Vulkan device or frame code, 6502, 68000 or LR35902 core, ini reader, logger, image loader, zip code or input code. If a module here does the job, use it. Do not write a new one.

## Using a module in another project

1. Find the module in the table below and read its section here, then its own `README.md`.
2. Copy the files the section lists into the project (this is "vendoring"). Most modules are two files. Copy the modules it depends on too.
3. Keep the copied files unchanged. Put a one-line comment or note in the project saying which module and which commit of this repository they came from.
4. Copy the licence notice: `LICENSE` for the module itself, and the entries of `THIRD_PARTY.md` that apply to the files you took.
5. Build and run the module's tests once in the new place if the project's compiler or flags differ from the ones the test scripts use.

## Licence

Everything is MIT (`LICENSE`) unless a file or `THIRD_PARTY.md` says otherwise. The exceptions that matter when you choose modules:

- `rawinput.h`, `rawinput.cpp` and `sys_input.h` in `rawinput` still carry GPL-3.0-or-later in their headers. Check the file headers before using them in a project that is not GPL. They cannot be linked into a program that links Valve's Steamworks SDK (see `steam`).
- `inifile` and `utf8conv` are public domain (The Unlicense).
- `gui\third_party\json.hpp` (nlohmann, MIT) and `gui\third_party\stb_truetype.h` (Sean Barrett, MIT or public domain) keep their authors' notices; everything else in `gui` is MIT.
- The bundled decoders, the SDL gamepad tables, the Khronos registry and the Wayland protocol files keep their authors' terms. `THIRD_PARTY.md` lists them.

## The vendoring rule

- The copy in this repository is the master. A program vendors a copy and keeps it byte-identical to the master.
- To change a module: change the master here first, run that module's tests, then copy the result to every program that vendors it.
- Never edit a vendored copy alone. A fix made only in a program is lost at the next sync.
- If the file you were asked to fix is a vendored copy, make the fix here and copy it back.

Build output (`build`, `out`, `dist`, `*.obj`, `*.exe`) inside the modules is scratch and is not committed. Ignore it.

Paths in this file use Windows backslashes (`audio\README.md`); on Linux read them with forward slashes.

## Before you write new code, check here

| Module | What it gives you | Platforms | Use it when ... |
|---|---|---|---|
| `arm7tdmi` | ARM7TDMI (ARMv4T, ARM and Thumb) core, bus-cycle timed through access-level callbacks, clean-room, SingleStepTests runner | any (plain C++17) | any task needs an ARM7TDMI (GBA, Nintendo DS ARM7). Never write a new ARM core |
| `arm946e` | ARM946E-S (ARMv5TE, ARM and Thumb) core built from `arm7tdmi`: CP15, ITCM/DTCM, high vectors, same bus callbacks | any (plain C++17) | any task needs an ARM9 / ARMv5TE (the Nintendo DS ARM9). Never write a new ARM core |
| `audio` | Mixer (samples, streams, groups), software voice mixer, XAudio2 and WASAPI backends, ALSA/PipeWire backend, WAV capture, optional OGG and MP3 decode | Windows, Linux | the program plays sound, needs a mixer, or records its audio to WAV |
| `frame_limiter` | `FrameLimiter`: paces a loop to a frame rate on a drift-free schedule (sleep, then a short yield loop), no catch-up burst after a stall, 1 ms timer tick on Windows while one exists | Windows, Linux | the present does not pace the loop (swap interval 0, Vulkan MAILBOX or IMMEDIATE, `VK_NeedsFrameLimiter`), or an emulator holds its machine's rate. Never write a new frame limiter |
| `gb_psg` | Game Boy sound channels (2 pulse, wave, noise), registers, frame sequencer; DMG, CGB and GBA models; channel layer only, the host mixes | any (plain C++17) | a GB, GBC or GBA program needs the PSG channels. Never write new GB sound channel code |
| `glgen` | Python generator for a minimal OpenGL/WGL loader (`aae_gl.*`, `aae_wgl.*`) | Windows, Linux | a program calls OpenGL functions and needs a loader |
| `gui` | C++17 GUI toolkit: immediate-mode `UIContext` (windows, menus, popups, text fields, lists, tabs, tooltips), retained widgets, themes, draw list, UTF-8 text editing, UI documents, the `winfont` text system, OpenGL 4.5 and Vulkan renderers, Win32 platform backend, `input` mapper adapter | Windows (GPU-run on an NVIDIA GPU); Linux: the example `hello_gui` runs under WSLg on Mesa llvmpipe (a CPU driver) on X11 and native Wayland, Vulkan and OpenGL, and ships as a Flatpak; core, font and the native tests build and pass with g++ there; never run on a real Linux GPU, SteamOS, gamescope or Plasma; no Linux system clipboard or cursor shapes | a program needs buttons, windows, text fields, menus, lists or a settings screen drawn over its own frame. Never bring in Dear ImGui or write a new immediate-mode GUI; use `gui` |
| `inifile` | Global-file ini reader/writer: `get_config_*`, `set_config_*`, batching, atomic save | Windows, Linux | a program reads or writes a `key=value` config file |
| `input` | Gamepad/joystick layer (XInput, DirectInput, WinMM, evdev), Linux keyboard/mouse over evdev, action mapper and rebinding-menu model | Windows, Linux | the program reads pads or joysticks, or needs named actions and a rebind screen |
| `jpeg_loader` | JPEG decoder (decode only) | Windows, Linux | a program loads `.jpg` files or memory images |
| `layered_settings` | Ini store with "first section in a chain wins" lookup, keeps unknown keys | any (plain C++17) | settings come in layers (game, then device) and unknown keys must survive a save |
| `lr35902` | Sharp LR35902 (Game Boy / Game Boy Color CPU) core, M-cycle timed, callback memory, interrupts, HALT, STOP/speed switch | any (plain C++17) | any task needs a Game Boy CPU. Never write a new LR35902 core |
| `m68000` | Motorola MC68000 core with cycle timing, per-instance, handler-table memory, trace and address-error exceptions | any (plain C++17) | any task needs a 68000 CPU. Never write a new 68000 core |
| `math` | Header-only 2D math in namespace `aae::math`: `vec2`/`vec3`/`vec4`, `mat2`/`mat4`, `ortho`; `Rect2D`; sRGB-to-linear colour helpers (`SRGB`, `SRGBHex`) | any (plain C++17) | a program needs vectors, matrices, an orthographic projection, a 2D rectangle or sRGB colour authoring and does not already have them |
| `monitor_select` | Stable multi-monitor selection (`monsel`) | Windows | a Win32 program opens or restores a window on a chosen monitor |
| `native_window` | Wayland window/input library with EGL binding (CMake) | Linux | a program needs its own Wayland window layer (normally reached through `window`) |
| `physics2d` | 2D collision tests in namespace `aae::collision`: AABB, circle, segment, capsule, convex polygon, oriented box and ray; overlap, contact (normal, depth, point), raycast and swept circle or capsule; Y-up / Y-down helpers; deterministic trig, PCG32 random and state hash | any (plain C++17) | a game tests shapes against each other, needs a push-out normal, a raycast or a swept mover, or needs maths that replays the same on every machine. Never write new 2D collision tests |
| `png_loader` | PNG decoder and encoder | Windows, Linux | a program loads or writes `.png` |
| `rawinput` | Windows Raw Input for keyboards and mice, `key[]`, `mouse_b`, callbacks, per-device state; also the neutral `sys_input.h` | Windows (`sys_input.h` also Linux) | a Windows program needs keyboard/mouse state, several mice, or key codes |
| `ref6502` | NMOS 6502 interpreter, callback memory, Klaus test runner | any (plain C11) | any task needs a 6502 CPU. Never write a new 6502 core |
| `sprite_anim` | Aseprite-style sprite animation: per-frame durations, frame tags played forward / reverse / ping-pong, event tags, slices, shared `SpriteAnimData`, `SpriteAnimInstance` (play, pause, seek, time scale, loop override, flips, completion and event callbacks), `SpriteAnimManager` (named library, play with followup, Aseprite JSON loader from file or string); no renderer | any (plain C++17) | a 2D program plays frame animations from a sprite sheet or loads Aseprite JSON. Never write new sprite animation playback or an Aseprite tag loader |
| `steam` | Steam layer behind a Valve-free header (`stm`): init and relaunch check, per-frame pump, overlay state, achievements and stats with a batched store, cloud file calls; null backend today, the real backend needs the Steamworks SDK (not in this repository) and is not written yet | Windows, Linux | a program ships on Steam. Never commit Valve's SDK; never call the SDK directly from a program |
| `stick_shape` | Joystick math: normalize, dead zone, saturation, calibration, curves, 4-way gate | any (plain C++17) | a program turns raw axis values into game values |
| `sys_log` | Asynchronous logger: `LOG_INFO(...)` and friends | Windows, Linux | a program logs to a file and console |
| `texture` | Picture files (PNG, JPEG, WebP; file, zip entry or memory) to RGBA8 GPU textures: `tex::TextureGL` (OpenGL 4.5) and `tex::TextureVK` (on `vk_core`) with the same options (sRGB or linear, filter, wrap, mips, row order), `Update` for changing pictures, and an inventory of live textures | Windows, Linux (the OpenGL class is run on Windows only) | a program loads a picture into a texture, or shows pixels that change (an emulator screen, a video frame). Never write a new texture loader or bring in stb_image |
| `utf8conv` | UTF-8 / UTF-16 / UTF-32 / wide string conversion, one header | Windows, Linux | the program converts between `std::string` UTF-8 and `wchar_t` or other widths |
| `vk_core` | Vulkan 1.3 device, swapchain and frame loop, VMA buffers, textures, uploads, deferred destroy, pipeline cache, per-frame helpers, HDR10 output; no SDK needed | Windows, Linux | a program renders with Vulkan. Never write new Vulkan device, swapchain or frame code |
| `vk_pipeline_variants` | `VKX_*` helpers over `vk_core`'s `VkFormatPipelines`: one pipeline per attachment-format key built from one create info, lookup for the open pass, lazy build with a log line, failed-key memory; one header | Windows, Linux | a program draws with dynamic rendering through `vk_core` and keeps pipelines per target format |
| `webp_loader` | WebP decoder (stills, lossy and lossless, decode only) | Windows, Linux | a program loads `.webp` |
| `window` | Game-independent window layer: Win32, X11 and Wayland backends behind `sys_window.h`, key codes, args, GL/Vulkan surface | Windows, Linux | a program needs a window. Never write a new WinMain, window procedure, X11 or Wayland window code |
| `zip_reader` | Zip reader and writer, raw DEFLATE, CRC-32 | Windows, Linux | a program reads or writes `.zip`, or needs DEFLATE or CRC-32 |

Hard rules from the developer:

- Never write a new 6502 core. Use `ref6502`.
- Never write a new 68000 core. Use `m68000`.
- Never write a new LR35902 (Game Boy CPU) core. Use `lr35902`.
- Never pick a monitor by `EnumDisplayMonitors`, DXGI or SDL index. The order changes when the driver re-enumerates. Use `monsel`.
- Never write a new WinMain, window procedure, or X11 or Wayland window code in a program. Use `window`, and change the master first.
- Never write new Vulkan device, swapchain or frame code in a program. Use `vk_core`, and change the master first.
- Never write a new immediate-mode GUI, widget set or UI text-measure and draw layer in a program. Use `gui`, and change the master first.

Include paths, link libraries and the files to compile are in each module's section below. Most modules are two files (`x.h` and `x.cpp`) with nothing else needed.

---

## arm7tdmi

**What it is.** An ARM7TDMI core in C++17: `arm7tdmi.h` and `arm7tdmi.cpp`. The ARM and Thumb instruction sets of ARMv4T, the seven processor modes with their banked registers, IRQ/FIQ, SWI, the undefined-instruction trap and the two-stage prefetch pipeline. Every bus cycle goes to the host with its width and access type (N or S, code or data, locked), and every internal cycle through its own callback. Clean-room: written from ARM's manuals and GBATEK. No dependencies. MIT. Source: `arm7tdmi\README.md`.

**Use it for.** Any task that needs an ARM7TDMI: a Game Boy Advance emulator, the ARM7 of a Nintendo DS, a test oracle. Never write a new ARM core.

**Entry points.** `Arm7tdmi cpu({ read, write, idle }, user)` with `uint32_t read(void*, uint32_t addr, int size, uint32_t access)`, `void write(void*, uint32_t addr, int size, uint32_t value, uint32_t access)` and `void idle(void*)`; `reset()`, `step()` (one instruction or one exception entry), `set_irq(bool)`, `flush_pipeline()`, `get_bank` / `set_bank`. Access flags `Arm7tdmi::Seq`, `Code`, `Lock`. Public state `r[16]`, `cpsr`, `spsr[bank]`, `pipe[2]`, `next_fetch`.

**How to integrate.** Copy the two files and compile `arm7tdmi.cpp`. Nothing else. The memory map is the three callbacks; the core keeps no clock, so the host charges 1 cycle plus its waitstates for each read or write and 1 for each `idle`.

**Tests.** `tests\fetch_sst.ps1` (or `sh tests/fetch_sst.sh`) once: it downloads the SingleStepTests ARM7TDMI data, about 880 MB, into `tests\data` (git-ignored). Then `tests\build_and_run.bat` (MSVC) builds and runs `sst_runner`, which compares every register, the pipeline and every bus transaction. On Linux build `tests/sst_runner.cpp` with `arm7tdmi.cpp`.

**Rules and traps.**

- Addresses are the ones the CPU drives, not aligned: the memory system ignores the low bits it does not decode.
- Halting (the GBA's HALTCNT) is outside the core: stop calling `step()` and advance the machine.
- After changing `r[15]` directly call `flush_pipeline()`.
- The multiply carry flag and the r15 edge cases follow the chip, not the "unpredictable" of the manual; the README says how each was settled.
- A fix to behaviour shared with `arm946e` goes into both cores and both test sets.
- If it lacks something, extend this core and keep the tests passing.

---

## arm946e

**What it is.** An ARM946E-S core (ARMv5TE, the ARM9 of the Nintendo DS) in C++17: `arm946e.h` and `arm946e.cpp`, built from the `arm7tdmi` code with the same bus callbacks. It adds the ARMv5TE instructions (`BLX`, `CLZ`, the saturating and DSP multiplies, `LDRD`/`STRD`, `BKPT`), interworking loads into PC, the CP15 system control coprocessor, the instruction and data TCMs and the high exception vectors. No dependencies. MIT. Source: `arm946e\README.md`.

**Use it for.** Any task that needs an ARM9 / ARMv5TE CPU. Use `arm7tdmi` for an ARM7TDMI. Never write a new ARM core.

**Entry points.** `Arm946e cpu({ read, write, idle, cp15_written }, user)` (the fourth callback is optional; a third constructor argument is the VINITHI pin, default `true`), `reset()`, `step()`, `set_irq(bool)`, `flush_pipeline()`, `get_bank` / `set_bank`, `cp15_write`. Public state as in `arm7tdmi`, plus `cp15`, `itcm`, `dtcm` and `halted`.

**How to integrate.** Copy the two files and compile `arm946e.cpp`. It does not need the `arm7tdmi` files at build time. A TCM access never reaches the read and write callbacks; it costs one `idle`.

**Tests.** `..\arm7tdmi\tests\fetch_sst.ps1` once (the data is kept in `arm7tdmi\tests\data`), then `tests\build_and_run.bat` (MSVC): `arm946e_tests` (97 hand-written checks, no data needed) and `sst_runner` (the ARM7TDMI suite against the ARMv4T subset, with the results ARMv5 defines differently counted by class). On Linux build `tests/arm946e_tests.cpp` and `tests/sst_runner.cpp` with `arm946e.cpp`.

**Rules and traps.**

- `reset()` starts at `0xFFFF0000` (high vectors) unless VINITHI is `false`.
- Change CP15 through `cp15_write` so the TCM layout follows.
- While `halted`, `step()` costs one `idle` and returns until IRQ or FIQ is asserted.
- Not modelled: the protection unit is stored but not enforced, there is no cache model, and instruction timing is the ARM7TDMI pattern (approximate for this chip). The README lists the gaps.
- A fix to the shared ARMv4T code goes into `arm7tdmi` too.

---

## audio

**What it is.** The audio system of AAE (the author's arcade emulator) copied out whole: the mixer (`mixer.h/.cpp`), a software voice mixer, backends, WAV writing. Source: `audio\README.md`. License MIT; the two optional decoders carry their own terms (public domain/MIT for `stb_vorbis`, CC0 for `minimp3`).

**Use it for.** Sound effects and short music, a master/group volume model, speaker-config and output options, capturing the output to WAV.

**Entry points.** `mixer.h` (`mixer_init(rate, fps)`, `mixer_update()`, `mixer_end()`, `load_sample_from_buffer`, `sample_start/stop`, `sample_set_volume/pan/freq`, `mixer_set_master_volume`, `mixer_wavwrite_start/stop`), `audio_backend.h` (`IAudioBackend`, `audio_backend_select(name)`), `voice_mixer.h`, `wav_writer.h`.

**How to integrate.**

- Portable files: `mixer.cpp`, `voice_mixer.cpp`, `wav_writer.cpp`. Backend headers are listed in the README.
- Windows: add `xaudio2_backend.cpp`, `wasapi_backend.cpp`, `voice_mixer.cpp` and `audio_3d.cpp`. `xaudio2_backend.cpp` needs `voice_mixer.cpp` and `wasapi_backend.cpp`. Call `audio_backend_select("wasapi")` or `("xaudio2")` before `mixer_init`; XAudio2 is the default. WASAPI has only been run on Windows 11.
- Linux: `linux\alsa_backend.cpp` (ALSA and PipeWire) and `linux\audio_3d_null.cpp` in place of `audio_3d.cpp`.
- It needs `sys_log.h` from the `sys_log` module and nothing else.
- OGG and MP3 are optional and switch on by `__has_include`. For OGG vendor `stb_vorbis.h` and add `stb_vorbis.c`. For MP3 vendor `minimp3.h` and `minimp3_ex.h`. Define `AUDIO_NO_OGG` or `AUDIO_NO_MP3` for `mixer.cpp` to leave one out. Without the decoder files you get WAV only. Formats are detected from the data, not the file name; the whole file is decoded to 16-bit PCM in memory, so use it for short sounds, not streaming music.

**Tests.** `tests\build_*.bat` build and run small unit tests (`microtest.h`). `build_voice_mixer.bat` and `build_mixer_decode.bat` run from this folder as they are; the decode test takes two files (`build_mixer_decode.bat <file.ogg> <file.mp3>`) and no test audio is kept here. The other scripts were written for AAE's tree (`..\util\sys_log.cpp`) and need their paths adjusted before they run here. No Linux test command is documented in the README.

**Rules and traps.**

- The layout is AAE's own (Windows files in the root, Linux files in `linux\`) and is kept so the copy stays byte-identical to AAE's.
- A program taking this version must add `wasapi_backend.cpp` and `voice_mixer.cpp` to its Windows build.

---

## frame_limiter

**What it is.** One class, `FrameLimiter`, in `frame_limiter.h` + `frame_limiter.cpp`: C++17, standard library only, plus `winmm` on Windows (linked by a pragma). MIT. Source: `frame_limiter\README.md`.

**Use it for.** Pacing a loop when the present call does not: OpenGL with swap interval 0, Vulkan MAILBOX or IMMEDIATE (with `vk_core`, while `VK_NeedsFrameLimiter(ctx)` is true), a headless loop, an emulator holding its machine's frame rate.

**Entry points.** `SetRate(hz)`, `Rate()`, `Period()`, `FrameLimiter::RateForRefresh(displayHz)`, `Throttle()` once at the end of each frame, `Reset()`, and `FrameLimiter::Advance(schedule, now, period)` (the schedule without the waiting).

**How to integrate.** Copy the two files and compile `frame_limiter.cpp`. Nothing else.

**Tests.** `tests\build_and_run.bat [c++17|c++20]` (MSVC). Linux: `g++ -std=c++17 -Wall -Wextra -pthread -I. tests/frame_limiter_tests.cpp frame_limiter.cpp -o /tmp/t && /tmp/t`. The schedule is tested with made-up times; one part runs real frames against the clock with wide upper bounds.

**Rules and traps.**

- Do not run it on top of a present that already waits for the display (FIFO, a swap interval): call `Reset()` on those frames instead of `Throttle()`.
- A frame more than one period late is not made up for; the schedule restarts, with no burst of fast frames.
- The last millisecond of each wait is a yield loop, on purpose.
- On Windows the process holds a 1 ms timer tick while at least one `FrameLimiter` exists.
- One limiter per loop, one thread; create and destroy limiters on one thread.
- `gui\example\hello_frame_limiter.h` is an older private copy in the `gui` example.

---

## gb_psg

**What it is.** The Game Boy's four sound channels (pulse with sweep, pulse, wave, noise) in plain C++17: `gb_psg.h` and `gb_psg.cpp`. Registers, length counters, envelopes, the 512 Hz frame sequencer and the NR52 master switch, for three models (`Dmg`, `Cgb`, `Agb`). Channel layer only: it has no clock of its own and makes no samples. No dependencies. MIT. Source: `gb_psg\README.md`.

**Use it for.** The PSG channels of a Game Boy, Game Boy Color or Game Boy Advance emulator. Never write new GB sound channel code.

**Entry points.** `GbPsg psg(GbPsg::Model::Dmg|Cgb|Agb)`, `reset()`, `write(reg, value)` and `read(reg)` by GB register number (0x10-0x26, 0x30-0x3F), `step(clocks)` in 4.194304 MHz clocks, `frame_sequencer_tick()` at 512 Hz, `channel_output(n)` (0-15), `dac_on()`, `nr50_value()`, `nr51_value()`.

**How to integrate.** Copy the two files and compile `gb_psg.cpp`. The host does the mixing, because the machines mix differently (GB: NR50/NR51, the DACs and the output capacitor; GBA: SOUNDCNT, SOUNDBIAS and the Direct Sound FIFOs). The README has the map from GBA sound bytes to GB register numbers.

**Tests.** `tests\build_and_run.bat` (MSVC) builds and runs `gb_psg_tests` (hand-written checks of the GBA model, no data). When the environment variable `GB_EMULATOR_DIR` names the folder of the author's Game Boy emulator it also runs the Blargg sound ROMs through that emulator's test runner; without it that part is skipped. No Linux command is documented.

**Rules and traps.**

- GB: call `frame_sequencer_tick()` on the falling edge of DIV bit 4 (bit 5 in double speed). GBA: every 32768 CPU cycles, and `step()` with CPU cycles / 4.
- On the GBA write the sound bytes one at a time, never as a read-modify-write of a pair: rewriting NRx1 reloads the length counter.
- Wave RAM access, retrigger corruption, power-off behaviour and unused register bits differ per model; the README has the table.
- If it lacks something, extend it here and keep the tests passing.

---

## glgen

**What it is.** `glgen.py` reads the Khronos registry (`registry\gl.xml`, `registry\wgl.xml`) and writes a small loader containing only the GL/WGL names one program uses: `aae_gl.h/.c` and, on Windows, `aae_wgl.h/.c`. Python 3.8+, standard library only, no network. Source: `glgen\README.md`.

**Use it for.** Giving a program an OpenGL loader without a generic loader library.

**Entry points.** Command line: `python glgen.py [--config PATH] [--registry DIR] [--out-dir DIR] [--list] [--check]`. In the generated code: `aaegl_load(getproc)`, `aaegl_load_default()`, `aaewgl_load(hdc)`, `AAEGL_AT_LEAST(maj, min)`, `aaegl_has_extension("GL_...")`.

**How to integrate.**

1. Write a `glgen.json` with `program`, `scan`, `skip_dirs`, `out_dir` (required) and optionally `extra_names` and `root`. `glgen\examples\aae\glgen.json` and `extra_names.txt` are the worked example. The extra-names file must list the names the loaders themselves need (`glGetString`, `glGetIntegerv`, `glGetStringi`, `glGetError`, `GL_VERSION`, `GL_EXTENSIONS`, `GL_NUM_EXTENSIONS`, `GL_NO_ERROR`, `wglGetExtensionsStringARB`, `wglGetExtensionsStringEXT`) or generation fails.
2. Run the shared script with `--config`, or vendor `glgen.py` and `registry\` into the program's `tools\glgen\` and run it with no arguments.
3. Include `aae_gl.h` before any other GL header (it errors otherwise). With a context current call `aaegl_load(...)`, then on Windows `aaewgl_load(hdc)`. Missing pointers stay NULL.
4. Re-run it whenever the program starts using a new `gl*`, `GL_*`, `wgl*` or `WGL_*` name, and commit the regenerated files.

**Tests.** `tests\check_aae.bat <AAE repo path>` runs the shared script against the AAE repo into a temp folder and compares the four files byte for byte with the committed ones (PASS/FAIL per file). It writes nothing into the repo. `--check` does the same for any program.

**Rules and traps.**

- File names and symbol prefixes (`aae_gl.*`, `aaegl_`, `AAEGL_`) are the same for every program on purpose. Do not rename them.
- A vendored `glgen.py` must stay at the path `tools/glgen/glgen.py`; that path is baked into the generated banner so output stays byte-identical.
- Linux: link `-ldl` on glibc older than 2.34, plus libGL for GL 1.0/1.1 calls.
- The registry is Apache-2.0. Updating it is described in the README; review every program's diff afterwards.

---

## gui

**What it is.** A GUI toolkit extracted from a game engine: the immediate-mode `UIContext` (windows, menus, popups, buttons, sliders, text fields with UTF-8 selection, undo and clipboard, combos, list boxes, tabs, trees, tooltips, images, a layout saver), the older retained widgets, themes (`default`, `windows-light`, `windows-dark`), a draw list with layers and stacking scopes, a JSON UI document system, skin files (`*.skin.json`: a skin is data, loaded by name with `UISkin_LoadFolder`, reloaded with `UISkin_ReloadChanged`; guide in `gui\README.md`, section "Skins"), an inspector and a style editor (with "Save as skin" and a border editor for nine-slice art), and `winfont`, the stb_truetype text system it draws with. Backends: OpenGL 4.5 renderer, Vulkan renderer on `vk_core`, a PNG texture loader for each (on `png_loader`), Win32 platform (clipboard, cursor, double-click time), a Linux platform file (in-memory clipboard only), and an adapter from the `input` module's `InputMapper`. File names kept the engine's `ui_*` names; no namespace. MIT; `json.hpp` and `stb_truetype.h` keep their authors' notices. Sources: `gui\README.md`, `gui\LESSONS.md`.

**Use it for.** Any program with its own frame that needs windows, menus, text fields and settings screens: tools, emulators, games. `UIContext` (`core\ui_context.h`) is the API for new code; the retained widgets (`UIButton`, `UISlider`, `ConfirmDialog`, ...) are the older API kept for existing screens.

**Entry points.**

- `core\ui_context.h`: `UIContext::Bind`, `Begin` / `End`, `SetCanvasSize`, `BeginWindow` / `EndWindow`, the widget calls, `DrawList()`.
- `core\ui_input.h`: `UIInputState::BeginFrame`, `UIInput_SetSampler` (`UIInputSample`); `core\ui_text_input_events.h` (`UITextInputEvents::PushChar`, `PushEditKey`) and `core\ui_navigation_events.h` for window events.
- `core\screen_theme.h`: `RegisterAllScreenThemes`, `RegisterScreenTheme`, `SetActiveScreenTheme`, `g_screenTheme`, `g_uiTheme`. `core\ui_atlas_cache.h`: `UITextureBackend`, `UIAtlas_SetTextureBackend`, `UIAtlas_Register`, `UIAtlas_ShutdownAll`. `backends\ui_texture_gl.h`: `UITextureGL_Backend`; `backends\ui_texture_vk.h`: `UITextureVK_Backend(VkContext&)`. `core\ui_platform.h`: `UIPlatform`. `core\ui_retained_host.h`: `UIRetainedHost_Set`.
- `font\winfont.h`, `font\winfont_textbox.h`: `UIFontSet`, `GameTextStyles`, `winfont::Shutdown`; `font\winfont_backend_gl.h` / `winfont_backend_vk.h`: `winfont::UseGL()`, `winfont::UseVK(ctx)` (install the default font backend). Backends: `backends\ui_renderer_gl.h` (`UIRendererGL`), `backends\ui_renderer_vk.h` (`UIRendererVK`), `font\winfont_backend_gl.h`, `font\winfont_backend_vk.h`, `backends\ui_platform_win32.h` (`UIPlatformWin32_Install`, `UIPlatformWin32_Cursor`), `backends\ui_platform_linux.h` (`UIPlatformLinux_Install`), `backends\ui_input_mapper_adapter.h` (`UIInputMapperAdapter_Install`, `UIInputMapperAdapter_Fill`).

**How to integrate.** `gui\example\` is a complete Windows and Linux program that does all of this on the `window` module (`build.bat`, `build_linux.sh`, `README.md`; the per-system parts are behind `hello_platform.h`).

- Copy the whole folder (keep it byte-identical) with `math`, `sys_log`, and for what you use `utf8conv`, `vk_core`, `vk_pipeline_variants`, `png_loader` and `zip_reader` (texture loaders), `input` beside it.
- Include paths: `gui`, `gui\core`, `gui\font`, `gui\backends`, `gui\third_party`, `math`, `sys_log`, `utf8conv`; for Vulkan also `vk_core`, `vk_core\third_party`, `vk_pipeline_variants` and the define `VK_NO_PROTOTYPES`; for the adapter `input`. C++17 (a C++20 build needs `/Zc:char8_t-`), `NOMINMAX` on Windows.
- Compile every `core\*.cpp`, `font\winfont_gl4_impl.cpp`, `sys_log\sys_log.cpp`, then per backend: GL = `font\winfont_backend_gl.cpp` + `backends\ui_renderer_gl.cpp`; Vulkan = `font\winfont_backend_vk.cpp` + `backends\ui_renderer_vk.cpp` (+ the `vk_core` sources); texture loader (optional) = `backends\ui_texture_gl.cpp` or `backends\ui_texture_vk.cpp` + `png_loader\png_loader.cpp` + `zip_reader\zip_reader.cpp` (add `png_loader` and `zip_reader` to the include path); Windows platform = `backends\ui_platform_win32.cpp`; Linux platform = `backends\ui_platform_linux.cpp`; adapter = `backends\ui_input_mapper_adapter.cpp` + `input\input_mapper.cpp` + `input\input_names.cpp`. Link `user32`.
- The host provides: for GL a header `gui_gl_loader.h` that includes its OpenGL loader (the module ships none), an sRGB-capable default framebuffer and `glEnable(GL_FRAMEBUFFER_SRGB)`; the font backend made with `winfont::UseGL()` or `winfont::UseVK(ctx)` (or bind a backend to a font or font set with `Font::SetBackend` / `UIFontSet::SetBackendAll`; baking keeps it, and with neither route `InitFromFile` logs an error and returns false); a font file; the canvas size every frame (`SetCanvasSize`, `BeginFrame`, the renderer's `SetScreenSize` / `SetFramebufferScale`); an input sampler; text and key events; a texture backend (`UIAtlas_SetTextureBackend(UITextureGL_Backend())` or `UITextureVK_Backend(ctx)`, or its own `UITextureBackend`; `UIAtlas_ShutdownAll()` before the context or device goes away); for OpenGL `glViewport(0, 0, targetW, targetH)` with the real target size before `Render` (only the scissors come from canvas size times framebuffer scale); on Win32 `WM_SETCURSOR` forwarded to `UIPlatformWin32_Cursor`; on Vulkan, input latency: with the default FIFO present policy the UI trails the mouse by the queued frames, so ask for `VkPresentPref::LowLatency` and run a frame limiter while `VK_NeedsFrameLimiter(ctx)` is true (the module does not pace frames; use the `frame_limiter` module). On Linux: the module's GL shaders are `#version 450 core` (since 2026-12-14; the core request in `example\hello_linux.cpp` has not been run on Linux yet), and a program that links the window module's Wayland backend with the gui font code must set `STBTT_STATIC` on the `native_window_core` target (both define `stbtt_*`; `example\CMakeLists.txt`). `gui\README.md` has the exact calls and a frame-loop sketch that is compiled by the tests.

**Tests.** `tests\build_and_run.bat [c++17|c++20] [noproof]` (MSVC, Python 3, Arial): the include-seam check, the shader-header check (SKIP without `glslangValidator` / `glslc`), 25 native suites built from this repository's sources (no GPU, no window; one covers PNG decode, the GL and Vulkan row order and the Linux platform file), the README sketch compile, a compile-only check of `ui_texture_vk.cpp`, and the mutation proofs. On Linux `tests/build_and_run_linux.sh [c++17|c++20] [noproof]` (g++, python3, DejaVu font, system `GL/glcorearb.h`) runs the same suites and proofs through the same `run_suites.py` (`--gcc`) and also compiles, without linking, the GL and Vulkan backends, the Linux platform file and the `input` adapter; the example builds on Linux with `example/build_linux.sh`. On Windows `ui_texture_gl.cpp` and the other two OpenGL files are not compiled by these tests (the module has no GL loader; the Linux script compiles them against the system GL header). They, both renderers and both texture loaders are compiled, linked and run on a GPU by the example: `example\build.bat selftest` builds `hello_gui` and runs its scripted checks (resize, minimize, input) on OpenGL 4.5 and Vulkan; `hello_gui --backend=gl|vk --shot=out.png` saves a frame (`example\README.md`). On Linux `bash example/build_linux.sh selftest` does the same on X11 and Wayland (a script the platform cannot run, such as `minimize` on Wayland, is a SKIP with exit code 77, never a pass), and `bash example/build-flatpak.sh` makes `example/dist/HelloGui-x86_64.flatpak` for a SteamOS run (run sheet in `example\README.md`); no current bundle exists (the only one built, at 151275f, predates the defect fixes and the core-context request), so build one on Linux from 8f9a8ef or later first. GPU runs: Windows and one NVIDIA GPU; on Linux only Mesa llvmpipe (CPU) under WSLg so far.

**Rules and traps.**

- The UI canvas is Y-down, world space is often Y-up; colours are linear (author with `SRGB()` / `SRGBHex()`); the atlas V rule differs per backend. `gui\LESSONS.md` has each rule with its symptom.
- Vulkan: call `SetFrameContext` on the renderer and the font backend exactly once per frame after `VK_BeginFrame` and before the first `Render` (a second call resets the vertex write heads), call `SetScreenSize` on both, and have a screen pass open when calling `Render`; several `Render` calls after one `SetFrameContext` append to the per-slot buffers.
- One GUI per process (text-event and navigation queues, focus group, tooltip state, inspector, style editor and the active theme are process-wide).
- UI documents default their theme to `kenney`, which this module does not ship: register a theme under that name or set the document's theme.
- `shaders\gui_spirv.h` is generated and committed; its bytes depend on the compiler version, so it is the source of truth (`python shaders\gen_gui_spirv.py --check`). `winfont_common.glsl` exists in `font\` and `shaders\`; keep both equal.
- A program that vendors it keeps it byte-identical to this master. Change the master first, run its tests, then copy.

---

## inifile

**What it is.** A small ini library for C++17: `iniFile.h` and `iniFile.cpp`, standard library only (plus `<windows.h>` for the atomic replace on Windows). Replaces the per-project copies of `iniFile.cpp`. Source: `inifile\README.md`.

**Use it for.** Reading and writing a program's config file. One global current file, set with `SetIniFile`.

**Entry points.** `SetIniFile`, `ReloadIniFile`, `has_config_section`, `get_config_int/float/bool/string`, `set_config_int/float/bool/string`, `ini_begin_batch` / `ini_end_batch` (and RAII `IniBatch`), `ini_set_log_callback`, `ini_set_case_insensitive`.

**How to integrate.** Add `iniFile.cpp`. Set a log callback that forwards to `sys_log` if the program uses it (the README shows `ini_set_log_callback(MyLog)` with `LOG_ERROR`). Call `ini_set_case_insensitive(true)` once at start-up, before `SetIniFile`, if wanted.

**Tests.** `tests\build_and_run.bat [c++17|c++20]` (MSVC). Linux: `g++ -std=c++17 -Wall -Wextra -I. tests/inifile_tests.cpp iniFile.cpp -o /tmp/t && /tmp/t`.

**Rules and traps.**

- Not thread-safe. Paths are UTF-8.
- Names are case-sensitive by default. Comments are full-line only (`;` or `#`); there are no inline comments, so values may contain `;`, `#` and `=`.
- `get_config_string(const char*, ...)` returns a `new[]` buffer: the caller `delete[]`s it. Use the `std::string` overload instead.
- Without a batch every successful set writes the file. Wrap many sets in `IniBatch`.
- Setters return `bool` and reject bad keys or values (logged).
- Other ini code here: `layered_settings` (different job, no globals). `inifile\MERGE_REVIEW.md` is the review of merging the per-project copies.

---

## input

**What it is.** Gamepad and joystick layer (Windows: XInput, DirectInput, WinMM; Linux: raw evdev) with one Allegro-4-style data model (`joy[]`, `num_joysticks`, `joy_x`, `joy_b1`) and stable device ids. Also a Linux keyboard/mouse backend over evdev, and an action mapper with a rebinding-menu model. No SDL anywhere. MIT. Sources: `input\README.md`, `input\MAPPER.md`.

**Use it for.** Pads and joysticks; named actions with per-player bindings, contexts, conflict detection and a renderer-free rebinding screen.

**Entry points.**

- `joystick.h` (usage guide at the top): `install_joystick()`, `poll_joystick()`, `remove_joystick()`, `joystick_check_combo`, `joystick_set_log_callback`, `joystick_set_window(hwnd)`, `joystick_set_ignore_list` and the other `joystick_set_*` hooks.
- `linux\evdev_input.h`: `EvdevInput_Initialize()`, `EvdevInput_Poll()`, `evdev_set_mouse_pos_callback`, keyboard LED calls.
- Mapper: `input_mapper.h` (`InputMapper`, `InputActionSpec`), `input_names.h`, `input_backend.h` (`InputSnapshot`, `InputBackend`), `input_mapper_ini.h` (`InputMapperLoadIni/SaveIni`), `input_settings_menu.h` (`InputSettingsMenu`).

**How to integrate.**

- Always compile `joy_log.cpp`, `joy_shape_pass.cpp`, `device_class.cpp`, `pad_db.cpp`, `pad_map.cpp`, and `stick_shape.cpp` (from `shared\stick_shape`, by include path).
- Windows: add `Joystick.cpp`. Libraries come in by `#pragma comment` (`dinput8`, `dxguid`, `hid`, `winmm`, `xinput`); link `user32`.
- Linux: add `linux\evdev_joystick.cpp` and `linux\evdev_device.cpp`. For keyboard and mouse also `linux\evdev_input.cpp` and `linux\evdev_keymap.cpp`, with `shared\rawinput` on the include path (for `sys_input.h`).
- Call the optional `joystick_set_*` hooks before `install_joystick()`. It returns 0 even with no pad attached.
- Mapper: link `input_mapper.cpp` and `input_names.cpp`, plus as wanted `input_settings_menu.cpp`, `input_mapper_ini.cpp` (needs `inifile`) and `input_backend_native.cpp` (needs `rawinput.cpp` and `Joystick.cpp`; the only file that includes `sys_input.h` and `joystick.h`).
- Copy the folder unchanged, root files plus `linux\`.

**Tests.** Windows: `tests\build_and_run.bat` (MSVC, optional `c++20`) builds and runs `test_device_class`, `test_joy_shape_pass`, `pad_map_tests`, `test_joy_log` and the headless `joystick_smoke`. The mapper tests are `tests\build_mapper_tests.bat` (`mapper_tests.cpp`). Linux:

```
wsl -e sh /mnt/c/path/to/this/repo/input/tests/build_and_run_linux.sh
```

In Git Bash set `MSYS_NO_PATHCONV=1` first or the path is rewritten. The script syntax-checks the Linux sources and runs the unit tests, `joystick_smoke` and `linux_input_smoke`. The smoke programs exit 0 with no devices.

**Rules and traps.**

- Needs `stick_shape` (and, for Linux keyboard/mouse, `rawinput\sys_input.h`) by include path. They are not copied into this folder.
- The Linux LED service saves and restores keyboard LEDs; do not call it from a test.
- Nothing grabs a device (no `EVIOCGRAB`).
- Windows keyboards and mice are not here: use `rawinput`. On Linux the `window` module already delivers keyboard, text and mouse events, so a game needs evdev only for gamepads (see `window`).
- The host owns per-device settings storage and the player-assignment UI. The library only reports ids.
- Some log lines still say "aae.ini [input] ...". That is known.
- The mapper's key table restates the `AAEKEY_*` (Windows VK) values and is `static_assert`ed against `sys_input.h` in `input_backend_native.cpp`. If `sys_input.h` changes, the build tells you.

---

## jpeg_loader

**What it is.** JPEG decoder, decode only, `jpeg_loader.h` + `jpeg_loader.cpp`, standard library only, MIT. Baseline, extended sequential and progressive Huffman, 8-bit, 1/3/4 components (CMYK handled). Truncated data still returns an image. Source: `jpeg_loader\README.md`.

**Use it for.** Loading JPEG files or memory images to 8-bit pixels.

**Entry points.** Namespace `jpeg_loader`: `load` (char* or `std::filesystem::path`), `load_from_file`, `load_from_memory`, `info*` (size without decoding), `image_free`, `failure_reason`, `set_flip_vertically_on_load`. `desired_channels` 1 to 4 converts.

**How to integrate.** Add the two files. Nothing else.

**Tests.** `tests\build_and_run.bat [c++17|c++20]` (MSVC) against `tests\data`. Linux: `g++ -std=c++17 -Wall -Wextra -pthread -I. tests/jpeg_loader_tests.cpp jpeg_loader.cpp -o /tmp/t && /tmp/t tests/data`.

**Rules and traps.** No encoder, no arithmetic coding, EXIF orientation not applied. Use the `std::filesystem::path` overload for Unicode names (the `const char*` overload uses the ANSI code page on Windows). Free results with `image_free`. `set_flip_vertically_on_load` is process-wide; the error state is thread-local. Limits: 32768 pixels per axis, 256 MiB output.

---

## layered_settings

**What it is.** Portable ini store for layered settings, `layered_settings.h` + `.cpp`, plain C++17, namespace `layset`, no globals. Source: `layered_settings\README.md`.

**Use it for.** Asking for a key across a chain of sections where the first section that has it wins (game section, then device section), and saving without losing keys it does not understand. AAE uses it for `input_devices.ini`.

**Entry points.** `layset::Store`: `Load`, `Save`, `Set`, `GetInt/GetFloat/GetString`, `Resolve(key, {sections...}, &out)`, `Keys`, `Has`, `HasSection`, `Erase`, `EraseSection`, `Sections`, `MalformedLines`.

**How to integrate.** Add the two files. Use it from one thread.

**Tests.** `tests\build.bat` builds, runs and deletes its output. The test source is AAE's with one changed include (`microtest.h` kept in `tests\`).

**Rules and traps.** Unknown sections and keys survive a save. `[name]` runs to the LAST `]` on the line. `Load` of a missing file succeeds with an empty store. `Save` is atomic. Check a vendored copy with `fc /b`. This is not `inifile`: that one has a single global file and different parsing rules (case handling, section order). Do not mix the two on one file without reading both READMEs.

---

## lr35902

**What it is.** The Game Boy and Game Boy Color CPU (Sharp LR35902) in C++17: `cpu_lr35902.h` and `cpu_lr35902.cpp`. Timed per M-cycle: before every bus access and internal cycle it calls the program's tick callback, so the rest of the machine advances in step. All documented opcodes and the CB block, IF/IE inside the core, 20 T interrupt dispatch, EI delay, HALT with the chip's timing and the HALT bug, STOP with a hook for the CGB speed switch. MIT. Source: `lr35902\README.md`.

**Use it for.** Any task that needs a Game Boy CPU: an emulator, a test oracle, a disassembly tool. Never write a new LR35902 core.

**Entry points.** `cpu_lr35902(read, write, user)` with `uint8_t read(void*, uint16_t)` and `void write(void*, uint16_t, uint8_t)`, `set_tick_callback`, `exec(cycles)` (whole steps, returns the residual), `reset()`, `get_ticks(reset)`, `request_interrupt(mask)`, `get_IF/set_IF/get_IE/set_IE`. Hooks for exact Game Boy hardware: `set_half_tick_callback`, `cgb_halt_timing`, `set_oam_bug_callback`, `write_pending`/`write_addr`/`write_value`, `set_stop_callback`, `set_post_fetch_callback`. Public registers `reg8[]`, `reg_SP`, `reg_PC`.

**How to integrate.** Copy the two files and compile `cpu_lr35902.cpp`. It logs through `sys_log` (`sys_log.h` on the include path); define `CPU_LR35902_NO_LOG` for that file to build without it. The whole 64 KB map is the program's read and write callbacks; wire $FF0F and $FFFF to the IF and IE calls. Advance the PPU, timer, APU and DMA from the tick callback, not between `exec` calls.

**Tests.** `tests\build_and_run.bat [c++17|c++20]` (MSVC) and `sh tests/build_and_run_linux.sh` (g++) build and run `lr35902_tests` (784 checks: timing of every opcode against a table from the documentation, bus order, flags, interrupts, HALT, STOP) and `lr35902_log_build` (the core as its own translation unit against the real `sys_log`). No ROMs.

**Rules and traps.**

- The tick callback runs before the access of its M-cycle.
- `reset()` leaves PC at 0 and SP at $FFFE; set the post-boot registers yourself when there is no boot ROM.
- A halted or stopped CPU still ticks through the callback.
- Illegal opcodes run as NOPs and are logged; the chip locks up.
- If it lacks something, extend this core and keep the tests passing.

---

## m68000

**What it is.** A from-scratch Motorola MC68000 core in C++17 with the documented cycle times: `cpu_m68000.h`, `cpu_m68000.cpp` and `m68000_mem.h`. Per-instance (any number of CPUs), original 68000 only (no 68010 or later). All documented instructions, interrupts with autovector or acknowledge callback, trace, address error with the full frame, STOP, RESET hook. MIT. Source: `m68000\README.md`.

**Use it for.** Any task that needs a 68000 CPU: an emulator driver, running a ROM as a test oracle, a differential test. Never write a new 68000 core and do not bring one in from outside.

**Entry points.** `cpu_m68000(read8, write8, read16, write16, cpu_num)`, `reset()`, `exec(cycles)` (returns the cycles used), `irq_line(level)`, `end_timeslice()`, `get_ticks(reset)`, `cycles_run_this_slice()`, `set_irq_ack_callback`, `set_reset_instr_callback`, `set_slice_end_callback`, `set_address_error_mode(Off|Warn|Strict)`, `GetPC/GetPPC/GetSP/GetSR`, public registers `dar[16]` and `pc`. Memory tables: `MemoryReadByte`, `MemoryWriteByte`, `MemoryReadWord`, `MemoryWriteWord` in `m68000_mem.h`.

**How to integrate.** Copy the three files and compile `cpu_m68000.cpp` with C++ exceptions enabled. It logs through `sys_log` (`sys_log.h` on the include path); define `CPU_M68000_NO_LOG` for that file to build without it. Build the four memory tables first (arrays of address ranges ending with `lowAddr = 0xffffffff`; each range has a handler or a byte array), then construct the core: the constructor resets the CPU and reads the reset vectors through the tables. Run `exec()` in slices; drive a timer system from the slice-end callback, or, for a direct call, from `CPU_M68000_SLICE_END(cycles, cpu_num)` defined in a program-owned `cpu_m68000_host.h` on the include path (included when present).

**Tests.** `tests\build_and_run.bat [c++17|c++20]` (MSVC) and `sh tests/build_and_run_linux.sh` (g++) build and run `m68000_timing_tests` (about 86,000 checks, logging stubbed) and `m68000_log_build` (the core as its own translation unit against the real `sys_log`). No ROMs or data files.

**Rules and traps.**

- A byte array used directly by a table holds each 16-bit word in little-endian order (the byte at address A is at offset `A ^ 1`). A big-endian ROM dump must have each byte pair swapped once after loading.
- Handlers receive the offset into their range, not the bus address.
- `exec()` runs whole instructions and can return slightly more than asked.
- The default address-error mode is `Warn` (misaligned access, logged). Set `Strict` for the real exception.
- No bus error (an unmapped read returns 0), no bus-cycle accuracy inside an instruction, no disassembler.
- A program that already defines the four table types must switch to the ones in `m68000_mem.h`.
- If it lacks something, extend this core and keep the tests passing.

---

## math

**What it is.** Four header-only files, standard library only: `MathUtils.h` (vectors, matrices, GLM-style helpers), `rect2d.h` (`Rect2D`), `circle.h` (the global `Circle` class, used by the older collision names in `physics2d`) and `color_srgb.h` (sRGB to linear colour helpers). The types live in namespace `aae::math`; `Rect2D` and `Circle` are global and use the global alias `Vec2` for `aae::math::vec2`. All four are MIT. Source: `math\README.md`.

**Use it for.** Vector and matrix maths, an orthographic projection (`ortho`), 2D rectangles and hit tests, and authoring colours in sRGB for a renderer that works in linear light.

**Entry points.** `aae::math::vec2`, `vec3`, `vec4` (and integer and double variants), `mat2`, `mat4` (column-major), `ortho`, `value_ptr`, `normalize`, `radians`, `degrees`; `Rect2D` (`contains`, `intersects`, `extendTo`); `SRGB(r,g,b,a)`, `SRGBHex(0xRRGGBB, a)`, `SRGBPackedToLinear`.

**How to integrate.** Copy the headers into one folder on the include path. `rect2d.h`, `circle.h` and `color_srgb.h` include `MathUtils.h`.

**Tests.** `tests\build_and_run.bat [c++17|c++20]` (MSVC). Linux: `g++ -std=c++17 -Wall -Wextra -I. tests/math_tests.cpp -o /tmp/t && /tmp/t`.

**Rules and traps.**

- `Rect2D` uses the global `Vec2` alias; a program with its own `Vec2` collides with it.
- `MathUtils.h` undefines the macros `min`, `max` and `clamp` when it is included.
- A program that vendors them keeps them byte-identical to this master (LF endings; use `-text` in `.gitattributes`).

---

## monitor_select

**What it is.** Stable multi-monitor selection for Win32 C++ (`monitor_select.h` + `.cpp`, C++17, links `user32.lib`, Windows 7 and up). Namespace `monsel`. Source: `monitor_select\README.md`.

**Use it for.** Choosing which monitor a window opens on, validating a restored window rect, centering in a work area, reacting to display changes.

**Entry points.** `monsel::Enumerate()`, `Primary()`, `FromWindow(HWND)`, `Select(number, deviceId, &reason)`, `IsRectVisible(RECT)`, `CenterInWorkArea(w, h, MonitorDesc)`, `DescribeAll()`.

**Numbering.** `1` is the OS primary monitor. `2..N` are the others sorted by left edge, then top. `deviceId` is the monitor device path from `DisplayConfigGetDeviceInfo`; `Select` tries the id, then the number, then falls back to the primary, and never fails. `\\.\DISPLAYn` is never an id.

**How to integrate.**

1. ini keys: `starting_monitor` (int, default 1) and `starting_monitor_id` (string, default empty).
2. At start-up call `monsel::Select(startingMonitor, startingMonitorId, &reason)` and log the reason plus `DescribeAll()`.
3. Validate any restored window rect with `IsRectVisible`; if not visible use `CenterInWorkArea` on the selected monitor.
4. On `WM_DISPLAYCHANGE`: borderless fullscreen refits to `FromWindow(hwnd).monitorRect`; a windowed window that is no longer visible moves with `CenterInWorkArea` on `Primary()`.
5. Vendor `monitor_select.h` and `.cpp` with a one-line "Vendored copy" comment at the top.

**Tests.** `test\build.bat` builds `test\monsel_list.exe [number] [deviceId]`, which prints every monitor and the `Select` result. It is a manual check, not a pass/fail suite.

**Rules and traps.**

- Never pick a monitor by `EnumDisplayMonitors`, DXGI or SDL index. When you touch any program's window code and see that pattern, switch it to `monsel`.
- The module does no logging; callers log what it returns. All strings are UTF-8.
- `window` uses `monitor_select` on Windows. A program using `window` gets this behaviour through `WindowConfig` and the `-monitor` / `-monitorid` flags (see `window`).

---

## native_window

**What it is.** A standalone C++17 Wayland window and input library: `native_window::core` (Wayland client 1.22+, wayland-cursor, xkbcommon) and a separate `native_window::egl` target for EGL binding. Namespace `nw`. Sources: `native_window\README.md`, `INTEGRATION.md`, `MASTER.md`.

**Use it for.** A native Wayland window with input, cursor, clipboard, text input, fractional scaling and client-side decorations. In practice it is reached through the `window` module's Wayland backend. Use it directly only when a program has its own window layer (AAE, the mp4 player and an emulator adapter are named in the docs).

**Entry points.** `include\native_window\window.h` and `egl.h`: `nw::Context`, `nw::Window`, `nw::EglBinding`.

**How to integrate.** CMake: `add_subdirectory` the folder and link `native_window::core`. For OpenGL include `egl.cmake` and link `native_window::egl`; the EGL binding and its test are off by default (`-DNATIVE_WINDOW_BUILD_EGL=ON`, needs EGL and wayland-egl dev packages). Ownership order: create a `Context`, then windows, then one `EglBinding` per GL window; destroy in the reverse order (binding, window, context). All methods and destruction belong to one owner thread. Window sizes and input positions are logical; renderers use `state().framebufferSize`; do not multiply the scale twice.

**Tests.**

```
cmake -S shared/native_window -B build/native-window -DBUILD_TESTING=ON
cmake --build build/native-window
ctest --test-dir build/native-window --output-on-failure
```

The tests are headless and cover scale rounding, URI/UTF-8 validation, event ordering, disconnects, transfer limits and decoration rasterization. The README says plainly that they are not evidence of compositor UI acceptance: compositor behaviour, mixed DPI, capture and presentation need hand testing on KDE, GNOME and SteamOS.

**Rules and traps.**

- No cross-thread command API, no Vulkan binding, no pointer warping, no desktop placement.
- Physical keys are evdev codes (no XKB +8 offset); symbols are XKB keysyms; text is UTF-8. Focus-enter keys marked `synchronized` seed held state and must not fire shortcuts.
- Keep raw evdev/gamepad handling separate; pick one keyboard/mouse source per logical input path so events do not double-fire.
- `window` depends on this module for its Wayland backend, and its `CMakeLists.txt` adds `..\native_window`; if the folder is missing the Wayland backend is turned off.

---

## physics2d

**What it is.** 2D collision tests and the deterministic maths under them, in plain C++17 on `aae::math::vec2`: `collision2d.h/.cpp` (namespace `aae::collision`), `coords2d.h` (Y-up / Y-down and pixel / NDC helpers, header only), `det.h/.cpp` (namespace `aae::physics::det`), `fp_strict.h` (refuses fast-maths builds) and `collision_tests.h/.cpp` (the older function names as wrappers). No broad phase, no physics response. MIT. Source: `physics2d\README.md`.

**Use it for.** Hit tests in a 2D game: do two shapes touch, how to push them apart, where a ray or a moving circle or capsule first hits. Maths that gives the same bits on every supported compiler, for replays and lockstep.

**Entry points.** Shapes `AABB`, `Circle`, `Segment`, `Capsule`, `ConvexPolygon`, `OrientedBox` (`makeOrientedBox`), `Ray`. Tests `overlaps(a, b)`, `contains(shape, point)`, `collide(a, b, Contact&)`, `raycast(ray, shape, RayHit&)`, `cast(mover, translation, target, CastHit&)`. Helpers `closestPoint`, `boundsOf`, `corners`, `convexHull`. `coords2d.h`: `YAxis`, `flipY`, `convert`, `rectFromTopLeft`, `rectFromBottomLeft`, `windowToNdcGL`, `windowToNdcVulkan`, `windowToWorld`. `det.h`: `det::sin`, `det::cos`, `det::sincos`, `det::atan2`, `det::Random`, `det::Hash`.

**How to integrate.** Copy the eight source files; compile `collision2d.cpp` and `det.cpp` (and `collision_tests.cpp` only for the older names). Put `math` on the include path (`MathUtils.h`; the older names also need `rect2d.h` and `circle.h`). Build with strict floating point: MSVC `/fp:precise`, GCC and Clang `-ffp-contract=off`, never fast maths.

**Tests.** `tests\build_and_run.bat [test_name]` (MSVC, `/W4 /WX`, plain x64 and `/arch:AVX2`) and `sh tests/build_and_run_linux.sh [test_name]` (g++ or `CXX=clang++`): `test_collision2d`, `test_compat`, `test_det`, `test_determinism` (a 1,000-circle scene whose final hash must be the same on every build), then the builds that must be refused. Both need the `math` folder beside this one.

**Rules and traps.**

- Nothing in it knows which way Y points; all shapes in one test must be in the same space. Convert with `coords2d.h`.
- `Contact::normal` points from shape A toward shape B.
- Polygons are convex, 3 or more points, either winding. `ConvexPolygon` is a view: keep the points alive.
- `-ffp-contract=off` cannot be detected by `fp_strict.h` and is required on GCC and Clang.
- `aae::collision::Circle` is not the global `Circle` class of `math\circle.h`; only the older names use the global one.
- For anything a replay depends on use `det::` trig and `det::Random`, not the C library.
- If it lacks a test or a shape, add it here and keep the tests passing.

---

## png_loader

**What it is.** PNG decoder and encoder, `png_loader.h` + `.cpp`, MIT. Decodes gray, RGB, palette, gray+alpha, RGBA (up to 16 bit, reduced to 8), `tRNS`, Adam7. Encodes 8-bit gray, gray+alpha, RGB, RGBA. Source: `png_loader\README.md`.

**Use it for.** Loading and saving PNG files (including saving an OpenGL framebuffer with `bottom_up`).

**Entry points.** Namespace `png_loader`: `load`, `load_from_file`, `load_from_memory`, `write_png`, `write_png_to_memory`, `image_free`, `failure_reason`, `set_flip_vertically_on_load`.

**How to integrate.** Add `png_loader.cpp` AND `zip_reader.cpp` from `shared\zip_reader`, with that folder on the include path. `zip_reader` is a required dependency (DEFLATE and CRC-32).

**Tests.** `tests\build_and_run.bat [c++17|c++20]` (MSVC; it compiles `..\..\zip_reader\zip_reader.cpp` too). Linux: `g++ -std=c++17 -Wall -Wextra -pthread -I. -I../zip_reader tests/png_loader_tests.cpp png_loader.cpp ../zip_reader/zip_reader.cpp -o /tmp/t && /tmp/t`.

**Rules and traps.** No 16-bit, palette or interlaced writing; no color management (only `tRNS` is read); 32768 pixels per side and 256 MiB limits. The flip flag is process-wide and never affects writing. Vendor `zip_reader.*` byte-identical alongside.

---

## rawinput

**What it is.** Windows Raw Input for keyboards and mice (C++17): Allegro-style `key[]` and `mouse_b`, GLFW-style callbacks, several mice and keyboards at once. `device_names.*` is MIT; `rawinput.h`, `rawinput.cpp` and `sys_input.h` still say GPL v3 or later in their headers (see `THIRD_PARTY.md`). Source: `rawinput\README.md`.

**Use it for.** Keyboard and mouse state on Windows, per-device assignments (arcade encoders, several mice), device names. The platform-neutral `sys_input.h` (key codes `AAEKEY_*`, callback types, query functions) compiles on Linux, and `input\linux\evdev_input.cpp` implements it there.

**Entry points.** `rawinput.h` (usage guide at the top): `RawInput_Initialize(hwnd)`, `RawInput_ProcessInput` (call it on `WM_INPUT`), `RawInput_SetPaused`, `RawInput_Shutdown`, `key[]`, `mouse_b`, `IsKeyDown`, `get_mouse_mickeys`, `SetKeyCallback`, `SetMouseButtonCallback`, `SetCursorPositionCallback`, per-device `RawInput_GetMouseCount/Name/Path`, `RawInput_FindMouseByPath`, the keyboard equivalents, `RawInput_SetSynchronous`, `RawInput_Inject`, `RawInput_SetUsbIdsPath`, `RawInput_SetLogCallback`.

**How to integrate.** Keep byte-identical copies of `rawinput.h`, `rawinput.cpp`, `sys_input.h`, `device_names.h` and `device_names.cpp`. No project headers needed. Initialize after the window exists; route `WM_INPUT` to `RawInput_ProcessInput` and `WM_ACTIVATEAPP` to `RawInput_SetPaused`. With the `window` module do this from an `IWin32MessageHook`.

**Tests.** `tests\build_and_run.bat [c++17|c++20]` builds and runs `test_device_names.exe` and `rawinput_tests.exe`. No devices needed: they feed hand-built records through `RawInput_Inject`.

**Rules and traps.**

- Default is a worker thread, so callbacks run on it. `RawInput_SetSynchronous(true)` before `RawInput_Initialize` gives no worker thread and lowest latency. The mode is fixed at initialization.
- Save the device PATH in settings, not the index; Windows does not keep the order stable.
- Callbacks must not call `RawInput_Initialize` or `RawInput_Shutdown`.
- Up to 8 mice and 8 keyboards; no hot-unplug handling; no gamepads.
- The legacy `KEY_*` names are defined unless `RAWINPUT_NO_LEGACY_KEY_NAMES` is set. `sys_input.h` itself has only `AAEKEY_*` because `KEY_*` collides with Linux headers.
- The old `rawinput_win32.h`, `bset`, `bclr`, `toUpper` are gone.

---

## ref6502

**What it is.** The reusable NMOS 6502 interpreter. Plain C11, no dependencies: `ref6502.h` and `ref6502.c`. All 151 documented opcodes, NMOS decimal-mode ADC/SBC, zero-page and pointer wraparound, JMP-indirect page bug, correct stack. No cycle counting. An undocumented opcode prints PC and opcode and calls `exit(2)`. Source: `ref6502\README.md`.

**Use it for.** Any task that needs a 6502 CPU (running a ROM as a test oracle, a disassembly tool, a differential test). Never write a new 6502 core.

**Entry points.**

```c
typedef struct cpu { uint16_t pc; uint8_t a, x, y, s, p;
                     uint8_t (*read)(uint16_t addr);
                     void (*write)(uint16_t addr, uint8_t value); } cpu;
void cpu_reset(cpu *c);   /* PC from $FFFC */
void cpu_step(cpu *c);    /* one instruction */
void cpu_nmi(cpu *c);     /* push PC/P, set I, PC from $FFFA */
```

**How to integrate.** Copy `ref6502.h` and `ref6502.c` into the project, or add this folder to the include path. Memory, ROM and hardware all live in the caller's `read` and `write` callbacks; the core has no memory. Interrupt timing is the caller's job: decide when an NMI is due and call `cpu_nmi`. There is no IRQ call.

**Tests.** `build_klaus.bat` builds and runs `klaus_test.c`, the runner for Klaus Dormann's functional test (`6502_functional_test.bin`; success parks at `$3469`). The test image is GPL-3.0 and is not in this repository; `ref6502\README.md` says where to download it. If you extend the core (cycle counts, IRQ, undocumented opcodes), extend it here and keep `klaus_test` passing.

**Rules and traps.** If the core lacks something you need (cycle counts, an IRQ call, undocumented opcodes), extend this one and keep `klaus_test` passing. Do not start a second core.

---

## sprite_anim

**What it is.** Sprite animation in the shape Aseprite exports, in plain C++17: `sprite_anim_defs.h` (data: `SpriteAnimFrame`, `AnimSlice`, `SpriteAnimData`, `AnimDirection`), `sprite_anim_instance.h` (header-only playback, `SpriteAnimInstance`) and `sprite_anim_manager.h/.cpp` (`SpriteAnimManager`: a named library, one active animation, the Aseprite JSON loader). It draws nothing and knows no renderer. Namespace `sprite_anim`; the type names are the engine's. MIT. Source: `sprite_anim\README.md`.

**Use it for.** Playing frame animations from a sprite sheet: per-frame durations, tags played forward, reverse or ping-pong, events on frames, slices for hitboxes and pivots, an attack that returns to idle when it ends.

**Entry points.** `SpriteAnimManager::LoadFromAsepriteJson(path, lookup)`, `LoadFromAsepriteJsonString(text, lookup, sourceName)`, `AddAnimationData`, `Play(name, restart, startTime)`, `PlayWithFollowup(name, followup)`, `Update(dt, eventCallback)`, `GetDrawState(SpriteAnimDrawState&)`, `FindSlice`, `GetProgress`, `GetInstance`. `SpriteAnimInstance::Bind`, `Play`, `Pause`, `Stop`, `Reset`, `SeekFrame`, `Update`, `SetTimeScale`, `SetLoopOverride`, `SetFlipX/Y`, `SetCompletionCallback`, `SetFireStartEvent`, `GetCurrentSpriteId`, `GetDrawState`. `SpriteAnimData::repeatCount` is the number of one-way runs a non-looping animation plays. `SpriteIdLookup` is `std::function<int(const std::string& frameName)>`.

**How to integrate.** Compile `sprite_anim_manager.cpp` (C++ exceptions on); the other three files are headers. Include paths: this folder, `math` (`MathUtils.h`), a folder with nlohmann `json.hpp` (`gui\third_party` has it) and `sys_log`. Link `sys_log.cpp`, or define `SPRITE_ANIM_NO_LOG` for the manager file. Give the loader a lookup from frame name to the program's sprite id, and draw from `GetDrawState` each frame.

**Tests.** `tests\build_and_run.bat [c++17|c++20]` (MSVC, `/W4 /WX`) and `sh tests/build_and_run_linux.sh [c++17|c++20]` (g++): `test_sprite_anim` built against the real `sys_log` and again with `SPRITE_ANIM_NO_LOG`. No data files, no GPU.

**Rules and traps.**

- It draws nothing: `GetDrawState` gives the sprite id, frame index, flips and pivot; position, colour, scale and rotation are the program's.
- `SpriteAnimData` is shared and must not change while bound. Call `UpdateTotalDuration()` on hand-built data; `AddAnimationData` and the loader do it.
- A finished play-once animation rests on its last frame (forward) or frame 0 (reverse and ping-pong).
- The event callback fires once per frame entered, in order, also across several frames in one `Update`. The starting frame's event fires only after `SetFireStartEvent(true)` (off by default). The completion callback fires once, after the last pass, and never for a looping animation.
- One `Update` that covers 4 or more whole passes of a looping animation skips them: it lands on the right frame and only the events of the remainder fire. A program that must not lose an event to a stall clamps `dt`.
- `Play` and `PlayWithFollowup` return false for an unknown name and change nothing. `Play` clears the followup and the loop override.
- Loader: one animation per `meta.frameTags` entry; with no tags (no member, or an empty list as Aseprite writes it), one looping `default` animation. A tag's `repeat` count becomes `repeatCount`. A failed load logs, returns 0 and leaves the library unchanged.
- A slice key holds until the next key of the same slice, and the loader carries the key in effect into each tag; `FindSlice` is null only before a slice's first key.
- `LoadFromAsepriteJson` takes a `std::filesystem::path`; build it from wide or `char8_t` text for names outside the system code page.
- `repeatCount` counts one-way runs, as Aseprite's `repeat` does: a ping-pong with 1 plays forward and stops on its last frame, 2 goes there and back. 0, the default, means once (there and back for ping-pong).
- It differs from the engine's original in several places (namespace, untagged sheets, slices, repeat counts, stalls, two-frame ping-pong, `GetProgress`, loader frame order, error handling); `sprite_anim\README.md` lists them.

---

## steam

**What it is.** A thin Steam layer in C++17 behind one header with nothing from Valve in it: `steam.h` (namespace `stm`), `steam.cpp` (all the rules), an internal driver interface (`steam_driver.h`) and one driver file per backend. Standard library only, no other module needed, MIT. **State on 2026-12-14: only the null driver exists.** The real backend (`steam_driver_sdk.cpp`) needs the Steamworks SDK and is not written yet, so `stm::Init` returns `Unavailable` in every build today. Sources: `steam\README.md`, `steam\DESIGN.md`.

**Use it for.** A program that will ship on Steam: write it against `steam.h` now; it builds and runs with no SDK and no Steam client. Not a wrapper for the whole SDK: no Steam Input, on-screen keyboard, rich presence, leaderboards, DLC, Workshop or networking.

**Entry points.** `stm::SetLogCallback`, `Init(InitInfo, &reason)` (`Ok`, `Unavailable`, `Relaunching`), `Pump()` once per frame, `Shutdown()`, `Available()`, `UserId()`, `RunningOnSteamDeck()`; `OverlayActive()`, `SetOverlayCallback`, `OverlayNeedsPresent()`; `UnlockAchievement`, `ClearAchievement`, `IsAchievementUnlocked`, `IndicateAchievementProgress`, `SetStatInt` / `GetStatInt`, `SetStatFloat` / `GetStatFloat`, `StoreStatsNow()`; `CloudEnabled()`, `CloudWrite`, `CloudRead`, `CloudExists`, `CloudDelete`.

**How to integrate.** Copy the folder. Compile `steam.cpp` and exactly one driver file (`steam_driver_null.cpp` today); on Linux `add_subdirectory(steam)` and link `shared_steam`. Pass a log callback. Call `Init` before creating the renderer device; on `Relaunching` exit at once; on `Unavailable` carry on. `packaging\` has SteamPipe upload templates (not yet run against a real app).

**Tests.** `tests\build_and_run.bat [c++17|c++20]` (MSVC) and `sh tests/build_and_run_linux.sh` (g++) build and run `steam_null_tests` (the null driver) and `steam_logic_tests` (a fake driver: init results, overlay events, the stats schedule with an injected clock, argument checks, cloud limits). No SDK, no Steam client. Nothing has been run against a Steam client yet.

**Rules and traps.**

- Never commit anything from Valve's SDK (header, library or copied declaration), here or in a public program. It is proprietary. `steam/sdk/` is git-ignored as a guard.
- GPL code cannot be linked with Valve's SDK: a Steam program leaves out `rawinput.h`, `rawinput.cpp`, `sys_input.h`, `input\input_backend_native.cpp` and the Linux evdev keyboard and mouse files, and takes keyboard and mouse from `window` events. A GPL program cannot use the real backend.
- Stats are sent by `Pump`: after an achievement change on the next `Pump`, otherwise at most once every 60 seconds, and at `Shutdown`. A send Steam refuses at once is retried 60 seconds later. Unlocking an already unlocked achievement sends nothing, so an unlock repeated every frame is safe; `StoreStatsNow()` is not rate-limited.
- The overlay callback runs inside `Pump`, after Steam's own callbacks have returned; it may call anything in `steam.h`.
- Cloud writes are whole files of 1 byte to 100 MiB. Steam Auto-Cloud (configured on the partner site, no code) is the first choice for saves.
- A release for another store is a second build with the null driver; one binary for both is not supported.
- One owner thread, one Steam connection per process. Setting `STEAMWORKS_SDK_DIR` stops the CMake build with an error until the real backend exists.
- The driver interface is internal and will change when the real backend is written; programs use `steam.h` only.

---

## stick_shape

**What it is.** Portable joystick shaping math, `stick_shape.h` + `.cpp`, plain C++17, includes only `<cmath>`, `<cstdint>`, `<algorithm>`. Namespace `stickshape`. No globals, no allocation. Source: `stick_shape\README.md`.

**Use it for.** Raw axis integer to -1..1 (`Normalize`), dead zone and saturation (`ShapeStick` radial for gamepad sticks, `ShapeAxis` per axis for arcade sticks, triggers and sliders), digital direction flags, triggers as buttons, calibration (`Calibrate`, `CalLearner`), feel (`Feel`, curve, anti-dead-zone, `Smooth`), and a 4-way gate (`UpdateGate4`).

**How to integrate.** Add the two files. The `input` module needs them by include path.

**Tests.** `test\build.bat` builds and runs `test\test_stick_shape.exe`. The test source is AAE's with one changed include (`microtest.h` kept in `test\`).

**Rules and traps.** Values are fractions 0..1 (programs store integer percents). Defaults: gamepads dead zone 10%, digital threshold 25%; arcade sticks and encoders dead zone 0%, threshold 50%. The digital threshold is applied to the RAW value before the dead zone. `Sanitize` fixes NaN and out-of-range parameters. Check a vendored copy with `fc /b`.

---

## sys_log

**What it is.** Asynchronous logger, `sys_log.h` + `sys_log.cpp`, standard library only (plus `<windows.h>` on Windows). Callers format a line and queue it; one writer thread does all file and console I/O. Source: `sys_log\README.md`.

**Use it for.** Program logging. `audio` requires it.

**Entry points.** `Log::open(utf8Path)`, `Log::close()`, `Log::flush()`, `Log::setLevel`, `Log::setConsoleOutputEnabled`, `Log::setTimestampsEnabled`, `Log::setMaxQueuedMessages`, and the macros `LogOpen(f)`, `LogClose()`, `LOG_DEBUG`, `LOG_INFO`, `LOG_WARN`, `LOG_ERROR`. Line format: `LEVEL (file.cpp:123 function) - message`.

**How to integrate.** Add the two files. Open the log early. For modules that take a log callback (`inifile`, `window`, `input`, `rawinput`), pass a function that calls the `LOG_*` macros.

**Tests.** `tests\build_and_run.bat [c++17|c++20]` (MSVC). Linux: `g++ -std=c++17 -Wall -Wextra -pthread -I. tests/sys_log_tests.cpp sys_log.cpp -o /tmp/t && /tmp/t` (add `-fsanitize=thread -g` for races). A unit test that does not want the writer can link a stub `void Log::write(Level, const char*, const char*, int, const char*, ...) {}` instead of `sys_log.cpp`.

**Rules and traps.**

- The queue is flushed once per batch. After a hard crash or `abort()` the newest lines can be missing. Call `Log::flush()` before a deliberate abort, `_exit`, or in a crash handler.
- Messages before `open()` wait in a queue of at most 4096. A running logger caps its backlog (default 65536) and drops with a notice rather than blocking.
- Messages up to 64 KB are kept whole. `Log::write` preserves `errno` and `GetLastError()`.
- Timestamps are off by default.
- `Log::close` is registered with `atexit` on the first successful `open()`.

---

## texture

**What it is.** Picture files to GPU textures in C++17, namespace `tex`: `texture.h/.cpp` (no graphics API: options, decoding, the inventory), `texture_gl.h/.cpp` (`TextureGL`, OpenGL 4.5) and `texture_vk.h/.cpp` (`TextureVK`, through `vk_core`). PNG, JPEG and WebP, recognised from the data, from a file, a zip entry or memory; always 8-bit RGBA with straight alpha. MIT. Source: `texture\README.md`.

**Use it for.** Loading sprites, atlases, backgrounds and data textures; a texture whose pixels change every frame (`Update`); a debug list of what is loaded and how much memory it takes. It replaces per-program texture classes built on stb_image.

**Entry points.** `tex::Options{ colorSpace, filter, wrap, mips, flipRows, premultiply }`, `tex::PixelArt()`. Without a GPU: `ReadImage`, `ReadImageFromZip`, `DecodeImage` into `tex::Image`, `DetectFormat`, `FlipRows`, `PremultiplyAlpha`, `MipLevelCount`. `TextureGL`: `Load(file, options)`, `LoadFromZip`, `LoadFromMemory`, `Create(rgba, byteCount, w, h, options, name)`, `Update`, `Destroy`, `Bind(unit)`, `id()`. `TextureVK`: the same with a `VkContext&` first, and `vk()`, `view()`, `sampler()`. Inventory: `Inventory()`, `LiveCount()`, `EstimatedBytes()`, `LiveCountNamed(name)`, `LogInventory()`.

**How to integrate.** Compile `texture.cpp` and the file for the program's API (`texture_gl.cpp` or `texture_vk.cpp`), with `png_loader`, `zip_reader`, `jpeg_loader`, `webp_loader` and `sys_log` compiled and on the include path (`TEXTURE_NO_JPEG` / `TEXTURE_NO_WEBP` leave a decoder out). OpenGL: the program writes a one-line `texture_gl_loader.h` that includes its OpenGL 4.5 loader, as with `gui_gl_loader.h` in `gui`. Vulkan: `vk_core` and its include paths; include `texture_vk.h` before any other Vulkan header.

**Tests.** `tests\build_and_run.bat [c++17|c++20]` (MSVC): `texture_tests` (no GPU), a compile with both decoders off, `texture_vk_tests` (headless, texels read back; again with the validation layer), `texture_gl_tests` (OpenGL 4.5 on a hidden window, texels and parameters read back) and a `glgen --check` of the test's loader. `sh tests/build_and_run_linux.sh [c++17|c++20]` runs the first three and compiles `texture_gl.cpp` without running it. GPU steps SKIP where there is no device.

**Rules and traps.**

- The top row of the picture is at v = 0 on both APIs (upright in a Y-down space). `Options::flipRows` gives the older OpenGL order. `gui`'s own OpenGL atlas loader uses the older order; do not share UV tables between them without checking.
- The default format is sRGB: render to an sRGB target, and use `ColorSpace::Linear` for data textures.
- Alpha is straight by default. For sprites drawn with a linear filter or mips set `Options::premultiply` (no colour fringe at the edges) and blend with `ONE, ONE_MINUS_SRC_ALPHA`.
- A destructor frees the texture: destroy every `TextureGL` while the context is current and every `TextureVK` before `VK_Shutdown`.
- A failed `Load*` or `Create` logs one line, returns false and leaves the object empty; the texture it held before is gone.
- The inventory is a list, not a cache: loading a file twice makes two textures.
- 8-bit RGBA only: no compressed, float or array textures, no animated WebP.
- `gui`'s `ui_texture_gl` / `ui_texture_vk` are separate, PNG-only loaders for UI atlases and are not built on this module.
- If it lacks a format or an option, add it here and keep the tests passing.

---

## utf8conv

**What it is.** Single header `utf8conv.h` for UTF-8, UTF-16, UTF-32 and wide-string conversion. C++17, standard library only (no `<windows.h>`, no `<codecvt>`). Source: `utf8conv\README.md`.

**Use it for.** Every UTF-8 to `wchar_t` conversion for Win32 calls (`CreateFileW`, `GetModuleFileNameW`) and path handling, in place of a third-party Windows-only header.

**Entry points.** Namespace `utf8conv`: `IsValidUtf8`, `Utf8ToUtf16`, `Utf16ToUtf8`, `Utf8ToUtf32`, `Utf32ToUtf8`, `Utf8ToWide`, `WideToUtf8`. All take `string_view` types.

**How to integrate.** Copy `utf8conv.h`. Nothing to compile.

**Tests.** `tests\build_and_run.bat [c++17|c++20]` (MSVC). Linux: `g++ -std=c++17 -Wall -Wextra -Wconversion -I. tests/utf8conv_tests.cpp -o /tmp/t && /tmp/t`.

**Rules and traps.** Never pass a null `const char*`. Invalid input becomes U+FFFD per maximal invalid subpart; nothing throws. Embedded NULs are kept. `window` keeps a copy of `utf8conv.h` that follows this master. So does `vk_core`.

---

## vk_core

**What it is.** The Vulkan 1.3 foundation under a renderer: instance and device, swapchain and its recreate, one frame loop (fences, semaphores, acquire, submit, present), a lazy screen pass with core-owned depth and MSAA images, VMA buffers, textures with mips, uploads and batches, deferred destroy, shader modules, a validated pipeline cache file, two per-frame helpers and HDR10 output. It draws nothing itself. Extracted from the Vulkan code of two programs, one of them AAE; `vk_core\LESSONS.md` says why each frame-code fix exists. MIT; VMA 3.5.0 is MIT, the Khronos headers Apache-2.0. Sources: `vk_core\README.md`, `vk_core\LESSONS.md`.

**Use it for.** Any program that renders with Vulkan, windowed or headless. Never write new Vulkan device, swapchain or frame code in a program; extend this master.

**Entry points.** All in `vk_core.h`, each with a comment that is the reference.

- Lifetime: `VK_SetLogCallback`, `VK_Init(ctx, VkInitInfo)`, `VK_Shutdown`, `VK_CheckResult`, `VK_DeviceExtensionEnabled`. `VkInitInfo::optionalFeatures` and `optionalDeviceExtensions` / `optionalDeviceExtensionCount` ask for device features and extensions, each enabled only where the device has it (`ctx.features` and `VK_DeviceExtensionEnabled` say what was); other device functions come from `ctx.vkGetDeviceProcAddr_`.
- Frame: `VK_BeginFrame` (returns `Ok`, `Skipped` or `DeviceLost`), `VK_BeginScreenPass` / `VK_EnsureScreenPass` / `VK_SuspendScreenPass` / `VK_ResumeScreenPass` / `VK_EndScreenPass`, `VK_SetScreenPassDefaults`, `VK_EndFrame`, `VK_RequestSwapchainRecreate`, `VK_RecreateSwapchain`, `VK_FrameTargetView`, `VK_SwapchainImageCount` / `VK_SwapchainImage` (for readback and capture), `VK_NeedsFrameLimiter` (frame pacing), `VK_ActivePipelineKey`, `VK_CmdImageBarrier`.
- Resources: `VK_CreateBuffer` (`VkMemUse::GpuOnly/CpuToGpu/GpuToCpu`), `VK_DestroyBuffer`, `VK_CreateImage` / `VK_DestroyImage` (attachments without pixels: colour, depth/stencil, MSAA), `VK_DeferDestroy`, `VK_FlushDeferred`, `VK_BeginUpload/EndUpload`, `VK_BeginUploadBatch/EndUploadBatch`, `VK_CreateTexture`, `VK_UpdateTexture`, `VK_DestroyTexture`, `VK_FindDepthFormat`, `VK_CreateShaderModule(FromFile)`.
- HDR: `VK_SetHdrRequest`, `VK_SetHdrLevels`, `VK_SetHdrSdrTone`, `VK_HdrNeedsSwapchainRecreate`, `VK_HdrSceneImage`. Helpers: `VkFrameArena`, `VkDescriptorRing` (`vk_frame_alloc.h`), `VK_ChoosePresentMode`, `VK_PresentModeNeedsLimiter`, `VkFormatPipelines`.

**How to integrate.**

- Copy the whole folder, with `window` beside it (only `sys_window.h` is needed; `VkInitInfo::surface` takes `GetSystemWindow().Presentation()`, null for headless).
- Windows: compile the 11 `vk_*.cpp` files, C++17, include paths `vk_core`, `vk_core\third_party`, `window`. No define is required (the module builds clean at `/W4` without `NOMINMAX` or `_CRT_SECURE_NO_WARNINGS`; the test script passes both for its tests). No link library. Linux: `add_subdirectory(vk_core)`, link `shared_vk_core` (adds `-ldl`).
- No Vulkan SDK: the headers are vendored and the loader is opened at run time. `VK_NO_PROTOTYPES` is set, so call `ctx.vkXxx_`, never a global `vkXxx`.
- Call `VK_RequestSwapchainRecreate` from `OnResize`. `VK_EndFrame` once for every `Ok`. The owner calls `VkFrameArena::BeginFrame` / `VkDescriptorRing::BeginFrame` after `VK_BeginFrame`; the core does not track them.

**Tests.** `tests\build_and_run.bat [c++17|c++20] [novalidation]` (MSVC) and `bash tests/build_and_run_linux.sh` (CMake, Ninja, `~/build/vk_core`; every smoke scenario on X11 and on Wayland): a compile of the README's frame-loop example (`tests/readme_example.cpp`), CPU tests, a shader check (SKIP without `glslc`), headless GPU tests and a windowed smoke test with pixel readback, all again with the validation layer (SKIP, not PASS, where the layer is not installed). A GPU test SKIPs without a Vulkan 1.3 device. Smoke windows appear on the desktop; leave it alone during the run.

**Rules and traps.**

- Requires Vulkan 1.3 with `synchronization2` and `dynamicRendering`. One owner thread per context; several contexts per process work. Never copy or move a live `VkContext`. Include `vk_core.h` before any other Vulkan header.
- Frame pacing follows the mode actually chosen, `ctx.presentMode`, which can change at every recreate: FIFO paces the loop, so run no frame limiter on top of it; MAILBOX or IMMEDIATE never block, so run one. Ask `VK_NeedsFrameLimiter(ctx)` each frame and run the limiter only while it is true; do not test `ctx.presentMode` yourself. `Strict` (default) with vsync is FIFO; `LowLatency` picks MAILBOX where offered and otherwise falls back (to FIFO with vsync); without vsync `Strict` usually picks IMMEDIATE.
- Build pipelines for `VK_ActivePipelineKey(ctx)`, never for the swapchain format (HDR and MSAA change the frame target). `ctx.sdrFormat` never changes.
- Device loss latches `ctx.deviceLost`; recovery is the program's: destroy its objects, `VK_Shutdown`, `VK_Init`, create them again.
- `VK_ReadbackFrameRGBA8`, `VK_DebugInject`, `VK_CORE_TEST_FAIL` and `VK_DebugLiveAllocationCount` are test support; `VK_CORE_DEVICE` chooses a GPU.
- State on 2026-12-10: tested on Windows 11 with one NVIDIA GPU and on Linux only with lavapipe under WSLg (X11 and Wayland), with and without validation. Not yet run: a real HDR10 display, a real device loss, monitor unplug, two monitors, a real Linux GPU driver, SteamOS, AMD or Intel. The README lists the hand checks.

---

## vk_pipeline_variants

**What it is.** One header, `vk_pipeline_variants.h`: program-side helpers (`VKX_*`) over `vk_core`'s `VkFormatPipelines` table. A pipeline is tied to the attachment formats and sample count of the pass it draws into; these helpers build one pipeline per key from one `VkGraphicsPipelineCreateInfo`, look up the one for the open pass, build a missing one with a log line, and remember keys that cannot be built. It is a module of its own, not a `vk_core` file, because it logs through `sys_log` and `vk_core` has no public way to emit a log line (only `VK_SetLogCallback`). MIT. Source: `vk_pipeline_variants\README.md`.

**Use it for.** A subsystem that draws through `vk_core` with dynamic rendering and keeps pipelines per target format (SDR, HDR scene image, depth, MSAA).

**Entry points.** `VKX_CreatePipelineVariants`, `VKX_ScreenKeys`, `VKX_PrewarmKeys`, `VKX_ForActivePass`, `VKX_ForActivePassLogged`, `VKX_PipelineForActivePass`, `VKX_PassOpen`, `VKX_PairComplete`, `VKX_KeyFailed`, `VKX_MarkKeyFailed`, `VKX_ForgetFailedKeys`, `VKX_ForgetTable`, `VKX_Empty`, `VKX_DestroyAll`.

**How to integrate.** Copy `vk_pipeline_variants.h` and put its folder on the include path. It needs `vk_core` (`vk_core.h`) and `sys_log` (`sys_log.h`; link `sys_log.cpp` or a stub `Log::write`).

**Tests.** `tests\build_and_run.bat [c++17|c++20]` (MSVC): builds the `vk_core` sources beside it and runs a headless GPU test (SKIP without a Vulkan 1.3 device). No Linux command is documented.

**Rules and traps.**

- The failed-key list is process-wide inline state keyed by the table's address, for one owner thread. Pass every table through `VKX_DestroyAll` (or `VKX_ForgetTable` in a destructor) before its storage is reused.
- A null pipeline from a lookup means skip the draw; binding a pipeline built for another format is undefined behaviour.
- A program that vendors it keeps it byte-identical to this master.

---

## webp_loader

**What it is.** WebP decoder, decode only, `webp_loader.h` + `.cpp`, standard library only, MIT. Lossy, lossless and lossy-with-alpha stills, simple and extended containers; bit-exact with libwebp's default decode (checked against Pillow). Source: `webp_loader\README.md`.

**Use it for.** Loading `.webp` stills to 8-bit pixels.

**Entry points.** Namespace `webp_loader`, the same shape as `jpeg_loader`: `load`, `load_from_file`, `load_from_memory`, `info*`, `image_free`, `failure_reason`, `set_flip_vertically_on_load`.

**How to integrate.** Add the two files.

**Tests.** `tests\build_and_run.bat [c++17|c++20]` against `tests\data` (13 files made with Pillow by `tests\make_test_data.py`). Linux: `g++ -std=c++17 -Wall -Wextra -pthread -I. tests/webp_loader_tests.cpp webp_loader.cpp -o /tmp/t && /tmp/t tests/data`.

**Rules and traps.** Animated WebP is rejected, not reduced to a first frame. No encoding, no color management. Damaged input fails whole (no partial image). 16383/16384 pixels per axis, 64 Mi pixels. Peak memory is a few times the output size.

---

## window

**What it is.** A game window and platform entry layer with no game in it. Win32 (Windows 10 1703 or later, x64, C++17) and Linux, where an X11 backend and a native Wayland backend (over `native_window`) are chosen at run time. Sources: `window\README.md`, `window\linux\LESSONS.md`.

**Use it for.** Every program that needs a window: creation, borderless fullscreen, Per-Monitor V2 DPI, monitor choice, key/pointer/text events, cursor hide/confine/custom image, keep-awake, OpenGL and Vulkan surfaces, HDR query. Never write a new WinMain, window procedure, X11 or Wayland window code in a program.

**Entry points.**

- `sys_window.h`: the contract. `ISystemWindow` (`GetSystemWindow()`, `Create(config, &events)`, `PumpEvents()`, `State()`, `Presentation()`, `RequestQuit(code)`, `SetCursorImage`, `SetCursorShape(PointerShape)`, `SetMousePos`, `Destroy()`, `ExitCode()`), `IPresentSurface` (`SwapBuffers`, `GetDrawableSize`, `RequiredVkInstanceExtensions`, `CreateVkSurface`, `QueryDisplayHdr`), `IWindowEvents` (`OnResize`, `OnModalFrame`, `OnKeyDown/OnKeyUp`, `OnTextInput`, `OnPointer*`, `OnDpiChanged`), `WindowConfig`, `WindowState`, `Window_SetLogCallback`.
- `window_keys.h`: `WKEY_*` (the Windows virtual-key values on every platform). Compare with `WKEY_*`, never `VK_*`.
- `window_args.h`: `WindowArgs_Apply(config, argc, argv)` for `-fullscreen`, `-windowed`, `-width N`, `-height N`, `-nocenter`, `-aspectwindow`, `-aspect N:M`, `-monitor N`, `-monitorid ID`, `-clip`, `-noclip`, `-disableNC`.
- `window_layout.h` (pure rect math), `display_refresh.h`.
- Windows: `win32\win32_private.h` (`win_get_window()`, `IWin32MessageHook`), `win32\win32_args.h` (`Win32_BuildUtf8Args`), `Win32_SetActiveAppSettings(false, true, true)` for crash handlers.
- Linux: `linux\linux_private.h` (see below).

**How to integrate.** Copy the whole folder. Steps (README "Integrating into a program"):

1. Add the files to the build. Windows: this folder on the include path, `monitor_select` vendored beside it; links `user32 gdi32 shell32 shcore dwmapi dxgi`. Linux: `add_subdirectory` the folder's `CMakeLists.txt` (target `shared_window`) and put `native_window\` beside it for the Wayland backend.
2. Write a portable `AppMain(int argc, char** argv)`: fill a `WindowConfig`, call `WindowArgs_Apply`, `Window_SetLogCallback(...)`, `GetSystemWindow().Create(config, &events)`, start input, audio and the renderer, then `while (window.PumpEvents()) RunFrame();`. Shut down in reverse; `Destroy()` the window last; return `window.ExitCode()`.
3. Implement `IWindowEvents`. At least `OnResize` and `OnModalFrame` (call the same `RunFrame` as the loop so the game does not freeze while the window is dragged; guard it against re-entry).
4. One entry file per OS. Windows: `wWinMain` calls `Win32_BuildUtf8Args` then `AppMain`. Linux: plain `main` calls `AppMain`, which may call `LinuxWindow_ApplyArgs(argc, argv)` first. `tests\linux_example_main.cpp` is a complete 60-line example.
5. Windows raw input, custom cursor or `WM_DEVICECHANGE`: install an `IWin32MessageHook`.
6. Renderers. Vulkan: instance extensions from `Presentation()->RequiredVkInstanceExtensions`, surface from `CreateVkSurface`. With `vk_core` pass `Presentation()` as `VkInitInfo::surface` and the core does both. OpenGL on Windows: create the context on `win_get_window()` and present with `Presentation()->SwapBuffers()`. OpenGL on Linux: `LinuxWindow_RequestGl({...})` BEFORE `Create` (without it the window has no GL visual), then `LinuxGl_CreateContext()`, `LinuxGl_GetProcAddress` for the loader, `LinuxGl_SetSwapInterval`.
7. `examples\hello_window\` at the repository root is a complete worked example for Windows (window, log, sound, pads). `tests\linux_example_main.cpp` is the 60-line Linux one.

**Linux API (`linux\linux_private.h`, no platform headers).** `LinuxWindow_SetBackendPreference(LinuxBackend::Auto|X11|Wayland)` before `Create`, `LinuxWindow_ApplyArgs` (`-x11`, `-wayland`, last wins), `LinuxWindow_ActiveBackend()`, `LinuxWindow_RequestGl(LinuxGlRequest)`, `LinuxGl_CreateContext/MakeCurrent/GetProcAddress/SetSwapInterval/DestroyContext`, `LinuxWindow_X11Display()`, `LinuxWindow_X11Window()`, `LinuxWindow_SetIcon`, `LinuxWindow_RefreshHz()`, `LinuxWindow_RequestClientSize`, `Linux_EmergencyRestore()` (crash handlers: opens a fresh X connection and undoes a blank cursor left on the root window, the one thing that outlives the process; best effort, not async-signal-safe). The environment variable `SHARED_WINDOW_BACKEND=x11|wayland` overrides the preference. Auto picks Wayland when `WAYLAND_DISPLAY` is set and the session is not gamescope.

**Tests.**

- Master, Windows: `tests\build_and_run.bat`. `tests\window_host.cpp` links only this module and `monitor_select`, so its build proves there is no other dependency. The `input` and `focus-loss-releases` scenarios send real input with `SendInput` and report SKIP if the desktop will not take it.
- `tests\window_probe.py game <exe> <window class> [args]` runs the drag-loop check against a real program.
- Linux, from Windows through WSL (Ubuntu), or `bash tests/build_and_run_linux.sh` on a Linux box:

```
wsl.exe -d Ubuntu -- bash -lc "cd /mnt/c/path/to/this/repo/window && bash tests/build_and_run_linux.sh"
```

  It configures with CMake and Ninja, builds into `~/build/shared_window` (never beside the sources), and runs `ctest`: unit tests (backend choice, key table, UTF-8, monitor order, layout, args, header hygiene) and the `linux_window_host` scenarios once per backend. Cursor scenarios SKIP if another window takes focus; Vulkan and GL scenarios SKIP where the driver does not allow them.
- Not automated, do by hand when the code changes: drag between monitors of different scaling, resize by each edge, unplug the monitor the window is on (Windows); the hand checklist in `linux\LESSONS.md` (SteamOS Game Mode and Desktop Mode, Ubuntu GNOME, two monitors with different scaling, cursor hidden from the first frame).
- Linux build packages (Debian/Ubuntu): `build-essential cmake ninja-build pkg-config libx11-dev libgl-dev libegl-dev libwayland-dev wayland-protocols libwayland-bin libxkbcommon-dev libxfixes-dev libxtst-dev`. Without the Wayland packages CMake turns the Wayland backend off and builds X11 only.

**Rules and traps.**

- Sizes are the client area in PHYSICAL pixels. The module never multiplies by the DPI scale; `WindowState::dpiScale` is for your UI.
- `WindowConfig` is what you ask for and is never written by the window; `WindowState` is what is true now.
- The window calls your code only through `IWindowEvents` and, on Windows, `IWin32MessageHook`.
- DPI awareness is `WindowConfig::dpiAware`. Do not also declare it in a manifest unless you never want it off.
- Win32 never sends `OnPointerRelative`: use raw input through the message hook.
- On Linux keyboard, text and mouse come from the window on both backends. Use evdev (the `input` module) for gamepads only.
- On Wayland `OnResize` is the signal to rebuild a Vulkan swapchain (no out-of-date report). `SetMousePos` is a logged no-op. `lockAspect` is X11 only. `center` and the monitor number are ignored (the compositor places windows).
- Ignored on Linux: `dpiAware`, `suppressAccessibilityPrompts`, `disableNC`, `disableRoundedCorners`, `iconResourceId`.
- `nativeClassName` is the X11 `WM_CLASS` and the Wayland app id; it must match the `.desktop` file name.
- Read `linux\LESSONS.md` before touching the Linux cursor, fullscreen, work-area or Wayland configure code. It says: do not simplify a fix because it looks redundant, each one answers a failure seen on a real machine. Read the first log lines (`Display backend: ...` and the environment line) before guessing at the environment.
- Files in the same folder that come from other masters (`monitor_select.*`, `utf8conv.h`) follow their own master. `native_window\` follows its own master.
- State on 2026-12-10: the Linux backends pass their automated tests under WSLg (XWayland and Weston) and have been field-tested by hand on one SteamOS machine: Game Mode (gamescope, X11) and Desktop Mode (Plasma, native Wayland and X11 on XWayland). That run covered Wayland input (keys, repeat, text, buttons, wheel, relative motion, confinement), cursor hiding, fullscreen, OpenGL and a Vulkan surface. The results and the limits found there (no keep-awake on XWayland, no way to ask a window to close in Game Mode) are in `linux\LESSONS.md`, "Field results". Not yet run: GNOME, a second monitor, Game Mode with `-wayland`, dead keys and compose.
- `OnPointerRelative` needs `libXi` on X11 and the compositor's relative-pointer protocol on Wayland; the log says so when it is missing. On X11 the module calls `setlocale(LC_CTYPE, "")` once if the program left the locale at "C" (text input needs it).
- `window\tests\fieldtest\`, if present, is a guided field-test program packaged as a flatpak for running the hand checklist on a real machine. Read its own README.

---

## zip_reader

**What it is.** Zip reader and writer, `zip_reader.h` + `.cpp`, standard library only, MIT. Stored and Deflate, CRC-32 checked, Zip64 read. Also exports the raw DEFLATE decoder and encoder and CRC-32. Source: `zip_reader\README.md`.

**Use it for.** Reading ROM or asset zips, writing or updating zips, DEFLATE and CRC-32 for other code (`png_loader` uses it).

**Entry points.** `ZipArchive` (`open`, `openMemory`, `entries`, `find`, `findCrc`, `read`), `ZipWriter` (`open` with `Create` or `Append`, `add`, `close`), `zipAddFile`, `zipReadRom`, `zipReadRomFromMemory`, `zipInflate`, `zipDeflate`, `zipCrc32`, `zipCrc32Update`, `ZipError` and `zipErrorText`.

**How to integrate.** Add the two files.

**Tests.** `tests\build_and_run.bat [c++17|c++20]` (MSVC). Linux: `g++ -std=c++17 -Wall -Wextra -pthread -I. tests/zip_reader_tests.cpp zip_reader.cpp -o /tmp/t && /tmp/t`.

**Rules and traps.** No encryption, no methods other than Stored and Deflate. Writing Zip64 is not supported (`TooLarge`). `ZipWriter` writes nothing until `close()`. One entry can be up to 2 GB uncompressed and is read and written whole in memory. One `ZipArchive` or `ZipWriter` is not thread-safe; the free functions are.

---

## Combinations

Only combinations the modules' own docs support are listed.

**Windows game or engine.**

- `window` for the window and event loop, with `monitor_select` vendored beside it (the window module uses it for monitor choice).
- `rawinput` for keyboards and mice via an `IWin32MessageHook` (`WM_INPUT`, `WM_DEVICECHANGE`); `input` for pads (`joystick_set_window(hwnd)` before `install_joystick()`); `stick_shape` compiled with `input`. For named actions add the `input` mapper with `input_backend_native.cpp`.
- `audio` with `sys_log`; `inifile` for config, with `ini_set_log_callback` pointing at `sys_log`.
- `utf8conv` for UTF-8 to wide conversion at Win32 call sites.
- `gui` for windows, menus, text fields and settings screens over the program's own frame: with `math`, `sys_log`, `utf8conv`, and `vk_core` plus `vk_pipeline_variants` (Vulkan) or a `glgen` loader behind a `gui_gl_loader.h` (OpenGL); the `input` mapper adapter for gamepad and keyboard actions.
- Renderer: Vulkan through `vk_core` (pass `Presentation()` as `VkInitInfo::surface`; it creates the surface itself), or OpenGL on `win_get_window()` with a loader generated by `glgen`.
- Images: `png_loader` (+ `zip_reader`), `jpeg_loader`, `webp_loader`.
- 2D collision: `physics2d` with `math`, built with strict floating point.
- Textures: `texture` over the image loaders and `zip_reader`, with `texture_vk.cpp` on `vk_core` or `texture_gl.cpp` behind the program's `texture_gl_loader.h`.

**Linux game or engine.**

- `window` through its `CMakeLists.txt`, with `native_window\` beside it for Wayland. A plain `main` calls `AppMain`.
- Keyboard, text and mouse from `OnKey*`, `OnTextInput` and `OnPointer*`. Gamepads from `input` (`linux\evdev_joystick.cpp`, `linux\evdev_device.cpp`, plus `stick_shape`). Do not read keyboards and mice from evdev as well.
- Audio from `audio` with `linux\alsa_backend.cpp` and `linux\audio_3d_null.cpp`; `sys_log`, `inifile` as on Windows.
- OpenGL: `LinuxWindow_RequestGl` before `Create`, `LinuxGl_CreateContext` after, `LinuxGl_GetProcAddress` passed to `aaegl_load(getproc)` from a `glgen` loader (the glgen README says the loader works with X11/GLX and Wayland/EGL).
- Vulkan: `vk_core` through its `CMakeLists.txt` (`shared_vk_core`), with the surface from `window`'s `Presentation()`; call `VK_RequestSwapchainRecreate` from `OnResize`, which Wayland needs.

**Emulator.**

- CPU: `ref6502` for a plain 6502 (callback memory, you schedule NMIs), which has no cycle counting: extend it there if a program needs cycle timing. `m68000` for a 68000, with cycle timing (handler-table memory, `exec(cycles)` slices, `irq_line`); it needs `sys_log` unless built with `CPU_M68000_NO_LOG`. `lr35902` for a Game Boy CPU, M-cycle timed through a tick callback (callback memory); it needs `sys_log` unless built with `CPU_LR35902_NO_LOG`.
- ROM zips: `zip_reader` (`zipReadRom`, `ZipArchive`).
- Output and input: `window`, `audio`, `input`/`rawinput` as above, `sys_log`, `inifile`. AAE is the program all of these were extracted from; its tree shows the working arrangement.
- Video: Vulkan through `vk_core` with the surface from `window`. An emulator that paces itself to the emulated machine's frame rate asks for `VkPresentPref::LowLatency` and runs its limiter only while `VK_NeedsFrameLimiter(ctx)` is true (MAILBOX or IMMEDIATE); with FIFO (the default, or LowLatency's fallback) the display paces it and it runs no limiter.

**Steam release.** `steam` with the null driver until its real backend exists. Call `stm::Init` before the renderer is created (`vk_core`'s `VK_Init` or the OpenGL context), `stm::Pump` once per frame beside `PumpEvents`, and pause from the overlay callback. Keyboard and mouse from `window` events, pads from `input`; not `rawinput` (GPL). Saves through Steam Auto-Cloud.

**Wayland-only window (no `window` module).** `native_window::core` plus `native_window::egl`, as `native_window\INTEGRATION.md` describes for AAE and emulator adapters. Prefer `window`.

**Settings with layers.** `layered_settings` for device-over-game lookups (used for `input_devices.ini` in AAE) next to `inifile` for the main config file. Keep them on different files.

---

## Changing a module

1. Change the master in this folder. Never start in a program's vendored copy.
2. Run that module's tests (below). A fix without a test run is not done.
3. If the module has other modules it depends on or that depend on it, run theirs too (for example `zip_reader` changes also need `png_loader` tests; `monitor_select` changes need the `window` host build; `sys_log` changes affect `audio`; a change to `window`'s `sys_window.h` needs the `vk_core` tests).
4. Copy the changed files byte-for-byte to every program that vendors them. Check with `fc /b` (Windows) or `cmp`.
5. Build and test each program that received the copy.
6. Note the change where the module's README records known copies (`audio\README.md` "Known differences", `native_window\MASTER.md`, `zip_reader\README.md`).

Where the tests run:

| Module | Windows (MSVC) | Linux |
|---|---|---|
| `audio` | `tests\build_voice_mixer.bat`, `tests\build_mixer_decode.bat <ogg> <mp3>`; other scripts need path edits | none documented |
| `arm7tdmi` | `tests\fetch_sst.ps1` once, then `tests\build_and_run.bat` | `sh tests/fetch_sst.sh`, then build `tests/sst_runner.cpp` with `arm7tdmi.cpp` |
| `arm946e` | `..\arm7tdmi\tests\fetch_sst.ps1` once, then `tests\build_and_run.bat` | build `tests/arm946e_tests.cpp` and `tests/sst_runner.cpp` with `arm946e.cpp` |
| `frame_limiter` | `tests\build_and_run.bat` | `g++ -std=c++17 -Wall -Wextra -pthread -I. tests/frame_limiter_tests.cpp frame_limiter.cpp -o /tmp/t && /tmp/t` |
| `gb_psg` | `tests\build_and_run.bat` (also runs the GB sound ROMs through the author's Game Boy emulator when `GB_EMULATOR_DIR` names its folder) | none documented |
| `glgen` | `tests\check_aae.bat <AAE repo>` | none documented |
| `gui` | `tests\build_and_run.bat` (optional `c++20`, `noproof`) | `wsl.exe -d Ubuntu -- bash -lc "cd /mnt/c/path/to/this/repo/gui && bash tests/build_and_run_linux.sh"` (optional `noproof`) |
| `inifile` | `tests\build_and_run.bat` | `g++ -std=c++17 -Wall -Wextra -I. tests/inifile_tests.cpp iniFile.cpp -o /tmp/t && /tmp/t` |
| `input` | `tests\build_and_run.bat`, `tests\build_mapper_tests.bat` | `wsl -e sh /mnt/c/path/to/this/repo/input/tests/build_and_run_linux.sh` (Git Bash: `MSYS_NO_PATHCONV=1`) |
| `jpeg_loader` | `tests\build_and_run.bat` | `g++ ... tests/jpeg_loader_tests.cpp jpeg_loader.cpp ... && /tmp/t tests/data` |
| `layered_settings` | `tests\build.bat` | none documented |
| `lr35902` | `tests\build_and_run.bat` | `sh tests/build_and_run_linux.sh` |
| `m68000` | `tests\build_and_run.bat` | `sh tests/build_and_run_linux.sh` |
| `math` | `tests\build_and_run.bat` | `g++ -std=c++17 -Wall -Wextra -I. tests/math_tests.cpp -o /tmp/t && /tmp/t` |
| `monitor_select` | `test\build.bat` (manual list tool) | not applicable |
| `native_window` | not applicable | in WSL: `cmake -S /mnt/c/path/to/this/repo/native_window -B ~/build/native_window -G Ninja -DBUILD_TESTING=ON -DNATIVE_WINDOW_BUILD_EGL=ON`, build, `ctest --test-dir ~/build/native_window` (build under `~`, never under `/mnt/c`) |
| `physics2d` | `tests\build_and_run.bat` (needs the `math` folder beside it) | `sh tests/build_and_run_linux.sh` |
| `png_loader` | `tests\build_and_run.bat` | `g++ ... -I../zip_reader tests/png_loader_tests.cpp png_loader.cpp ../zip_reader/zip_reader.cpp ...` |
| `rawinput` | `tests\build_and_run.bat` | not applicable |
| `ref6502` | `build_klaus.bat` | none documented |
| `sprite_anim` | `tests\build_and_run.bat` (needs `math`, `gui\third_party` and `sys_log` beside it) | `sh tests/build_and_run_linux.sh` |
| `steam` | `tests\build_and_run.bat` | `sh tests/build_and_run_linux.sh` |
| `stick_shape` | `test\build.bat` | none documented |
| `sys_log` | `tests\build_and_run.bat` | `g++ -std=c++17 -Wall -Wextra -pthread -I. tests/sys_log_tests.cpp sys_log.cpp ...` |
| `texture` | `tests\build_and_run.bat` (needs the loader modules, `zip_reader`, `sys_log`, `vk_core`, `window` and `glgen` beside it) | `sh tests/build_and_run_linux.sh` |
| `utf8conv` | `tests\build_and_run.bat` | `g++ -std=c++17 -Wall -Wextra -Wconversion -I. tests/utf8conv_tests.cpp ...` |
| `vk_core` | `tests\build_and_run.bat` (optional `novalidation`) | `wsl.exe -d Ubuntu -- bash -lc "cd /mnt/c/path/to/this/repo/vk_core && bash tests/build_and_run_linux.sh"` |
| `vk_pipeline_variants` | `tests\build_and_run.bat` (needs the `vk_core` folder beside it) | none documented |
| `webp_loader` | `tests\build_and_run.bat` | `g++ ... tests/webp_loader_tests.cpp webp_loader.cpp ... && /tmp/t tests/data` |
| `window` | `tests\build_and_run.bat` | `wsl.exe -d Ubuntu -- bash -lc "cd /mnt/c/path/to/this/repo/window && bash tests/build_and_run_linux.sh"` |
| `zip_reader` | `tests\build_and_run.bat` | `g++ ... tests/zip_reader_tests.cpp zip_reader.cpp ...` |

The full Linux g++ lines are in each module's section above. The `.bat` files take an optional `c++17` or `c++20` argument unless noted.

---

## Adding a module

Every module in this repository follows the same shape, so that a person or an agent can find and use it from the table alone. A new module needs all of these:

1. A folder at the repository root named after the module, lower case with underscores.
2. A `README.md` in that folder: what it is, the entry points, how to integrate it (files to compile, include paths, link libraries), how to run the tests, and the rules and traps.
3. Tests that run from a script in the folder (`tests\build_and_run.bat` for MSVC; a `g++` line or shell script for Linux when the module is portable).
4. A licence line at the top of each source file (`// SPDX-License-Identifier: MIT` or the copyright line the other modules use). A file from another author keeps that author's notice and gets a row in `THIRD_PARTY.md`.
5. A row in the table "Before you write new code, check here" in this file, a section for the module below it, and a row in the test table under "Changing a module".
6. A line in `llms.txt` and a row in the module table of the root `README.md`.
7. No absolute paths from the author's machine in the code, the README or the scripts.

`python tools/check_index.py` checks items 2, 5 and 6 for every module folder and fails if one is missing. CI runs it on every push.
