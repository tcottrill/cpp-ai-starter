# png_loader

A PNG decoder and encoder for C++17 programs. Two files (`png_loader.h`,
`png_loader.cpp`). It uses the DEFLATE decoder/encoder and CRC-32 of the shared
`zip_reader` library, so that library is a required dependency.

## What it supports

* **Decoding** to 8-bit pixels, tightly packed, top row first, straight alpha.
  Source types: grayscale (1, 2, 4, 8, 16 bit), RGB (8, 16), palette (1, 2, 4,
  8), gray+alpha (8, 16), RGBA (8, 16); `tRNS` transparency for palette, gray
  and RGB (colors keyed to alpha); Adam7 interlacing; several `IDAT` chunks.
  16-bit samples are reduced to 8 bits by keeping the high byte. Chunk CRCs and
  the zlib Adler-32 are checked.
* `source_channels` describes the expanded source, including palette colors and
  `tRNS` transparency (a palette with `tRNS` is 4, a gray image with a `tRNS`
  key is 2).
* `desired_channels` converts to 1 (gray), 2 (gray+alpha), 3 (RGB) or 4 (RGBA);
  0 keeps the source's. Added alpha is opaque (255); color to gray is a
  luminance mix (77/150/29 over 256).
* **Encoding** 8-bit gray, gray+alpha, RGB or RGBA to a file or to memory, with
  an optional row stride and a bottom-up flag for OpenGL framebuffer readback.
  The file is written only after the whole image is encoded; if writing fails
  the partial file is removed.

## What it does not support

* Writing 16-bit, palette or interlaced PNGs. Output is always 8 bits per
  channel, and decoding never returns 16-bit data.
* Color management: ancillary chunks other than `tRNS` (`gAMA`, `iCCP`, `sRGB`,
  `tEXt`, ...) are skipped; an unknown critical chunk is an error.
* Images wider or taller than 32768 pixels, and inputs or outputs over 256 MiB
  (refused with a failure reason).

## API

```cpp
namespace png_loader {
enum Channels { keep_channels = 0, gray = 1, gray_alpha = 2, rgb = 3, rgba = 4 };

unsigned char* load(const char* filename, int* w, int* h, int* source_channels, int desired_channels = keep_channels) noexcept;
unsigned char* load(const std::filesystem::path&, ...same...) noexcept;     // wide-character open on Windows
unsigned char* load_from_file(std::FILE*, ...same...) noexcept;
unsigned char* load_from_memory(const unsigned char* data, int length, ...same...) noexcept;

bool write_png(const std::filesystem::path&, int width, int height, int channels,
               const void* pixels, std::size_t stride_bytes = 0, bool bottom_up = false) noexcept;
bool write_png_to_memory(std::vector<unsigned char>& out, int width, int height, int channels,
                         const void* pixels, std::size_t stride_bytes = 0, bool bottom_up = false) noexcept;

void image_free(void* pixels) noexcept;
const char* failure_reason() noexcept;           // text of the last failure on this thread, or null
void set_flip_vertically_on_load(int flip) noexcept;
}
```

The output pointers (`w`, `h`, `source_channels`) are optional and set only on
success. On failure the result is null and `failure_reason()` says why. A zero
`stride_bytes` means tightly packed rows. Free results with `image_free`.

## Limits

32768 pixels per side; 256 MiB of input and of decoded output.

## Thread safety

`failure_reason()` is thread-local. `set_flip_vertically_on_load` is
process-wide (like stb_image's flag): it applies to every later load on every
thread, and each load reads it once. Writing is never affected by it. The
loaders keep no other shared state.

## Dependencies

`zip_reader.h` and `zip_reader.cpp` (from `shared\zip_reader`),
plus the standard library. Compile both `.cpp` files and add the zip_reader
folder to the include path.

## License

MIT (`SPDX-License-Identifier: MIT`).

## Tests

`tests\build_and_run.bat [c++17|c++20]` builds `tests\build\png_loader_tests.exe`
with MSVC (`/W4`; it compiles `..\..\zip_reader\zip_reader.cpp` too) and runs it;
the exit code is nonzero if any check fails. On Linux:
`g++ -std=c++17 -Wall -Wextra -pthread -I. -I../zip_reader tests/png_loader_tests.cpp png_loader.cpp ../zip_reader/zip_reader.cpp -o /tmp/t && /tmp/t`.

Besides round trips through the library's own encoder, the tests decode five
small PNGs written by an independent encoder (Python's `zlib` and `struct`:
RGBA with Sub/Paeth filters, palette with `tRNS`, 16-bit gray, 1-bit gray, Adam7
RGB with two `IDAT` chunks) and check the pixels against the values that went in.

## Vendoring

Programs vendor byte-identical copies of `png_loader.h` and `png_loader.cpp` (and
`zip_reader.*`) and keep them in sync with this master in
`shared\png_loader`. Change the master, run its tests, then copy.
AAE vendors them as `aae/system/graphics/png_loader.*` and
`aae/system/util/zip_reader.*`.
