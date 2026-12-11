// SPDX-License-Identifier: MIT
// smoke_scenarios_port.cpp - two smoke scenarios for what a renderer moved
// onto vk_core relies on beyond the frame loop: textures uploaded in the
// middle of a frame, and the swapchain image accessors a screenshot copies
// from. The contract is smoke_main.cpp's (which lists them): one window, real
// pixels, SKIP only for the reasons named there.
#include <cstdio>
#include <string>
#include <vector>

#include "smoke_scenarios_port.h"
#include "smoke_support.h"
#include "vk_internal.h"   // test hook: the upload submit count

namespace smoke {

namespace {

const VkScreenPassInfo kBlack{};

// A tightly packed RGBA8 image of one opaque colour.
std::vector<uint8_t> Solid(uint32_t w, uint32_t h, uint8_t r, uint8_t g, uint8_t b)
{
    std::vector<uint8_t> px((size_t)w * h * 4);
    for (size_t i = 0; i < px.size(); i += 4) {
        px[i] = r;
        px[i + 1] = g;
        px[i + 2] = b;
        px[i + 3] = 255;
    }
    return px;
}

// UNORM with a nearest sampler and one level: the texel bytes reach the
// screen unchanged (0 and 255 encode the same on an _SRGB swapchain).
VkTextureDesc NearestDesc(uint32_t w, uint32_t h)
{
    VkTextureDesc d;
    d.format = VK_FORMAT_R8G8B8A8_UNORM;
    d.width = w;
    d.height = h;
    d.filter = VK_FILTER_NEAREST;
    return d;
}

// A frame with no readback, so the frame before the next one may still be in
// flight when that one starts.
bool PlainFrame(VkContext& ctx, Renderer& r)
{
    VkFrame f;
    if (!BeginFrame(ctx, f))
        return false;
    VK_EnsureScreenPass(ctx, f);
    const float pos[3][3] = { { -0.6f, -0.6f, 0.5f }, { 0.6f, -0.6f, 0.5f }, { 0.0f, 0.7f, 0.5f } };
    const float red[4] = { 1, 0, 0, 1 };
    r.DrawTri(ctx, f.cmd, pos, red);
    VK_EndScreenPass(ctx, f);
    return EndFrame(ctx, f);
}

// Texture a over the left half, texture b over the right half.
void DrawBoth(VkContext& ctx, const VkFrame& f, Renderer& ra, Renderer& rb, const VkTexture& a, const VkTexture& b)
{
    const float W = (float)ctx.swapchainExtent.width, H = (float)ctx.swapchainExtent.height;
    const float half = (float)(uint32_t)(W / 2);
    VK_BeginScreenPass(ctx, f, kBlack);
    ra.DrawTextured(ctx, f.cmd, a.view, a.sampler, 0, 0, half, H);
    rb.DrawTextured(ctx, f.cmd, b.view, b.sampler, half, 0, W - half, H);
    VK_EndScreenPass(ctx, f);
}

void CheckBoth(const VkContext& ctx, bool asked, const Image& img, const char* what)
{
    if (!asked) {
        ReadbackRefused(ctx, what);
        return;
    }
    const Rgba left = img.At(img.w / 4, img.h / 2);
    const Rgba right = img.At(img.w * 3 / 4, img.h / 2);
    if (!Near(left, 0, 255, 0, 2))
        Fail("%s: left (%d,%d,%d), want the green texture made with its own upload", what, left.r, left.g, left.b);
    else if (!Near(right, 255, 0, 255, 2))
        Fail("%s: right (%d,%d,%d), want the magenta texture made in the upload batch", what, right.r, right.g,
             right.b);
}

bool IsBgra(VkFormat f)
{
    return f == VK_FORMAT_B8G8R8A8_SRGB || f == VK_FORMAT_B8G8R8A8_UNORM;
}

bool Is8BitRgba(VkFormat f)
{
    return IsBgra(f) || f == VK_FORMAT_R8G8B8A8_SRGB || f == VK_FORMAT_R8G8B8A8_UNORM;
}

// The copy a screenshot makes: the frame's swapchain image, after the screen
// pass, to TRANSFER_SRC, into `buf`, and back to COLOR_ATTACHMENT for
// VK_EndFrame's release barrier.
void RecordCopy(VkContext& ctx, VkCommandBuffer cmd, VkImage image, const VkBufferRes& buf, VkExtent2D e)
{
    VK_CmdImageBarrier(ctx, cmd, image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                       VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, 0, 1);
    VkBufferImageCopy region{};
    region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    region.imageExtent = { e.width, e.height, 1 };
    ctx.vkCmdCopyImageToBuffer_(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf.buffer, 1, &region);
    // The queue idle after the frame makes the copy complete; this makes its
    // writes visible to the host read.
    VkBufferMemoryBarrier2 bb{ VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2 };
    bb.srcStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
    bb.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    bb.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
    bb.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
    bb.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    bb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    bb.buffer = buf.buffer;
    bb.size = VK_WHOLE_SIZE;
    VkDependencyInfo dep{ VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
    dep.bufferMemoryBarrierCount = 1;
    dep.pBufferMemoryBarriers = &bb;
    ctx.vkCmdPipelineBarrier2_(cmd, &dep);
    VK_CmdImageBarrier(ctx, cmd, image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                       VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 0, 1);
}

// One pixel of the copied image as RGBA.
Rgba CopiedAt(const VkBufferRes& buf, VkExtent2D e, bool bgra, uint32_t x, uint32_t y)
{
    const uint8_t* p = static_cast<const uint8_t*>(buf.mapped) + ((size_t)y * e.width + x) * 4;
    return bgra ? Rgba{ p[2], p[1], p[0], p[3] } : Rgba{ p[0], p[1], p[2], p[3] };
}

} // namespace

// Textures made inside a frame, after VK_BeginFrame and before the screen
// pass: one by VK_CreateTexture with no upload open (its own upload, submitted
// and waited for at once), one inside VK_BeginUploadBatch / VK_EndUploadBatch.
// Both are drawn in that same frame and read back; the frame before is still
// in flight when the uploads submit. Two more frames draw them again.
void ScenarioUploadMidFrame()
{
    if (!OpenWindow())
        return;
    VkContext ctx;
    if (!InitContext(ctx, BaseInfo()))
        return;
    SetResizeTarget(&ctx);
    Renderer ra, rb;   // Renderer::DrawTextured takes one texture per renderer
    VkTexture texA, texB;
    if (ra.Init(ctx) && rb.Init(ctx) && PlainFrame(ctx, ra) && PlainFrame(ctx, ra) && PlainFrame(ctx, ra)) {
        VkFrame f;
        if (BeginFrame(ctx, f)) {
            const uint32_t submits0 = ctx.impl->testUploadSubmitCount;
            const std::vector<uint8_t> green = Solid(8, 8, 0, 255, 0);
            const std::vector<uint8_t> magenta = Solid(8, 8, 255, 0, 255);
            bool made = Check(VK_CreateTexture(ctx, NearestDesc(8, 8), green.data(), green.size(), texA),
                              "upload_mid_frame: VK_CreateTexture (own upload) inside the frame failed");
            if (made)
                made = Check(ctx.impl->testUploadSubmitCount == submits0 + 1,
                             "upload_mid_frame: the texture's own upload did not submit once");
            bool batchOpen = false;
            if (made)
                made = batchOpen = Check(VK_BeginUploadBatch(ctx), "upload_mid_frame: VK_BeginUploadBatch inside the frame failed");
            if (made)
                made = Check(VK_CreateTexture(ctx, NearestDesc(8, 8), magenta.data(), magenta.size(), texB),
                             "upload_mid_frame: VK_CreateTexture inside the upload batch failed");
            if (made)
                made = Check(ctx.impl->testUploadSubmitCount == submits0 + 1,
                             "upload_mid_frame: a texture in the open batch submitted on its own");
            if (batchOpen)
                made = Check(VK_EndUploadBatch(ctx), "upload_mid_frame: VK_EndUploadBatch inside the frame failed") && made;
            if (made)
                Check(ctx.impl->testUploadSubmitCount == submits0 + 2, "upload_mid_frame: the batch did not submit once");

            Image img;
            bool asked = false;
            if (!Failed()) {
                DrawBoth(ctx, f, ra, rb, texA, texB);
                asked = VK_ReadbackFrameRGBA8(ctx, f, img.px, img.w, img.h);
            }
            if (EndFrame(ctx, f) && !Failed())
                CheckBoth(ctx, asked, img, "upload_mid_frame (the upload frame)");
        }
        for (int i = 0; i < 2 && !Failed() && !Skipped(); ++i) {
            VkFrame g;
            if (!BeginFrame(ctx, g))
                break;
            DrawBoth(ctx, g, ra, rb, texA, texB);
            Image img;
            const bool asked = VK_ReadbackFrameRGBA8(ctx, g, img.px, img.w, img.h);
            if (!EndFrame(ctx, g))
                break;
            CheckBoth(ctx, asked, img, "upload_mid_frame (a later frame)");
        }
    }
    VK_DestroyTexture(ctx, texA);
    VK_DestroyTexture(ctx, texB);
    ra.Shutdown(ctx);
    rb.Shutdown(ctx);
    ShutdownContext(ctx);
}

// VK_SwapchainImageCount and VK_SwapchainImage: 0 and null without a
// swapchain (a context never initialized, a headless one); in a windowed
// context the count equals the image count the core logged for the swapchain
// in use, every index below it has an image and the count itself has none.
// In four frames the frame's image is copied between VK_EndScreenPass and
// VK_EndFrame (moved to TRANSFER_SRC and back with VK_CmdImageBarrier) and the
// copy must hold that frame's clear colour. SKIP (after the accessor checks)
// when the surface does not allow TRANSFER_SRC on swapchain images.
void ScenarioSwapchainImageAccessor()
{
    {
        VkContext none;
        Check(VK_SwapchainImageCount(none) == 0 && VK_SwapchainImage(none, 0) == VK_NULL_HANDLE,
              "swapchain_image_accessor: a context never initialized reports a swapchain image");
        VkContext headless;
        VkInitInfo hi = BaseInfo();
        hi.surface = nullptr;
        if (!InitContext(headless, hi))
            return;
        Check(headless.headless, "swapchain_image_accessor: the context without a surface is not headless");
        Check(VK_SwapchainImageCount(headless) == 0 && VK_SwapchainImage(headless, 0) == VK_NULL_HANDLE,
              "swapchain_image_accessor: a headless context reports a swapchain image");
        ShutdownContext(headless);
        if (Failed() || Skipped())
            return;
    }

    if (!OpenWindow())
        return;
    VkContext ctx;
    if (!InitContext(ctx, BaseInfo()))
        return;
    SetResizeTarget(&ctx);
    Check(!ctx.hdrActive && Is8BitRgba(ctx.swapchainFormat),
          "swapchain_image_accessor: not an 8-bit SDR swapchain with hdrRequest 0");
    VkBufferRes buf;
    for (int i = 0; i < 4 && !Failed() && !Skipped(); ++i) {
        VkFrame f;
        if (!BeginFrame(ctx, f))
            break;
        // The last swapchain line the core logged describes the swapchain in
        // use (VK_BeginFrame may just have recreated it).
        const std::string line = LastVkLog(" images, format ", 0);
        unsigned lw = 0, lh = 0, logged = 0;
        const bool parsed = std::sscanf(line.c_str(), "swapchain: %ux%u, %u images", &lw, &lh, &logged) == 3;
        const uint32_t count = VK_SwapchainImageCount(ctx);
        const VkImage image = VK_SwapchainImage(ctx, f.imageIndex);
        if (!parsed)
            Fail("swapchain_image_accessor: no swapchain line with an image count in the log");
        else if (count != logged)
            Fail("swapchain_image_accessor: VK_SwapchainImageCount is %u, the core logged %u images", count, logged);
        else if (f.imageIndex >= count || image == VK_NULL_HANDLE)
            Fail("swapchain_image_accessor: VK_SwapchainImage(frame.imageIndex %u) is null inside a frame (count %u)",
                 f.imageIndex, count);
        else if (VK_SwapchainImage(ctx, count) != VK_NULL_HANDLE)
            Fail("swapchain_image_accessor: VK_SwapchainImage(count) is not null");
        for (uint32_t k = 0; k < count && !Failed(); ++k)
            for (uint32_t j = 0; j < k && !Failed(); ++j)
                if (VK_SwapchainImage(ctx, k) == VK_NULL_HANDLE || VK_SwapchainImage(ctx, k) == VK_SwapchainImage(ctx, j))
                    Fail("swapchain_image_accessor: image %u is null or the same as image %u", k, j);

        VkScreenPassInfo pi;
        pi.clearColor[0] = 0.2f + 0.2f * (float)i;   // a different colour every frame
        pi.clearColor[1] = 0.5f;
        pi.clearColor[2] = 0.75f;
        VK_BeginScreenPass(ctx, f, pi);
        VK_EndScreenPass(ctx, f);
        const VkExtent2D e = ctx.swapchainExtent;
        bool copied = false;
        if (!Failed() && ctx.swapchainTransferSrc && ctx.vkCmdCopyImageToBuffer_) {
            const VkDeviceSize bytes = (VkDeviceSize)e.width * e.height * 4;
            if (buf.size != bytes && !VK_CreateBuffer(ctx, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, VkMemUse::GpuToCpu, buf))
                Fail("swapchain_image_accessor: the copy buffer of %llu bytes failed", (unsigned long long)bytes);
            if (!Failed()) {
                RecordCopy(ctx, f.cmd, image, buf, e);
                copied = true;
            }
        }
        if (!EndFrame(ctx, f) || Failed())
            break;
        if (!copied) {
            if (!ctx.swapchainTransferSrc)
                Skip("the surface does not allow TRANSFER_SRC on swapchain images (no copy from VK_SwapchainImage)");
            else
                Skip("device limitation: vkCmdCopyImageToBuffer is not available");
            break;
        }
        if (!Check(ctx.vkQueueWaitIdle_(ctx.gfxQueue) == VK_SUCCESS, "swapchain_image_accessor: vkQueueWaitIdle"))
            break;
        const bool bgra = IsBgra(ctx.swapchainFormat);
        const int r = ExpectedByte(ctx, pi.clearColor[0]), g = ExpectedByte(ctx, pi.clearColor[1]),
                  b = ExpectedByte(ctx, pi.clearColor[2]);
        const Rgba c = CopiedAt(buf, e, bgra, e.width / 2, e.height / 2);
        const Rgba k = CopiedAt(buf, e, bgra, 2, 2);
        if (!Near(c, r, g, b, 2) || !Near(k, r, g, b, 2))
            Fail("swapchain_image_accessor (frame %d): copied centre (%d,%d,%d), corner (%d,%d,%d), want the clear "
                 "colour (%d,%d,%d)", i, c.r, c.g, c.b, k.r, k.g, k.b, r, g, b);
    }
    VK_DestroyBuffer(ctx, buf);
    ShutdownContext(ctx);
}

} // namespace smoke
