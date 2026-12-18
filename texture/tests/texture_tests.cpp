// SPDX-License-Identifier: MIT
// CPU tests for texture.h: format detection, decoding of PNG, JPEG and WebP,
// files, zip entries, row flipping, mip counts and the inventory. No GPU.
//
// Usage: texture_tests <jpeg_loader/tests/data> <webp_loader/tests/data>
// The two folders hold the decoders' own test pictures and reference pixels.
// sys_log is replaced by the stub below, which records every line.
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "microtest.h"
#include "jpeg_loader.h"
#include "png_loader.h"
#include "sys_log.h"
#include "texture.h"
#include "zip_reader.h"

namespace fs = std::filesystem;

// ---------------------------------------------------------------- log stub

struct Line { Log::Level level; std::string text; };
static std::vector<Line> g_lines;

namespace Log {
void write(Level level, const char*, const char*, int, const char* format, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, format);
    std::vsnprintf(buf, sizeof(buf), format, ap);
    va_end(ap);
    g_lines.push_back({ level, buf });
}
}

static int CountLines(Log::Level level, const char* needle)
{
    int n = 0;
    for (const Line& l : g_lines)
        if (l.level == level && l.text.find(needle) != std::string::npos)
            ++n;
    return n;
}

// ---------------------------------------------------------------- helpers

static fs::path g_jpegData, g_webpData, g_scratch;

static std::vector<uint8_t> ReadBytes(const fs::path& p)
{
    std::ifstream in(p, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

static bool WriteBytes(const fs::path& p, const std::vector<uint8_t>& bytes)
{
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()), (std::streamsize)bytes.size());
    return out.good();
}

// A 3x2 RGBA picture in which every byte is different, top row first.
static std::vector<uint8_t> Pixels3x2()
{
    std::vector<uint8_t> px(3 * 2 * 4);
    for (size_t i = 0; i < px.size(); ++i)
        px[i] = (uint8_t)(10 + i * 9);
    return px;
}

static std::vector<uint8_t> Png3x2()
{
    std::vector<uint8_t> file;
    const std::vector<uint8_t> px = Pixels3x2();
    png_loader::write_png_to_memory(file, 3, 2, 4, px.data());
    return file;
}

// ---------------------------------------------------------------- tests

static void DetectsFormats()
{
    const std::vector<uint8_t> png = Png3x2();
    CHECK(tex::DetectFormat(png.data(), png.size()) == tex::FileFormat::Png);

    const uint8_t jpeg[12] = { 0xFF, 0xD8, 0xFF, 0xE0, 0, 16, 'J', 'F', 'I', 'F', 0, 1 };
    CHECK(tex::DetectFormat(jpeg, sizeof(jpeg)) == tex::FileFormat::Jpeg);

    const uint8_t webp[12] = { 'R', 'I', 'F', 'F', 1, 2, 3, 4, 'W', 'E', 'B', 'P' };
    CHECK(tex::DetectFormat(webp, sizeof(webp)) == tex::FileFormat::Webp);

    const uint8_t wave[12] = { 'R', 'I', 'F', 'F', 1, 2, 3, 4, 'W', 'A', 'V', 'E' };
    CHECK(tex::DetectFormat(wave, sizeof(wave)) == tex::FileFormat::Unknown);
    CHECK(tex::DetectFormat(png.data(), 11) == tex::FileFormat::Unknown);   // too short to tell
    CHECK(tex::DetectFormat(nullptr, 100) == tex::FileFormat::Unknown);

    CHECK(std::strcmp(tex::FileFormatName(tex::FileFormat::Png), "PNG") == 0);
    CHECK(std::strcmp(tex::FileFormatName(tex::FileFormat::Unknown), "unknown") == 0);
}

static void CountsMipLevels()
{
    CHECK_EQ(tex::MipLevelCount(1, 1), 1u);
    CHECK_EQ(tex::MipLevelCount(2, 2), 2u);
    CHECK_EQ(tex::MipLevelCount(3, 1), 2u);
    CHECK_EQ(tex::MipLevelCount(64, 64), 7u);
    CHECK_EQ(tex::MipLevelCount(1024, 600), 11u);
    CHECK_EQ(tex::MipLevelCount(1, 1025), 11u);
    CHECK_EQ(tex::MipLevelCount(0, 8), 0u);
    CHECK_EQ(tex::MipLevelCount(8, -1), 0u);
}

static void FlipsRows()
{
    // 2 wide, 3 high: rows A, B, C become C, B, A; the texels in a row keep their order.
    std::vector<uint8_t> px(2 * 3 * 4);
    for (size_t i = 0; i < px.size(); ++i)
        px[i] = (uint8_t)i;
    const std::vector<uint8_t> before = px;
    tex::FlipRows(px.data(), 2, 3);
    CHECK(std::memcmp(px.data(), before.data() + 16, 8) == 0);
    CHECK(std::memcmp(px.data() + 8, before.data() + 8, 8) == 0);
    CHECK(std::memcmp(px.data() + 16, before.data(), 8) == 0);
    tex::FlipRows(px.data(), 2, 3);
    CHECK(px == before);

    // One row, no rows and a null pointer change nothing and do not crash.
    std::vector<uint8_t> one = { 1, 2, 3, 4, 5, 6, 7, 8 };
    tex::FlipRows(one.data(), 2, 1);
    CHECK(one[0] == 1 && one[7] == 8);
    tex::FlipRows(one.data(), 2, 0);
    tex::FlipRows(nullptr, 2, 2);

    tex::Image image;
    image.width = 1;
    image.height = 2;
    image.rgba = { 1, 2, 3, 4, 5, 6, 7, 8 };
    tex::FlipRows(image);
    CHECK(image.rgba[0] == 5 && image.rgba[4] == 1);
}

static void DecodesPng()
{
    const std::vector<uint8_t> file = Png3x2();
    tex::Image image;
    std::string why = "stale";
    CHECK(tex::DecodeImage(file.data(), file.size(), image, &why));
    CHECK(why.empty());
    CHECK_EQ(image.width, 3);
    CHECK_EQ(image.height, 2);
    CHECK_EQ(image.sourceChannels, 4);
    CHECK(image.rgba == Pixels3x2());      // top row first, straight alpha, untouched

    // A gray PNG becomes RGBA with the gray in all three channels and alpha 255.
    const uint8_t gray[4] = { 0, 80, 160, 255 };
    std::vector<uint8_t> grayFile;
    CHECK(png_loader::write_png_to_memory(grayFile, 2, 2, 1, gray));
    CHECK(tex::DecodeImage(grayFile.data(), grayFile.size(), image));
    CHECK_EQ(image.sourceChannels, 1);
    CHECK_EQ(image.rgba.size(), (size_t)16);
    CHECK(image.rgba[4] == 80 && image.rgba[5] == 80 && image.rgba[6] == 80 && image.rgba[7] == 255);
    CHECK(image.rgba[12] == 255 && image.rgba[15] == 255);

    // No reason pointer is fine.
    CHECK(tex::DecodeImage(file.data(), file.size(), image, nullptr));
}

static void DecodesJpeg()
{
    const std::vector<uint8_t> file = ReadBytes(g_jpegData / "gradient_17x33_c_base_ss0_q90_noopt.jpg");
    CHECK(!file.empty());
    // What the decoder itself gives for three channels: DecodeImage must add
    // an opaque alpha to exactly those values.
    int rw = 0, rh = 0, rc = 0;
    unsigned char* rgb = jpeg_loader::load_from_memory(file.data(), (int)file.size(), &rw, &rh, &rc, jpeg_loader::rgb);
    CHECK(rgb != nullptr && rw == 17 && rh == 33);
    const std::vector<uint8_t> want(rgb, rgb + (rgb ? (size_t)(17 * 33 * 3) : 0));
    jpeg_loader::image_free(rgb);
    tex::Image image;
    std::string why;
    CHECK(tex::DecodeImage(file.data(), file.size(), image, &why));
    CHECK_EQ(image.width, 17);
    CHECK_EQ(image.height, 33);
    CHECK_EQ(image.sourceChannels, 3);
    bool same = image.rgba.size() == (size_t)(17 * 33 * 4) && want.size() == (size_t)(17 * 33 * 3);
    for (size_t i = 0; same && i < (size_t)(17 * 33); ++i)
        same = image.rgba[i * 4] == want[i * 3] && image.rgba[i * 4 + 1] == want[i * 3 + 1] &&
               image.rgba[i * 4 + 2] == want[i * 3 + 2] && image.rgba[i * 4 + 3] == 255;
    CHECK(same);
}

static void DecodesWebp()
{
    const std::vector<uint8_t> file = ReadBytes(g_webpData / "lossless_alpha_17x33.webp");
    const std::vector<uint8_t> want = ReadBytes(g_webpData / "lossless_alpha_17x33.rgba");
    CHECK(!file.empty());
    tex::Image image;
    CHECK(tex::DecodeImage(file.data(), file.size(), image));
    CHECK_EQ(image.width, 17);
    CHECK_EQ(image.height, 33);
    CHECK_EQ(image.sourceChannels, 4);
    CHECK(image.rgba == want);

    const std::vector<uint8_t> lossy = ReadBytes(g_webpData / "lossy_64x48_q10.webp");
    const std::vector<uint8_t> lossyWant = ReadBytes(g_webpData / "lossy_64x48_q10.rgba");
    CHECK(tex::DecodeImage(lossy.data(), lossy.size(), image));
    CHECK_EQ(image.width, 64);
    CHECK_EQ(image.height, 48);
    CHECK(image.rgba == lossyWant);
}

static void RefusesBadData()
{
    tex::Image image;
    image.width = 9;                       // a failed call must clear what was there
    image.rgba = { 1, 2, 3, 4 };
    std::string why;

    CHECK(!tex::DecodeImage(nullptr, 10, image, &why));
    CHECK(image.empty() && image.width == 0 && !why.empty());

    const std::vector<uint8_t> file = Png3x2();
    CHECK(!tex::DecodeImage(file.data(), 0, image, &why));
    CHECK(!why.empty());

    // Truncated: the signature is there, the pixels are not.
    why.clear();
    CHECK(!tex::DecodeImage(file.data(), file.size() / 2, image, &why));
    CHECK(image.empty());
    CHECK(why.rfind("PNG: ", 0) == 0);

    // Not a picture at all.
    const std::string text = "This is a text file, not a picture.";
    why.clear();
    CHECK(!tex::DecodeImage(reinterpret_cast<const uint8_t*>(text.data()), text.size(), image, &why));
    CHECK(why == "not a PNG, JPEG or WebP file");

    // A JPEG signature with nothing behind it.
    const uint8_t jpeg[16] = { 0xFF, 0xD8, 0xFF, 0xE0, 0, 16, 'J', 'F', 'I', 'F', 0, 1, 0, 0, 0, 0 };
    why.clear();
    CHECK(!tex::DecodeImage(jpeg, sizeof(jpeg), image, &why));
    CHECK(why.rfind("JPEG: ", 0) == 0);

    // An animated or broken WebP container.
    const uint8_t webp[16] = { 'R', 'I', 'F', 'F', 8, 0, 0, 0, 'W', 'E', 'B', 'P', 'X', 'X', 'X', 'X' };
    why.clear();
    CHECK(!tex::DecodeImage(webp, sizeof(webp), image, &why));
    CHECK(why.rfind("WebP: ", 0) == 0);

    CHECK_EQ(CountLines(Log::Level::Error, ""), 0);   // the reading functions never log
}

static void ReadsFiles()
{
    const fs::path file = g_scratch / "three_by_two.png";
    CHECK(WriteBytes(file, Png3x2()));
    tex::Image image;
    std::string why;
    CHECK(tex::ReadImage(file, image, &why));
    CHECK(image.rgba == Pixels3x2());

    // A name outside ASCII (e acute and a CJK character).
    const fs::path odd = g_scratch / fs::path(L"caf\u00E9_\u56FE.png");
    CHECK(WriteBytes(odd, Png3x2()));
    CHECK(tex::ReadImage(odd, image, &why));
    CHECK_EQ(image.width, 3);

    CHECK(!tex::ReadImage(g_scratch / "no_such_file.png", image, &why));
    CHECK(why == "cannot open the file");
    CHECK(image.empty());

    const fs::path empty = g_scratch / "empty.png";
    CHECK(WriteBytes(empty, {}));
    CHECK(!tex::ReadImage(empty, image, &why));
    CHECK(why == "the file is empty");

    // A folder is not a file.
    CHECK(!tex::ReadImage(g_scratch, image, &why));
    CHECK(!why.empty());
}

static void ReadsZipEntries()
{
    const fs::path zipPath = g_scratch / "art.zip";
    const std::vector<uint8_t> png = Png3x2();
    const std::string note = "not a picture";
    {
        ZipWriter w;
        CHECK(w.open(zipPath, ZipWriteMode::Create));
        CHECK(w.add("art/pic.png", png.data(), png.size()));
        CHECK(w.add("notes.txt", reinterpret_cast<const uint8_t*>(note.data()), note.size()));
        CHECK(w.close());
    }
    tex::Image image;
    std::string why;
    CHECK(tex::ReadImageFromZip(zipPath, "art/pic.png", image, &why));
    CHECK(image.rgba == Pixels3x2());
    CHECK(tex::ReadImageFromZip(zipPath, "pic.png", image, &why));          // folder optional
    CHECK(tex::ReadImageFromZip(zipPath, "ART\\PIC.PNG", image, &why));     // case and slash
    CHECK_EQ(image.height, 2);

    CHECK(!tex::ReadImageFromZip(zipPath, "ship.png", image, &why));
    CHECK(why == "zip: no entry named 'ship.png'");
    CHECK(image.empty());

    CHECK(!tex::ReadImageFromZip(zipPath, "notes.txt", image, &why));
    CHECK(why == "not a PNG, JPEG or WebP file");

    CHECK(!tex::ReadImageFromZip(g_scratch / "missing.zip", "pic.png", image, &why));
    CHECK(why.rfind("zip: ", 0) == 0);

    // A file that is not a zip.
    CHECK(!tex::ReadImageFromZip(g_scratch / "three_by_two.png", "pic.png", image, &why));
    CHECK(why.rfind("zip: ", 0) == 0);
}

static void UploadHelpersLog()
{
    g_lines.clear();
    tex::Options flip;
    flip.flipRows = true;
    tex::Image image;

    // flipRows is applied by the helpers the texture classes share.
    CHECK(tex::detail::ReadForUpload(g_scratch / "three_by_two.png", flip, image, "Test"));
    const std::vector<uint8_t> px = Pixels3x2();
    CHECK(std::memcmp(image.rgba.data(), px.data() + 12, 12) == 0);
    CHECK(std::memcmp(image.rgba.data() + 12, px.data(), 12) == 0);
    CHECK(tex::detail::ReadForUpload(g_scratch / "three_by_two.png", tex::Options(), image, "Test"));
    CHECK(image.rgba == px);
    CHECK_EQ((int)g_lines.size(), 0);

    // A failure is one error line that names the caller, the file and the reason.
    CHECK(!tex::detail::ReadForUpload(g_scratch / "no_such_file.png", flip, image, "Test"));
    CHECK_EQ((int)g_lines.size(), 1);
    CHECK_EQ(CountLines(Log::Level::Error, "Test: '"), 1);
    CHECK_EQ(CountLines(Log::Level::Error, "no_such_file.png': cannot open the file"), 1);

    g_lines.clear();
    std::string name;
    CHECK(tex::detail::ReadForUploadFromZip(g_scratch / "art.zip", "pic.png", flip, image, name, "Test"));
    const std::string tail = "art.zip|pic.png";
    CHECK(name.size() > tail.size() && name.compare(name.size() - tail.size(), tail.size(), tail) == 0);
    CHECK(std::memcmp(image.rgba.data(), px.data() + 12, 12) == 0);
    CHECK(!tex::detail::ReadForUploadFromZip(g_scratch / "art.zip", "ship.png", flip, image, name, "Test"));
    CHECK_EQ(CountLines(Log::Level::Error, "art.zip|ship.png': zip: no entry named 'ship.png'"), 1);

    g_lines.clear();
    const std::vector<uint8_t> file = Png3x2();
    CHECK(tex::detail::DecodeForUpload(file.data(), file.size(), flip, "memory picture", image, "Test"));
    CHECK(std::memcmp(image.rgba.data(), px.data() + 12, 12) == 0);
    CHECK(!tex::detail::DecodeForUpload(file.data(), 20, flip, "memory picture", image, "Test"));
    CHECK_EQ(CountLines(Log::Level::Error, "Test: 'memory picture': PNG: "), 1);

    CHECK(tex::detail::PixelsValid(px.data(), 3, 2, 24));
    CHECK(!tex::detail::PixelsValid(px.data(), 3, 2, 23));
    CHECK(!tex::detail::PixelsValid(px.data(), 0, 2, 0));
    CHECK(!tex::detail::PixelsValid(px.data(), 3, -2, 24));
    CHECK(!tex::detail::PixelsValid(nullptr, 3, 2, 24));
}

static void KeepsInventory()
{
    CHECK_EQ(tex::LiveCount(), 0);
    CHECK_EQ(tex::EstimatedBytes(), (size_t)0);
    CHECK(tex::Inventory().empty());

    const uint64_t a = tex::detail::InventoryAdd("ship.png", 4, 4, 3, tex::Api::OpenGL);
    const uint64_t b = tex::detail::InventoryAdd("tiles.png", 8, 2, 1, tex::Api::Vulkan);
    const uint64_t c = tex::detail::InventoryAdd("ship.png", 4, 4, 1, tex::Api::Vulkan);
    CHECK(a != 0 && b > a && c > b);
    CHECK_EQ(tex::LiveCount(), 3);
    CHECK_EQ(tex::LiveCountNamed("ship.png"), 2);          // loaded twice
    CHECK_EQ(tex::LiveCountNamed("tiles.png"), 1);
    CHECK_EQ(tex::LiveCountNamed("Ship.png"), 0);          // exact names only
    // 4x4 with three levels is 64 + 16 + 4 bytes; the others are one level.
    CHECK_EQ(tex::EstimatedBytes(), (size_t)(84 + 64 + 64));

    const std::vector<tex::InventoryEntry> list = tex::Inventory();
    CHECK_EQ(list.size(), (size_t)3);
    if (list.size() == 3) {
        CHECK(list[0].serial == a && list[1].serial == b && list[2].serial == c);   // oldest first
        CHECK(list[0].name == "ship.png" && list[0].api == tex::Api::OpenGL);
        CHECK_EQ(list[0].bytes, (size_t)84);
        CHECK(list[1].width == 8 && list[1].height == 2 && list[1].mipLevels == 1u);
        CHECK(list[1].api == tex::Api::Vulkan);
    }

    g_lines.clear();
    tex::LogInventory();
    CHECK_EQ((int)g_lines.size(), 4);
    CHECK_EQ(CountLines(Log::Level::Info, "ship.png"), 2);
    CHECK_EQ(CountLines(Log::Level::Info, "textures alive: 3"), 1);

    tex::detail::InventoryRemove(b);
    CHECK_EQ(tex::LiveCount(), 2);
    CHECK_EQ(tex::LiveCountNamed("tiles.png"), 0);
    tex::detail::InventoryRemove(b);                       // twice is harmless
    tex::detail::InventoryRemove(0);
    CHECK_EQ(tex::LiveCount(), 2);
    tex::detail::InventoryRemove(a);
    tex::detail::InventoryRemove(c);
    CHECK_EQ(tex::LiveCount(), 0);

    // Serials are never reused.
    const uint64_t d = tex::detail::InventoryAdd("", 1, 1, 1, tex::Api::OpenGL);
    CHECK(d > c);
    tex::detail::InventoryRemove(d);
}

// The sRGB curve, written out again here so the test does not lean on the
// module's own table.
static double SrgbToLinear(double s) { return s <= 0.04045 ? s / 12.92 : std::pow((s + 0.055) / 1.055, 2.4); }
static double LinearToSrgb(double l) { return l <= 0.0031308 ? l * 12.92 : 1.055 * std::pow(l, 1.0 / 2.4) - 0.055; }

static void PremultipliesAlpha()
{
    // Linear: plain multiply, rounded to nearest. Alpha itself never changes.
    std::vector<uint8_t> px = {
        200, 100, 50, 255,      // opaque: untouched
        200, 100, 50, 128,
        255, 255, 255, 1,
        200, 100, 50, 0,        // transparent: colour gone
    };
    tex::PremultiplyAlpha(px.data(), 4, 1, tex::ColorSpace::Linear);
    CHECK(px[0] == 200 && px[1] == 100 && px[2] == 50 && px[3] == 255);
    CHECK(px[4] == 100 && px[5] == 50 && px[6] == 25 && px[7] == 128);     // 100.4, 50.2, 25.1
    CHECK(px[8] == 1 && px[9] == 1 && px[10] == 1 && px[11] == 1);
    CHECK(px[12] == 0 && px[13] == 0 && px[14] == 0 && px[15] == 0);

    // sRGB: the multiply happens in linear light. Every colour and alpha pair
    // is within one step of the exact value, opaque is untouched, and
    // transparent is black.
    int worst = 0;
    bool opaqueSame = true, clearBlack = true, neverBrighter = true;
    for (int a = 0; a < 256; a += 5) {
        for (int c = 0; c < 256; ++c) {
            uint8_t one[4] = { (uint8_t)c, (uint8_t)c, (uint8_t)c, (uint8_t)a };
            tex::PremultiplyAlpha(one, 1, 1, tex::ColorSpace::SRGB);
            const double exact = LinearToSrgb(SrgbToLinear(c / 255.0) * (a / 255.0)) * 255.0;
            const int diff = std::abs((int)one[0] - (int)std::lround(exact));
            if (diff > worst) worst = diff;
            if (a == 255 && one[0] != c) opaqueSame = false;
            if (a == 0 && one[0] != 0) clearBlack = false;
            if (one[0] > c) neverBrighter = false;
            if (one[0] != one[1] || one[1] != one[2] || one[3] != a) worst = 99;
        }
    }
    CHECK(worst <= 1);
    CHECK(opaqueSame);
    CHECK(clearBlack);
    CHECK(neverBrighter);

    // Half alpha on white is brighter in sRGB than a plain multiply gives:
    // half the light is about 188, not 128.
    uint8_t white[4] = { 255, 255, 255, 128 };
    tex::PremultiplyAlpha(white, 1, 1, tex::ColorSpace::SRGB);
    CHECK(white[0] >= 187 && white[0] <= 189);

    // Nothing to do, and nothing to crash on.
    tex::PremultiplyAlpha(nullptr, 2, 2, tex::ColorSpace::SRGB);
    tex::PremultiplyAlpha(white, 0, 1, tex::ColorSpace::Linear);
    CHECK(white[3] == 128);

    // The upload helpers premultiply first, then flip the rows.
    std::vector<uint8_t> two = { 200, 200, 200, 128,      // row 0
                                 100, 100, 100, 255 };    // row 1
    tex::Options o;
    o.colorSpace = tex::ColorSpace::Linear;
    o.premultiply = true;
    o.flipRows = true;
    tex::detail::PrepareForUpload(two.data(), 1, 2, o);
    CHECK(two[0] == 100 && two[3] == 255);                // row 1 first, untouched
    CHECK(two[4] == 100 && two[7] == 128);                // row 0, multiplied
    tex::Options plain;
    tex::detail::PrepareForUpload(two.data(), 1, 2, plain);   // the default changes nothing
    CHECK(two[0] == 100 && two[4] == 100 && two[7] == 128);

    // A file read for upload with the option set comes back multiplied.
    const uint8_t src[8] = { 200, 100, 50, 128,  10, 20, 30, 255 };
    std::vector<uint8_t> file;
    CHECK(png_loader::write_png_to_memory(file, 2, 1, 4, src));
    tex::Image image;
    tex::Options pm;
    pm.colorSpace = tex::ColorSpace::Linear;
    pm.premultiply = true;
    CHECK(tex::detail::DecodeForUpload(file.data(), file.size(), pm, "pm", image, "Test"));
    CHECK(image.rgba[0] == 100 && image.rgba[1] == 50 && image.rgba[2] == 25 && image.rgba[3] == 128);
    CHECK(image.rgba[4] == 10 && image.rgba[7] == 255);
    // DecodeImage itself never multiplies.
    CHECK(tex::DecodeImage(file.data(), file.size(), image));
    CHECK(image.rgba[0] == 200 && image.rgba[3] == 128);
}

static void OptionsDefaults()
{
    const tex::Options o;
    CHECK(o.colorSpace == tex::ColorSpace::SRGB && o.filter == tex::Filter::Linear);
    CHECK(o.wrap == tex::Wrap::Clamp && o.mips && !o.flipRows && !o.premultiply);
    const tex::Options p = tex::PixelArt();
    CHECK(p.filter == tex::Filter::Nearest && !p.mips && p.colorSpace == tex::ColorSpace::SRGB);
}

int main(int argc, char** argv)
{
    if (argc < 3) {
        std::printf("usage: texture_tests <jpeg data folder> <webp data folder>\n");
        return 2;
    }
    g_jpegData = fs::path(argv[1]);
    g_webpData = fs::path(argv[2]);
    std::error_code ec;
    g_scratch = fs::temp_directory_path(ec) / "shared_texture_tests";
    fs::remove_all(g_scratch, ec);
    fs::create_directories(g_scratch, ec);

    DetectsFormats();
    CountsMipLevels();
    FlipsRows();
    DecodesPng();
    DecodesJpeg();
    DecodesWebp();
    RefusesBadData();
    ReadsFiles();
    ReadsZipEntries();
    UploadHelpersLog();
    KeepsInventory();
    PremultipliesAlpha();
    OptionsDefaults();

    fs::remove_all(g_scratch, ec);
    std::printf("\n%d checks, %d failures\n", g_tests, g_fails);
    return g_fails ? 1 : 0;
}
