# webp_loader

A WebP decoder for C++17 programs (decode only). Two files (`webp_loader.h`,
`webp_loader.cpp`), standard library only.

## What it supports

* Still WebP images: lossy (VP8), lossless (VP8L), and lossy with an `ALPH`
  alpha chunk (raw or lossless-compressed, with any of the alpha filters), in
  simple or extended (`VP8X`) containers. Unknown chunks (`ICCP`, `EXIF`,
  `XMP `, ...) are skipped.
* Pixels are bit-exact with libwebp's default decode, fancy chroma upsampling
  included: the tests compare against Pillow's decode byte for byte.
* Output is 8-bit pixels, tightly packed, top row first by default, straight
  (not premultiplied) alpha. `source_channels` is 3 or 4. `desired_channels`
  of 1, 2, 3 or 4 converts; 0 keeps the source's. Added alpha is opaque; color
  to gray is a luminance mix (77/150/29 over 256).
* `info*()` reads the size and channel count from the headers without decoding
  pixels. For lossless images it reports the header's alpha hint; a full load
  also reports 4 when the decoded image has transparent pixels despite the hint.
* Inputs libwebp also accepts: a missing pad byte after an odd-sized final
  chunk, bytes after the RIFF container, a stray `ALPH` chunk before a lossless
  image (ignored), extra bytes after raw alpha data.

## What it does not support

* Encoding.
* Animated WebP (`ANIM`/`ANMF` chunks or the `VP8X` animation flag) is rejected,
  not reduced to its first frame.
* Color management (`ICCP` is skipped) and EXIF orientation are not applied.
* Damaged input fails as a whole: there is no partial image for a truncated
  file.

## API

```cpp
namespace webp_loader {
enum Channels { keep_channels = 0, gray = 1, gray_alpha = 2, rgb = 3, rgba = 4 };

unsigned char* load(const char* filename, int* w, int* h, int* source_channels, int desired_channels = keep_channels) noexcept;
unsigned char* load(const std::filesystem::path&, ...same...) noexcept;   // use this one for Unicode names
unsigned char* load_from_file(std::FILE*, ...same...) noexcept;           // binary mode; starts at the current position
unsigned char* load_from_memory(const unsigned char* data, int length, ...same...) noexcept;

bool info(const char* filename, int* w, int* h, int* source_channels) noexcept;
bool info(const std::filesystem::path&, ...) noexcept;
bool info_from_file(std::FILE*, ...) noexcept;     // restores the position; needs a seekable stream
bool info_from_memory(const unsigned char* data, int length, ...) noexcept;

void image_free(void* pixels) noexcept;
const char* failure_reason() noexcept;             // null after a successful load or info call
void set_flip_vertically_on_load(int flip) noexcept;
}
```

Output pointers are optional and written only on success. The `const char*`
overloads convert the name with the platform's narrow encoding (the ANSI code
page on Windows). `load_from_file` reads exactly one RIFF container and leaves
the stream just after it on success. All functions are `noexcept`: errors,
including out-of-memory, come back as a null pointer or `false` with a reason.

## Limits

The RIFF container (encoded input) is at most 256 MiB, and the image at most
64 Mi pixels (256 MiB as RGBA); lossless prefix tables are capped at 256 MiB.
The formats themselves cap the size at 16383 (lossy) or 16384 (lossless)
pixels per axis. Decoding works on a full RGBA image of 32-bit words plus, for
lossy files, the YUV planes, so peak memory is a few times the output size.

## Thread safety

The error state (`failure_reason()`) is thread-local. `set_flip_vertically_on_load`
is process-wide; each load reads the setting once before decoding. Decoding
itself keeps no shared state.

## Dependencies

Standard library only.

## License

MIT (`SPDX-License-Identifier: MIT`).

## Tests

`tests\build_and_run.bat [c++17|c++20]` builds `tests\build\webp_loader_tests.exe`
with MSVC (`/W4`) and runs it against `tests\data`; the exit code is nonzero if
any check fails. On Linux:
`g++ -std=c++17 -Wall -Wextra -pthread -I. tests/webp_loader_tests.cpp webp_loader.cpp -o /tmp/t && /tmp/t tests/data`.

The decoder has no encoder to round-trip with, so the tests use 13 small WebP
files written by Pillow (libwebp) with `tests\make_test_data.py` (lossy at
several qualities and sizes down to 1x1, lossy with alpha, lossless with and
without alpha, 2-, 11- and 200-color palettes, near-lossless) and Pillow's
decode of each as reference pixels. They check exact agreement with those
pixels through every entry point, sizes and channels, channel conversions,
flip-on-load, stream positions, failure behavior for bad input and every
truncation of every file, hand-built unusual containers, 20,000 randomly
damaged files and concurrent decoding. To regenerate the data, run
`python tests\make_test_data.py` (needs Pillow with WebP support; the files in
`tests\data` came from Pillow 12.2.0).

## Vendoring

Programs vendor byte-identical copies of `webp_loader.h` and `webp_loader.cpp`
and keep them in sync with this master in `shared\webp_loader`.
Change the master, run its tests, then copy.
