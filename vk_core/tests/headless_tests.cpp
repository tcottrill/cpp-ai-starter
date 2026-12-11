// SPDX-License-Identifier: MIT
// GPU tests for vk_core that need no window: init, shutdown, device choice,
// logging, the headless frame API, memory, uploads, textures, shaders and the
// pipeline cache; with headless_device_tests.cpp (images, UNDEFINED barriers
// on reused attachments, optional device features and extensions), which this
// file runs and whose checks it counts. Prints "SKIP: <reason>" and exits 0 when the machine has no
// Vulkan 1.3 device, and exits 77 with "SKIP: validation layer not installed"
// when --validation is asked for and the layer is missing.
//
// Usage: headless_tests [--validation] [--verbose]
//   --validation  enables the Khronos layer; any validation error fails the run
//   --verbose     prints every module log line
//
// Scratch files (pipeline cache, a SPIR-V file) go next to the executable.
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "microtest.h"
#include "vk_core.h"
#include "headless_support.h"
// Module-private, for test hooks only: the upload submit counter and the
// frame code's deferred-destroy drain.
#include "vk_internal.h"
#include "smoke_shaders/test_trivial_vert.spv.inc"

// ---------------------------------------------------------------- harness
// Shared with headless_device_tests.cpp through headless_support.h.

std::vector<LogLine> g_log;
static bool g_verbose = false;
static bool g_validation = false;
static uint32_t g_validationErrors = 0;
static uint32_t g_validationWarnings = 0;
static std::string g_tmpDir = ".";

void CaptureLog(int level, const char* message)
{
    g_log.push_back({ level, message ? message : "" });
    // Validation findings are failures and must be seen; the rest only on request.
    const bool isValidation = message && std::strstr(message, "validation:") != nullptr;
    if (g_verbose || (isValidation && level >= 1))
        std::printf("  log[%d] %s\n", level, message ? message : "");
}

bool LogHas(int level, const char* needle)
{
    for (const LogLine& l : g_log)
        if (l.level == level && l.text.find(needle) != std::string::npos)
            return true;
    return false;
}

bool LogHasLevel(int level)
{
    for (const LogLine& l : g_log)
        if (l.level == level)
            return true;
    return false;
}

void SetEnv(const char* name, const char* value)
{
#ifdef _WIN32
    _putenv_s(name, value ? value : "");   // "" removes the variable
#else
    if (value) setenv(name, value, 1); else unsetenv(name);
#endif
}

VkInitInfo HeadlessInfo()
{
    VkInitInfo info;
    info.appName = "vk_core headless tests";
    info.validation = g_validation;
    return info;
}

// Shuts down and keeps the validation tally, which VK_Shutdown leaves in ctx.
// Only a live context adds to it: a no-op shutdown leaves the count of the
// previous shutdown in ctx, which was already added.
//
// leak_check: every test must have destroyed what it made, so once the
// deferred objects are flushed VMA must report no live allocation.
void Shutdown(VkContext& ctx)
{
    const bool live = ctx.impl != nullptr;
    if (live && ctx.device) {
        VK_FlushDeferred(ctx);
        CHECK_EQ(VK_DebugLiveAllocationCount(ctx), 0u);
    }
    VK_Shutdown(ctx);
    if (live) {
        g_validationErrors += ctx.validationErrorCount;
        g_validationWarnings += ctx.validationWarningCount;
    }
}

static bool AllHandlesNull(const VkContext& c)
{
    bool ok = c.instance == VK_NULL_HANDLE && c.phys == VK_NULL_HANDLE &&
              c.device == VK_NULL_HANDLE && c.surface == VK_NULL_HANDLE &&
              c.gfxQueue == VK_NULL_HANDLE && c.presentQueue == VK_NULL_HANDLE &&
              c.cmdPool == VK_NULL_HANDLE && c.cmdBuffers.empty() &&
              c.uploadPool == VK_NULL_HANDLE && c.uploadCmd == VK_NULL_HANDLE &&
              c.uploadFence == VK_NULL_HANDLE && c.pipelineCache == VK_NULL_HANDLE &&
              c.impl == nullptr && !c.deviceLost && !c.headless &&
              c.vkGetInstanceProcAddr_ == nullptr && c.vkCreateDevice_ == nullptr &&
              c.vkDestroyDevice_ == nullptr && c.vkCmdDraw_ == nullptr;
    for (uint32_t i = 0; i < VkContext::kFramesInFlight; ++i)
        ok = ok && c.imageAvailable[i] == VK_NULL_HANDLE && c.inFlight[i] == VK_NULL_HANDLE;
    return ok;
}

// ---------------------------------------------------------------- tests

static void init_shutdown_twice()
{
    VkContext ctx;
    for (int round = 0; round < 2; ++round) {
        CHECK(VK_Init(ctx, HeadlessInfo()));
        CHECK(ctx.instance != VK_NULL_HANDLE);
        CHECK(ctx.device != VK_NULL_HANDLE);
        CHECK(ctx.gfxQueue != VK_NULL_HANDLE);
        CHECK(ctx.headless);
        CHECK(ctx.surface == VK_NULL_HANDLE);
        CHECK(ctx.presentQueue == VK_NULL_HANDLE);
        CHECK(ctx.impl != nullptr);
        CHECK_EQ(ctx.cmdBuffers.size(), (size_t)VkContext::kFramesInFlight);
        CHECK(ctx.uploadPool != VK_NULL_HANDLE && ctx.uploadCmd != VK_NULL_HANDLE &&
              ctx.uploadFence != VK_NULL_HANDLE);
        for (uint32_t i = 0; i < VkContext::kFramesInFlight; ++i)
            CHECK(ctx.imageAvailable[i] != VK_NULL_HANDLE && ctx.inFlight[i] != VK_NULL_HANDLE);
        // Headless enables no surface or swapchain extension, so none of
        // their entry points may be loaded.
        CHECK(ctx.vkCreateSwapchainKHR_ == nullptr);
        CHECK(ctx.vkDestroySurfaceKHR_ == nullptr);
        CHECK(ctx.vkSetHdrMetadataEXT_ == nullptr);
        // Required core entries, including the 3D additions.
        CHECK(ctx.vkCmdDrawIndexed_ != nullptr && ctx.vkCmdResolveImage_ != nullptr &&
              ctx.vkFlushMappedMemoryRanges_ != nullptr && ctx.vkQueueSubmit2_ != nullptr);
        CHECK(ctx.maxSamples >= 1 && ctx.maxAnisotropy >= 1.0f);
        if (ctx.features.samplerAnisotropy)
            CHECK(ctx.maxAnisotropy > 1.0f);
        Shutdown(ctx);
        CHECK(AllHandlesNull(ctx));
    }
    // Shutting down a reset context is a no-op.
    Shutdown(ctx);
    CHECK(AllHandlesNull(ctx));
}

static void two_contexts()
{
    VkContext a, b;
    CHECK(VK_Init(a, HeadlessInfo()));
    CHECK(VK_Init(b, HeadlessInfo()));
    CHECK(a.device != VK_NULL_HANDLE && b.device != VK_NULL_HANDLE);
    CHECK(a.device != b.device);
    CHECK(a.impl != b.impl);
    CHECK_EQ(a.vkDeviceWaitIdle_(a.device), VK_SUCCESS);
    Shutdown(a);
    CHECK(AllHandlesNull(a));
    // b must not depend on anything a owned (the loader module included).
    CHECK(b.device != VK_NULL_HANDLE);
    CHECK_EQ(b.vkDeviceWaitIdle_(b.device), VK_SUCCESS);
    Shutdown(b);
    CHECK(AllHandlesNull(b));
}

static void double_init_fails()
{
    VkContext ctx;
    CHECK(VK_Init(ctx, HeadlessInfo()));
    const VkInstance inst = ctx.instance;
    const VkDevice dev = ctx.device;
    VkContextImpl* const impl = ctx.impl;
    g_log.clear();
    CHECK(!VK_Init(ctx, HeadlessInfo()));
    CHECK(LogHasLevel(2));
    CHECK(ctx.instance == inst && ctx.device == dev && ctx.impl == impl);
    CHECK_EQ(ctx.vkDeviceWaitIdle_(ctx.device), VK_SUCCESS);
    Shutdown(ctx);
    CHECK(AllHandlesNull(ctx));
}

static void headless_frame_is_skipped()
{
    VkFrame frame{};
    VkContext never;                 // never initialized: must not crash
    CHECK(VK_BeginFrame(never, frame) == VkFrameStatus::Skipped);

    VkContext ctx;
    CHECK(VK_Init(ctx, HeadlessInfo()));
    for (int i = 0; i < 3; ++i)
        CHECK(VK_BeginFrame(ctx, frame) == VkFrameStatus::Skipped);
    CHECK(frame.cmd == VK_NULL_HANDLE);
    Shutdown(ctx);
}

// No swapchain, nothing to pace: false even when presentMode names a mode that
// would need a limiter (set by hand here, so the answer cannot come from FIFO).
static void needs_frame_limiter_without_swapchain()
{
    VkContext never;                 // never initialized
    CHECK(!VK_NeedsFrameLimiter(never));
    never.presentMode = VK_PRESENT_MODE_MAILBOX_KHR;
    CHECK(!VK_NeedsFrameLimiter(never));

    VkContext ctx;
    CHECK(VK_Init(ctx, HeadlessInfo()));
    CHECK(!VK_NeedsFrameLimiter(ctx));
    ctx.presentMode = VK_PRESENT_MODE_IMMEDIATE_KHR;
    CHECK(!VK_NeedsFrameLimiter(ctx));
    ctx.presentMode = VK_PRESENT_MODE_MAILBOX_KHR;
    CHECK(!VK_NeedsFrameLimiter(ctx));
    Shutdown(ctx);
}

static void check_result()
{
    VkContext ctx;
    CHECK(VK_Init(ctx, HeadlessInfo()));
    g_log.clear();
    CHECK(VK_CheckResult(ctx, VK_SUCCESS, "test success"));
    CHECK(!ctx.deviceLost);
    CHECK(!LogHasLevel(2));
    CHECK(!VK_CheckResult(ctx, VK_ERROR_OUT_OF_DEVICE_MEMORY, "test oom"));
    CHECK(!ctx.deviceLost);
    CHECK(LogHas(2, "test oom"));
    CHECK(!VK_CheckResult(ctx, VK_ERROR_DEVICE_LOST, "test lost"));
    CHECK(ctx.deviceLost);
    VkFrame frame{};
    CHECK(VK_BeginFrame(ctx, frame) == VkFrameStatus::DeviceLost);
    // The device is not really lost, so shutdown must still be clean, and a
    // re-init starts with the latch cleared.
    Shutdown(ctx);
    CHECK(AllHandlesNull(ctx));
    CHECK(VK_Init(ctx, HeadlessInfo()));
    CHECK(!ctx.deviceLost);
    CHECK(VK_BeginFrame(ctx, frame) == VkFrameStatus::Skipped);
    Shutdown(ctx);
}

static void device_override()
{
    VkContext ctx;

    // Index 0 of the enumeration order. Only success is asserted: device 0
    // may be unusable on another machine, and then scoring picks one.
    SetEnv("VK_CORE_DEVICE", "0");
    g_log.clear();
    CHECK(VK_Init(ctx, HeadlessInfo()));
    VkPhysicalDeviceProperties props{};
    if (ctx.phys)
        ctx.vkGetPhysicalDeviceProperties_(ctx.phys, &props);
    Shutdown(ctx);

    // A case-insensitive name substring selects the same device.
    std::string sub(props.deviceName);
    if (sub.size() > 6) sub = sub.substr(sub.size() - 6);
    for (char& ch : sub) ch = (char)std::tolower((unsigned char)ch);
    SetEnv("VK_CORE_DEVICE", sub.c_str());
    g_log.clear();
    CHECK(VK_Init(ctx, HeadlessInfo()));
    CHECK(!LogHas(1, "VK_CORE_DEVICE"));
    // Each instance hands out its own VkPhysicalDevice handles, so the same
    // GPU is recognised by its ids and name.
    VkPhysicalDeviceProperties props2{};
    if (ctx.phys)
        ctx.vkGetPhysicalDeviceProperties_(ctx.phys, &props2);
    CHECK(props2.vendorID == props.vendorID && props2.deviceID == props.deviceID &&
          std::strcmp(props2.deviceName, props.deviceName) == 0);
    Shutdown(ctx);

    // No match: warn, then fall back to scoring.
    SetEnv("VK_CORE_DEVICE", "no-such-gpu");
    g_log.clear();
    CHECK(VK_Init(ctx, HeadlessInfo()));
    CHECK(LogHas(1, "VK_CORE_DEVICE"));
    CHECK(ctx.device != VK_NULL_HANDLE);
    Shutdown(ctx);

    // An index past the end behaves the same.
    SetEnv("VK_CORE_DEVICE", "99");
    g_log.clear();
    CHECK(VK_Init(ctx, HeadlessInfo()));
    CHECK(LogHas(1, "VK_CORE_DEVICE"));
    Shutdown(ctx);

    SetEnv("VK_CORE_DEVICE", nullptr);
}

static void log_callback()
{
    VkContext ctx;
    g_log.clear();
    CHECK(VK_Init(ctx, HeadlessInfo()));
    CHECK(LogHasLevel(0));
    Shutdown(ctx);

    // No callback: the module stays silent and still works.
    VK_SetLogCallback(nullptr);
    g_log.clear();
    CHECK(VK_Init(ctx, HeadlessInfo()));
    Shutdown(ctx);
    CHECK(g_log.empty());
    VK_SetLogCallback(CaptureLog);
}

// A failure after the device exists (forced through the module's test hook)
// must leave every public handle null, and the same struct must init again.
static void failed_init_then_reinit()
{
    VkContext ctx;
    SetEnv("VK_CORE_TEST_FAIL", "command_objects");
    g_log.clear();
    CHECK(!VK_Init(ctx, HeadlessInfo()));
    SetEnv("VK_CORE_TEST_FAIL", nullptr);
    CHECK(LogHas(2, "forced failure"));
    CHECK(AllHandlesNull(ctx));
    // The failed init's teardown may raise validation messages (a leak would);
    // VK_Init resets the counts, so collect them now.
    g_validationErrors += ctx.validationErrorCount;
    g_validationWarnings += ctx.validationWarningCount;

    CHECK(VK_Init(ctx, HeadlessInfo()));
    CHECK(ctx.uploadFence != VK_NULL_HANDLE);
    Shutdown(ctx);
    CHECK(AllHandlesNull(ctx));
}

// Only with --validation: proves the messenger counts errors, so a clean run
// means something. A wrong sType is caught by the layer and ignored by drivers.
static void validation_counts_errors()
{
    if (!g_validation)
        return;
    VkContext ctx;
    CHECK(VK_Init(ctx, HeadlessInfo()));
    if (!ctx.validationEnabled) {
        Shutdown(ctx);
        return;
    }
    const uint32_t before = ctx.validationErrorCount;
    VkFenceCreateInfo bad{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    VkFence fence = VK_NULL_HANDLE;
    std::printf("  (one validation error expected next)\n");
    if (ctx.vkCreateFence_(ctx.device, &bad, nullptr, &fence) == VK_SUCCESS && fence)
        ctx.vkDestroyFence_(ctx.device, fence, nullptr);
    CHECK(ctx.validationErrorCount > before);
    ctx.validationErrorCount = before;   // the expected error is not a finding
    Shutdown(ctx);
}

// ---------------------------------------------------------------- resource helpers

static std::vector<uint8_t> SolidPixels(uint32_t w, uint32_t h, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    std::vector<uint8_t> px((size_t)w * h * 4);
    for (size_t i = 0; i < px.size(); i += 4) {
        px[i + 0] = r; px[i + 1] = g; px[i + 2] = b; px[i + 3] = a;
    }
    return px;
}

// Copies one mip level of a sampled texture into a readback buffer. Returns
// false when the copy entry point is missing (optional) or a step fails.
static bool ReadLevel(VkContext& ctx, const VkTexture& tex, uint32_t level, uint32_t texelBytes,
                      std::vector<uint8_t>& out)
{
    out.clear();
    if (!ctx.vkCmdCopyImageToBuffer_)
        return false;
    const uint32_t w = std::max(1u, tex.width >> level);
    const uint32_t h = std::max(1u, tex.height >> level);
    const VkDeviceSize size = (VkDeviceSize)w * h * texelBytes;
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

static bool Near(int got, int want, int tol) { return got >= want - tol && got <= want + tol; }

static bool WriteFileBytes(const std::string& path, const void* data, size_t n)
{
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f)
        return false;
    const bool ok = n == 0 || std::fwrite(data, 1, n, f) == n;
    std::fclose(f);
    return ok;
}

static std::vector<uint8_t> ReadFileBytes(const std::string& path)
{
    std::vector<uint8_t> out;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f)
        return out;
    uint8_t buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0)
        out.insert(out.end(), buf, buf + n);
    std::fclose(f);
    return out;
}

static int CountCacheWarnings()
{
    int n = 0;
    for (const LogLine& l : g_log)
        if (l.level == 1 && l.text.find("pipeline cache") != std::string::npos)
            ++n;
    return n;
}

// ---------------------------------------------------------------- resource tests

static void buffer_roundtrip()
{
    VkContext ctx;
    CHECK(VK_Init(ctx, HeadlessInfo()));
    VkBufferRes src, dst, gpu;
    CHECK(VK_CreateBuffer(ctx, 4096, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VkMemUse::CpuToGpu, src));
    CHECK(src.buffer != VK_NULL_HANDLE && src.allocation != nullptr && src.mapped != nullptr);
    CHECK_EQ(src.size, (VkDeviceSize)4096);
    CHECK(VK_CreateBuffer(ctx, 4096, VK_BUFFER_USAGE_TRANSFER_DST_BIT, VkMemUse::GpuToCpu, dst));
    CHECK(dst.mapped != nullptr);
    CHECK(VK_CreateBuffer(ctx, 256, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, VkMemUse::GpuOnly, gpu));
    CHECK(gpu.buffer != VK_NULL_HANDLE && gpu.mapped == nullptr);

    if (src.mapped && dst.mapped) {
        uint8_t* s = static_cast<uint8_t*>(src.mapped);
        for (uint32_t i = 0; i < 4096; ++i)
            s[i] = (uint8_t)(i * 7 + 3);
        std::memset(dst.mapped, 0, 4096);
        CHECK(VK_BeginUpload(ctx));
        VkBufferCopy region{ 0, 0, 4096 };
        ctx.vkCmdCopyBuffer_(VK_UploadCmd(ctx), src.buffer, dst.buffer, 1, &region);
        CHECK(VK_EndUpload(ctx));
        CHECK(std::memcmp(src.mapped, dst.mapped, 4096) == 0);
    }

    // Size 0 is refused and leaves the output empty.
    VkBufferRes none;
    g_log.clear();
    CHECK(!VK_CreateBuffer(ctx, 0, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VkMemUse::CpuToGpu, none));
    CHECK(none.buffer == VK_NULL_HANDLE && LogHasLevel(2));

    CHECK(VK_FindMemoryType(ctx, 0xFFFFFFFFu, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != UINT32_MAX);
    CHECK_EQ(VK_FindMemoryType(ctx, 0u, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT), UINT32_MAX);

    VK_DestroyBuffer(ctx, src);
    VK_DestroyBuffer(ctx, dst);
    VK_DestroyBuffer(ctx, gpu);
    CHECK(src.buffer == VK_NULL_HANDLE && src.allocation == nullptr && src.mapped == nullptr && src.size == 0);
    Shutdown(ctx);
}

static void texture_mips_readback()
{
    VkContext ctx;
    CHECK(VK_Init(ctx, HeadlessInfo()));
    const uint32_t W = 64, H = 64;
    std::vector<uint8_t> px((size_t)W * H * 4);
    for (uint32_t y = 0; y < H; ++y)
        for (uint32_t x = 0; x < W; ++x) {
            uint8_t* p = &px[((size_t)y * W + x) * 4];
            const bool left = x < W / 2;
            p[0] = left ? 255 : 0; p[1] = 0; p[2] = left ? 0 : 255; p[3] = 255;
        }
    VkTexture tex;
    CHECK(VK_CreateTextureRGBA8_UNORM_FromPixels(ctx, px.data(), W, H, tex, true, false));
    CHECK(tex.image != VK_NULL_HANDLE && tex.view != VK_NULL_HANDLE && tex.sampler != VK_NULL_HANDLE &&
          tex.allocation != nullptr);
    CHECK(tex.format == VK_FORMAT_R8G8B8A8_UNORM && tex.width == W && tex.height == H);
    CHECK_EQ(tex.mipLevels, 7u);

    std::vector<uint8_t> got;
    if (!ctx.vkCmdCopyImageToBuffer_) {
        std::printf("  SKIP readback: vkCmdCopyImageToBuffer unavailable\n");
    } else {
        CHECK(ReadLevel(ctx, tex, 0, 4, got));
        CHECK(got == px);
        CHECK(ReadLevel(ctx, tex, 6, 4, got));
        if (got.size() == 4)
            CHECK(Near(got[0], 128, 2) && Near(got[1], 0, 2) && Near(got[2], 128, 2) && Near(got[3], 255, 2));

        // Update: new level 0, and the chain is regenerated from it.
        const std::vector<uint8_t> green = SolidPixels(W, H, 0, 255, 0, 255);
        CHECK(VK_UpdateTexture(ctx, tex, green.data(), green.size()));
        CHECK(ReadLevel(ctx, tex, 0, 4, got));
        CHECK(got == green);
        CHECK(ReadLevel(ctx, tex, 6, 4, got));
        if (got.size() == 4)
            CHECK(Near(got[0], 0, 2) && Near(got[1], 255, 2) && Near(got[2], 0, 2));
    }

    // A wrong byte count is refused and leaves the texture as it was.
    g_log.clear();
    CHECK(!VK_UpdateTexture(ctx, tex, px.data(), px.size() - 4));
    CHECK(LogHasLevel(2));
    CHECK(tex.image != VK_NULL_HANDLE);

    VK_DestroyTexture(ctx, tex);
    CHECK(tex.image == VK_NULL_HANDLE && tex.view == VK_NULL_HANDLE && tex.sampler == VK_NULL_HANDLE &&
          tex.allocation == nullptr);
    Shutdown(ctx);
}

static void texture_srgb_wrapper()
{
    VkContext ctx;
    CHECK(VK_Init(ctx, HeadlessInfo()));
    const std::vector<uint8_t> px = SolidPixels(8, 8, 10, 20, 30, 255);
    VkTexture a, b;
    CHECK(VK_CreateTextureRGBA8_SRGB_FromPixels(ctx, px.data(), 8, 8, a));
    CHECK(a.format == VK_FORMAT_R8G8B8A8_SRGB);
    CHECK(VK_CreateTextureRGBA8_SRGB_FromPixels(ctx, px.data(), 8, 8, b, false, true));
    CHECK(b.format == VK_FORMAT_R8G8B8A8_SRGB);
    CHECK_EQ(b.mipLevels, 1u);

    // The general entry point, asking for more anisotropy than any device
    // has: clamped, not refused.
    VkTextureDesc d{};
    d.format = VK_FORMAT_R8G8B8A8_UNORM;
    d.width = 8; d.height = 8;
    d.generateMips = false;
    d.filter = VK_FILTER_LINEAR;
    d.addressMode = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    d.maxAnisotropy = 1000.0f;
    VkTexture c;
    CHECK(VK_CreateTexture(ctx, d, px.data(), px.size(), c));
    CHECK_EQ(c.mipLevels, 1u);
    const VkSamplerCreateInfo& sci = ctx.impl->testLastTextureSampler;
    if (ctx.features.samplerAnisotropy) {
        CHECK(sci.anisotropyEnable == VK_TRUE);
        CHECK(sci.maxAnisotropy == ctx.maxAnisotropy);   // clamped to the device limit
    } else {
        CHECK(sci.anisotropyEnable == VK_FALSE && sci.maxAnisotropy == 1.0f);
    }
    CHECK(sci.addressModeU == VK_SAMPLER_ADDRESS_MODE_REPEAT && sci.magFilter == VK_FILTER_LINEAR);

    // Bad input fails cleanly: null pixels, wrong byte count, zero size.
    VkTexture bad;
    g_log.clear();
    CHECK(!VK_CreateTexture(ctx, d, nullptr, px.size(), bad));
    CHECK(!VK_CreateTexture(ctx, d, px.data(), px.size() + 1, bad));
    d.width = 0;
    CHECK(!VK_CreateTexture(ctx, d, px.data(), 0, bad));
    CHECK(bad.image == VK_NULL_HANDLE && LogHasLevel(2));

    VK_DestroyTexture(ctx, a);
    VK_DestroyTexture(ctx, b);
    VK_DestroyTexture(ctx, c);
    Shutdown(ctx);
}

// Review Focus 3: a format the blit cascade cannot use must still give a
// texture, with one level, rather than fail or record an invalid blit.
static void mips_unsupported_format()
{
    VkContext ctx;
    CHECK(VK_Init(ctx, HeadlessInfo()));
    if (!ctx.vkGetPhysicalDeviceFormatProperties_) {
        std::printf("  SKIP mips_unsupported_format: no format query\n");
        Shutdown(ctx);
        return;
    }
    // Mip generation needs BLIT_SRC, BLIT_DST and linear filtering; a probed
    // format missing any of them (but still sampleable and copyable) will do.
    // Integer formats never filter linearly, so the second probe nearly
    // always finds one even where they can blit.
    const VkFormatFeatureFlags blitNeed = VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT |
                                          VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    const VkFormatFeatureFlags baseNeed = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
    const struct { VkFormat f; uint32_t bytes; const char* name; } probes[] = {
        { VK_FORMAT_R8G8B8A8_UINT, 4, "R8G8B8A8_UINT" },
        { VK_FORMAT_R32G32B32A32_UINT, 16, "R32G32B32A32_UINT" },
    };
    int pick = -1, pickPass = -1;
    // First pass: lacks BLIT_SRC itself (the case the brief names).
    for (int pass = 0; pass < 2 && pick < 0; ++pass) {
        pickPass = pass;
        for (int i = 0; i < 2 && pick < 0; ++i) {
            VkFormatProperties fp{};
            ctx.vkGetPhysicalDeviceFormatProperties_(ctx.phys, probes[i].f, &fp);
            const VkFormatFeatureFlags have = fp.optimalTilingFeatures;
            if ((have & baseNeed) != baseNeed)
                continue;
            const bool unusable = pass == 0 ? (have & VK_FORMAT_FEATURE_BLIT_SRC_BIT) == 0
                                            : (have & blitNeed) != blitNeed;
            if (unusable)
                pick = i;
        }
    }
    if (pick < 0) {
        std::printf("  SKIP mips_unsupported_format: every probed format can blit\n");
        Shutdown(ctx);
        return;
    }
    VkTextureDesc d{};
    d.format = probes[pick].f;
    d.width = 8; d.height = 8;
    d.generateMips = true;
    d.filter = VK_FILTER_NEAREST;
    d.addressMode = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    d.maxAnisotropy = 1.0f;
    // A one-level texture has no TRANSFER_SRC of its own; the readback needs it.
    d.extraUsage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    std::vector<uint8_t> px((size_t)8 * 8 * probes[pick].bytes);
    for (size_t i = 0; i < px.size(); ++i)
        px[i] = (uint8_t)(i * 13);
    VkTexture tex;
    CHECK(VK_CreateTexture(ctx, d, px.data(), px.size(), tex));
    CHECK_EQ(tex.mipLevels, 1u);
    std::vector<uint8_t> got;
    if (ctx.vkCmdCopyImageToBuffer_) {
        CHECK(ReadLevel(ctx, tex, 0, probes[pick].bytes, got));
        CHECK(got == px);
    }
    std::printf("  mips_unsupported_format: used %s (%s)\n", probes[pick].name,
                pickPass == 0 ? "no BLIT_SRC" : "blits, but no linear filter");
    VK_DestroyTexture(ctx, tex);
    Shutdown(ctx);
}

// A LINEAR sampler on a format that cannot filter linearly is invalid at
// draw time; the module falls back to NEAREST (all three) with one warning.
static void linear_filter_fallback()
{
    VkContext ctx;
    CHECK(VK_Init(ctx, HeadlessInfo()));
    VkFormatProperties fp{};
    if (ctx.vkGetPhysicalDeviceFormatProperties_)
        ctx.vkGetPhysicalDeviceFormatProperties_(ctx.phys, VK_FORMAT_R8G8B8A8_UINT, &fp);
    const VkFormatFeatureFlags have = fp.optimalTilingFeatures;
    if (!(have & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) || (have & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT)) {
        std::printf("  SKIP linear_filter_fallback: R8G8B8A8_UINT not sampleable, or filters linearly\n");
        Shutdown(ctx);
        return;
    }
    VkTextureDesc d{};
    d.format = VK_FORMAT_R8G8B8A8_UINT;
    d.width = 4; d.height = 4;
    d.filter = VK_FILTER_LINEAR;
    const std::vector<uint8_t> px = SolidPixels(4, 4, 1, 2, 3, 4);
    VkTexture tex;
    g_log.clear();
    CHECK(VK_CreateTexture(ctx, d, px.data(), px.size(), tex));
    int warnings = 0;
    for (const LogLine& l : g_log)
        if (l.level == 1 && l.text.find("NEAREST") != std::string::npos)
            ++warnings;
    CHECK_EQ(warnings, 1);
    const VkSamplerCreateInfo& sci = ctx.impl->testLastTextureSampler;
    CHECK(sci.magFilter == VK_FILTER_NEAREST && sci.minFilter == VK_FILTER_NEAREST &&
          sci.mipmapMode == VK_SAMPLER_MIPMAP_MODE_NEAREST);
    VK_DestroyTexture(ctx, tex);

    // A format that does filter keeps LINEAR and says nothing.
    g_log.clear();
    CHECK(VK_CreateTextureRGBA8_UNORM_FromPixels(ctx, px.data(), 4, 4, tex));
    CHECK(ctx.impl->testLastTextureSampler.magFilter == VK_FILTER_LINEAR);
    CHECK(!LogHasLevel(1));
    VK_DestroyTexture(ctx, tex);
    Shutdown(ctx);
}

// Only meaningful with --validation and synchronization validation active:
// proves a write-after-write hazard is reported, so a clean
// undefined_barrier_orders_reuse (headless_device_tests.cpp) means something.
static bool g_syncValidationActive = false;
static void sync_validation_active()
{
    if (!g_validation)
        return;
    VkContext ctx;
    CHECK(VK_Init(ctx, HeadlessInfo()));
    if (!ctx.validationEnabled) {
        Shutdown(ctx);
        return;
    }
    VkBufferRes src, dst;
    CHECK(VK_CreateBuffer(ctx, 256, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VkMemUse::CpuToGpu, src));
    CHECK(VK_CreateBuffer(ctx, 256, VK_BUFFER_USAGE_TRANSFER_DST_BIT, VkMemUse::GpuOnly, dst));
    const uint32_t before = ctx.validationErrorCount;
    std::printf("  (one synchronization hazard expected next, if sync validation is active)\n");
    if (VK_BeginUpload(ctx)) {
        // Two writes to one buffer with no barrier between: WRITE_AFTER_WRITE.
        VkBufferCopy region{ 0, 0, 256 };
        ctx.vkCmdCopyBuffer_(VK_UploadCmd(ctx), src.buffer, dst.buffer, 1, &region);
        ctx.vkCmdCopyBuffer_(VK_UploadCmd(ctx), src.buffer, dst.buffer, 1, &region);
        CHECK(VK_EndUpload(ctx));
    }
    g_syncValidationActive = ctx.validationErrorCount > before;
    ctx.validationErrorCount = before;   // the deliberate hazard is not a finding
    std::printf("  synchronization validation: %s\n", g_syncValidationActive ? "active" : "NOT active");
    VK_DestroyBuffer(ctx, src);
    VK_DestroyBuffer(ctx, dst);
    Shutdown(ctx);
}

static void upload_batch()
{
    VkContext ctx;
    CHECK(VK_Init(ctx, HeadlessInfo()));
    CHECK(VK_UploadCmd(ctx) == VK_NULL_HANDLE);
    const uint32_t before = ctx.impl->testUploadSubmitCount;

    VkTexture tex[8];
    std::vector<uint8_t> px[8];
    CHECK(VK_BeginUploadBatch(ctx));
    CHECK(VK_BeginUploadBatch(ctx));          // nested: joins the open batch
    CHECK(VK_UploadCmd(ctx) != VK_NULL_HANDLE);
    for (int i = 0; i < 8; ++i) {
        px[i] = SolidPixels(16, 16, (uint8_t)(i * 30), (uint8_t)(255 - i * 30), (uint8_t)i, 255);
        CHECK(VK_CreateTextureRGBA8_UNORM_FromPixels(ctx, px[i].data(), 16, 16, tex[i]));
    }
    // Destroyed while the batch's commands still reference it: must wait
    // for the batch, not be destroyed under it.
    VkTexture doomed;
    CHECK(VK_CreateTextureRGBA8_UNORM_FromPixels(ctx, px[0].data(), 16, 16, doomed));
    VK_DestroyTexture(ctx, doomed);
    // A plain upload cannot start inside a batch.
    g_log.clear();
    CHECK(!VK_BeginUpload(ctx));
    CHECK(LogHasLevel(2));

    CHECK(VK_EndUploadBatch(ctx));            // inner end: nothing submitted
    CHECK_EQ(ctx.impl->testUploadSubmitCount, before);
    CHECK(VK_EndUploadBatch(ctx));            // outer end: one submit for all
    CHECK_EQ(ctx.impl->testUploadSubmitCount, before + 1);
    CHECK(VK_UploadCmd(ctx) == VK_NULL_HANDLE);

    g_log.clear();
    CHECK(!VK_EndUploadBatch(ctx));           // unbalanced
    CHECK(LogHasLevel(2));

    std::vector<uint8_t> got;
    for (int i = 0; i < 8 && ctx.vkCmdCopyImageToBuffer_; ++i) {
        CHECK(ReadLevel(ctx, tex[i], 0, 4, got));
        CHECK(got == px[i]);
        CHECK(ReadLevel(ctx, tex[i], tex[i].mipLevels - 1, 4, got));
        if (got.size() == 4)
            CHECK(Near(got[0], px[i][0], 1) && Near(got[1], px[i][1], 1) && Near(got[2], px[i][2], 1));
    }
    for (VkTexture& t : tex)
        VK_DestroyTexture(ctx, t);
    Shutdown(ctx);
}

static void deferred_destroy_outside_frame()
{
    VkContext ctx;
    CHECK(VK_Init(ctx, HeadlessInfo()));
    const std::vector<uint8_t> px = SolidPixels(4, 4, 1, 2, 3, 4);
    VkTexture tex;
    VkBufferRes buf;
    CHECK(VK_CreateTextureRGBA8_UNORM_FromPixels(ctx, px.data(), 4, 4, tex));
    CHECK(VK_CreateBuffer(ctx, 1024, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, VkMemUse::CpuToGpu, buf));
    const uint32_t live = VK_DebugLiveAllocationCount(ctx);
    CHECK(live >= 2u);

    // Every VK_DeferDestroy overload, with handles made by hand; a leaked one
    // shows up as a validation error at device destruction.
    VkSamplerCreateInfo si{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    si.maxLod = 1.0f;
    VkSampler sampler = VK_NULL_HANDLE;
    CHECK_EQ(ctx.vkCreateSampler_(ctx.device, &si, nullptr, &sampler), VK_SUCCESS);
    VkImageViewCreateInfo vi{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    vi.image = tex.image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = tex.format;
    vi.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    VkImageView view = VK_NULL_HANDLE;
    CHECK_EQ(ctx.vkCreateImageView_(ctx.device, &vi, nullptr, &view), VK_SUCCESS);
    VkDescriptorPoolSize ps{ VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1 };
    VkDescriptorPoolCreateInfo pi{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    pi.maxSets = 1;
    pi.poolSizeCount = 1;
    pi.pPoolSizes = &ps;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    CHECK_EQ(ctx.vkCreateDescriptorPool_(ctx.device, &pi, nullptr, &pool), VK_SUCCESS);
    VK_DeferDestroy(ctx, sampler);
    VK_DeferDestroy(ctx, view);
    VK_DeferDestroy(ctx, pool);
    VK_DeferDestroy(ctx, (VkPipeline)VK_NULL_HANDLE);   // null handles are ignored

    VK_DestroyTexture(ctx, tex);
    VK_DestroyBuffer(ctx, buf);
    CHECK(tex.image == VK_NULL_HANDLE && buf.buffer == VK_NULL_HANDLE);
    // Outside a frame nothing is destroyed until a flush (or two frames).
    CHECK_EQ(VK_DebugLiveAllocationCount(ctx), live);
    VK_FlushDeferred(ctx);
    CHECK_EQ(VK_DebugLiveAllocationCount(ctx), 0u);
    VK_FlushDeferred(ctx);                    // nothing left: harmless
    Shutdown(ctx);
}

// The rule the frame code (VK_BeginFrame) relies on, driven through the
// module-private hook it will call: pending objects go once BOTH slots have
// been waited since the last push; in-frame objects go with their own slot.
static void deferred_destroy_slots()
{
    VkContext ctx;
    CHECK(VK_Init(ctx, HeadlessInfo()));
    const std::vector<uint8_t> px = SolidPixels(4, 4, 1, 2, 3, 4);
    VkTexture a, b;

    CHECK(VK_CreateTextureRGBA8_UNORM_FromPixels(ctx, px.data(), 4, 4, a));
    VK_DestroyTexture(ctx, a);                 // outside a frame: pending
    VkInternal_DrainSlot(ctx, 0);
    CHECK_EQ(VK_DebugLiveAllocationCount(ctx), 1u);
    CHECK(VK_CreateTextureRGBA8_UNORM_FromPixels(ctx, px.data(), 4, 4, b));
    VK_DestroyTexture(ctx, b);                 // a new push restarts the count
    VkInternal_DrainSlot(ctx, 1);
    CHECK_EQ(VK_DebugLiveAllocationCount(ctx), 2u);
    VkInternal_DrainSlot(ctx, 0);
    CHECK_EQ(VK_DebugLiveAllocationCount(ctx), 0u);

    // Inside a frame on slot 1: only slot 1's wait releases it.
    CHECK(VK_CreateTextureRGBA8_UNORM_FromPixels(ctx, px.data(), 4, 4, a));
    ctx.impl->inFrame = true;
    ctx.frameIndex = 1;
    VK_DestroyTexture(ctx, a);
    ctx.impl->inFrame = false;
    ctx.frameIndex = 0;
    VkInternal_DrainSlot(ctx, 0);
    CHECK_EQ(VK_DebugLiveAllocationCount(ctx), 1u);
    VkInternal_DrainSlot(ctx, 1);
    CHECK_EQ(VK_DebugLiveAllocationCount(ctx), 0u);
    Shutdown(ctx);
}

static void shader_module_from_array()
{
    VkContext ctx;
    CHECK(VK_Init(ctx, HeadlessInfo()));

    // A SPIR-V header and nothing else: no capability, memory model or
    // entry point. Refused before the driver (or the layer) sees it.
    const uint32_t headerOnly[5] = { 0x07230203u, 0x00010000u, 0u, 1u, 0u };
    g_log.clear();
    CHECK(VK_CreateShaderModule(ctx, headerOnly, sizeof(headerOnly)) == VK_NULL_HANDLE);
    CHECK(LogHasLevel(2));
    CHECK(VK_CreateShaderModule(ctx, nullptr, 64) == VK_NULL_HANDLE);
    CHECK(VK_CreateShaderModule(ctx, test_trivial_vert_spv, sizeof(test_trivial_vert_spv) - 2) == VK_NULL_HANDLE);
    std::vector<uint32_t> wrongMagic(test_trivial_vert_spv, test_trivial_vert_spv + sizeof(test_trivial_vert_spv) / 4);
    wrongMagic[0] = 0x03022307u;
    CHECK(VK_CreateShaderModule(ctx, wrongMagic.data(), wrongMagic.size() * 4) == VK_NULL_HANDLE);

    VkShaderModule m = VK_CreateShaderModule(ctx, test_trivial_vert_spv, sizeof(test_trivial_vert_spv));
    CHECK(m != VK_NULL_HANDLE);
    if (m)
        ctx.vkDestroyShaderModule_(ctx.device, m, nullptr);

    const std::string path = g_tmpDir + "/vk_core_test_trivial.spv";
    CHECK(WriteFileBytes(path, test_trivial_vert_spv, sizeof(test_trivial_vert_spv)));
    m = VK_CreateShaderModuleFromFile(ctx, path.c_str());
    CHECK(m != VK_NULL_HANDLE);
    if (m)
        ctx.vkDestroyShaderModule_(ctx.device, m, nullptr);
    std::remove(path.c_str());
    g_log.clear();
    CHECK(VK_CreateShaderModuleFromFile(ctx, path.c_str()) == VK_NULL_HANDLE);
    CHECK(LogHasLevel(2));
    Shutdown(ctx);
}

static void depth_format()
{
    VkContext ctx;
    CHECK(VK_Init(ctx, HeadlessInfo()));
    const VkFormat d = VK_FindDepthFormat(ctx, false);
    CHECK(d == VK_FORMAT_D32_SFLOAT || d == VK_FORMAT_D32_SFLOAT_S8_UINT || d == VK_FORMAT_D24_UNORM_S8_UINT);
    const VkFormat ds = VK_FindDepthFormat(ctx, true);
    CHECK(ds == VK_FORMAT_D32_SFLOAT_S8_UINT || ds == VK_FORMAT_D24_UNORM_S8_UINT);
    Shutdown(ctx);
}

// Review Focus 2: no bad cache file may fail init or reach the driver, and
// each costs exactly one warning.
static void pipeline_cache_bad_files()
{
    VkContext ctx;
    CHECK(VK_Init(ctx, HeadlessInfo()));
    VkPhysicalDeviceProperties props{};
    ctx.vkGetPhysicalDeviceProperties_(ctx.phys, &props);
    CHECK(ctx.pipelineCache != VK_NULL_HANDLE);   // no path: an empty cache all the same
    Shutdown(ctx);

    const std::string path = g_tmpDir + "/vk_core_test.pcache";
    const std::string tmp = path + ".tmp";
    VkInitInfo info = HeadlessInfo();
    info.pipelineCachePath = path.c_str();

    uint8_t header[32] = {};
    const uint32_t version = 1, badVendor = 0xFFFFu;
    std::memcpy(header + 0, "VKPC", 4);
    std::memcpy(header + 4, &version, 4);
    std::memcpy(header + 8, &badVendor, 4);
    std::memcpy(header + 12, &props.deviceID, 4);
    std::memcpy(header + 16, props.pipelineCacheUUID, 16);
    std::vector<uint8_t> wrongVendor(header, header + 32);
    wrongVendor.resize(32 + 64, 0xAB);
    const uint8_t ten[10] = { 'V', 'K', 'P', 'C', 1, 0, 0, 0, 0, 0 };
    // Our header right for THIS device, then garbage where the driver blob
    // belongs: must never reach the driver as a valid cache.
    std::vector<uint8_t> garbageBlob = wrongVendor;
    std::memcpy(&garbageBlob[8], &props.vendorID, 4);

    const struct { const char* name; const void* data; size_t size; } cases[] = {
        { "zero-byte file", nullptr, 0 },
        { "10-byte file", ten, sizeof(ten) },
        { "header for vendor 0xFFFF", wrongVendor.data(), wrongVendor.size() },
        { "valid header, garbage blob", garbageBlob.data(), garbageBlob.size() },
    };
    for (const auto& c : cases) {
        CHECK(WriteFileBytes(path, c.data, c.size));
        g_log.clear();
        const bool ok = VK_Init(ctx, info);
        CHECK(ok);
        CHECK(ctx.pipelineCache != VK_NULL_HANDLE);
        const int warnings = CountCacheWarnings();
        if (warnings != 1)
            std::printf("  case '%s': %d pipeline cache warnings\n", c.name, warnings);
        CHECK_EQ(warnings, 1);
        Shutdown(ctx);
    }

    // good_roundtrip: no file yet (first run is not a warning), shutdown
    // writes one, the next init takes it without a word.
    std::remove(path.c_str());
    g_log.clear();
    CHECK(VK_Init(ctx, info));
    CHECK_EQ(CountCacheWarnings(), 0);
    Shutdown(ctx);
    const std::vector<uint8_t> file = ReadFileBytes(path);
    CHECK(file.size() > 32);
    if (file.size() > 32) {
        uint32_t v = 0, vendor = 0, device = 0;
        std::memcpy(&v, &file[4], 4);
        std::memcpy(&vendor, &file[8], 4);
        std::memcpy(&device, &file[12], 4);
        CHECK(std::memcmp(&file[0], "VKPC", 4) == 0);
        CHECK_EQ(v, 1u);
        CHECK_EQ(vendor, props.vendorID);
        CHECK_EQ(device, props.deviceID);
        CHECK(std::memcmp(&file[16], props.pipelineCacheUUID, 16) == 0);
    }
    CHECK(ReadFileBytes(tmp).empty());           // the temporary was renamed away
    g_log.clear();
    CHECK(VK_Init(ctx, info));
    CHECK_EQ(CountCacheWarnings(), 0);
    CHECK(LogHas(0, "pipeline cache loaded"));
    Shutdown(ctx);
    std::remove(path.c_str());
}

// leak_check beyond the per-test check in Shutdown: re-creating into a live
// texture releases the old one, and an init/shutdown cycle with resources
// left to the module's teardown leaves nothing behind.
// ---------------------------------------------------------------- per-frame helpers

static void frame_arena()
{
    VkContext ctx;
    CHECK(VK_Init(ctx, HeadlessInfo()));
    VkFrameArena arena;
    // Before Init and before any BeginFrame there is nothing to hand out.
    CHECK(arena.Alloc(ctx, 16, 16).ptr == nullptr);
    CHECK(arena.Init(ctx, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, 256));
    CHECK(!arena.Init(ctx, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, 256));   // already initialized
    CHECK(arena.Alloc(ctx, 16, 16).ptr == nullptr);                    // no BeginFrame yet
    CHECK_EQ(arena.Capacity(0), 256u);
    CHECK_EQ(arena.Capacity(1), 256u);

    arena.BeginFrame(ctx, 0);
    const VkArenaAlloc a = arena.Alloc(ctx, 10, 1);
    const VkArenaAlloc b = arena.Alloc(ctx, 32, 64);
    CHECK(a.ptr != nullptr && b.ptr != nullptr);
    CHECK(a.buffer != VK_NULL_HANDLE && a.buffer == b.buffer);
    CHECK_EQ(a.offset, 0u);
    CHECK_EQ(b.offset % 64, 0u);
    CHECK(b.offset >= a.offset + 10);                  // no overlap
    CHECK_EQ((uint8_t*)b.ptr - (uint8_t*)a.ptr, (long long)(b.offset - a.offset));
    CHECK_EQ(arena.Capacity(0), 256u);                 // nothing grew
    const VkArenaAlloc z = arena.Alloc(ctx, 8, 0);     // align 0 means 1
    CHECK(z.ptr != nullptr && z.offset == b.offset + 32);

    // Write patterns, then ask for more than the buffer holds.
    std::memset(a.ptr, 0xA5, 10);
    std::memset(b.ptr, 0x5A, 32);
    const VkArenaAlloc big = arena.Alloc(ctx, 1000, 16);
    CHECK(big.ptr != nullptr);
    CHECK(big.buffer != VK_NULL_HANDLE && big.buffer != a.buffer);
    CHECK_EQ(big.offset, 0u);
    CHECK(arena.Capacity(0) >= 1000 && arena.Capacity(0) >= 512);
    std::memset(big.ptr, 0xEE, 1000);
    // The earlier ranges still read back what was written: their old buffer
    // lives until the deferred list drains.
    bool intact = true;
    for (int i = 0; i < 10; ++i) intact = intact && ((uint8_t*)a.ptr)[i] == 0xA5;
    for (int i = 0; i < 32; ++i) intact = intact && ((uint8_t*)b.ptr)[i] == 0x5A;
    CHECK(intact);
    // Later requests of the frame continue in the new buffer.
    const VkArenaAlloc after = arena.Alloc(ctx, 4, 4);
    CHECK(after.buffer == big.buffer && after.offset >= 1000);
    CHECK_EQ(arena.Offset(0) >= 1004, true);

    // Slot 1 has its own buffer.
    arena.BeginFrame(ctx, 1);
    const VkArenaAlloc c = arena.Alloc(ctx, 16, 16);
    CHECK(c.ptr != nullptr && c.buffer != VK_NULL_HANDLE);
    CHECK(c.buffer != big.buffer && c.buffer != a.buffer);
    CHECK_EQ(c.offset, 0u);

    // BeginFrame on slot 0 rewinds it; the grown buffer is kept.
    const VkDeviceSize grown = arena.Capacity(0);
    arena.BeginFrame(ctx, 0);
    CHECK_EQ(arena.Offset(0), 0u);
    CHECK_EQ(arena.Capacity(0), grown);
    const VkArenaAlloc again = arena.Alloc(ctx, 16, 16);
    CHECK(again.ptr != nullptr && again.offset == 0 && again.buffer == big.buffer);

    // Bad frame index is refused and leaves the current slot alone.
    g_log.clear();
    arena.BeginFrame(ctx, VkContext::kFramesInFlight);
    CHECK(LogHas(2, "frame"));
    const VkArenaAlloc still = arena.Alloc(ctx, 16, 16);
    CHECK(still.buffer == big.buffer && still.offset == 16);

    // An impossible request fails cleanly and the arena keeps working.
    CHECK(arena.Alloc(ctx, UINT64_MAX, 1).ptr == nullptr);
    CHECK(arena.Alloc(ctx, 8, 8).ptr != nullptr);

    arena.Shutdown(ctx);
    CHECK(arena.Alloc(ctx, 16, 16).ptr == nullptr);
    arena.Shutdown(ctx);                               // twice is fine
    CHECK(arena.Init(ctx, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, 0));   // usable again
    CHECK_EQ(arena.Capacity(0), 256u);
    arena.Shutdown(ctx);
    Shutdown(ctx);
}

// One uniform-buffer binding: enough to make a real layout.
static VkDescriptorSetLayout MakeUboLayout(VkContext& ctx, uint32_t count)
{
    VkDescriptorSetLayoutBinding bind{};
    bind.binding = 0;
    bind.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    bind.descriptorCount = count;
    bind.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    VkDescriptorSetLayoutCreateInfo ci{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    ci.bindingCount = 1;
    ci.pBindings = &bind;
    VkDescriptorSetLayout layout = VK_NULL_HANDLE;
    if (ctx.vkCreateDescriptorSetLayout_(ctx.device, &ci, nullptr, &layout) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    return layout;
}

static void descriptor_ring()
{
    VkContext ctx;
    CHECK(VK_Init(ctx, HeadlessInfo()));
    const VkDescriptorSetLayout layout = MakeUboLayout(ctx, 1);
    CHECK(layout != VK_NULL_HANDLE);

    VkDescriptorRing ring;
    const VkDescriptorPoolSize sizes[] = { { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 8 } };
    CHECK(!ring.Init(ctx, sizes, 0, 4));              // no sizes
    CHECK(!ring.Init(ctx, sizes, 1, 0));              // no sets
    CHECK(!ring.Init(ctx, nullptr, 1, 4));
    CHECK(ring.Init(ctx, sizes, 1, 4));
    CHECK(!ring.Init(ctx, sizes, 1, 4));              // already initialized
    CHECK(ring.Alloc(ctx, layout) == VK_NULL_HANDLE); // no BeginFrame yet
    CHECK_EQ(ring.PoolCount(0), 0u);

    ring.BeginFrame(ctx, 0);
    std::vector<VkDescriptorSet> sets;
    for (int i = 0; i < 10; ++i)
        sets.push_back(ring.Alloc(ctx, layout));
    bool allSet = true;
    for (VkDescriptorSet s : sets) allSet = allSet && s != VK_NULL_HANDLE;
    CHECK(allSet);
    std::vector<VkDescriptorSet> sorted(sets);
    std::sort(sorted.begin(), sorted.end());
    CHECK(std::adjacent_find(sorted.begin(), sorted.end()) == sorted.end());   // distinct
    CHECK_EQ(ring.PoolCount(0), 3u);                  // 4 + 4 + 2
    CHECK_EQ(ring.PoolCount(1), 0u);                  // slots are independent

    // The reset reuses the pools: the count stays and 10 more sets add none.
    ring.BeginFrame(ctx, 0);
    CHECK_EQ(ring.PoolCount(0), 3u);
    std::vector<VkDescriptorSet> sets2;
    for (int i = 0; i < 10; ++i)
        sets2.push_back(ring.Alloc(ctx, layout));
    allSet = true;
    for (VkDescriptorSet s : sets2) allSet = allSet && s != VK_NULL_HANDLE;
    CHECK(allSet);
    CHECK_EQ(ring.PoolCount(0), 3u);

    // A frame that needs more than the chain holds adds a pool, then keeps it.
    for (int i = 0; i < 4; ++i)
        CHECK(ring.Alloc(ctx, layout) != VK_NULL_HANDLE);
    CHECK_EQ(ring.PoolCount(0), 4u);

    // Slot 1 builds its own chain.
    ring.BeginFrame(ctx, 1);
    CHECK(ring.Alloc(ctx, layout) != VK_NULL_HANDLE);
    CHECK_EQ(ring.PoolCount(1), 1u);
    CHECK_EQ(ring.PoolCount(0), 4u);

    // Sets are usable: write one and let validation look at it.
    VkBufferRes ubo;
    CHECK(VK_CreateBuffer(ctx, 256, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, VkMemUse::CpuToGpu, ubo));
    VkDescriptorBufferInfo bi{ ubo.buffer, 0, 256 };
    VkWriteDescriptorSet w{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
    w.dstSet = sets2[0];
    w.dstBinding = 0;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    w.pBufferInfo = &bi;
    ctx.vkUpdateDescriptorSets_(ctx.device, 1, &w, 0, nullptr);
    VK_DestroyBuffer(ctx, ubo);

    // Bad frame index: refused.
    g_log.clear();
    ring.BeginFrame(ctx, VkContext::kFramesInFlight);
    CHECK(LogHas(2, "frame"));

    ring.Shutdown(ctx);
    CHECK(ring.Alloc(ctx, layout) == VK_NULL_HANDLE);
    ring.Shutdown(ctx);                               // twice is fine
    CHECK_EQ(ring.PoolCount(0), 0u);
    ctx.vkDestroyDescriptorSetLayout_(ctx.device, layout, nullptr);
    Shutdown(ctx);
}

static void leak_check()
{
    VkContext ctx;
    CHECK(VK_Init(ctx, HeadlessInfo()));
    const std::vector<uint8_t> px = SolidPixels(32, 32, 9, 9, 9, 255);
    VkTexture tex;
    CHECK(VK_CreateTextureRGBA8_UNORM_FromPixels(ctx, px.data(), 32, 32, tex));
    CHECK(VK_CreateTextureRGBA8_UNORM_FromPixels(ctx, px.data(), 32, 32, tex));   // replaces
    VkBufferRes buf;
    CHECK(VK_CreateBuffer(ctx, 64, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VkMemUse::CpuToGpu, buf));
    VK_DestroyBuffer(ctx, buf);
    VK_DestroyTexture(ctx, tex);
    VK_FlushDeferred(ctx);
    CHECK_EQ(VK_DebugLiveAllocationCount(ctx), 0u);

    // Destroyed but not flushed: VK_Shutdown drains the pending list itself.
    CHECK(VK_CreateTextureRGBA8_UNORM_FromPixels(ctx, px.data(), 32, 32, tex));
    VK_DestroyTexture(ctx, tex);
    VK_Shutdown(ctx);
    g_validationErrors += ctx.validationErrorCount;
    g_validationWarnings += ctx.validationWarningCount;
    CHECK(AllHandlesNull(ctx));
}

// VkInitInfo's HDR levels seed the context, clamped exactly as VK_SetHdrLevels
// and VK_SetHdrSdrTone clamp, so a program need not call the setters after
// VK_Init. Headless contexts carry the values too (they are plain fields).
static void hdr_levels_seeded_from_init_info()
{
    VkContext ctx;
    VkInitInfo info = HeadlessInfo();
    info.hdrPaperWhite = 320.0f;
    info.hdrPeak = 850.0f;
    info.hdrHeadroom = 1.5f;
    info.hdrSdrTone = 0;
    CHECK(VK_Init(ctx, info));
    float pw = 0, pk = 0, hr = 0;
    VkHdrClampLevels(320.0f, 850.0f, 1.5f, pw, pk, hr);
    CHECK(ctx.hdrPaperWhite == pw && ctx.hdrPeak == pk && ctx.hdrHeadroom == hr);
    CHECK(ctx.hdrPaperWhite == 320.0f && ctx.hdrPeak == 850.0f && ctx.hdrHeadroom == 1.5f);
    CHECK_EQ(ctx.hdrSdrTone, (int)hdr::kToneSrgb);
    Shutdown(ctx);

    // Out of range: the same clamp as the setter on a live context.
    info.hdrPaperWhite = 1.0e9f;
    info.hdrPeak = -5.0f;
    info.hdrHeadroom = 0.25f;
    info.hdrSdrTone = 42;
    CHECK(VK_Init(ctx, info));
    VkContext ref;
    CHECK(VK_Init(ref, HeadlessInfo()));
    VK_SetHdrLevels(ref, 1.0e9f, -5.0f, 0.25f);
    VK_SetHdrSdrTone(ref, 42);
    CHECK(ctx.hdrPaperWhite == ref.hdrPaperWhite && ctx.hdrPeak == ref.hdrPeak && ctx.hdrHeadroom == ref.hdrHeadroom);
    CHECK_EQ(ctx.hdrSdrTone, ref.hdrSdrTone);
    CHECK(ctx.hdrHeadroom == 1.0f);
    Shutdown(ref);
    Shutdown(ctx);

    // The defaults are the documented ones.
    CHECK(VK_Init(ctx, HeadlessInfo()));
    CHECK(ctx.hdrPaperWhite == 200.0f && ctx.hdrPeak == 1000.0f && ctx.hdrHeadroom == 1.0f);
    CHECK_EQ(ctx.hdrSdrTone, (int)hdr::kToneGamma22);
    Shutdown(ctx);
}

// VK_DebugInject on a context that cannot run frames is harmless, and an
// armed fault does not survive VK_Shutdown into the next VK_Init.
static void debug_inject_without_frames()
{
    VkContext never;
    VK_DebugInject(never, VkDebugFault::DeviceLostOnSubmit);   // no impl: ignored
    CHECK(never.impl == nullptr && !never.deviceLost);

    VkContext ctx;
    CHECK(VK_Init(ctx, HeadlessInfo()));
    VK_DebugInject(ctx, VkDebugFault::DeviceLostOnSubmit);
    VkFrame f{};
    for (int i = 0; i < 3; ++i)
        CHECK(VK_BeginFrame(ctx, f) == VkFrameStatus::Skipped);
    CHECK(!ctx.deviceLost);
    CHECK(ctx.impl->debugFault == VkDebugFault::DeviceLostOnSubmit);   // still armed: no submit happened
    VK_DebugInject(ctx, VkDebugFault::None);
    CHECK(ctx.impl->debugFault == VkDebugFault::None);
    VK_DebugInject(ctx, VkDebugFault::RejectSubmit);
    Shutdown(ctx);
    CHECK(VK_Init(ctx, HeadlessInfo()));
    CHECK(ctx.impl->debugFault == VkDebugFault::None);
    Shutdown(ctx);
}

static void run_all()
{
    init_shutdown_twice();
    two_contexts();
    double_init_fails();
    headless_frame_is_skipped();
    needs_frame_limiter_without_swapchain();
    check_result();
    device_override();
    log_callback();
    failed_init_then_reinit();
    validation_counts_errors();
    buffer_roundtrip();
    texture_mips_readback();
    texture_srgb_wrapper();
    mips_unsupported_format();
    linear_filter_fallback();
    sync_validation_active();
    RunDeviceTests(g_tests, g_fails);   // headless_device_tests.cpp
    upload_batch();
    deferred_destroy_outside_frame();
    deferred_destroy_slots();
    shader_module_from_array();
    depth_format();
    pipeline_cache_bad_files();
    frame_arena();
    descriptor_ring();
    hdr_levels_seeded_from_init_info();
    debug_inject_without_frames();
    leak_check();
}

int main(int argc, char** argv)
{
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--validation") == 0) g_validation = true;
        else if (std::strcmp(argv[i], "--verbose") == 0) g_verbose = true;
    }
    if (argc > 0 && argv[0]) {
        const std::string exe(argv[0]);
        const size_t slash = exe.find_last_of("/\\");
        if (slash != std::string::npos)
            g_tmpDir = exe.substr(0, slash);
    }
    // A stray value from the caller's shell would change device choice.
    SetEnv("VK_CORE_DEVICE", nullptr);
    SetEnv("VK_CORE_TEST_FAIL", nullptr);
    // Synchronization validation is off by default in the Khronos layer; the
    // layer reads its settings from VK_KHRONOS_VALIDATION_* variables when the
    // instance is created. sync_validation_active reports whether it took.
    if (g_validation)
        SetEnv("VK_KHRONOS_VALIDATION_VALIDATE_SYNC", "true");
    VK_SetLogCallback(CaptureLog);

    // Probe: no Vulkan runtime or no 1.3 device is a SKIP, any other init
    // failure is a FAIL.
    VkContext probe;
    if (!VK_Init(probe, HeadlessInfo())) {
        for (const LogLine& l : g_log) {
            if (l.level == 2 && (l.text.find("Vulkan runtime not found") != std::string::npos ||
                                 l.text.find("no Vulkan 1.3 device") != std::string::npos ||
                                 l.text.find("Vulkan 1.3 instance not supported") != std::string::npos)) {
                std::printf("SKIP: %s\n", l.text.c_str());
                return 0;
            }
        }
        for (const LogLine& l : g_log)
            if (l.level >= 1) std::printf("  log[%d] %s\n", l.level, l.text.c_str());
        std::printf("FAIL: headless VK_Init failed\n");
        return 1;
    }
    const bool validationCovered = probe.validationEnabled;
    Shutdown(probe);
    // A run asked to validate that cannot is not a pass: the plain run
    // already covers everything else.
    if (g_validation && !validationCovered) {
        std::printf("SKIP: validation layer not installed\n");
        return 77;
    }

    run_all();

    if (g_validation) {
        CHECK_EQ(g_validationErrors, 0u);
        std::printf("validation: %u errors, %u warnings\n", g_validationErrors, g_validationWarnings);
    }
    std::printf("\n%d checks, %d failures\n", g_tests, g_fails);
    return g_fails ? 1 : 0;
}
