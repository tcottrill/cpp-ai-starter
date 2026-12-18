// SPDX-License-Identifier: MIT
// texture.cpp: file decoding and the inventory. See texture.h.

#include "texture.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstring>
#include <fstream>
#include <new>

#include "png_loader.h"
#include "zip_reader.h"
#ifndef TEXTURE_NO_JPEG
#include "jpeg_loader.h"
#endif
#ifndef TEXTURE_NO_WEBP
#include "webp_loader.h"
#endif
#include "sys_log.h"

namespace tex {

namespace {

const size_t kMaxFileBytes = 256u * 1024u * 1024u;

void SetReason(std::string* reason, const std::string& text)
{
    if (reason)
        *reason = text;
}

bool Fail(Image& out, std::string* reason, const std::string& text)
{
    out = Image();
    SetReason(reason, text);
    return false;
}

// Takes the pixels a decoder returned (or null) and the decoder's own reason.
template <typename FreeFn>
bool Adopt(unsigned char* pixels, int w, int h, int channels, const char* why, FreeFn freeFn,
           const char* formatName, Image& out, std::string* reason)
{
    if (!pixels) {
        std::string text = std::string(formatName) + ": ";
        text += (why && *why) ? why : "could not decode the data";
        return Fail(out, reason, text);
    }
    if (w <= 0 || h <= 0) {
        freeFn(pixels);
        return Fail(out, reason, std::string(formatName) + ": the picture has no pixels");
    }
    const size_t bytes = (size_t)w * (size_t)h * 4u;
    try {
        out.rgba.assign(pixels, pixels + bytes);
    } catch (const std::bad_alloc&) {
        freeFn(pixels);
        return Fail(out, reason, "out of memory");
    }
    freeFn(pixels);
    out.width = w;
    out.height = h;
    out.sourceChannels = channels;
    SetReason(reason, std::string());
    return true;
}

bool ReadWholeFile(const std::filesystem::path& file, std::vector<uint8_t>& bytes, std::string& why)
{
    bytes.clear();
    std::ifstream in(file, std::ios::binary | std::ios::ate);
    if (!in) {
        why = "cannot open the file";
        return false;
    }
    const std::streamoff size = in.tellg();
    if (size <= 0) {
        why = "the file is empty";
        return false;
    }
    if ((unsigned long long)size > kMaxFileBytes) {
        why = "the file is larger than 256 MiB";
        return false;
    }
    try {
        bytes.resize((size_t)size);
    } catch (const std::bad_alloc&) {
        why = "out of memory";
        return false;
    }
    in.seekg(0);
    in.read(reinterpret_cast<char*>(bytes.data()), size);
    if (in.gcount() != size) {
        bytes.clear();
        why = "the file could not be read to its end";
        return false;
    }
    return true;
}

struct Live {
    InventoryEntry entry;
};

std::vector<Live>& Table()
{
    static std::vector<Live> table;
    return table;
}

uint64_t g_nextSerial = 1;

} // namespace

// ---------------------------------------------------------------- formats

FileFormat DetectFormat(const uint8_t* data, size_t size)
{
    if (!data || size < 12)
        return FileFormat::Unknown;
    static const uint8_t png[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    if (std::memcmp(data, png, 8) == 0)
        return FileFormat::Png;
    if (data[0] == 0xFF && data[1] == 0xD8 && data[2] == 0xFF)
        return FileFormat::Jpeg;
    if (std::memcmp(data, "RIFF", 4) == 0 && std::memcmp(data + 8, "WEBP", 4) == 0)
        return FileFormat::Webp;
    return FileFormat::Unknown;
}

const char* FileFormatName(FileFormat format)
{
    switch (format) {
    case FileFormat::Png:  return "PNG";
    case FileFormat::Jpeg: return "JPEG";
    case FileFormat::Webp: return "WebP";
    default:               return "unknown";
    }
}

// ---------------------------------------------------------------- decoding

bool DecodeImage(const uint8_t* data, size_t size, Image& out, std::string* reason)
{
    out = Image();
    if (!data || size == 0)
        return Fail(out, reason, "no data");
    if (size > kMaxFileBytes || size > (size_t)INT_MAX)
        return Fail(out, reason, "the data is larger than 256 MiB");

    const int length = (int)size;
    int w = 0, h = 0, channels = 0;
    switch (DetectFormat(data, size)) {
    case FileFormat::Png: {
        unsigned char* px = png_loader::load_from_memory(data, length, &w, &h, &channels, png_loader::rgba);
        return Adopt(px, w, h, channels, px ? nullptr : png_loader::failure_reason(), png_loader::image_free,
                     "PNG", out, reason);
    }
    case FileFormat::Jpeg: {
#ifndef TEXTURE_NO_JPEG
        unsigned char* px = jpeg_loader::load_from_memory(data, length, &w, &h, &channels, jpeg_loader::rgba);
        return Adopt(px, w, h, channels, px ? nullptr : jpeg_loader::failure_reason(), jpeg_loader::image_free,
                     "JPEG", out, reason);
#else
        return Fail(out, reason, "JPEG: this build has no JPEG decoder (TEXTURE_NO_JPEG)");
#endif
    }
    case FileFormat::Webp: {
#ifndef TEXTURE_NO_WEBP
        unsigned char* px = webp_loader::load_from_memory(data, length, &w, &h, &channels, webp_loader::rgba);
        return Adopt(px, w, h, channels, px ? nullptr : webp_loader::failure_reason(), webp_loader::image_free,
                     "WebP", out, reason);
#else
        return Fail(out, reason, "WebP: this build has no WebP decoder (TEXTURE_NO_WEBP)");
#endif
    }
    default:
        break;
    }
    return Fail(out, reason, "not a PNG, JPEG or WebP file");
}

bool ReadImage(const std::filesystem::path& file, Image& out, std::string* reason)
{
    out = Image();
    std::vector<uint8_t> bytes;
    std::string why;
    if (!ReadWholeFile(file, bytes, why))
        return Fail(out, reason, why);
    return DecodeImage(bytes.data(), bytes.size(), out, reason);
}

bool ReadImageFromZip(const std::filesystem::path& zipFile, std::string_view entry, Image& out,
                      std::string* reason)
{
    out = Image();
    ZipArchive zip;
    if (!zip.open(zipFile))
        return Fail(out, reason, "zip: " + zip.errorText());
    const ZipEntry* found = zip.find(entry);
    if (!found)
        return Fail(out, reason, "zip: no entry named '" + std::string(entry) + "'");
    std::vector<uint8_t> bytes;
    if (!zip.read(*found, bytes))
        return Fail(out, reason, "zip: " + zip.errorText());
    return DecodeImage(bytes.data(), bytes.size(), out, reason);
}

void FlipRows(uint8_t* rgba, int width, int height)
{
    if (!rgba || width <= 0 || height <= 1)
        return;
    const size_t row = (size_t)width * 4u;
    uint8_t* top = rgba;
    uint8_t* bottom = rgba + row * (size_t)(height - 1);
    for (; top < bottom; top += row, bottom -= row)
        std::swap_ranges(top, top + row, bottom);
}

void PremultiplyAlpha(uint8_t* rgba, int width, int height, ColorSpace colorSpace)
{
    if (!rgba || width <= 0 || height <= 0)
        return;
    const size_t count = (size_t)width * (size_t)height;

    if (colorSpace == ColorSpace::Linear) {
        for (size_t i = 0; i < count; ++i) {
            uint8_t* p = rgba + i * 4;
            const unsigned a = p[3];
            if (a == 255)
                continue;
            for (int c = 0; c < 3; ++c)
                p[c] = (uint8_t)((p[c] * a + 127u) / 255u);
        }
        return;
    }

    // sRGB: to linear light, times alpha, back to sRGB.
    // Built once, on first use; a function-local static is safe from any thread.
    struct Table {
        float value[256];
        Table()
        {
            for (int v = 0; v < 256; ++v) {
                const float s = (float)v / 255.0f;
                value[v] = s <= 0.04045f ? s / 12.92f : std::pow((s + 0.055f) / 1.055f, 2.4f);
            }
        }
    };
    static const Table table;
    const float* toLinear = table.value;
    for (size_t i = 0; i < count; ++i) {
        uint8_t* p = rgba + i * 4;
        const unsigned a = p[3];
        if (a == 255)
            continue;
        if (a == 0) {
            p[0] = p[1] = p[2] = 0;
            continue;
        }
        const float alpha = (float)a / 255.0f;
        for (int c = 0; c < 3; ++c) {
            const float lin = toLinear[p[c]] * alpha;
            const float s = lin <= 0.0031308f ? lin * 12.92f : 1.055f * std::pow(lin, 1.0f / 2.4f) - 0.055f;
            const float scaled = s * 255.0f + 0.5f;
            p[c] = (uint8_t)(scaled <= 0.0f ? 0.0f : (scaled >= 255.0f ? 255.0f : scaled));
        }
    }
}

uint32_t MipLevelCount(int width, int height)
{
    if (width <= 0 || height <= 0)
        return 0;
    uint32_t levels = 1;
    for (int size = std::max(width, height); size > 1; size >>= 1)
        ++levels;
    return levels;
}

// ---------------------------------------------------------------- inventory

std::vector<InventoryEntry> Inventory()
{
    std::vector<InventoryEntry> out;
    out.reserve(Table().size());
    for (const Live& l : Table())
        out.push_back(l.entry);
    return out;
}

int LiveCount()
{
    return (int)Table().size();
}

size_t EstimatedBytes()
{
    size_t total = 0;
    for (const Live& l : Table())
        total += l.entry.bytes;
    return total;
}

int LiveCountNamed(std::string_view name)
{
    int n = 0;
    for (const Live& l : Table())
        if (l.entry.name == name)
            ++n;
    return n;
}

void LogInventory()
{
    for (const Live& l : Table()) {
        const InventoryEntry& e = l.entry;
        LOG_INFO("texture #%llu %s %dx%d, %u level(s), about %zu KiB: %s", (unsigned long long)e.serial,
                 e.api == Api::Vulkan ? "Vulkan" : "OpenGL", e.width, e.height, (unsigned)e.mipLevels,
                 e.bytes / 1024u, e.name.empty() ? "(no name)" : e.name.c_str());
    }
    LOG_INFO("textures alive: %d, about %zu KiB", LiveCount(), EstimatedBytes() / 1024u);
}

namespace detail {

uint64_t InventoryAdd(std::string_view name, int width, int height, uint32_t mipLevels, Api api)
{
    Live l;
    l.entry.serial = g_nextSerial++;
    l.entry.name = std::string(name);
    l.entry.width = width;
    l.entry.height = height;
    l.entry.mipLevels = mipLevels;
    l.entry.api = api;
    // Every level of a full chain together is at most 4/3 of level 0.
    size_t bytes = 0;
    int w = width, h = height;
    for (uint32_t level = 0; level < mipLevels; ++level) {
        bytes += (size_t)w * (size_t)h * 4u;
        w = std::max(1, w / 2);
        h = std::max(1, h / 2);
    }
    l.entry.bytes = bytes;
    Table().push_back(std::move(l));
    return Table().back().entry.serial;
}

void InventoryRemove(uint64_t serial)
{
    std::vector<Live>& table = Table();
    for (size_t i = 0; i < table.size(); ++i)
        if (table[i].entry.serial == serial) {
            table.erase(table.begin() + (std::ptrdiff_t)i);
            return;
        }
}

std::string PathText(const std::filesystem::path& p)
{
    const auto u8 = p.generic_u8string();
    return std::string(u8.begin(), u8.end());
}

void PrepareForUpload(uint8_t* rgba, int width, int height, const Options& options)
{
    if (options.premultiply)
        PremultiplyAlpha(rgba, width, height, options.colorSpace);
    if (options.flipRows)
        FlipRows(rgba, width, height);
}

bool ReadForUpload(const std::filesystem::path& file, const Options& options, Image& out, const char* who)
{
    std::string why;
    if (!ReadImage(file, out, &why)) {
        LOG_ERROR("%s: '%s': %s", who, PathText(file).c_str(), why.c_str());
        return false;
    }
    PrepareForUpload(out.rgba.data(), out.width, out.height, options);
    return true;
}

bool ReadForUploadFromZip(const std::filesystem::path& zipFile, std::string_view entry, const Options& options,
                          Image& out, std::string& name, const char* who)
{
    name = PathText(zipFile) + "|" + std::string(entry);
    std::string why;
    if (!ReadImageFromZip(zipFile, entry, out, &why)) {
        LOG_ERROR("%s: '%s': %s", who, name.c_str(), why.c_str());
        return false;
    }
    PrepareForUpload(out.rgba.data(), out.width, out.height, options);
    return true;
}

bool DecodeForUpload(const uint8_t* data, size_t size, const Options& options, std::string_view name,
                     Image& out, const char* who)
{
    std::string why;
    if (!DecodeImage(data, size, out, &why)) {
        LOG_ERROR("%s: '%.*s': %s", who, (int)name.size(), name.data(), why.c_str());
        return false;
    }
    PrepareForUpload(out.rgba.data(), out.width, out.height, options);
    return true;
}

bool PixelsValid(const uint8_t* rgba, int width, int height, size_t byteCount)
{
    if (!rgba || width <= 0 || height <= 0)
        return false;
    return (size_t)width * (size_t)height * 4u == byteCount;
}

} // namespace detail

} // namespace tex
