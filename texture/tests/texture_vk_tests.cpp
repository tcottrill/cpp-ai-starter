// SPDX-License-Identifier: MIT
// GPU test for tex::TextureVK without a window: a headless vk_core context
// makes real textures and the texels are read back from the image.
//
// Prints "SKIP: <reason>" and exits 0 when the machine has no Vulkan 1.3
// device. sys_log is replaced by the stub below, which records every line.
//
// Usage: texture_vk_tests [--validation]
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "microtest.h"
#include "texture_vk.h"
#include "png_loader.h"
#include "sys_log.h"
#include "zip_reader.h"

namespace fs = std::filesystem;

// ---------------------------------------------------------------- log stubs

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

static int CountErrors(const char* needle)
{
    int n = 0;
    for (const Line& l : g_lines)
        if (l.level == Log::Level::Error && l.text.find(needle) != std::string::npos)
            ++n;
    return n;
}

struct CoreLine { int level; std::string text; };
static std::vector<CoreLine> g_core;
static int g_validationFindings = 0;

static void CoreLog(int level, const char* message)
{
    g_core.push_back({ level, message ? message : "" });
    if (message && std::strstr(message, "validation:") && level >= 1) {
        ++g_validationFindings;
        std::printf("  vk_core log[%d] %s\n", level, message);
    }
}

// ---------------------------------------------------------------- helpers

static fs::path g_scratch;

// Reads one mip level of an RGBA8 texture back into `out`.
static bool ReadLevel(VkContext& ctx, const VkTexture& tex, uint32_t level, std::vector<uint8_t>& out)
{
    out.clear();
    if (!ctx.vkCmdCopyImageToBuffer_)
        return false;
    const uint32_t w = std::max(1u, tex.width >> level);
    const uint32_t h = std::max(1u, tex.height >> level);
    const VkDeviceSize size = (VkDeviceSize)w * h * 4u;
    VkBufferRes rb;
    if (!VK_CreateBuffer(ctx, size, VK_BUFFER_USAGE_TRANSFER_DST_BIT, VkMemUse::GpuToCpu, rb))
        return false;
    bool ok = VK_BeginUpload(ctx);
    if (ok) {
        VkCommandBuffer cmd = VK_UploadCmd(ctx);
        VK_CmdImageBarrier(ctx, cmd, tex.image, VK_IMAGE_ASPECT_COLOR_BIT,
                           VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, level, 1);
        VkBufferImageCopy r{};
        r.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        r.imageSubresource.mipLevel = level;
        r.imageSubresource.layerCount = 1;
        r.imageExtent = { w, h, 1 };
        ctx.vkCmdCopyImageToBuffer_(cmd, tex.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb.buffer, 1, &r);
        VK_CmdImageBarrier(ctx, cmd, tex.image, VK_IMAGE_ASPECT_COLOR_BIT,
                           VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, level, 1);
        ok = VK_EndUpload(ctx);
    }
    if (ok && rb.mapped) {
        const uint8_t* p = static_cast<const uint8_t*>(rb.mapped);
        out.assign(p, p + size);
    }
    VK_DestroyBuffer(ctx, rb);
    return ok && !out.empty();
}

// 4 wide, 2 high, every byte different. Row 0 is bytes 0..15, row 1 is 16..31.
static std::vector<uint8_t> Pixels4x2()
{
    std::vector<uint8_t> px(4 * 2 * 4);
    for (size_t i = 0; i < px.size(); ++i)
        px[i] = (uint8_t)(7 + i * 7);
    return px;
}

static std::vector<uint8_t> RowsReversed(const std::vector<uint8_t>& px, int width)
{
    const size_t row = (size_t)width * 4u;
    std::vector<uint8_t> out;
    for (size_t at = px.size(); at >= row; at -= row)
        out.insert(out.end(), px.begin() + (std::ptrdiff_t)(at - row), px.begin() + (std::ptrdiff_t)at);
    return out;
}

static std::vector<uint8_t> PngOf(const std::vector<uint8_t>& px, int w, int h)
{
    std::vector<uint8_t> file;
    png_loader::write_png_to_memory(file, w, h, 4, px.data());
    return file;
}

static bool WriteBytes(const fs::path& p, const std::vector<uint8_t>& bytes)
{
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()), (std::streamsize)bytes.size());
    return out.good();
}

static bool Near(int got, int want, int tol) { return got >= want - tol && got <= want + tol; }

// ---------------------------------------------------------------- tests

static void CreatesFromPixels(VkContext& ctx)
{
    const std::vector<uint8_t> px = Pixels4x2();
    tex::Options plain;
    plain.colorSpace = tex::ColorSpace::Linear;
    plain.mips = false;

    tex::TextureVK t;
    CHECK(!t.valid());
    CHECK(t.Create(ctx, px.data(), px.size(), 4, 2, plain, "pixels"));
    CHECK(t.valid());
    CHECK(t.view() != VK_NULL_HANDLE && t.sampler() != VK_NULL_HANDLE);
    CHECK(t.vk().format == VK_FORMAT_R8G8B8A8_UNORM);
    CHECK_EQ(t.width(), 4);
    CHECK_EQ(t.height(), 2);
    CHECK_EQ(t.mipLevels(), 1u);
    CHECK(t.name() == "pixels");
    CHECK_EQ(tex::LiveCount(), 1);
    CHECK_EQ(tex::LiveCountNamed("pixels"), 1);

    // The first row given is the first row of the image (v = 0).
    std::vector<uint8_t> got;
    CHECK(ReadLevel(ctx, t.vk(), 0, got));
    CHECK(got == px);

    // flipRows puts the last row given first.
    tex::Options flipped = plain;
    flipped.flipRows = true;
    CHECK(t.Create(ctx, px.data(), px.size(), 4, 2, flipped, "pixels flipped"));
    CHECK_EQ(tex::LiveCount(), 1);                 // the first texture was destroyed
    CHECK(ReadLevel(ctx, t.vk(), 0, got));
    CHECK(got == RowsReversed(px, 4));

    t.Destroy();
    CHECK(!t.valid());
    CHECK(t.name().empty());
    CHECK_EQ(tex::LiveCount(), 0);
    t.Destroy();                                   // twice is harmless
}

static void AppliesOptions(VkContext& ctx)
{
    // 64x64, left half red, right half blue: the smallest level is their average.
    const int W = 64, H = 64;
    std::vector<uint8_t> px((size_t)W * H * 4);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            uint8_t* p = &px[((size_t)y * W + x) * 4];
            const bool left = x < W / 2;
            p[0] = left ? 255 : 0; p[1] = 0; p[2] = left ? 0 : 255; p[3] = 255;
        }

    tex::TextureVK srgb;
    CHECK(srgb.Create(ctx, px.data(), px.size(), W, H));          // the defaults
    CHECK(srgb.vk().format == VK_FORMAT_R8G8B8A8_SRGB);
    CHECK(srgb.options().mips && srgb.options().colorSpace == tex::ColorSpace::SRGB);
    // One level is allowed where the device cannot blit the format.
    CHECK(srgb.mipLevels() == tex::MipLevelCount(W, H) || srgb.mipLevels() == 1u);

    tex::Options linear;
    linear.colorSpace = tex::ColorSpace::Linear;
    linear.wrap = tex::Wrap::Repeat;
    tex::TextureVK lin;
    CHECK(lin.Create(ctx, px.data(), px.size(), W, H, linear));
    CHECK(lin.vk().format == VK_FORMAT_R8G8B8A8_UNORM);
    if (lin.mipLevels() == 7u) {
        std::vector<uint8_t> got;
        CHECK(ReadLevel(ctx, lin.vk(), 6, got));
        if (got.size() == 4)
            CHECK(Near(got[0], 128, 2) && Near(got[1], 0, 2) && Near(got[2], 128, 2) && Near(got[3], 255, 2));
    } else {
        std::printf("  SKIP mip content: the device made %u level(s)\n", lin.mipLevels());
    }

    tex::TextureVK pixelArt;
    CHECK(pixelArt.Create(ctx, px.data(), px.size(), W, H, tex::PixelArt()));
    CHECK_EQ(pixelArt.mipLevels(), 1u);
    CHECK(pixelArt.options().filter == tex::Filter::Nearest);

    CHECK_EQ(tex::LiveCount(), 3);
    // Each estimate counts every level at 4 bytes a texel.
    size_t want = 0;
    for (const tex::InventoryEntry& e : tex::Inventory()) {
        CHECK(e.api == tex::Api::Vulkan);
        CHECK(e.bytes >= (size_t)W * H * 4);
        want += e.bytes;
    }
    CHECK_EQ(tex::EstimatedBytes(), want);
}   // all three go out of scope here

static void LoadsFiles(VkContext& ctx)
{
    const std::vector<uint8_t> px = Pixels4x2();
    const std::vector<uint8_t> png = PngOf(px, 4, 2);
    tex::Options plain;
    plain.colorSpace = tex::ColorSpace::Linear;
    plain.mips = false;
    std::vector<uint8_t> got;

    tex::TextureVK fromMemory;
    CHECK(fromMemory.LoadFromMemory(ctx, png.data(), png.size(), plain, "memory picture"));
    CHECK(fromMemory.name() == "memory picture");
    CHECK(ReadLevel(ctx, fromMemory.vk(), 0, got));
    CHECK(got == px);

    const fs::path file = g_scratch / "four_by_two.png";
    CHECK(WriteBytes(file, png));
    tex::TextureVK fromFile;
    CHECK(fromFile.Load(ctx, file, plain));
    CHECK(fromFile.name().find("four_by_two.png") != std::string::npos);
    CHECK(ReadLevel(ctx, fromFile.vk(), 0, got));
    CHECK(got == px);

    // The same file a second time shows up as a duplicate name.
    tex::TextureVK again;
    CHECK(again.Load(ctx, file, plain));
    CHECK_EQ(tex::LiveCountNamed(fromFile.name()), 2);

    const fs::path zipPath = g_scratch / "art.zip";
    {
        ZipWriter w;
        CHECK(w.open(zipPath, ZipWriteMode::Create));
        CHECK(w.add("art/pic.png", png.data(), png.size()));
        CHECK(w.close());
    }
    tex::Options flipped = plain;
    flipped.flipRows = true;
    tex::TextureVK fromZip;
    CHECK(fromZip.LoadFromZip(ctx, zipPath, "pic.png", flipped));
    CHECK(fromZip.name().find("art.zip|pic.png") != std::string::npos);
    CHECK(ReadLevel(ctx, fromZip.vk(), 0, got));
    CHECK(got == RowsReversed(px, 4));

    CHECK_EQ(tex::LiveCount(), 4);
}

static void Updates(VkContext& ctx)
{
    const std::vector<uint8_t> px = Pixels4x2();
    std::vector<uint8_t> next = px;
    for (uint8_t& b : next)
        b = (uint8_t)(255 - b);
    tex::Options plain;
    plain.colorSpace = tex::ColorSpace::Linear;
    plain.mips = false;
    std::vector<uint8_t> got;

    tex::TextureVK t;
    CHECK(t.Create(ctx, px.data(), px.size(), 4, 2, plain));
    CHECK(t.Update(next.data(), next.size()));
    CHECK(ReadLevel(ctx, t.vk(), 0, got));
    CHECK(got == next);
    CHECK_EQ(tex::LiveCount(), 1);

    // A texture made with flipRows keeps flipping in Update.
    tex::Options flipped = plain;
    flipped.flipRows = true;
    CHECK(t.Create(ctx, px.data(), px.size(), 4, 2, flipped));
    CHECK(t.Update(next.data(), next.size()));
    CHECK(ReadLevel(ctx, t.vk(), 0, got));
    CHECK(got == RowsReversed(next, 4));

    // Wrong size, null pixels: refused, the texture stays as it was.
    g_lines.clear();
    CHECK(!t.Update(next.data(), next.size() - 4));
    CHECK(!t.Update(nullptr, next.size()));
    CHECK_EQ(CountErrors("Update needs 4x2 RGBA8"), 2);
    CHECK(t.valid());
    CHECK(ReadLevel(ctx, t.vk(), 0, got));
    CHECK(got == RowsReversed(next, 4));

    tex::TextureVK empty;
    CHECK(!empty.Update(next.data(), next.size()));
    CHECK_EQ(CountErrors("Update on an empty texture"), 1);
}

static void FailsCleanly(VkContext& ctx)
{
    const std::vector<uint8_t> px = Pixels4x2();
    CHECK_EQ(tex::LiveCount(), 0);

    // A failed call destroys what the object held and leaves it empty.
    tex::TextureVK t;
    CHECK(t.Create(ctx, px.data(), px.size(), 4, 2));
    g_lines.clear();
    CHECK(!t.Load(ctx, g_scratch / "no_such_file.png"));
    CHECK(!t.valid());
    CHECK_EQ(tex::LiveCount(), 0);
    CHECK_EQ(CountErrors("TextureVK: '"), 1);
    CHECK_EQ(CountErrors("no_such_file.png': cannot open the file"), 1);

    g_lines.clear();
    CHECK(!t.Create(ctx, px.data(), px.size() - 1, 4, 2, tex::Options(), "short"));
    CHECK(!t.Create(ctx, nullptr, px.size(), 4, 2));
    CHECK(!t.Create(ctx, px.data(), 0, 0, 0));
    CHECK_EQ(CountErrors("bad pixels"), 3);
    CHECK_EQ(CountErrors("'short'"), 1);

    g_lines.clear();
    const std::string text = "not a picture, but long enough to look at";
    CHECK(!t.LoadFromMemory(ctx, reinterpret_cast<const uint8_t*>(text.data()), text.size(), tex::Options(), "text"));
    CHECK_EQ(CountErrors("TextureVK: 'text': not a PNG, JPEG or WebP file"), 1);

    g_lines.clear();
    CHECK(!t.LoadFromZip(ctx, g_scratch / "art.zip", "ship.png"));
    CHECK_EQ(CountErrors("zip: no entry named 'ship.png'"), 1);

    CHECK(!t.valid());
    CHECK_EQ(tex::LiveCount(), 0);
}

static void Premultiplies(VkContext& ctx)
{
    // Two texels: half transparent, and opaque.
    const std::vector<uint8_t> px = { 200, 100, 50, 128,  10, 20, 30, 255 };
    const std::vector<uint8_t> want = { 100, 50, 25, 128,  10, 20, 30, 255 };
    tex::Options o;
    o.colorSpace = tex::ColorSpace::Linear;
    o.mips = false;
    o.premultiply = true;
    std::vector<uint8_t> got;

    tex::TextureVK t;
    CHECK(t.Create(ctx, px.data(), px.size(), 2, 1, o));
    CHECK(t.options().premultiply);
    CHECK(ReadLevel(ctx, t.vk(), 0, got));
    CHECK(got == want);

    // Update multiplies too: it takes straight alpha like Create.
    const std::vector<uint8_t> next = { 255, 255, 255, 0,  200, 100, 50, 128 };
    CHECK(t.Update(next.data(), next.size()));
    CHECK(ReadLevel(ctx, t.vk(), 0, got));
    CHECK(got == (std::vector<uint8_t>{ 0, 0, 0, 0,  100, 50, 25, 128 }));

    // From a file, with the rows flipped as well.
    const std::vector<uint8_t> rows = { 200, 100, 50, 128,      // row 0
                                        10, 20, 30, 255 };      // row 1
    const std::vector<uint8_t> png = PngOf(rows, 1, 2);
    o.flipRows = true;
    CHECK(t.LoadFromMemory(ctx, png.data(), png.size(), o, "pm"));
    CHECK(ReadLevel(ctx, t.vk(), 0, got));
    CHECK(got == (std::vector<uint8_t>{ 10, 20, 30, 255,  100, 50, 25, 128 }));

    // Without the option the texels are stored as given.
    tex::Options straight;
    straight.colorSpace = tex::ColorSpace::Linear;
    straight.mips = false;
    CHECK(t.Create(ctx, px.data(), px.size(), 2, 1, straight));
    CHECK(ReadLevel(ctx, t.vk(), 0, got));
    CHECK(got == px);
}

static void Moves(VkContext& ctx)
{
    const std::vector<uint8_t> px = Pixels4x2();
    tex::Options plain;
    plain.colorSpace = tex::ColorSpace::Linear;
    plain.mips = false;
    std::vector<uint8_t> got;

    tex::TextureVK a;
    CHECK(a.Create(ctx, px.data(), px.size(), 4, 2, plain, "a"));
    const VkImage image = a.vk().image;

    tex::TextureVK b(std::move(a));
    CHECK(!a.valid() && a.name().empty());
    CHECK(b.valid() && b.vk().image == image && b.name() == "a");
    CHECK_EQ(tex::LiveCount(), 1);
    CHECK(ReadLevel(ctx, b.vk(), 0, got));
    CHECK(got == px);

    // Move assignment destroys what the target held.
    tex::TextureVK c;
    CHECK(c.Create(ctx, px.data(), px.size(), 4, 2, plain, "c"));
    CHECK_EQ(tex::LiveCount(), 2);
    c = std::move(b);
    CHECK(!b.valid());
    CHECK(c.vk().image == image && c.name() == "a");
    CHECK_EQ(tex::LiveCount(), 1);
    CHECK_EQ(tex::LiveCountNamed("c"), 0);

    // Update still works after a move (the context pointer moved too).
    CHECK(c.Update(px.data(), px.size()));

    // A vector of textures moves them as it grows.
    std::vector<tex::TextureVK> many;
    for (int i = 0; i < 5; ++i) {
        many.emplace_back();
        CHECK(many.back().Create(ctx, px.data(), px.size(), 4, 2, plain));
    }
    CHECK_EQ(tex::LiveCount(), 6);
    many.clear();
    CHECK_EQ(tex::LiveCount(), 1);
}

int main(int argc, char** argv)
{
    VkInitInfo info;
    info.appName = "texture tests";
    for (int i = 1; i < argc; ++i)
        if (std::strcmp(argv[i], "--validation") == 0)
            info.validation = true;

    VK_SetLogCallback(CoreLog);
    VkContext ctx;
    if (!VK_Init(ctx, info)) {
        for (const CoreLine& l : g_core)
            if (l.level == 2 && (l.text.find("Vulkan runtime not found") != std::string::npos ||
                                 l.text.find("no Vulkan 1.3 device") != std::string::npos ||
                                 l.text.find("Vulkan 1.3 instance not supported") != std::string::npos)) {
                std::printf("SKIP: %s\n", l.text.c_str());
                return 0;
            }
        for (const CoreLine& l : g_core)
            if (l.level >= 1)
                std::printf("  vk_core log[%d] %s\n", l.level, l.text.c_str());
        std::printf("FAIL: headless VK_Init failed\n");
        return 1;
    }
    if (info.validation && !ctx.validationEnabled) {
        std::printf("SKIP: validation layer not installed\n");
        VK_Shutdown(ctx);
        return 77;
    }

    std::error_code ec;
    g_scratch = fs::temp_directory_path(ec) / "shared_texture_vk_tests";
    fs::remove_all(g_scratch, ec);
    fs::create_directories(g_scratch, ec);

    CreatesFromPixels(ctx);
    AppliesOptions(ctx);
    LoadsFiles(ctx);
    Updates(ctx);
    FailsCleanly(ctx);
    Premultiplies(ctx);
    Moves(ctx);

    // Everything is destroyed: nothing in the inventory, and once the deferred
    // objects are flushed, no allocation left in the device.
    CHECK_EQ(tex::LiveCount(), 0);
    CHECK_EQ(ctx.vkDeviceWaitIdle_(ctx.device), VK_SUCCESS);
    VK_FlushDeferred(ctx);
    CHECK_EQ(VK_DebugLiveAllocationCount(ctx), 0u);
    VK_Shutdown(ctx);
    CHECK_EQ(g_validationFindings, 0);

    fs::remove_all(g_scratch, ec);
    std::printf("\n%d checks, %d failures%s\n", g_tests, g_fails, info.validation ? " (validation on)" : "");
    return g_fails ? 1 : 0;
}
