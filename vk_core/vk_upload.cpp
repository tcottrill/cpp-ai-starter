// SPDX-License-Identifier: MIT
// vk_upload.cpp - the upload command buffer (single uploads and nestable
// batches), VK_CmdImageBarrier and the core's swapchain acquire barrier.
//
// Merged from the two programs this module was extracted from: one
// program's VK_EndUpload (every exit
// reports its VkResult) and AAE's batch (one submit for many textures, and
// objects referenced by the unsubmitted batch wait for it). The batch state
// that was file-scope there lives in VkContextImpl here.
#include "vk_internal.h"

namespace {

bool BeginRecording(VkContext& ctx, const char* what)
{
    // One buffer in its own pool, so resetting the pool is the cheapest
    // way to recycle it.
    if (!VK_CheckResult(ctx, ctx.vkResetCommandPool_(ctx.device, ctx.uploadPool, 0), what))
        return false;
    VkCommandBufferBeginInfo bi{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (!VK_CheckResult(ctx, ctx.vkBeginCommandBuffer_(ctx.uploadCmd, &bi), what))
        return false;
    ctx.impl->uploadRecording = true;
    return true;
}

// Ends, submits and waits for the upload command buffer, then releases what
// waited for it. Runs OUTSIDE the frame loop (loading), so a failure here is
// often the first sign of a sick device: every exit names its VkResult.
bool SubmitAndWait(VkContext& ctx, const char* what)
{
    VkContextImpl& impl = *ctx.impl;
    impl.uploadRecording = false;   // whatever happens next, it no longer records

    // Readback: makes transfer writes visible to the host once the fence
    // wait returns, so GpuToCpu buffers can be read straight away.
    VkMemoryBarrier2 mb{ VK_STRUCTURE_TYPE_MEMORY_BARRIER_2 };
    mb.srcStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
    mb.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    mb.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
    mb.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
    VkDependencyInfo dep{ VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
    dep.memoryBarrierCount = 1;
    dep.pMemoryBarriers = &mb;
    ctx.vkCmdPipelineBarrier2_(ctx.uploadCmd, &dep);

    bool submitted = false;
    bool ok = VK_CheckResult(ctx, ctx.vkEndCommandBuffer_(ctx.uploadCmd), what) &&
              VK_CheckResult(ctx, ctx.vkResetFences_(ctx.device, 1, &ctx.uploadFence), what);
    if (ok) {
        VkCommandBufferSubmitInfo csi{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO };
        csi.commandBuffer = ctx.uploadCmd;
        VkSubmitInfo2 si{ VK_STRUCTURE_TYPE_SUBMIT_INFO_2 };
        si.commandBufferInfoCount = 1;
        si.pCommandBufferInfos = &csi;
        ok = VK_CheckResult(ctx, ctx.vkQueueSubmit2_(ctx.gfxQueue, 1, &si, ctx.uploadFence), what);
        submitted = ok;
        if (ok)
            impl.testUploadSubmitCount++;
    }
    if (ok)
        ok = VK_CheckResult(ctx, ctx.vkWaitForFences_(ctx.device, 1, &ctx.uploadFence, VK_TRUE, UINT64_MAX), what);

    // Release what waited for this upload only when the GPU provably is
    // done with it: it ran, it was never submitted (a rejected submit leaves
    // its resources untouched), or the device is lost. After a failed wait
    // the queue idle decides; if even that fails the objects stay until
    // VK_Shutdown rather than risk a use-after-free.
    bool done = ok || !submitted || ctx.deviceLost;
    if (!done)
        done = VK_CheckResult(ctx, ctx.vkQueueWaitIdle_(ctx.gfxQueue), what) || ctx.deviceLost;
    if (done) {
        VkInternal_UploadCompleted(ctx);
    } else {
        impl.pending.Append(impl.uploadOwned);
        impl.pending.Append(impl.uploadDeferred);
        impl.pendingSlotsWaited = 0;
        // The command buffer may still be pending; resetting its pool for
        // the next upload would be invalid, so uploads stop here.
        impl.uploadUnusable = true;
        VKC_ERROR("%s: upload completion unknown; no further uploads on this context (VK_Shutdown + VK_Init)", what);
    }
    return ok;
}

bool Usable(VkContext& ctx, const char* what)
{
    if (!ctx.impl || !ctx.device) {
        VKC_ERROR("%s: context not initialized", what);
        return false;
    }
    if (ctx.deviceLost) {
        VKC_ERROR("%s: device lost", what);
        return false;
    }
    if (ctx.impl->uploadUnusable) {
        VKC_ERROR("%s: an earlier upload may still be running; uploads are disabled", what);
        return false;
    }
    return true;
}

} // namespace

bool VK_BeginUpload(VkContext& ctx)
{
    if (!Usable(ctx, "VK_BeginUpload"))
        return false;
    if (ctx.impl->uploadRecording) {
        VKC_ERROR("VK_BeginUpload: %s is already open", ctx.impl->uploadBatchDepth ? "an upload batch" : "an upload");
        return false;
    }
    return BeginRecording(ctx, "VK_BeginUpload");
}

bool VK_EndUpload(VkContext& ctx)
{
    if (!ctx.impl || !ctx.impl->uploadRecording) {
        VKC_ERROR("VK_EndUpload: no upload open");
        return false;
    }
    if (ctx.impl->uploadBatchDepth > 0) {
        VKC_ERROR("VK_EndUpload: a batch is open; end it with VK_EndUploadBatch");
        return false;
    }
    return SubmitAndWait(ctx, "VK_EndUpload");
}

bool VK_BeginUploadBatch(VkContext& ctx)
{
    if (!Usable(ctx, "VK_BeginUploadBatch"))
        return false;
    VkContextImpl& impl = *ctx.impl;
    if (impl.uploadBatchDepth > 0) {
        ++impl.uploadBatchDepth;   // nested: join the batch already recording
        return true;
    }
    if (impl.uploadRecording) {
        VKC_ERROR("VK_BeginUploadBatch: a plain upload is open; end it first");
        return false;
    }
    if (!BeginRecording(ctx, "VK_BeginUploadBatch"))
        return false;
    impl.uploadBatchDepth = 1;
    return true;
}

bool VK_EndUploadBatch(VkContext& ctx)
{
    if (!ctx.impl || ctx.impl->uploadBatchDepth <= 0) {
        VKC_ERROR("VK_EndUploadBatch: no batch open");
        return false;
    }
    if (--ctx.impl->uploadBatchDepth > 0)
        return true;   // an outer batch still owns the command buffer
    const bool ok = SubmitAndWait(ctx, "VK_EndUploadBatch");
    if (!ok)
        VKC_ERROR("VK_EndUploadBatch: submit failed; textures recorded in this batch are unusable");
    return ok;
}

VkCommandBuffer VK_UploadCmd(VkContext& ctx)
{
    return (ctx.impl && ctx.impl->uploadRecording) ? ctx.uploadCmd : VK_NULL_HANDLE;
}

// ---------------------------------------------------------------- barriers

namespace {

// How a layout is used: the stage, and the reads and writes made in it. As
// the source of a barrier only the writes matter (a read needs only the
// execution dependency); as the destination both do.
struct LayoutUse {
    VkPipelineStageFlags2 stage;
    VkAccessFlags2 read;
    VkAccessFlags2 write;
};

LayoutUse UseOf(VkImageLayout layout)
{
    switch (layout) {
    case VK_IMAGE_LAYOUT_UNDEFINED:
        return { VK_PIPELINE_STAGE_2_NONE, 0, 0 };
    case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
        return { VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT, 0 };
    case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
        return { VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, 0, VK_ACCESS_2_TRANSFER_WRITE_BIT };
    case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
        return { VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                 VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, 0 };
    case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
        return { VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                 VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT };
    case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
    case VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL:
        return { VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                 VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT };
    case VK_IMAGE_LAYOUT_PRESENT_SRC_KHR:
        // The presentation engine is ordered by semaphores, not by this
        // barrier. As a source, COLOR_ATTACHMENT_OUTPUT chains with the
        // acquire semaphore's wait stage; as a destination nothing follows.
        return { VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0 };
    default:
        return { VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT };
    }
}

VkImageMemoryBarrier2 BarrierFor(VkImage image, VkImageAspectFlags aspect, VkImageLayout oldLayout,
                                  VkImageLayout newLayout, uint32_t baseMip, uint32_t mipCount)
{
    VkImageMemoryBarrier2 b{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2 };
    b.oldLayout = oldLayout;
    b.newLayout = newLayout;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange.aspectMask = aspect;
    b.subresourceRange.baseMipLevel = baseMip;
    b.subresourceRange.levelCount = mipCount;
    b.subresourceRange.baseArrayLayer = 0;
    b.subresourceRange.layerCount = 1;
    return b;
}

void Record(VkContext& ctx, VkCommandBuffer cmd, const VkImageMemoryBarrier2& b)
{
    VkDependencyInfo dep{ VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
    dep.imageMemoryBarrierCount = 1;
    dep.pImageMemoryBarriers = &b;
    ctx.vkCmdPipelineBarrier2_(cmd, &dep);
}

// The swapchain acquire masks (LESSONS.md, item 2): the source stage is the
// stage the submit waits imageAvailable at, with no source access, because
// the presentation engine, not an earlier command, last used the image and
// the semaphore orders it. Right ONLY for an image just handed back by an
// acquire; any other image needs its earlier writes waited for.
void SetAcquireMasks(VkImageMemoryBarrier2& b)
{
    b.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    b.srcAccessMask = 0;
    b.dstStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    b.dstAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
}

} // namespace

void VkInternal_CmdSwapchainAcquireBarrier(VkContext& ctx, VkCommandBuffer cmd, VkImage image)
{
    if (!cmd || !image || !ctx.vkCmdPipelineBarrier2_)
        return;
    // From UNDEFINED: the frame's first use of an acquired image discards
    // its contents (the first open clears, the HDR encode writes every pixel).
    VkImageMemoryBarrier2 b = BarrierFor(image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                                         VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 0, 1);
    SetAcquireMasks(b);
    Record(ctx, cmd, b);
}

void VK_CmdImageBarrier(VkContext& ctx, VkCommandBuffer cmd, VkImage image, VkImageAspectFlags aspect,
                        VkImageLayout oldLayout, VkImageLayout newLayout, uint32_t baseMip, uint32_t mipCount)
{
    if (!cmd || !image || !ctx.vkCmdPipelineBarrier2_)
        return;
    if (newLayout == VK_IMAGE_LAYOUT_UNDEFINED) {
        VKC_ERROR("VK_CmdImageBarrier: UNDEFINED is not a valid new layout");
        return;
    }

    VkImageMemoryBarrier2 b = BarrierFor(image, aspect, oldLayout, newLayout, baseMip, mipCount);

    // Swapchain acquire and release keep the exact, asymmetric masks of
    // the swapchain barrier of one of the two programs this module was
    // extracted from (LESSONS.md, item 2):
    // one catch-all set for both directions corrupted GPU state on the
    // release path with two frames in flight. Only PRESENT_SRC names a
    // swapchain image here: UNDEFINED -> COLOR_ATTACHMENT is a program's own
    // colour target as often as not (reused every frame), so it takes the
    // general UNDEFINED path below. The core's own first use of an acquired
    // swapchain image goes through VkInternal_CmdSwapchainAcquireBarrier.
    const bool acquire = oldLayout == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR &&
                         newLayout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    const bool release = oldLayout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL &&
                         newLayout == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    if (acquire) {
        SetAcquireMasks(b);
    } else if (release) {
        b.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        b.srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
        b.dstStageMask = VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT;
        b.dstAccessMask = 0;
    } else {
        const LayoutUse from = UseOf(oldLayout);
        const LayoutUse to = UseOf(newLayout);
        if (oldLayout == VK_IMAGE_LAYOUT_UNDEFINED) {
            // UNDEFINED drops the contents but not the ordering: an image
            // reused every frame (a depth buffer or colour target shared by
            // both frames in flight) must not be written again before the
            // previous use's writes in the same stages finish. Waiting on the
            // destination's own stage and writes orders this use after the
            // last one (LESSONS.md, item 17).
            b.srcStageMask = to.stage;
            b.srcAccessMask = to.write;
        } else {
            b.srcStageMask = from.stage;
            b.srcAccessMask = from.write;
        }
        b.dstStageMask = newLayout == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR ? VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT : to.stage;
        b.dstAccessMask = to.read | to.write;
    }
    Record(ctx, cmd, b);
}
