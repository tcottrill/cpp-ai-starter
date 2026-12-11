// SPDX-License-Identifier: MIT
// vk_screen_pass.cpp - the screen pass: lazy open, suspend and resume around
// a program's offscreen passes, the core-owned depth and MSAA attachments,
// and the pass key pipelines are chosen by.
//
// The lazy pass is AAE's (VK_EnsureFramePass, VK_SuspendFramePass,
// VK_ResumeFramePass): opening a pass costs a tile store and reload on tile
// GPUs, so nothing is opened until something draws, the first open clears and
// later opens of the same frame load. Its state was file-scope in AAE and
// lives in VkContextImpl here.
//
// Every later open is preceded by a barrier on each attachment: the earlier
// instance's stores (and MSAA resolve) and this instance's loads are both
// COLOR_ATTACHMENT_OUTPUT / fragment-test accesses of DIFFERENT rendering
// instances, which nothing else orders. AAE relied on the barriers of the
// offscreen work recorded in between; that holds only while such work exists.
#include "vk_internal.h"

namespace {

// A call that must touch nothing, whatever state the pass is in: one made
// while VK_BeginFrame or VK_EndFrame runs (from a callback inside them), or
// one with a VkFrame that is not the open frame's (the stale copy the outer
// half of a re-entered frame function still holds). One error line. Checked
// before the "nothing to do" early returns, so a stale frame is always told.
bool ForeignCall(VkContext& ctx, const VkFrame& frame, const char* what)
{
    const VkContextImpl* impl = ctx.impl;
    if (!impl || ctx.deviceLost)
        return false;   // nothing is recorded after a loss; FrameUsable says so quietly
    if (impl->inFrameCall) {
        VKC_ERROR("%s: called while VK_BeginFrame or VK_EndFrame is running; ignored", what);
        return true;
    }
    if (impl->frameOpen && frame.serial != impl->frameSerial) {
        VKC_ERROR("%s: the VkFrame is not the open frame's (serial %u, open frame %u; a stale copy?); ignored",
                  what, frame.serial, impl->frameSerial);
        return true;
    }
    return false;
}

bool FrameUsable(VkContext& ctx, const VkFrame& frame, const char* what)
{
    if (ctx.deviceLost)
        return false;   // nothing is recorded after a loss
    if (ForeignCall(ctx, frame, what))
        return false;
    VkContextImpl* impl = ctx.impl;
    if (!impl || !impl->frameOpen || frame.cmd != impl->frameCmd || frame.cmd == VK_NULL_HANDLE) {
        VKC_ERROR("%s: no frame open, or not this frame's VkFrame; ignored", what);
        return false;
    }
    return true;
}

// A program's own pass still open: beginning the screen pass inside it would
// nest rendering instances (undefined behaviour, a driver crash at best).
bool OtherPassOpen(VkContext& ctx, const char* what)
{
    if (ctx.impl->passOpen || ctx.activeColorFormat == VK_FORMAT_UNDEFINED)
        return false;
    VKC_ERROR("%s: another pass is still open (activeColorFormat %d); missing its end? Ignored",
              what, (int)ctx.activeColorFormat);
    return true;
}

VkImageAspectFlags DepthAspect(VkFormat f)
{
    return VK_FormatHasStencil(f) ? (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT) : VK_IMAGE_ASPECT_DEPTH_BIT;
}

} // namespace

void VkInternal_OpenScreenPass(VkContext& ctx, const VkScreenPassInfo& info)
{
    VkContextImpl& impl = *ctx.impl;
    VkCommandBuffer cmd = impl.frameCmd;
    const VkFrameTarget target = VkInternal_FrameTarget(ctx, impl.frameImageIndex);
    if (!target.view) {
        VKC_ERROR("screen pass: no frame target for image %u; ignored", impl.frameImageIndex);
        return;
    }
    const bool first = !impl.passOpenedThisFrame;
    const bool msaa = ctx.screenSamples > 1 && impl.screenMsaaView != VK_NULL_HANDLE;
    const bool depth = ctx.screenDepthFormat != VK_FORMAT_UNDEFINED && impl.screenDepthView != VK_NULL_HANDLE;
    const VkImageAspectFlags depthAspect = DepthAspect(ctx.screenDepthFormat);

    if (first) {
        // Contents of all three are discarded: the first open defines them.
        // The MSAA and depth images are each ONE image shared by both frames
        // in flight: VK_CmdImageBarrier's UNDEFINED path waits for the
        // previous frame's writes (and resolve) in the same stage
        // (LESSONS.md, items 17 and 19).
        VkInternal_FrameTargetAcquire(ctx, cmd, impl.frameImageIndex);
        if (msaa)
            VK_CmdImageBarrier(ctx, cmd, impl.screenMsaaImage, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                               VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 0, 1);
        if (depth)
            VK_CmdImageBarrier(ctx, cmd, impl.screenDepthImage, depthAspect, VK_IMAGE_LAYOUT_UNDEFINED,
                               VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, 0, 1);
    } else {
        // LOAD after this frame's earlier instance: its stores first.
        VK_CmdImageBarrier(ctx, cmd, target.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                           VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 0, 1);
        if (msaa)
            VK_CmdImageBarrier(ctx, cmd, impl.screenMsaaImage, VK_IMAGE_ASPECT_COLOR_BIT,
                               VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 0, 1);
        if (depth)
            VK_CmdImageBarrier(ctx, cmd, impl.screenDepthImage, depthAspect, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                               VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, 0, 1);
    }

    // Colour: clear when asked; on a first open without a clear the contents
    // are the program's to overwrite (DONT_CARE); otherwise keep them.
    const VkAttachmentLoadOp colorLoad = info.clear ? VK_ATTACHMENT_LOAD_OP_CLEAR
                                       : first      ? VK_ATTACHMENT_LOAD_OP_DONT_CARE
                                                    : VK_ATTACHMENT_LOAD_OP_LOAD;
    VkRenderingAttachmentInfo ca{ VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    ca.imageView = msaa ? impl.screenMsaaView : target.view;
    ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    ca.loadOp = colorLoad;
    ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    for (int i = 0; i < 4; ++i)
        ca.clearValue.color.float32[i] = info.clearColor[i];
    if (msaa) {
        // Resolved into the frame target at every vkCmdEndRendering of the
        // pass (each suspend too); the MSAA image itself is stored so a
        // resumed pass continues where it left off.
        ca.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
        ca.resolveImageView = target.view;
        ca.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    }

    // Depth (and stencil) is cleared at the first open of every frame, clear
    // or not: an undefined depth buffer is never what a program wants.
    VkRenderingAttachmentInfo da{ VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    if (depth) {
        da.imageView = impl.screenDepthView;
        da.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        da.loadOp = (first || info.clear) ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        da.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        da.clearValue.depthStencil = { info.clearDepth, info.clearStencil };
    }

    const VkExtent2D extent = VK_FrameTargetExtent(ctx);
    VkRenderingInfo ri{ VK_STRUCTURE_TYPE_RENDERING_INFO };
    ri.renderArea = { { 0, 0 }, extent };
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &ca;
    if (depth) {
        ri.pDepthAttachment = &da;
        if (VK_FormatHasStencil(ctx.screenDepthFormat))
            ri.pStencilAttachment = &da;
    }
    ctx.vkCmdBeginRendering_(cmd, &ri);

    VkViewport vp{ 0.0f, 0.0f, (float)extent.width, (float)extent.height, 0.0f, 1.0f };
    ctx.vkCmdSetViewport_(cmd, 0, 1, &vp);
    VkRect2D sc{ { 0, 0 }, extent };
    ctx.vkCmdSetScissor_(cmd, 0, 1, &sc);

    impl.passOpen = true;
    impl.passOpenedThisFrame = true;
    // Pipelines are chosen by the open pass, never by the swapchain format.
    ctx.activeColorFormat = target.format;
    ctx.activeDepthFormat = depth ? ctx.screenDepthFormat : VK_FORMAT_UNDEFINED;
    ctx.activeSamples = msaa ? ctx.screenSamples : 1;
}

void VkInternal_CloseScreenPass(VkContext& ctx)
{
    VkContextImpl& impl = *ctx.impl;
    if (!impl.passOpen)
        return;
    ctx.vkCmdEndRendering_(impl.frameCmd);
    impl.passOpen = false;
    ctx.activeColorFormat = VK_FORMAT_UNDEFINED;
    ctx.activeDepthFormat = VK_FORMAT_UNDEFINED;
    ctx.activeSamples = 0;
}

// ---------------------------------------------------------------- public

void VK_BeginScreenPass(VkContext& ctx, const VkFrame& frame, const VkScreenPassInfo& info)
{
    if (!FrameUsable(ctx, frame, "VK_BeginScreenPass"))
        return;
    if (ctx.impl->passOpen) {
        VKC_ERROR("VK_BeginScreenPass: the screen pass is already open; ignored");
        return;
    }
    if (OtherPassOpen(ctx, "VK_BeginScreenPass"))
        return;
    VkInternal_OpenScreenPass(ctx, info);
}

void VK_SetScreenPassDefaults(VkContext& ctx, const VkScreenPassInfo& info)
{
    if (!ctx.impl) {
        VKC_ERROR("VK_SetScreenPassDefaults: context not initialized");
        return;
    }
    // Kept for the life of the context (VK_Init starts from VkScreenPassInfo's
    // defaults); read at each lazy first open and by VK_EndFrame's own pass.
    ctx.impl->passInfo = info;
}

void VK_EnsureScreenPass(VkContext& ctx, const VkFrame& frame)
{
    if (ForeignCall(ctx, frame, "VK_EnsureScreenPass"))
        return;
    if (ctx.impl && ctx.impl->passOpen && !ctx.deviceLost)
        return;   // open already: nothing to do
    if (!FrameUsable(ctx, frame, "VK_EnsureScreenPass") || OtherPassOpen(ctx, "VK_EnsureScreenPass"))
        return;
    VkScreenPassInfo info = ctx.impl->passInfo;   // first open: the defaults (VK_SetScreenPassDefaults)
    if (ctx.impl->passOpenedThisFrame)
        info.clear = false;                       // later opens: LOAD
    VkInternal_OpenScreenPass(ctx, info);
}

void VK_SuspendScreenPass(VkContext& ctx, const VkFrame& frame)
{
    if (ForeignCall(ctx, frame, "VK_SuspendScreenPass"))
        return;
    // Not open (never opened yet, or already suspended): nothing to suspend,
    // which is what a caller that suspends unconditionally wants.
    if (!ctx.impl || !ctx.impl->passOpen)
        return;
    if (!FrameUsable(ctx, frame, "VK_SuspendScreenPass"))
        return;
    VkInternal_CloseScreenPass(ctx);
}

void VK_ResumeScreenPass(VkContext& ctx, const VkFrame& frame)
{
    VK_EnsureScreenPass(ctx, frame);
}

void VK_EndScreenPass(VkContext& ctx, const VkFrame& frame)
{
    if (ForeignCall(ctx, frame, "VK_EndScreenPass"))
        return;
    if (!ctx.impl || !ctx.impl->passOpen)
        return;
    if (!FrameUsable(ctx, frame, "VK_EndScreenPass"))
        return;
    VkInternal_CloseScreenPass(ctx);
}
