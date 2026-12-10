// Self-contained tests for the shared PNG loader/writer. No framework.
// Build and run: tests\build_and_run.bat [c++17|c++20]
//
// Two kinds of input: images the loader's own encoder wrote (round trips, all
// pixel-exact), and PNG files made by an independent encoder (Python's zlib
// and struct, see the comment above the embedded arrays) so the decoder is not
// only tested against its own encoder.

#include "png_loader.h"
#include "zip_reader.h"   // zipCrc32 / zipDeflate, used here to build test PNGs

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

static int g_checks = 0;
static int g_failed = 0;

#define CHECK(cond) \
    do { \
        ++g_checks; \
        if (!(cond)) { \
            ++g_failed; \
            std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        } \
    } while (0)

typedef std::vector<unsigned char> Bytes;

// ---------------------------------------------------------------- helpers

static fs::path make_path(const std::string& utf8) {
#if defined(__cpp_lib_char8_t)
    const std::u8string u(utf8.begin(), utf8.end());
    return fs::path(u);
#else
    return fs::u8path(utf8);
#endif
}

static Bytes read_file(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return Bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

static std::FILE* open_rb(const std::string& path) {
    std::FILE* f = nullptr;
#if defined(_MSC_VER)
    if (fopen_s(&f, path.c_str(), "rb") != 0) f = nullptr;
#else
    f = std::fopen(path.c_str(), "rb");
#endif
    return f;
}

static void write_file(const fs::path& p, const Bytes& b) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    if (!b.empty()) f.write((const char*)b.data(), (std::streamsize)b.size());
}

static fs::path make_temp_dir() {
    const auto tick = std::chrono::steady_clock::now().time_since_epoch().count();
    fs::path d = fs::temp_directory_path() / ("png_loader_tests_" + std::to_string((long long)tick));
    fs::create_directories(d);
    return d;
}

static Bytes random_bytes(size_t n, uint32_t seed) {
    Bytes v(n);
    uint32_t s = seed ? seed : 1u;
    for (size_t i = 0; i < n; i++) {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        v[i] = (unsigned char)(s >> 11);
    }
    return v;
}

struct Freer { void operator()(unsigned char* p) const { png_loader::image_free(p); } };
typedef std::unique_ptr<unsigned char, Freer> Pixels;

struct Loaded {
    Pixels px;
    int w = 0, h = 0, src = 0;
    explicit operator bool() const { return px != nullptr; }
    size_t size(int channels) const { return (size_t)w * (size_t)h * (size_t)channels; }
};

static Loaded load_mem(const Bytes& b, int desired = 0) {
    Loaded l;
    l.px.reset(png_loader::load_from_memory(b.empty() ? nullptr : b.data(), (int)b.size(), &l.w, &l.h, &l.src, desired));
    return l;
}

static bool same(const Loaded& l, const unsigned char* expect, size_t n) {
    return l.px && std::memcmp(l.px.get(), expect, n) == 0;
}

static Bytes flip_rows(const Bytes& px, int w, int h, int ch) {
    Bytes out(px.size());
    const size_t row = (size_t)w * (size_t)ch;
    for (int y = 0; y < h; y++)
        std::memcpy(&out[(size_t)(h - 1 - y) * row], &px[(size_t)y * row], row);
    return out;
}

static bool encode(Bytes& out, int w, int h, int ch, const Bytes& px, size_t stride = 0, bool bottomUp = false) {
    return png_loader::write_png_to_memory(out, w, h, ch, px.data(), stride, bottomUp);
}

// PNG builder (independent of png_loader's writer): stored in zlib wrapper with
// zipDeflate, so any raw scanline data can be wrapped.
static void be32(Bytes& v, uint32_t x) {
    v.push_back((unsigned char)(x >> 24)); v.push_back((unsigned char)(x >> 16));
    v.push_back((unsigned char)(x >> 8)); v.push_back((unsigned char)x);
}

static void add_chunk(Bytes& out, const char* type, const Bytes& data) {
    be32(out, (uint32_t)data.size());
    const size_t start = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data.begin(), data.end());
    be32(out, zipCrc32(out.data() + start, out.size() - start));
}

static uint32_t adler32(const Bytes& d) {
    uint32_t a = 1, b = 0;
    for (unsigned char c : d) { a = (a + c) % 65521u; b = (b + a) % 65521u; }
    return (b << 16) | a;
}

static Bytes zlib_wrap(const Bytes& raw) {
    Bytes packed;
    zipDeflate(raw.empty() ? nullptr : raw.data(), raw.size(), packed);
    Bytes z = { 0x78, 0x9C };
    z.insert(z.end(), packed.begin(), packed.end());
    be32(z, adler32(raw));
    return z;
}

typedef std::vector<std::pair<std::string, Bytes>> ChunkList;

static Bytes build_png(uint32_t w, uint32_t h, int depth, int ctype, const Bytes& raw,
                       const ChunkList& beforeIdat = ChunkList(), int interlace = 0) {
    Bytes out = { 137, 80, 78, 71, 13, 10, 26, 10 };
    Bytes ihdr;
    be32(ihdr, w); be32(ihdr, h);
    ihdr.push_back((unsigned char)depth); ihdr.push_back((unsigned char)ctype);
    ihdr.push_back(0); ihdr.push_back(0); ihdr.push_back((unsigned char)interlace);
    add_chunk(out, "IHDR", ihdr);
    for (const auto& c : beforeIdat) add_chunk(out, c.first.c_str(), c.second);
    add_chunk(out, "IDAT", zlib_wrap(raw));
    add_chunk(out, "IEND", Bytes());
    return out;
}

// Scanlines with filter type 0 in front of every row.
static Bytes raw_rows(const std::vector<Bytes>& rows) {
    Bytes raw;
    for (const Bytes& r : rows) { raw.push_back(0); raw.insert(raw.end(), r.begin(), r.end()); }
    return raw;
}

// Start offsets of each chunk (the length field) in a PNG.
static std::vector<size_t> chunk_offsets(const Bytes& png) {
    std::vector<size_t> v;
    size_t p = 8;
    while (p + 12 <= png.size()) {
        v.push_back(p);
        const size_t len = ((size_t)png[p] << 24) | ((size_t)png[p + 1] << 16) | ((size_t)png[p + 2] << 8) | png[p + 3];
        p += 12 + len;
    }
    return v;
}

static void fix_crc(Bytes& png, size_t chunkOff) {
    const size_t len = ((size_t)png[chunkOff] << 24) | ((size_t)png[chunkOff + 1] << 16) | ((size_t)png[chunkOff + 2] << 8) | png[chunkOff + 3];
    const uint32_t c = zipCrc32(&png[chunkOff + 4], len + 4);
    png[chunkOff + 8 + len] = (unsigned char)(c >> 24); png[chunkOff + 9 + len] = (unsigned char)(c >> 16);
    png[chunkOff + 10 + len] = (unsigned char)(c >> 8); png[chunkOff + 11 + len] = (unsigned char)c;
}

// ---------------------------------------------------------------- independent-encoder PNGs
//
// Made once with Python's standard library only (zlib.compress + struct, own
// PNG chunk and filter code); the *Pixels arrays are the values that went in.
// kPngRgba2x2:      2x2 RGBA 8-bit, filters Sub and Paeth
// kPngPalette4x4:   4x4 8-bit palette (5 entries), tRNS for the first 3; filters None/Up/Sub/Avg
// kPngGray16_3x3:   3x3 16-bit grayscale, filters Paeth/Sub/Up (the expected array is the high bytes)
// kPngGray1_10x2:   10x2 1-bit grayscale (packed rows, 10 is not a multiple of 8)
// kPngRgbAdam7_5x5: 5x5 RGB 8-bit, Adam7 interlaced, two IDAT chunks

static const unsigned char kPngRgba2x2[] = {
    0x89,0x50,0x4e,0x47,0x0d,0x0a,0x1a,0x0a,0x00,0x00,0x00,0x0d,0x49,0x48,0x44,0x52,
    0x00,0x00,0x00,0x02,0x00,0x00,0x00,0x02,0x08,0x06,0x00,0x00,0x00,0x72,0xb6,0x0d,
    0x24,0x00,0x00,0x00,0x19,0x49,0x44,0x41,0x54,0x78,0xda,0x63,0xfc,0xcf,0xc0,0xf0,
    0x9f,0xf1,0x3f,0x43,0x23,0x0b,0x23,0x90,0xe6,0x12,0x95,0xd7,0x00,0x00,0x37,0x08,
    0x04,0xec,0x41,0x28,0xd9,0x62,0x00,0x00,0x00,0x00,0x49,0x45,0x4e,0x44,0xae,0x42,
    0x60,0x82,
};
static const unsigned char kPngRgba2x2Pixels[] = { 255, 0, 0, 255, 0, 255, 0, 128, 0, 0, 255, 0, 10, 20, 30, 40 };

static const unsigned char kPngPalette4x4[] = {
    0x89,0x50,0x4e,0x47,0x0d,0x0a,0x1a,0x0a,0x00,0x00,0x00,0x0d,0x49,0x48,0x44,0x52,
    0x00,0x00,0x00,0x04,0x00,0x00,0x00,0x04,0x08,0x03,0x00,0x00,0x00,0x9e,0x2f,0x6e,
    0x4c,0x00,0x00,0x00,0x0f,0x50,0x4c,0x54,0x45,0xff,0x00,0x00,0x00,0xff,0x00,0x00,
    0x00,0xff,0xff,0xff,0xff,0x09,0x08,0x07,0x72,0x99,0x99,0x08,0x00,0x00,0x00,0x03,
    0x74,0x52,0x4e,0x53,0x00,0x80,0xc8,0x54,0x4a,0x16,0x17,0x00,0x00,0x00,0x1c,0x49,
    0x44,0x41,0x54,0x78,0xda,0x63,0x60,0x60,0x64,0x62,0x66,0x62,0x61,0x62,0xf8,0xc7,
    0xc8,0xc8,0xf0,0x9f,0x81,0x99,0x99,0x89,0x89,0x01,0x00,0x13,0x03,0x02,0x18,0xc9,
    0xc7,0xd7,0x4a,0x00,0x00,0x00,0x00,0x49,0x45,0x4e,0x44,0xae,0x42,0x60,0x82,
};
static const unsigned char kPngPalette4x4Rgba[] = { 255, 0, 0, 0, 0, 255, 0, 128, 0, 0, 255, 200, 255, 255, 255, 255, 9, 8, 7, 255, 255, 255, 255, 255, 0, 0, 255, 200, 0, 255, 0, 128, 0, 255, 0, 128, 0, 255, 0, 128, 255, 0, 0, 0, 255, 0, 0, 0, 255, 255, 255, 255, 9, 8, 7, 255, 9, 8, 7, 255, 0, 0, 255, 200 };

static const unsigned char kPngGray16_3x3[] = {
    0x89,0x50,0x4e,0x47,0x0d,0x0a,0x1a,0x0a,0x00,0x00,0x00,0x0d,0x49,0x48,0x44,0x52,
    0x00,0x00,0x00,0x03,0x00,0x00,0x00,0x03,0x10,0x00,0x00,0x00,0x00,0x23,0xd3,0x36,
    0x20,0x00,0x00,0x00,0x1d,0x49,0x44,0x41,0x54,0x78,0xda,0x63,0x61,0x60,0x10,0x32,
    0xc9,0x3b,0xcb,0xf8,0xff,0xff,0x9a,0x73,0xa1,0x46,0x4c,0x0d,0x8d,0x61,0xc6,0xff,
    0x98,0x00,0x4e,0x78,0x08,0x12,0x8f,0x8f,0x73,0x18,0x00,0x00,0x00,0x00,0x49,0x45,
    0x4e,0x44,0xae,0x42,0x60,0x82,
};
static const unsigned char kPngGray16_3x3High[] = { 0, 18, 128, 255, 171, 0, 127, 1, 254 };

static const unsigned char kPngGray1_10x2[] = {
    0x89,0x50,0x4e,0x47,0x0d,0x0a,0x1a,0x0a,0x00,0x00,0x00,0x0d,0x49,0x48,0x44,0x52,
    0x00,0x00,0x00,0x0a,0x00,0x00,0x00,0x02,0x01,0x00,0x00,0x00,0x00,0x49,0x1a,0x70,
    0x7d,0x00,0x00,0x00,0x0e,0x49,0x44,0x41,0x54,0x78,0xda,0x63,0xd8,0x74,0x80,0xd1,
    0x77,0x33,0x00,0x07,0xd0,0x02,0x74,0xa2,0x90,0x7f,0x53,0x00,0x00,0x00,0x00,0x49,
    0x45,0x4e,0x44,0xae,0x42,0x60,0x82,
};
static const unsigned char kPngGray1_10x2Pixels[] = { 255, 0, 255, 255, 0, 0, 255, 0, 255, 255, 0, 255, 0, 0, 255, 255, 0, 255, 0, 0 };

static const unsigned char kPngRgbAdam7_5x5[] = {
    0x89,0x50,0x4e,0x47,0x0d,0x0a,0x1a,0x0a,0x00,0x00,0x00,0x0d,0x49,0x48,0x44,0x52,
    0x00,0x00,0x00,0x05,0x00,0x00,0x00,0x05,0x08,0x02,0x00,0x00,0x01,0x75,0x0a,0x81,
    0x24,0x00,0x00,0x00,0x14,0x49,0x44,0x41,0x54,0x78,0xda,0x63,0x64,0x67,0xe6,0x66,
    0x3c,0xcf,0x9c,0xcf,0xc8,0xbe,0x38,0xff,0x04,0x43,0x0a,0x63,0x36,0x71,0x97,0x98,
    0xb8,0x00,0x00,0x00,0x32,0x49,0x44,0x41,0x54,0xb3,0x2d,0x0b,0xc3,0x82,0x14,0x46,
    0xf6,0x60,0xdb,0x14,0x06,0x23,0x20,0x62,0xb4,0x64,0x56,0x01,0x52,0x2c,0x0c,0x01,
    0x46,0x0c,0x0c,0x46,0x4c,0x20,0x2a,0xc0,0x88,0x91,0x5d,0x5b,0xc5,0x88,0x41,0x12,
    0x8e,0x20,0xb2,0x92,0x70,0x04,0x00,0x8e,0x4f,0x0c,0x39,0xd2,0x06,0x18,0xa6,0x00,
    0x00,0x00,0x00,0x49,0x45,0x4e,0x44,0xae,0x42,0x60,0x82,
};
static const unsigned char kPngRgbAdam7_5x5Pixels[] = { 7, 3, 11, 57, 3, 36, 107, 3, 61, 157, 3, 86, 207, 3, 111, 7, 43, 36, 57, 43, 61, 107, 43, 86, 157, 43, 111, 207, 43, 136, 7, 83, 61, 57, 83, 86, 107, 83, 111, 157, 83, 136, 207, 83, 161, 7, 123, 86, 57, 123, 111, 107, 123, 136, 157, 123, 161, 207, 123, 186, 7, 163, 111, 57, 163, 136, 107, 163, 161, 157, 163, 186, 207, 163, 211 };


// ---------------------------------------------------------------- tests

static void test_roundtrips(const fs::path&) {
    const int sizes[][2] = { {1, 1}, {3, 5}, {257, 129}, {1, 40}, {40, 1} };
    for (int ch = 1; ch <= 4; ch++) {
        for (const auto& sz : sizes) {
            const int w = sz[0], h = sz[1];
            const Bytes px = random_bytes((size_t)w * (size_t)h * (size_t)ch, (uint32_t)(ch * 1000 + w * 7 + h));
            Bytes png;
            CHECK(encode(png, w, h, ch, px));
            CHECK(png.size() > 20 && png[0] == 137 && png[1] == 'P' && png[2] == 'N' && png[3] == 'G');
            Loaded l = load_mem(png);
            CHECK(l && l.w == w && l.h == h && l.src == ch);
            CHECK(l && same(l, px.data(), px.size()));
            CHECK(png_loader::failure_reason() == nullptr);   // cleared by the success

            // Same result requesting the channel count explicitly.
            Loaded l2 = load_mem(png, ch);
            CHECK(l2 && same(l2, px.data(), px.size()));
        }
    }

    // Smooth content (compresses well, uses the filters) and a flat image.
    {
        const int w = 100, h = 60, ch = 3;
        Bytes px((size_t)w * h * ch);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                px[((size_t)y * w + x) * 3 + 0] = (unsigned char)(x * 2);
                px[((size_t)y * w + x) * 3 + 1] = (unsigned char)(y * 4);
                px[((size_t)y * w + x) * 3 + 2] = (unsigned char)((x + y) & 255);
            }
        Bytes png;
        CHECK(encode(png, w, h, ch, px));
        CHECK(png.size() < px.size() / 3);
        Loaded l = load_mem(png);
        CHECK(l && same(l, px.data(), px.size()));
        Bytes flat((size_t)64 * 64 * 4, 0x7F);
        CHECK(encode(png, 64, 64, 4, flat));
        l = load_mem(png);
        CHECK(l && l.w == 64 && same(l, flat.data(), flat.size()));
    }

    // Output pointers are all optional.
    {
        const Bytes px = random_bytes(12, 3u);
        Bytes png;
        CHECK(encode(png, 2, 2, 3, px));
        Pixels p(png_loader::load_from_memory(png.data(), (int)png.size(), nullptr, nullptr, nullptr));
        CHECK(p && std::memcmp(p.get(), px.data(), px.size()) == 0);
    }
}

static void test_files(const fs::path& dir) {
    const int w = 33, h = 17, ch = 4;
    const Bytes px = random_bytes((size_t)w * h * ch, 99u);

    // ASCII path, three ways to load it.
    const fs::path ascii = dir / "plain.png";
    CHECK(png_loader::write_png(ascii, w, h, ch, px.data()));
    CHECK(fs::exists(ascii));
    {
        int lw = 0, lh = 0, ls = 0;
        Pixels p(png_loader::load(ascii, &lw, &lh, &ls));
        CHECK(p && lw == w && lh == h && ls == ch && std::memcmp(p.get(), px.data(), px.size()) == 0);
        const std::string narrow = ascii.string();
        Pixels q(png_loader::load(narrow.c_str(), &lw, &lh, &ls));
        CHECK(q && lw == w && std::memcmp(q.get(), px.data(), px.size()) == 0);
        std::FILE* f = open_rb(narrow);
        CHECK(f != nullptr);
        if (f) {
            Pixels r(png_loader::load_from_file(f, &lw, &lh, &ls));
            CHECK(r && lw == w && std::memcmp(r.get(), px.data(), px.size()) == 0);
            std::fclose(f);
        }
    }

    // Non-ASCII file name and folder.
    {
        const fs::path sub = dir / make_path("f\xC3\xB6lder_\xE6\x97\xA5\xE6\x9C\xAC");
        fs::create_directories(sub);
        const fs::path up = sub / make_path("bild_\xC3\xA9\xE6\x97\xA5.png");
        CHECK(png_loader::write_png(up, w, h, ch, px.data()));
        CHECK(fs::exists(up));
        int lw = 0, lh = 0, ls = 0;
        Pixels p(png_loader::load(up, &lw, &lh, &ls));
        CHECK(p && lw == w && lh == h && ls == ch && std::memcmp(p.get(), px.data(), px.size()) == 0);
    }

    // The written file is the same bytes as the memory encoder produces.
    {
        Bytes mem;
        CHECK(encode(mem, w, h, ch, px));
        CHECK(read_file(ascii) == mem);
    }

    // Failures: missing file, unwritable path.
    {
        int lw = 0, lh = 0, ls = 0;
        Pixels p(png_loader::load(dir / "missing.png", &lw, &lh, &ls));
        CHECK(!p && png_loader::failure_reason() != nullptr);
        Pixels q(png_loader::load("", &lw, &lh, &ls));
        CHECK(!q);
        const fs::path bad = dir / "no_such_folder" / "x.png";
        CHECK(!png_loader::write_png(bad, w, h, ch, px.data()));
        CHECK(!fs::exists(bad));
        Pixels n(png_loader::load_from_file(nullptr, &lw, &lh, &ls));
        CHECK(!n);
    }

    // Multi-chunk and interlaced files from the independent encoder, through a FILE*.
    {
        const fs::path ip = dir / "adam7.png";
        write_file(ip, Bytes(kPngRgbAdam7_5x5, kPngRgbAdam7_5x5 + sizeof(kPngRgbAdam7_5x5)));
        int lw = 0, lh = 0, ls = 0;
        const std::string narrow = ip.string();
        std::FILE* f = open_rb(narrow);
        CHECK(f != nullptr);
        if (f) {
            Pixels p(png_loader::load_from_file(f, &lw, &lh, &ls));
            CHECK(p && lw == 5 && lh == 5 && ls == 3 && std::memcmp(p.get(), kPngRgbAdam7_5x5Pixels, 75) == 0);
            std::fclose(f);
        }
    }
}

static void test_channel_conversions() {
    const int w = 7, h = 5;
    const size_t n = (size_t)w * h;
    const Bytes rgb = random_bytes(n * 3, 21u);
    const Bytes rgba = random_bytes(n * 4, 22u);
    const Bytes gray = random_bytes(n, 23u);
    const Bytes ga = random_bytes(n * 2, 24u);
    Bytes pRgb, pRgba, pGray, pGa;
    CHECK(encode(pRgb, w, h, 3, rgb));
    CHECK(encode(pRgba, w, h, 4, rgba));
    CHECK(encode(pGray, w, h, 1, gray));
    CHECK(encode(pGa, w, h, 2, ga));

    // The luminance formula of the loader (77/150/29 over 256, as in stb_image);
    // exact for equal channels, which the gray cases below rely on.
    auto lum = [](unsigned r, unsigned g, unsigned b) { return (unsigned char)((77u * r + 150u * g + 29u * b) >> 8); };

    // RGB source.
    {
        Loaded a = load_mem(pRgb, 4);
        CHECK(a && a.src == 3);   // source_channels is the file's, not the requested
        bool ok = a && a.w == w && a.h == h;
        for (size_t i = 0; ok && i < n; i++)
            ok = a.px.get()[i * 4] == rgb[i * 3] && a.px.get()[i * 4 + 1] == rgb[i * 3 + 1] &&
                 a.px.get()[i * 4 + 2] == rgb[i * 3 + 2] && a.px.get()[i * 4 + 3] == 255;   // added alpha is opaque
        CHECK(ok);
        Loaded g = load_mem(pRgb, 1);
        ok = g && g.src == 3;
        for (size_t i = 0; ok && i < n; i++) ok = g.px.get()[i] == lum(rgb[i * 3], rgb[i * 3 + 1], rgb[i * 3 + 2]);
        CHECK(ok);
        Loaded g2 = load_mem(pRgb, 2);
        ok = g2 && g2.src == 3;
        for (size_t i = 0; ok && i < n; i++)
            ok = g2.px.get()[i * 2] == lum(rgb[i * 3], rgb[i * 3 + 1], rgb[i * 3 + 2]) && g2.px.get()[i * 2 + 1] == 255;
        CHECK(ok);
    }
    // RGBA source.
    {
        Loaded a = load_mem(pRgba, 3);
        bool ok = a && a.src == 4;
        for (size_t i = 0; ok && i < n; i++)
            ok = std::memcmp(a.px.get() + i * 3, &rgba[i * 4], 3) == 0;   // alpha dropped, color kept
        CHECK(ok);
        Loaded g2 = load_mem(pRgba, 2);
        ok = g2 && g2.src == 4;
        for (size_t i = 0; ok && i < n; i++)
            ok = g2.px.get()[i * 2] == lum(rgba[i * 4], rgba[i * 4 + 1], rgba[i * 4 + 2]) && g2.px.get()[i * 2 + 1] == rgba[i * 4 + 3];
        CHECK(ok);
        Loaded g = load_mem(pRgba, 1);
        ok = g && g.src == 4;
        for (size_t i = 0; ok && i < n; i++) ok = g.px.get()[i] == lum(rgba[i * 4], rgba[i * 4 + 1], rgba[i * 4 + 2]);
        CHECK(ok);
    }
    // Gray source: replicated into color, opaque alpha.
    {
        Loaded c3 = load_mem(pGray, 3);
        bool ok = c3 && c3.src == 1;
        for (size_t i = 0; ok && i < n; i++)
            ok = c3.px.get()[i * 3] == gray[i] && c3.px.get()[i * 3 + 1] == gray[i] && c3.px.get()[i * 3 + 2] == gray[i];
        CHECK(ok);
        Loaded c4 = load_mem(pGray, 4);
        ok = c4 && c4.src == 1;
        for (size_t i = 0; ok && i < n; i++)
            ok = c4.px.get()[i * 4] == gray[i] && c4.px.get()[i * 4 + 2] == gray[i] && c4.px.get()[i * 4 + 3] == 255;
        CHECK(ok);
        Loaded c2 = load_mem(pGray, 2);
        ok = c2 && c2.src == 1;
        for (size_t i = 0; ok && i < n; i++) ok = c2.px.get()[i * 2] == gray[i] && c2.px.get()[i * 2 + 1] == 255;
        CHECK(ok);
    }
    // Gray+alpha source.
    {
        Loaded c4 = load_mem(pGa, 4);
        bool ok = c4 && c4.src == 2;
        for (size_t i = 0; ok && i < n; i++)
            ok = c4.px.get()[i * 4] == ga[i * 2] && c4.px.get()[i * 4 + 1] == ga[i * 2] &&
                 c4.px.get()[i * 4 + 2] == ga[i * 2] && c4.px.get()[i * 4 + 3] == ga[i * 2 + 1];
        CHECK(ok);
        Loaded c1 = load_mem(pGa, 1);
        ok = c1 && c1.src == 2;
        for (size_t i = 0; ok && i < n; i++) ok = c1.px.get()[i] == ga[i * 2];
        CHECK(ok);
        Loaded c3 = load_mem(pGa, 3);
        ok = c3 && c3.src == 2;
        for (size_t i = 0; ok && i < n; i++) ok = c3.px.get()[i * 3] == ga[i * 2] && c3.px.get()[i * 3 + 2] == ga[i * 2];
        CHECK(ok);
    }
    // Bad desired_channels.
    {
        Loaded bad = load_mem(pRgb, 5);
        CHECK(!bad && png_loader::failure_reason() != nullptr);
        Loaded neg = load_mem(pRgb, -1);
        CHECK(!neg && png_loader::failure_reason() != nullptr);
    }
}

static void test_stride_and_orientation() {
    const int w = 5, h = 4, ch = 3;
    const Bytes tight = random_bytes((size_t)w * h * ch, 31u);

    // stride_bytes: rows padded to 20 bytes with a recognizable filler.
    {
        const size_t stride = 20;
        Bytes padded(stride * h, 0xEE);
        for (int y = 0; y < h; y++)
            std::memcpy(&padded[y * stride], &tight[(size_t)y * w * ch], (size_t)w * ch);
        Bytes png;
        CHECK(encode(png, w, h, ch, padded, stride));
        Loaded l = load_mem(png);
        CHECK(l && l.w == w && l.h == h && same(l, tight.data(), tight.size()));

        // A stride smaller than a row is refused, and `out` is left empty.
        Bytes out(10, 1);
        CHECK(!png_loader::write_png_to_memory(out, w, h, ch, tight.data(), (size_t)w * ch - 1));
        CHECK(out.empty());
        CHECK(png_loader::failure_reason() != nullptr);
    }

    // bottom_up: the first row in memory becomes the last row of the image.
    {
        Bytes png;
        CHECK(encode(png, w, h, ch, tight, 0, true));
        Loaded l = load_mem(png);
        const Bytes flipped = flip_rows(tight, w, h, ch);
        CHECK(l && same(l, flipped.data(), flipped.size()));
        // bottom_up with a stride.
        const size_t stride = 17;
        Bytes padded(stride * h, 0x55);
        for (int y = 0; y < h; y++)
            std::memcpy(&padded[y * stride], &tight[(size_t)y * w * ch], (size_t)w * ch);
        CHECK(encode(png, w, h, ch, padded, stride, true));
        l = load_mem(png);
        CHECK(l && same(l, flipped.data(), flipped.size()));
    }

    // set_flip_vertically_on_load (restored to 0 afterwards).
    {
        Bytes png;
        CHECK(encode(png, w, h, ch, tight));
        const Bytes flipped = flip_rows(tight, w, h, ch);
        png_loader::set_flip_vertically_on_load(1);
        Loaded a = load_mem(png);
        Loaded a4 = load_mem(png, 4);
        png_loader::set_flip_vertically_on_load(0);
        Loaded b = load_mem(png);
        CHECK(a && same(a, flipped.data(), flipped.size()));
        CHECK(b && same(b, tight.data(), tight.size()));
        bool ok = (bool)a4;
        for (int y = 0; ok && y < h; y++)
            for (int x = 0; ok && x < w; x++)
                ok = std::memcmp(a4.px.get() + ((size_t)y * w + x) * 4, &flipped[((size_t)y * w + x) * 3], 3) == 0 &&
                     a4.px.get()[((size_t)y * w + x) * 4 + 3] == 255;
        CHECK(ok);   // flipping applies to converted output too
        // Writing is never affected by the flag.
        png_loader::set_flip_vertically_on_load(1);
        Bytes png2;
        CHECK(encode(png2, w, h, ch, tight));
        png_loader::set_flip_vertically_on_load(0);
        CHECK(png2 == png);
    }
}

static void test_failures(const fs::path& dir) {
    // Null, empty, garbage.
    {
        Pixels p(png_loader::load_from_memory(nullptr, 0, nullptr, nullptr, nullptr));
        CHECK(!p && png_loader::failure_reason() != nullptr);
        p.reset(png_loader::load_from_memory(nullptr, 100, nullptr, nullptr, nullptr));
        CHECK(!p && png_loader::failure_reason() != nullptr);
        const unsigned char one = 0;
        p.reset(png_loader::load_from_memory(&one, 0, nullptr, nullptr, nullptr));
        CHECK(!p && png_loader::failure_reason() != nullptr);
        p.reset(png_loader::load_from_memory(&one, -5, nullptr, nullptr, nullptr));
        CHECK(!p && png_loader::failure_reason() != nullptr);
        Loaded g = load_mem(random_bytes(500, 8u));
        CHECK(!g && png_loader::failure_reason() != nullptr && *png_loader::failure_reason());
        const Bytes sig = { 137, 80, 78, 71, 13, 10, 26, 10 };
        Loaded s = load_mem(sig);
        CHECK(!s && png_loader::failure_reason() != nullptr);
    }

    // Outputs are set only on success.
    {
        int w = -1, h = -1, c = -1;
        const Bytes junk = random_bytes(64, 5u);
        Pixels p(png_loader::load_from_memory(junk.data(), (int)junk.size(), &w, &h, &c));
        CHECK(!p && w == -1 && h == -1 && c == -1);
    }

    // Truncated at every length shorter than the end of the last IDAT.
    {
        const Bytes px = random_bytes((size_t)9 * 7 * 4, 14u);
        Bytes png;
        CHECK(encode(png, 9, 7, 4, px));
        const std::vector<size_t> offs = chunk_offsets(png);
        CHECK(offs.size() >= 3);   // IHDR, IDAT..., IEND
        const size_t iendStart = offs.empty() ? 0 : offs.back();
        int accepted = 0;
        for (size_t cut = 0; cut < iendStart; cut++) {
            Loaded l = load_mem(Bytes(png.begin(), png.begin() + (std::ptrdiff_t)cut));
            if (l) ++accepted;
            else if (png_loader::failure_reason() == nullptr) ++accepted;   // a failure must say why
        }
        CHECK(accepted == 0);

        // Same through a FILE*.
        const fs::path tp = dir / "trunc.png";
        write_file(tp, Bytes(png.begin(), png.begin() + (std::ptrdiff_t)(iendStart - 5)));
        Pixels p(png_loader::load(tp, nullptr, nullptr, nullptr));
        CHECK(!p && png_loader::failure_reason() != nullptr);
    }

    // Bad CRC in each chunk type; corrupted IDAT with a fixed-up CRC.
    {
        const Bytes px = random_bytes((size_t)16 * 16 * 3, 15u);
        Bytes png;
        CHECK(encode(png, 16, 16, 3, px));
        const std::vector<size_t> offs = chunk_offsets(png);
        for (size_t off : offs) {
            Bytes bad = png;
            bad[off + 8] ^= 0x01;   // first byte of the chunk's data (or its CRC if empty)
            Loaded l = load_mem(bad);
            CHECK(!l && png_loader::failure_reason() != nullptr);
        }
        // Flip a byte of the IDAT payload, keep the chunk CRC valid: must fail
        // cleanly through the deflate or Adler-32 check.
        size_t idat = 0;
        for (size_t off : offs)
            if (png[off + 4] == 'I' && png[off + 5] == 'D') { idat = off; break; }
        CHECK(idat != 0);
        if (idat) {
            const size_t len = ((size_t)png[idat] << 24) | ((size_t)png[idat + 1] << 16) | ((size_t)png[idat + 2] << 8) | png[idat + 3];
            int failedClean = 0, total = 0;
            for (size_t k = 2; k < len; k += 7) {   // skip the 2-byte zlib header
                Bytes bad = png;
                bad[idat + 8 + k] ^= 0x41;
                fix_crc(bad, idat);
                Loaded l = load_mem(bad);
                ++total;
                if (!l && png_loader::failure_reason() != nullptr) ++failedClean;
                // else: it decoded to something (allowed, no crash)
            }
            CHECK(failedClean >= total / 2);   // most flips must be caught
        }
        // Bad zlib header (method not deflate) with valid chunk CRC.
        if (idat) {
            Bytes bad = png;
            bad[idat + 8] = 0x00; bad[idat + 9] = 0x00;
            fix_crc(bad, idat);
            Loaded l = load_mem(bad);
            CHECK(!l && png_loader::failure_reason() != nullptr);
        }
    }

    // Structural problems in hand-built files.
    {
        const Bytes row1 = { 10, 20, 30 };
        const Bytes good = build_png(1, 1, 8, 2, raw_rows({ row1 }));
        Loaded ok = load_mem(good);
        CHECK(ok && ok.w == 1 && ok.h == 1 && ok.src == 3 && ok.px.get()[0] == 10 && ok.px.get()[2] == 30);

        // Unknown ancillary chunk is skipped; unknown critical chunk is an error.
        Loaded anc = load_mem(build_png(1, 1, 8, 2, raw_rows({ row1 }), { { "abCD", Bytes{ 1, 2, 3 } } }));
        CHECK(anc && anc.px.get()[1] == 20);
        Loaded txt = load_mem(build_png(1, 1, 8, 2, raw_rows({ row1 }), { { "tEXt", Bytes{ 'a', 0, 'b' } } }));
        CHECK(txt && txt.px.get()[1] == 20);
        Loaded crit = load_mem(build_png(1, 1, 8, 2, raw_rows({ row1 }), { { "ABCD", Bytes{ 1 } } }));
        CHECK(!crit && png_loader::failure_reason() != nullptr);

        // Header values.
        CHECK(!load_mem(build_png(0, 1, 8, 2, raw_rows({ row1 }))));                      // zero width
        CHECK(!load_mem(build_png(1, 0, 8, 2, Bytes())));                                 // zero height
        CHECK(!load_mem(build_png(1, 1, 4, 2, raw_rows({ row1 }))));                      // RGB at 4 bits
        CHECK(!load_mem(build_png(1, 1, 16, 3, raw_rows({ Bytes{ 0 } }))));               // palette at 16 bits
        CHECK(!load_mem(build_png(1, 1, 8, 5, raw_rows({ row1 }))));                      // color type 5
        CHECK(!load_mem(build_png(1, 1, 3, 0, raw_rows({ Bytes{ 0 } }))));                // gray at 3 bits
        CHECK(!load_mem(build_png(40000, 1, 8, 0, raw_rows({ Bytes(40000, 0) }))));       // wider than 32768
        CHECK(png_loader::failure_reason() != nullptr);

        // Compression/filter method fields other than 0 are rejected.
        Bytes badMethod = good;
        badMethod[8 + 8 + 10] = 1;   // IHDR compression method
        fix_crc(badMethod, 8);
        CHECK(!load_mem(badMethod));
        Bytes badFilterMethod = good;
        badFilterMethod[8 + 8 + 11] = 1;
        fix_crc(badFilterMethod, 8);
        CHECK(!load_mem(badFilterMethod));
        Bytes badInterlace = good;
        badInterlace[8 + 8 + 12] = 2;
        fix_crc(badInterlace, 8);
        CHECK(!load_mem(badInterlace));

        // Invalid scanline filter type.
        Bytes badFilter = raw_rows({ row1 });
        badFilter[0] = 9;
        CHECK(!load_mem(build_png(1, 1, 8, 2, badFilter)));

        // Missing scanline data / extra scanline data.
        CHECK(!load_mem(build_png(2, 2, 8, 2, raw_rows({ Bytes(6, 1) }))));
        CHECK(!load_mem(build_png(1, 1, 8, 2, Bytes())));

        // tRNS where it is not allowed, palette index without PLTE.
        CHECK(!load_mem(build_png(1, 1, 8, 6, raw_rows({ Bytes{ 1, 2, 3, 4 } }), { { "tRNS", Bytes{ 0, 0 } } })));
        (void)load_mem(build_png(1, 1, 8, 3, raw_rows({ Bytes{ 0 } }), { { "tRNS", Bytes{ 0 } } }));
        ++g_checks;   // palette tRNS before PLTE: outcome not documented, it only must not crash
        CHECK(!load_mem(build_png(1, 1, 8, 2, raw_rows({ row1 }), { { "tRNS", Bytes{ 0, 1 } } })));   // wrong key size

        // A header that claims a huge image with almost no data: refused
        // without trying to allocate gigabytes.
        CHECK(!load_mem(build_png(32768, 32768, 8, 6, raw_rows({ Bytes(4, 0) }))));
        CHECK(png_loader::failure_reason() != nullptr);

        // Missing IHDR / IDAT.
        Bytes noIdat = { 137, 80, 78, 71, 13, 10, 26, 10 };
        {
            Bytes ihdr;
            be32(ihdr, 1); be32(ihdr, 1);
            ihdr.push_back(8); ihdr.push_back(2); ihdr.push_back(0); ihdr.push_back(0); ihdr.push_back(0);
            add_chunk(noIdat, "IHDR", ihdr);
            add_chunk(noIdat, "IEND", Bytes());
        }
        CHECK(!load_mem(noIdat));
        Bytes noHeader = { 137, 80, 78, 71, 13, 10, 26, 10 };
        add_chunk(noHeader, "IDAT", zlib_wrap(raw_rows({ row1 })));
        add_chunk(noHeader, "IEND", Bytes());
        CHECK(!load_mem(noHeader));
    }

    // image_free(nullptr) is safe.
    png_loader::image_free(nullptr);
    ++g_checks;

    // failure_reason is per thread: a failure on another thread does not change ours.
    {
        const Bytes px = random_bytes(12, 6u);
        Bytes png;
        CHECK(encode(png, 2, 2, 3, px));
        Loaded ok = load_mem(png);
        CHECK(ok && png_loader::failure_reason() == nullptr);
        const char* seenInThread = nullptr;
        std::thread t([&seenInThread] {
            const Bytes junk = random_bytes(64, 7u);
            Pixels p(png_loader::load_from_memory(junk.data(), (int)junk.size(), nullptr, nullptr, nullptr));
            seenInThread = png_loader::failure_reason();
        });
        t.join();
        CHECK(seenInThread != nullptr);
        CHECK(png_loader::failure_reason() == nullptr);
    }

    // Writer argument checks.
    {
        Bytes out;
        const Bytes px = random_bytes(16, 2u);
        CHECK(!png_loader::write_png_to_memory(out, 2, 2, 0, px.data()));
        CHECK(!png_loader::write_png_to_memory(out, 2, 2, 5, px.data()));
        CHECK(!png_loader::write_png_to_memory(out, 0, 2, 3, px.data()));
        CHECK(!png_loader::write_png_to_memory(out, 2, -1, 3, px.data()));
        CHECK(!png_loader::write_png_to_memory(out, 2, 2, 3, nullptr));
        CHECK(out.empty());
        CHECK(png_loader::failure_reason() != nullptr);
    }
}

static void test_independent_pngs(const fs::path&) {
    // 2x2 RGBA with Sub/Paeth filters.
    {
        const Bytes png(kPngRgba2x2, kPngRgba2x2 + sizeof(kPngRgba2x2));
        Loaded l = load_mem(png);
        CHECK(l && l.w == 2 && l.h == 2 && l.src == 4 && same(l, kPngRgba2x2Pixels, 16));
        Loaded l3 = load_mem(png, 3);
        bool ok = l3 && l3.src == 4;
        for (int i = 0; ok && i < 4; i++) ok = std::memcmp(l3.px.get() + i * 3, kPngRgba2x2Pixels + i * 4, 3) == 0;
        CHECK(ok);
    }
    // 4x4 palette with tRNS: source has alpha, so 4 channels; entries past the tRNS list are opaque.
    {
        const Bytes png(kPngPalette4x4, kPngPalette4x4 + sizeof(kPngPalette4x4));
        Loaded l = load_mem(png);
        CHECK(l && l.w == 4 && l.h == 4 && l.src == 4 && same(l, kPngPalette4x4Rgba, 64));
        Loaded l3 = load_mem(png, 3);
        bool ok = l3 && l3.src == 4;
        for (int i = 0; ok && i < 16; i++) ok = std::memcmp(l3.px.get() + i * 3, kPngPalette4x4Rgba + i * 4, 3) == 0;
        CHECK(ok);
    }
    // 3x3 16-bit gray: 8-bit output is the high byte of each sample.
    {
        const Bytes png(kPngGray16_3x3, kPngGray16_3x3 + sizeof(kPngGray16_3x3));
        Loaded l = load_mem(png);
        CHECK(l && l.w == 3 && l.h == 3 && l.src == 1 && same(l, kPngGray16_3x3High, 9));
        Loaded l4 = load_mem(png, 4);
        bool ok = l4 && l4.src == 1;
        for (int i = 0; ok && i < 9; i++)
            ok = l4.px.get()[i * 4] == kPngGray16_3x3High[i] && l4.px.get()[i * 4 + 1] == kPngGray16_3x3High[i] &&
                 l4.px.get()[i * 4 + 2] == kPngGray16_3x3High[i] && l4.px.get()[i * 4 + 3] == 255;
        CHECK(ok);
    }
    // 10x2 1-bit gray, packed rows.
    {
        const Bytes png(kPngGray1_10x2, kPngGray1_10x2 + sizeof(kPngGray1_10x2));
        Loaded l = load_mem(png);
        CHECK(l && l.w == 10 && l.h == 2 && l.src == 1 && same(l, kPngGray1_10x2Pixels, 20));
    }
    // 5x5 RGB Adam7 with two IDAT chunks.
    {
        const Bytes png(kPngRgbAdam7_5x5, kPngRgbAdam7_5x5 + sizeof(kPngRgbAdam7_5x5));
        Loaded l = load_mem(png);
        CHECK(l && l.w == 5 && l.h == 5 && l.src == 3 && same(l, kPngRgbAdam7_5x5Pixels, 75));
        Loaded l4 = load_mem(png, 4);
        bool ok = l4 && l4.src == 3;
        for (int i = 0; ok && i < 25; i++)
            ok = std::memcmp(l4.px.get() + i * 4, kPngRgbAdam7_5x5Pixels + i * 3, 3) == 0 && l4.px.get()[i * 4 + 3] == 255;
        CHECK(ok);
        png_loader::set_flip_vertically_on_load(1);
        Loaded lf = load_mem(png);
        png_loader::set_flip_vertically_on_load(0);
        const Bytes expect = flip_rows(Bytes(kPngRgbAdam7_5x5Pixels, kPngRgbAdam7_5x5Pixels + 75), 5, 5, 3);
        CHECK(lf && same(lf, expect.data(), expect.size()));   // flip also applies to interlaced files
    }

    // The same pixels written by our encoder and read back equal what the
    // independent files decoded to (cross-check of encoder against decoder).
    {
        Bytes png;
        CHECK(encode(png, 5, 5, 3, Bytes(kPngRgbAdam7_5x5Pixels, kPngRgbAdam7_5x5Pixels + 75)));
        Loaded l = load_mem(png);
        CHECK(l && same(l, kPngRgbAdam7_5x5Pixels, 75));
    }
}

static void test_builder_cases() {
    // tRNS color key on 8-bit RGB: the matching pixel gets alpha 0, source has 4 channels.
    {
        const Bytes png = build_png(2, 1, 8, 2, raw_rows({ Bytes{ 1, 2, 3, 4, 5, 6 } }),
                                    { { "tRNS", Bytes{ 0, 1, 0, 2, 0, 3 } } });
        Loaded l = load_mem(png);
        const unsigned char expect[] = { 1, 2, 3, 0, 4, 5, 6, 255 };
        CHECK(l && l.src == 4 && same(l, expect, 8));
        Loaded l3 = load_mem(png, 3);
        const unsigned char expect3[] = { 1, 2, 3, 4, 5, 6 };
        CHECK(l3 && l3.src == 4 && same(l3, expect3, 6));
    }
    // tRNS key on 8-bit gray.
    {
        const Bytes png = build_png(3, 1, 8, 0, raw_rows({ Bytes{ 7, 8, 7 } }), { { "tRNS", Bytes{ 0, 7 } } });
        Loaded l = load_mem(png);   // source is gray + alpha (2 channels), so that is what comes back
        const unsigned char expect2[] = { 7, 0, 8, 255, 7, 0 };
        CHECK(l && l.src == 2 && same(l, expect2, 6));
        Loaded l4 = load_mem(png, 4);
        const unsigned char expect[] = { 7, 7, 7, 0, 8, 8, 8, 255, 7, 7, 7, 0 };
        CHECK(l4 && l4.src == 2 && same(l4, expect, 12));
    }
    // 2-bit gray scales to 0, 85, 170, 255; 4-bit to v*17.
    {
        Loaded l = load_mem(build_png(4, 1, 2, 0, raw_rows({ Bytes{ 0x1B } })));   // 00 01 10 11
        const unsigned char expect[] = { 0, 85, 170, 255 };
        CHECK(l && l.src == 1 && same(l, expect, 4));
        Loaded m = load_mem(build_png(3, 1, 4, 0, raw_rows({ Bytes{ 0x0F, 0x50 } })));   // 0, 15, 5
        const unsigned char expect4[] = { 0, 255, 85 };
        CHECK(m && same(m, expect4, 3));
    }
    // 16-bit gray+alpha, RGBA and gray from RGB at 16 bits.
    {
        Loaded l = load_mem(build_png(1, 1, 16, 4, raw_rows({ Bytes{ 0x12, 0x34, 0xAB, 0xCD } })));
        const unsigned char expect[] = { 0x12, 0xAB };
        CHECK(l && l.src == 2 && same(l, expect, 2));
        Loaded r = load_mem(build_png(1, 1, 16, 6, raw_rows({ Bytes{ 0x11, 0x11, 0x22, 0x22, 0x33, 0x33, 0x44, 0x44 } })));
        const unsigned char expectR[] = { 0x11, 0x22, 0x33, 0x44 };
        CHECK(r && r.src == 4 && same(r, expectR, 4));
        Loaded g = load_mem(build_png(1, 1, 16, 6, raw_rows({ Bytes{ 0x80, 0x00, 0x80, 0x00, 0x80, 0x00, 0x10, 0x00 } })), 2);
        const unsigned char expectG[] = { 0x80, 0x10 };
        CHECK(g && same(g, expectG, 2));
        Loaded rgb16 = load_mem(build_png(1, 1, 16, 2, raw_rows({ Bytes{ 0xFF, 0xEE, 0x00, 0x11, 0x7F, 0x80 } })));
        const unsigned char expect16[] = { 0xFF, 0x00, 0x7F };
        CHECK(rgb16 && rgb16.src == 3 && same(rgb16, expect16, 3));
    }
    // Palette without tRNS has 3 source channels; fewer palette entries than indices read as opaque black.
    {
        const Bytes png = build_png(3, 1, 8, 3, raw_rows({ Bytes{ 0, 1, 9 } }),
                                    { { "PLTE", Bytes{ 200, 100, 50, 1, 2, 3 } } });
        Loaded l = load_mem(png);
        const unsigned char expect[] = { 200, 100, 50, 1, 2, 3, 0, 0, 0 };
        CHECK(l && l.src == 3 && same(l, expect, 9));
    }
    // Every filter type on a multi-row RGBA image, built by hand: Sub, Up, Average, Paeth.
    // Rows are 2 pixels (8 bytes); filtered values computed here from the spec.
    {
        const unsigned char r0[8] = { 10, 20, 30, 40, 50, 60, 70, 80 };
        const unsigned char r1[8] = { 12, 25, 31, 47, 60, 61, 90, 85 };
        const unsigned char r2[8] = { 100, 90, 80, 70, 60, 50, 40, 30 };
        const unsigned char r3[8] = { 0, 255, 0, 255, 128, 64, 32, 16 };
        Bytes raw;
        // row 0: Sub (type 1), previous row is zero
        raw.push_back(1);
        for (int i = 0; i < 8; i++) raw.push_back((unsigned char)(r0[i] - (i >= 4 ? r0[i - 4] : 0)));
        // row 1: Up (type 2)
        raw.push_back(2);
        for (int i = 0; i < 8; i++) raw.push_back((unsigned char)(r1[i] - r0[i]));
        // row 2: Average (type 3)
        raw.push_back(3);
        for (int i = 0; i < 8; i++) {
            const unsigned a = i >= 4 ? r2[i - 4] : 0, b = r1[i];
            raw.push_back((unsigned char)(r2[i] - (a + b) / 2));
        }
        // row 3: Paeth (type 4)
        raw.push_back(4);
        for (int i = 0; i < 8; i++) {
            const int a = i >= 4 ? r3[i - 4] : 0, b = r2[i], c = i >= 4 ? r2[i - 4] : 0;
            const int p = a + b - c, pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
            const int pred = (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c);
            raw.push_back((unsigned char)(r3[i] - pred));
        }
        Loaded l = load_mem(build_png(2, 4, 8, 6, raw));
        Bytes expect;
        for (const unsigned char* r : { r0, r1, r2, r3 }) expect.insert(expect.end(), r, r + 8);
        CHECK(l && l.src == 4 && same(l, expect.data(), expect.size()));
    }
}

int main() {
    const fs::path dir = make_temp_dir();

    test_roundtrips(dir);
    test_files(dir);
    test_channel_conversions();
    test_stride_and_orientation();
    test_failures(dir);
    test_independent_pngs(dir);
    test_builder_cases();

    png_loader::set_flip_vertically_on_load(0);
    std::error_code ec;
    fs::remove_all(dir, ec);

    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
