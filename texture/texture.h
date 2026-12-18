// SPDX-License-Identifier: MIT
// texture.h: image files to RGBA8 pixels, the options a texture is made with,
// and a list of the textures that are alive. No graphics API in this file.
//
// The GPU side is one class per API, each in its own file pair:
//   texture_gl.h   tex::TextureGL   OpenGL 4.5
//   texture_vk.h   tex::TextureVK   Vulkan, through vk_core
// Both take the same tex::Options and give the same result for the same file,
// including which way up the picture is (see "Rows" below).
//
// Reading:
//   tex::Image image;
//   std::string why;
//   if (!tex::ReadImage("art/ship.png", image, &why)) ...            // a file
//   if (!tex::ReadImageFromZip("art.zip", "ship.png", image, &why)) ... // a zip entry
//   if (!tex::DecodeImage(bytes, byteCount, image, &why)) ...        // a file image in memory
//
// PNG, JPEG and WebP are recognised from the first bytes of the data, never
// from the file name. The result is always 8-bit RGBA with straight alpha,
// tightly packed.
//
// Rows. Image::rgba holds the top row of the picture first. Both texture
// classes upload the rows in that order, so on both APIs the first row is at
// v = 0: a quad with v = 0 at its top edge shows the picture upright in a
// Y-down space (Vulkan NDC, or an OpenGL projection made with
// ortho(0, w, h, 0)). Options::flipRows reverses the rows before the upload,
// which puts the picture's bottom row at v = 0 (the older OpenGL habit).
//
// Colour. ColorSpace::SRGB (the default) is for pictures: the GPU converts
// the texels to linear light when it samples them. ColorSpace::Linear is for
// data (normal maps, masks, lookup tables): no conversion.
//
// Alpha. Pictures come out of the decoders with straight alpha: a transparent
// texel still has a colour. A linear filter and the mip chain blend that
// colour into the texels beside it, which shows as a dark or light fringe
// round a sprite. Options::premultiply multiplies each colour by its alpha
// before the upload (and so before the mips are made), which removes the
// fringe. A premultiplied texture is drawn with the blend factors
// ONE, ONE_MINUS_SRC_ALPHA, not SRC_ALPHA, ONE_MINUS_SRC_ALPHA. For
// ColorSpace::SRGB the multiply is done in linear light and the result stored
// as sRGB again, so it is right after the GPU's conversion; for
// ColorSpace::Linear the bytes are multiplied as they are.
//
// One thread: the inventory and the two texture classes are for the thread
// that owns the graphics context. ReadImage, ReadImageFromZip and DecodeImage
// touch no shared state and may run on any thread.
//
// Plain C++17. Needs png_loader, zip_reader and, unless switched off,
// jpeg_loader and webp_loader. Define TEXTURE_NO_JPEG or TEXTURE_NO_WEBP for
// texture.cpp to build without one. Logs through sys_log.

#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace tex {

// ----------------------------------------------------------------------------
// Options a texture is created with
// ----------------------------------------------------------------------------

enum class ColorSpace { SRGB, Linear };
enum class Filter { Nearest, Linear };     // also picks how mip levels are blended
enum class Wrap { Clamp, Repeat };

struct Options {
    ColorSpace colorSpace = ColorSpace::SRGB;
    Filter     filter = Filter::Linear;
    Wrap       wrap = Wrap::Clamp;
    bool       mips = true;        // a full mip chain; false = one level
    bool       flipRows = false;   // bottom row of the picture at v = 0
    bool       premultiply = false; // colour times alpha before the upload (see "Alpha")
};

// Options for pixel art: nearest filter, one level, clamp, sRGB.
inline Options PixelArt()
{
    Options o;
    o.filter = Filter::Nearest;
    o.mips = false;
    return o;
}

// ----------------------------------------------------------------------------
// Pixels
// ----------------------------------------------------------------------------

struct Image {
    int width = 0;
    int height = 0;
    int sourceChannels = 0;            // what the file held: 1 gray, 2 gray+alpha, 3 RGB, 4 RGBA
    std::vector<uint8_t> rgba;         // width * height * 4 bytes, top row first

    bool empty() const { return rgba.empty(); }
};

enum class FileFormat { Unknown, Png, Jpeg, Webp };

// The format the leading bytes announce. Unknown for anything else, including
// fewer than 12 bytes.
FileFormat DetectFormat(const uint8_t* data, size_t size);
const char* FileFormatName(FileFormat format);

// Each returns false and leaves `out` empty on failure; *reason (optional) then
// says why in one sentence. Nothing is logged: the caller decides.
// Limits: 256 MiB of file data; the decoders' own limits on picture size.
bool DecodeImage(const uint8_t* data, size_t size, Image& out, std::string* reason = nullptr);
bool ReadImage(const std::filesystem::path& file, Image& out, std::string* reason = nullptr);
// `entry` is matched the way zip_reader matches names: case-insensitive, either
// slash, and a bare file name finds the entry in any folder.
bool ReadImageFromZip(const std::filesystem::path& zipFile, std::string_view entry, Image& out,
                      std::string* reason = nullptr);

// Reverses the order of the rows in place.
void FlipRows(uint8_t* rgba, int width, int height);
inline void FlipRows(Image& image) { FlipRows(image.rgba.data(), image.width, image.height); }

// Multiplies every colour by its alpha, in place; alpha is unchanged. Rounded
// to the nearest value. With ColorSpace::SRGB the colours are taken as sRGB
// and multiplied in linear light; with ColorSpace::Linear as plain numbers.
// Doing it twice multiplies twice: do not use it on pixels that are
// premultiplied already.
void PremultiplyAlpha(uint8_t* rgba, int width, int height, ColorSpace colorSpace);

// Levels in a full mip chain: 1 for 1x1, 2 for 2x2, 11 for 1024x600. 0 for a
// size that is not positive.
uint32_t MipLevelCount(int width, int height);

// ----------------------------------------------------------------------------
// Inventory: every TextureGL and TextureVK that is alive, for a debug screen
// or a leak check at shutdown. Owner thread only.
// ----------------------------------------------------------------------------

enum class Api { OpenGL, Vulkan };

struct InventoryEntry {
    uint64_t    serial = 0;      // unique per texture made, never reused
    std::string name;            // the file, "zip|entry", or the name the caller gave
    int         width = 0;
    int         height = 0;
    uint32_t    mipLevels = 0;
    Api         api = Api::OpenGL;
    size_t      bytes = 0;       // estimate: 4 bytes a texel, every level
};

std::vector<InventoryEntry> Inventory();     // oldest first
int    LiveCount();
size_t EstimatedBytes();                     // sum of the entries
// How many live textures carry this name: 2 or more means the same file was
// loaded more than once. Names are compared exactly.
int    LiveCountNamed(std::string_view name);
// Writes one LOG_INFO line per live texture and a total.
void   LogInventory();

// Used by the texture classes; a program does not call these.
namespace detail {
uint64_t InventoryAdd(std::string_view name, int width, int height, uint32_t mipLevels, Api api);
void     InventoryRemove(uint64_t serial);
// What every upload path does to the pixels first: premultiply, then flipRows.
void     PrepareForUpload(uint8_t* rgba, int width, int height, const Options& options);
// Decodes what `source` names and prepares it for upload. Logs the failure.
bool     ReadForUpload(const std::filesystem::path& file, const Options& options, Image& out, const char* who);
bool     ReadForUploadFromZip(const std::filesystem::path& zipFile, std::string_view entry, const Options& options,
                              Image& out, std::string& name, const char* who);
bool     DecodeForUpload(const uint8_t* data, size_t size, const Options& options, std::string_view name,
                         Image& out, const char* who);
// True when width, height and byteCount describe one RGBA8 picture.
bool     PixelsValid(const uint8_t* rgba, int width, int height, size_t byteCount);
std::string PathText(const std::filesystem::path& p);   // UTF-8
} // namespace detail

} // namespace tex
