// SPDX-License-Identifier: MIT
#ifndef WEBP_LOADER_H
#define WEBP_LOADER_H

#include <cstdio>
#include <filesystem>

namespace webp_loader {

using byte = unsigned char;
enum Channels { keep_channels = 0, gray = 1, gray_alpha = 2, rgb = 3, rgba = 4 };

// C++17. Decodes a single VP8 or VP8L still image, including straight alpha.
// Pixels are tightly packed, top row first. Source channels are RGB or RGBA.
// Optional output parameters are written only on success. Release with image_free.
byte *load(const char *filename, int *width, int *height, int *source_channels,
           int desired_channels = keep_channels) noexcept;
byte *load(const std::filesystem::path &filename, int *width, int *height, int *source_channels,
           int desired_channels = keep_channels) noexcept;
// Reads one RIFF container starting at the current stream position.
byte *load_from_file(std::FILE *file, int *width, int *height, int *source_channels,
                     int desired_channels = keep_channels) noexcept;
byte *load_from_memory(const byte *data, int length, int *width, int *height, int *source_channels,
                       int desired_channels = keep_channels) noexcept;

// Read container and image headers without expanding pixels. Stream info requires
// a seekable file and restores its position. Animated containers are rejected.
// VP8L info reports the header's alpha hint. Load also detects actual alpha.
// Encoded input and RGBA image size are each limited to 256 MiB.
bool info(const char *filename, int *width, int *height, int *source_channels) noexcept;
bool info(const std::filesystem::path &filename, int *width, int *height, int *source_channels) noexcept;
bool info_from_file(std::FILE *file, int *width, int *height, int *source_channels) noexcept;
bool info_from_memory(const byte *data, int length, int *width, int *height, int *source_channels) noexcept;

void image_free(void *pixels) noexcept;
const char *failure_reason() noexcept;               // Thread-local. Null after success.
void set_flip_vertically_on_load(int flip) noexcept; // Process-wide.
} // namespace webp_loader
#endif
