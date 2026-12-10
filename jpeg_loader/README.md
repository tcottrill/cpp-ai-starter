# jpeg_loader

A JPEG decoder for C++17 programs (decode only). Two files (`jpeg_loader.h`,
`jpeg_loader.cpp`), standard library only.

## What it supports

* Baseline, extended sequential and progressive Huffman JPEGs, 8-bit, with 1, 3
  or 4 components. 4-component files are treated as CMYK or YCCK according to the
  Adobe APP14 marker.
* Output is 8-bit pixels, tightly packed, top row first by default.
  `source_channels` is 1 for grayscale and 3 for color (CMYK included),
  whatever channel count was requested. `desired_channels` of 1, 2, 3 or 4
  converts; added alpha is opaque.
* `info*()` reads the size and channel count without decoding pixels.
* Robustness: if the headers were complete, truncated or damaged entropy data
  still returns an image (blocks that were never decoded are mid-gray;
  progressive files show what was decoded so far).

## What it does not support

* Encoding. Arithmetic coding, lossless and hierarchical modes are rejected.
* EXIF orientation is not applied.

## API

```cpp
namespace jpeg_loader {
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
overloads use the platform's narrow `fopen` (the ANSI code page on Windows).
`load_from_file` leaves the stream after EOI on success; if the data has no EOI,
it is left where decoding stopped. A non-seekable stream works but is read byte
by byte.

## Limits

At most 32768 pixels per axis; at most 256 MiB of decoded output and 256 MiB of
working planes (progressive files need three times the sample bytes); a
sequential frame may scan each component once, and a progressive frame may
visit at most 64 times its block count over all scans.

## Thread safety

The error state (`failure_reason()`) is thread-local. `set_flip_vertically_on_load`
is process-wide; each load reads the setting once before decoding. Decoding
itself keeps no shared state.

## Dependencies

Standard library only.

## License

MIT (`SPDX-License-Identifier: MIT`).

## Tests

`tests\build_and_run.bat [c++17|c++20]` builds `tests\build\jpeg_loader_tests.exe`
with MSVC (`/W4`) and runs it against `tests\data`; the exit code is nonzero if
any check fails. On Linux:
`g++ -std=c++17 -Wall -Wextra -pthread -I. tests/jpeg_loader_tests.cpp jpeg_loader.cpp -o /tmp/t && /tmp/t tests/data`.

The decoder has no encoder to round-trip with, so the tests use six small real
JPEGs (made with Pillow by the owner's `make_jpgs.py`: 4:4:4 baseline and
progressive versions of one picture, 4:2:0 with restart markers, two grayscale
files, one CMYK) and Pillow's decode of two of them as reference pixels. They
check sizes and channels, channel conversions, flip-on-load, Unicode paths,
failure behavior, truncation and agreement with the reference to within a few
levels.

The owner's full comparison against `stb_image`, the API contract checks, the
fuzz runs and the timing tests live in AAE's `tools\jpeg_tests` and are not part
of this folder.

## Vendoring

Programs vendor byte-identical copies of `jpeg_loader.h` and `jpeg_loader.cpp` and
keep them in sync with this master in `shared\jpeg_loader`. Change
the master, run its tests, then copy. AAE vendors them as
`aae/system/graphics/jpeg_loader.*`.
