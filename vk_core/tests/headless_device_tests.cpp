// SPDX-License-Identifier: MIT
// More GPU tests without a window, run by headless_tests (which owns main and
// the harness, headless_support.h): images made with VK_CreateImage (their
// aspect included), barriers from UNDEFINED on a reused attachment, a
// program's optional device features and extensions (and the retry without
// them), and the refusal of a re-entered VK_BeginFrame / VK_EndFrame.
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "microtest.h"
#include "headless_support.h"
// Module-private, for test hooks only: the last image view aspect and the
// frame-call guard.
#include "vk_internal.h"

namespace {

// Review fix 1: a barrier from UNDEFINED must still order after the previous
// use. One image (from VK_CreateImage), cleared in two submits with no host
// wait between, each preceded by UNDEFINED -> its attachment layout (the
// shared depth buffer, or a program's own colour target, of two frames in
// flight). Synchronization validation reports a WRITE_AFTER_WRITE hazard if
// the second barrier waits for nothing.
void ClearTwiceAfterUndefined(bool depth)
{
    VkContext ctx;
    CHECK(VK_Init(ctx, HeadlessInfo()));
    VkImageDesc d;
    if (depth) {
        d.format = VK_FindDepthFormat(ctx, false);
        CHECK(d.format != VK_FORMAT_UNDEFINED);
        d.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
        d.aspect = VK_FormatHasStencil(d.format) ? (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT)
                                                 : VK_IMAGE_ASPECT_DEPTH_BIT;
    } else {
        d.format = VK_FORMAT_R8G8B8A8_UNORM;
        d.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        d.aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    }
    d.width = d.height = 64;
    const VkImageLayout layout = depth ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
                                       : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    VkImageRes img;
    CHECK(VK_CreateImage(ctx, d, img));
    if (!img.view) {
        Shutdown(ctx);
        return;
    }

    for (uint32_t i = 0; i < 2; ++i) {
        VkCommandBuffer cmd = ctx.cmdBuffers[i];
        VkCommandBufferBeginInfo bi{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        CHECK_EQ(ctx.vkBeginCommandBuffer_(cmd, &bi), VK_SUCCESS);
        VK_CmdImageBarrier(ctx, cmd, img.image, d.aspect, VK_IMAGE_LAYOUT_UNDEFINED, layout, 0, 1);
        VkRenderingAttachmentInfo a{ VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
        a.imageView = img.view;
        a.imageLayout = layout;
        a.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        if (depth)
            a.clearValue.depthStencil = { 1.0f, 0 };
        else
            a.clearValue.color = { { 0.0f, 0.5f, 1.0f, 1.0f } };
        VkRenderingInfo ri{ VK_STRUCTURE_TYPE_RENDERING_INFO };
        ri.renderArea = { { 0, 0 }, { 64, 64 } };
        ri.layerCount = 1;
        if (depth) {
            ri.pDepthAttachment = &a;
            if (d.aspect & VK_IMAGE_ASPECT_STENCIL_BIT)
                ri.pStencilAttachment = &a;
        } else {
            ri.colorAttachmentCount = 1;
            ri.pColorAttachments = &a;
        }
        ctx.vkCmdBeginRendering_(cmd, &ri);
        ctx.vkCmdEndRendering_(cmd);
        CHECK_EQ(ctx.vkEndCommandBuffer_(cmd), VK_SUCCESS);
    }
    // Two submits back to back; the frame fences are borrowed and left
    // signalled again, as VK_Init made them.
    CHECK_EQ(ctx.vkResetFences_(ctx.device, 2, ctx.inFlight), VK_SUCCESS);
    for (uint32_t i = 0; i < 2; ++i) {
        VkCommandBufferSubmitInfo csi{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO };
        csi.commandBuffer = ctx.cmdBuffers[i];
        VkSubmitInfo2 si{ VK_STRUCTURE_TYPE_SUBMIT_INFO_2 };
        si.commandBufferInfoCount = 1;
        si.pCommandBufferInfos = &csi;
        CHECK_EQ(ctx.vkQueueSubmit2_(ctx.gfxQueue, 1, &si, ctx.inFlight[i]), VK_SUCCESS);
    }
    CHECK_EQ(ctx.vkWaitForFences_(ctx.device, 2, ctx.inFlight, VK_TRUE, UINT64_MAX), VK_SUCCESS);

    VK_DestroyImage(ctx, img);
    Shutdown(ctx);
}

void undefined_barrier_orders_reuse() { ClearTwiceAfterUndefined(true); }

// Final review A1: the same for a COLOUR image, UNDEFINED -> COLOR_ATTACHMENT.
// That pair once took the swapchain acquire masks (no source access), which
// left a program's own colour target with no dependency on its previous
// frame's writes.
void undefined_barrier_orders_colour_reuse() { ClearTwiceAfterUndefined(false); }

// VK_CreateImage: a depth image, a 4x MSAA colour image, a sample count the
// format cannot do (clamped, one warning), mips, bad input refused,
// re-creation into a live struct, and destroy + flush leaving no allocation.
void create_image()
{
    VkContext ctx;
    CHECK(VK_Init(ctx, HeadlessInfo()));
    const uint32_t live0 = VK_DebugLiveAllocationCount(ctx);

    VkImageDesc dd;
    dd.format = VK_FindDepthFormat(ctx, false);
    dd.width = 96; dd.height = 64;
    dd.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    dd.aspect = VK_FormatHasStencil(dd.format) ? (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT)
                                               : VK_IMAGE_ASPECT_DEPTH_BIT;
    VkImageRes depth;
    CHECK(VK_CreateImage(ctx, dd, depth));
    CHECK(depth.image != VK_NULL_HANDLE && depth.view != VK_NULL_HANDLE && depth.allocation != nullptr);
    CHECK(depth.format == dd.format && depth.width == 96 && depth.height == 64);
    CHECK(depth.mipLevels == 1u && depth.samples == 1u);

    VkImageDesc cd;
    cd.format = VK_FORMAT_R8G8B8A8_UNORM;
    cd.width = cd.height = 32;
    cd.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    cd.aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    cd.samples = 4;
    VkImageRes msaa;
    g_log.clear();
    CHECK(VK_CreateImage(ctx, cd, msaa));
    if (ctx.maxSamples >= 4) {
        CHECK_EQ(msaa.samples, 4u);
        CHECK(!LogHas(1, "samples"));
    } else {
        CHECK(msaa.samples < 4u && LogHas(1, "samples"));
    }

    // A count the format cannot do for this usage: the highest power of two
    // it can do below it, and one warning.
    VkImageFormatProperties ifp{};
    CHECK_EQ(ctx.vkGetPhysicalDeviceImageFormatProperties_(ctx.phys, cd.format, VK_IMAGE_TYPE_2D,
                 VK_IMAGE_TILING_OPTIMAL, cd.usage, 0, &ifp), VK_SUCCESS);
    VkPhysicalDeviceProperties props{};
    ctx.vkGetPhysicalDeviceProperties_(ctx.phys, &props);
    const VkSampleCountFlags ok = ifp.sampleCounts & props.limits.framebufferColorSampleCounts;
    uint32_t bad = 0;
    for (uint32_t s = 64; s > 1 && !bad; s >>= 1)
        if (!(ok & s))
            bad = s;
    if (!bad) {
        std::printf("  SKIP create_image clamp: the format allows every sample count up to 64\n");
    } else {
        uint32_t want = 1;
        for (uint32_t s = bad >> 1; s > 1 && want == 1; s >>= 1)
            if (ok & s)
                want = s;
        cd.samples = bad;
        VkImageRes clamped;
        g_log.clear();
        CHECK(VK_CreateImage(ctx, cd, clamped));
        CHECK_EQ(clamped.samples, want);
        int warnings = 0;
        for (const LogLine& l : g_log)
            if (l.level == 1 && l.text.find("samples") != std::string::npos)
                ++warnings;
        CHECK_EQ(warnings, 1);
        std::printf("  create_image: %u samples asked, %u used\n", bad, clamped.samples);
        VK_DestroyImage(ctx, clamped);
    }

    // Mips: all levels in the view, clamped to the full chain; refused with
    // samples > 1 (a multisampled image has one level).
    VkImageDesc md = cd;
    md.samples = 1;
    md.mipLevels = 99;
    md.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    VkImageRes mips;
    CHECK(VK_CreateImage(ctx, md, mips));
    CHECK_EQ(mips.mipLevels, 6u);   // 32x32: 32, 16, 8, 4, 2, 1
    VkImageRes none;
    if (ctx.maxSamples >= 4) {
        md.samples = 4;
        md.mipLevels = 2;
        g_log.clear();
        CHECK(!VK_CreateImage(ctx, md, none));
        CHECK(none.image == VK_NULL_HANDLE && LogHasLevel(2));
    }

    // Bad input: refused, logged, out left empty.
    VkImageDesc zero = cd;
    zero.width = 0;
    g_log.clear();
    CHECK(!VK_CreateImage(ctx, zero, none));
    CHECK(none.image == VK_NULL_HANDLE && none.view == VK_NULL_HANDLE && LogHasLevel(2));

    // Re-creating into a live struct defers the old image, not leaks it.
    CHECK(VK_CreateImage(ctx, dd, depth));
    VK_DestroyImage(ctx, depth);
    VK_DestroyImage(ctx, msaa);
    VK_DestroyImage(ctx, mips);
    CHECK(depth.image == VK_NULL_HANDLE && depth.view == VK_NULL_HANDLE && depth.allocation == nullptr &&
          depth.samples == 0);
    VK_FlushDeferred(ctx);
    CHECK_EQ(VK_DebugLiveAllocationCount(ctx), live0);
    Shutdown(ctx);
}

// Final review A6: a program's optional device features and extensions. Each
// feature is in ctx.features exactly when the device has it; a name no device
// has is left off without failing init; a real extension is on when listed.
void optional_features_and_extensions()
{
    VkContext ctx;
    VkInitInfo info = HeadlessInfo();
    info.optionalFeatures.sampleRateShading = VK_TRUE;
    info.optionalFeatures.independentBlend = VK_TRUE;
    const char* const exts[] = { "VK_NOT_A_REAL_extension", VK_EXT_MEMORY_BUDGET_EXTENSION_NAME, nullptr };
    info.optionalDeviceExtensions = exts;
    info.optionalDeviceExtensionCount = 3;
    g_log.clear();
    CHECK(VK_Init(ctx, info));
    CHECK(LogHas(0, "VK_NOT_A_REAL_extension"));
    VkPhysicalDeviceFeatures have{};
    ctx.vkGetPhysicalDeviceFeatures_(ctx.phys, &have);
    CHECK(ctx.features.sampleRateShading == have.sampleRateShading);
    CHECK(ctx.features.independentBlend == have.independentBlend);
    CHECK(ctx.features.samplerAnisotropy == have.samplerAnisotropy);   // the module's own, as before
    CHECK(ctx.features.geometryShader == VK_FALSE);                     // not asked for: off
    CHECK(!VK_DeviceExtensionEnabled(ctx, "VK_NOT_A_REAL_extension"));
    CHECK(!VK_DeviceExtensionEnabled(ctx, nullptr));
    CHECK(!VK_DeviceExtensionEnabled(ctx, VK_KHR_SWAPCHAIN_EXTENSION_NAME));   // headless: never enabled

    uint32_t n = 0;
    ctx.vkEnumerateDeviceExtensionProperties_(ctx.phys, nullptr, &n, nullptr);
    std::vector<VkExtensionProperties> list(n);
    if (n)
        ctx.vkEnumerateDeviceExtensionProperties_(ctx.phys, nullptr, &n, list.data());
    bool listed = false;
    for (uint32_t i = 0; i < n; ++i)
        listed = listed || std::strcmp(list[i].extensionName, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME) == 0;
    CHECK(VK_DeviceExtensionEnabled(ctx, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME) == listed);
    std::printf("  optional: sampleRateShading %u, independentBlend %u, %s %s\n", ctx.features.sampleRateShading,
                ctx.features.independentBlend, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME, listed ? "on" : "not listed");
    Shutdown(ctx);
    CHECK(!VK_DeviceExtensionEnabled(ctx, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME));   // reset context

    // Without the request none of them is on.
    CHECK(VK_Init(ctx, HeadlessInfo()));
    CHECK(ctx.features.sampleRateShading == VK_FALSE && ctx.features.independentBlend == VK_FALSE);
    CHECK(!VK_DeviceExtensionEnabled(ctx, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME));
    Shutdown(ctx);
}

// Module log lines of one level, the validation layer's and the loader's own
// ("vulkan runtime") left out: those describe the machine, not the module.
int ModuleLines(int level, const char* needle = nullptr)
{
    int n = 0;
    for (const LogLine& l : g_log)
        if (l.level == level && l.text.find("validation:") == std::string::npos &&
            l.text.find("vulkan runtime:") == std::string::npos &&
            (!needle || l.text.find(needle) != std::string::npos))
            ++n;
    return n;
}

// Minor fix 1: a vkCreateDevice that fails while the program's optional
// extensions or features are on (an extension listed without one it depends
// on makes the create invalid) is retried once without any of them. The
// failure is forced through VK_CORE_TEST_FAIL=device_optional, which fails
// only the attempt that carries optional items.
void optional_items_dropped_on_retry()
{
    VkContext probe;
    CHECK(VK_Init(probe, HeadlessInfo()));
    VkPhysicalDeviceFeatures have{};
    probe.vkGetPhysicalDeviceFeatures_(probe.phys, &have);
    uint32_t n = 0;
    probe.vkEnumerateDeviceExtensionProperties_(probe.phys, nullptr, &n, nullptr);
    std::vector<VkExtensionProperties> list(n);
    if (n)
        probe.vkEnumerateDeviceExtensionProperties_(probe.phys, nullptr, &n, list.data());
    bool budget = false;
    for (uint32_t i = 0; i < n; ++i)
        budget = budget || std::strcmp(list[i].extensionName, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME) == 0;
    Shutdown(probe);
    if (!budget && !have.sampleRateShading && !have.independentBlend) {
        std::printf("  SKIP optional_items_dropped_on_retry: the device has none of the optional items used\n");
        return;
    }

    VkInitInfo info = HeadlessInfo();
    info.optionalFeatures.sampleRateShading = VK_TRUE;
    info.optionalFeatures.independentBlend = VK_TRUE;
    const char* const exts[] = { VK_EXT_MEMORY_BUDGET_EXTENSION_NAME };
    info.optionalDeviceExtensions = exts;
    info.optionalDeviceExtensionCount = 1;

    VkContext ctx;
    SetEnv("VK_CORE_TEST_FAIL", "device_optional");
    g_log.clear();
    const bool ok = VK_Init(ctx, info);
    SetEnv("VK_CORE_TEST_FAIL", nullptr);
    CHECK(ok);
    CHECK_EQ(ModuleLines(1), 1);                         // exactly one warning: the retry
    CHECK_EQ(ModuleLines(1, "vkCreateDevice"), 1);
    CHECK_EQ(ModuleLines(2), 0);                         // a recovered failure is no error
    CHECK(!VK_DeviceExtensionEnabled(ctx, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME));
    CHECK(ctx.features.sampleRateShading == VK_FALSE && ctx.features.independentBlend == VK_FALSE);
    CHECK(ctx.features.samplerAnisotropy == have.samplerAnisotropy);   // the module's own stay
    CHECK(ctx.features.fillModeNonSolid == have.fillModeNonSolid);
    Shutdown(ctx);

    // The hook fails only an attempt WITH optional items: without any there
    // is nothing to drop, so init runs as usual, with no warning.
    SetEnv("VK_CORE_TEST_FAIL", "device_optional");
    g_log.clear();
    const bool plain = VK_Init(ctx, HeadlessInfo());
    SetEnv("VK_CORE_TEST_FAIL", nullptr);
    CHECK(plain);
    CHECK_EQ(ModuleLines(1), 0);
    Shutdown(ctx);

    // Without the hook the same request keeps every item the device has.
    CHECK(VK_Init(ctx, info));
    CHECK(VK_DeviceExtensionEnabled(ctx, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME) == budget);
    CHECK(ctx.features.sampleRateShading == have.sampleRateShading);
    Shutdown(ctx);
}

// Minor fix 2: VK_CreateImage's aspect. 0 derives it from the format; an
// aspect the format does not have is refused before anything is created.
void create_image_aspect()
{
    VkContext ctx;
    CHECK(VK_Init(ctx, HeadlessInfo()));
    const uint32_t live0 = VK_DebugLiveAllocationCount(ctx);
    const VkFormat depthStencil = VK_FindDepthFormat(ctx, true);
    const VkFormat depthAny = VK_FindDepthFormat(ctx, false);

    // Refused: one error line each, out empty, nothing allocated.
    struct Bad { VkFormat format; VkImageUsageFlags usage; VkImageAspectFlags aspect; const char* what; };
    const Bad bad[] = {
        { depthAny, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_COLOR_BIT, "COLOR on a depth format" },
        { VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT, "DEPTH on a colour format" },
        { VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_IMAGE_ASPECT_STENCIL_BIT, "STENCIL on a colour format" },
        { VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
          VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT, "STENCIL on a depth-only format" },
    };
    for (const Bad& b : bad) {
        if (b.format == VK_FORMAT_UNDEFINED)
            continue;
        VkImageDesc d;
        d.format = b.format;
        d.width = d.height = 16;
        d.usage = b.usage;
        d.aspect = b.aspect;
        VkImageRes none;
        g_log.clear();
        const bool made = VK_CreateImage(ctx, d, none);
        CHECK(!made);
        CHECK(none.image == VK_NULL_HANDLE && none.view == VK_NULL_HANDLE && none.allocation == nullptr);
        CHECK_EQ(ModuleLines(2), 1);
        CHECK_EQ(ModuleLines(2, "aspect"), 1);
        CHECK_EQ(VK_DebugLiveAllocationCount(ctx), live0);
        if (made) {
            std::printf("  create_image_aspect: %s was accepted\n", b.what);
            VK_DestroyImage(ctx, none);
            VK_FlushDeferred(ctx);
        }
    }

    // Aspect 0: COLOR for a colour format, DEPTH | STENCIL for a depth-stencil
    // format, DEPTH for a depth-only one (the view the attachment needs).
    struct Good { VkFormat format; VkImageUsageFlags usage; VkImageAspectFlags want; };
    const Good good[] = {
        { VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_IMAGE_ASPECT_COLOR_BIT },
        { depthStencil, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT },
        { depthAny, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
          VK_FormatHasStencil(depthAny) ? VkImageAspectFlags(VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT)
                                        : VkImageAspectFlags(VK_IMAGE_ASPECT_DEPTH_BIT) },
    };
    for (const Good& g : good) {
        if (g.format == VK_FORMAT_UNDEFINED) {
            std::printf("  SKIP create_image_aspect: no depth format with stencil\n");
            continue;
        }
        VkImageDesc d;
        d.format = g.format;
        d.width = d.height = 16;
        d.usage = g.usage;
        d.aspect = 0;
        VkImageRes img;
        g_log.clear();
        CHECK(VK_CreateImage(ctx, d, img));
        CHECK(img.image != VK_NULL_HANDLE && img.view != VK_NULL_HANDLE);
        CHECK_EQ(ModuleLines(2), 0);
        CHECK_EQ(ctx.impl->testLastImageViewAspect, g.want);
        VK_DestroyImage(ctx, img);
    }
    VK_FlushDeferred(ctx);
    CHECK_EQ(VK_DebugLiveAllocationCount(ctx), live0);
    Shutdown(ctx);
}

// Minor fix 3a: a VK_BeginFrame or VK_EndFrame that arrives while one of them
// is running is refused (one error line, Skipped, nothing touched). Driven
// without a window: the module calls the log callback synchronously from
// inside VK_EndFrame ("no frame open" on a headless context), and this
// callback calls both functions again from there.
VkContext* g_reenterCtx = nullptr;
bool g_reentering = false;
VkFrameStatus g_innerBegin = VkFrameStatus::Ok;
VkFrameStatus g_innerEnd = VkFrameStatus::Ok;

void ReenteringLog(int level, const char* message)
{
    CaptureLog(level, message);
    if (!g_reenterCtx || g_reentering || level != 2 || !message || !std::strstr(message, "VK_EndFrame: no frame open"))
        return;
    g_reentering = true;
    VkFrame inner{};
    g_innerBegin = VK_BeginFrame(*g_reenterCtx, inner);
    g_innerEnd = VK_EndFrame(*g_reenterCtx, inner);
    g_reentering = false;
    g_reenterCtx = nullptr;   // once
}

void frame_call_reentry_refused()
{
    VkContext ctx;
    CHECK(VK_Init(ctx, HeadlessInfo()));
    g_reenterCtx = &ctx;
    g_innerBegin = g_innerEnd = VkFrameStatus::Ok;
    g_log.clear();
    VK_SetLogCallback(ReenteringLog);
    VkFrame f{};
    const VkFrameStatus outer = VK_EndFrame(ctx, f);
    VK_SetLogCallback(CaptureLog);
    g_reenterCtx = nullptr;
    CHECK(outer == VkFrameStatus::Skipped);
    CHECK(g_innerBegin == VkFrameStatus::Skipped);
    CHECK(g_innerEnd == VkFrameStatus::Skipped);
    CHECK_EQ(ModuleLines(2, "VK_BeginFrame: called while"), 1);
    CHECK_EQ(ModuleLines(2, "VK_EndFrame: called while"), 1);
    CHECK_EQ(ModuleLines(2, "VK_EndFrame: no frame open"), 1);   // the outer call's own, only

    // The guard is released on the way out: the next call is an ordinary one.
    g_log.clear();
    CHECK(VK_EndFrame(ctx, f) == VkFrameStatus::Skipped);
    CHECK_EQ(ModuleLines(2, "called while"), 0);
    CHECK_EQ(ModuleLines(2, "VK_EndFrame: no frame open"), 1);
    CHECK(VK_BeginFrame(ctx, f) == VkFrameStatus::Skipped);   // headless, as always
    CHECK(!ctx.impl->inFrameCall);
    Shutdown(ctx);
}

} // namespace

void RunDeviceTests(int& checks, int& failures)
{
    undefined_barrier_orders_reuse();
    undefined_barrier_orders_colour_reuse();
    create_image();
    optional_features_and_extensions();
    optional_items_dropped_on_retry();
    create_image_aspect();
    frame_call_reentry_refused();
    checks += g_tests;
    failures += g_fails;
}
