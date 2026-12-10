# audio

AAE's audio system, copied out whole for use in other programs.
Source: `aae/system/audio/` in the AAE repository (2026-12-08: commit `387ffe4`,
the WASAPI backend, plus the uncommitted OGG/MP3 switch described below;
2026-12-10: commit `2148f0b`, WASAPI sends 32-bit float to the device).
Apart from the licence line in each file header, every source file AAE also has
matches AAE's. License: MIT (see the file headers and the LICENSE file at the
root); the two decoders carry their own terms, below.

## What is in it

Portable (no operating system calls):

* `audio_backend.h` - the `IAudioBackend` interface the mixer talks to
* `mixer.cpp/.h` - the mixer: samples, streams, volumes, groups
* `voice_mixer.cpp/.h` - software mixing of voices into one PCM stream, for
  backends that cannot mix voices themselves
* `software_voice_backend.h` - the per-voice half of `IAudioBackend` on top of
  `voice_mixer`, shared by the WASAPI and Linux backends
* `mono_stereo_width.h`, `sample_fold.h`, `mixer_groups.h`, `output_tone.h`
* `wav_writer.cpp/.h`, `async_wav_capture.h`, `emptywav.h`, `error_wav.h`

Windows only:

* `xaudio2_backend.cpp/.h` - XAudio2 implementation of `IAudioBackend`, and
  the factory that picks the Windows backend
* `wasapi_backend.cpp/.h` - WASAPI shared-mode implementation (32-bit float
  stream; the WAV capture stays 16-bit stereo)
* `windows_audio_output.h` - output policy, surround upmix and stereo capture
  fold used by both Windows backends
* `audio_3d.cpp/.h` - X3DAudio positioning

Linux only:

* `linux/alsa_backend.cpp/.h` - ALSA and PipeWire implementation
* `linux/audio_3d_null.cpp` - stand-in for `audio_3d.cpp`

Optional decoders (not in AAE's copy, AAE loads WAV only):

* `stb_vorbis.h`, `stb_vorbis.c` - OGG Vorbis, v1.11, public domain / MIT
* `minimp3.h`, `minimp3_ex.h` - MP3, CC0

The layout is AAE's own: the Windows files sit in the root, the Linux files in
`linux/`. It was kept as is so the copy stays byte-identical.

It needs `sys_log.h` (see `shared\sys_log`) and nothing else.

## Choosing the Windows backend

Both Windows backends are compiled in. Call `audio_backend_select("wasapi")` or
`audio_backend_select("xaudio2")` before `mixer_init`; XAudio2 is the default.
WASAPI has only been run on Windows 11.

## OGG and MP3

`mixer.cpp` turns each format on by itself when its decoder header is on the
include path (`__has_include`). So:

* To load OGG: vendor `stb_vorbis.h` and add `stb_vorbis.c` to the build.
* To load MP3: vendor `minimp3.h` and `minimp3_ex.h` (header only; `mixer.cpp`
  compiles the implementation).
* To leave one out although its files are present, define `AUDIO_NO_OGG` or
  `AUDIO_NO_MP3` for `mixer.cpp`.
* A program that does not vendor the decoder files gets WAV only, with the
  same `mixer.cpp`. This is how AAE builds.

Loading goes through the normal sample loaders (`load_sample`,
`load_sample_from_buffer`); the format is detected from the data, not the
file name. The whole file is decoded to 16-bit PCM in memory, so this is for
sound effects and short music, not streaming.

Fixed on 2026-12-08: a stereo OGG was decoded only to its halfway point.

## Known differences in other programs' copies (as of 2026-12-06)

Pet-GPT (`petemu/sys_audio/`) and Yamfe (`Window/sys_audio/`) carry older
copies of this code. Their two additions are in this master:
`IAudioBackend::FlushStream()` (XAudio2 and Linux backends) and the virtual
destructor on `InPlaceFloatXAPO`.

Still different: their `mixer.cpp` calls `FlushStream()` from a stream-reset
function this master's mixer does not have, and differs from this one in about
50 to 90 other lines that have not been compared in detail. This master is
newer than theirs in `mixer.cpp`, `voice_mixer.*`, `xaudio2_backend.*` and
`linux/alsa_backend.cpp` (voice pan, cubic voice resampling, audio-thread
fixes, WASAPI, shared Windows output code). Compare before replacing their
copies.

A program taking this version must add `wasapi_backend.cpp` and
`voice_mixer.cpp` to its Windows build; `xaudio2_backend.cpp` now needs both.

## Tests

`tests/build_*.bat` build and run the small unit tests (`microtest.h`).

* `build_voice_mixer.bat` and `build_mixer_decode.bat` run from this folder as
  they are. The decode test takes two files:
  `build_mixer_decode.bat <file.ogg> <file.mp3>`. No test audio is kept here.
* The other scripts were written to run from AAE's tree (`..\util\sys_log.cpp`);
  their paths need adjusting here.

## Vendoring rule

Programs vendor byte-identical copies and keep them in sync with this master.
Change the master, run its tests, then copy.
