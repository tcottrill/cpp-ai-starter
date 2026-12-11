// SPDX-License-Identifier: MIT
// vk_frame.cpp - VK_BeginFrame / VK_EndFrame, the frame target and the test
// readback. The screen pass is in vk_screen_pass.cpp.
//
// The ordering is the compositor frame of one of the two programs this module
// was extracted from (the one of its two frame paths that survived): fence wait, acquire, reset of this
// slot's command buffer only, record, release barrier, fence reset
// immediately before the submit, a rejected submit skips the present,
// present. AAE's lazy screen pass is kept: VK_BeginFrame opens no pass.
#include "vk_internal.h"
#include "sys_window.h"

#include <cstring>

namespace {

// An acquire normally returns within a frame; the bound only keeps a broken
// presentation engine from hanging the program (the frame is then Skipped).
const uint64_t kAcquireTimeoutNs = 1000000000ull;

VkFrameStatus Failure(const VkContext& ctx)
{
    return ctx.deviceLost ? VkFrameStatus::DeviceLost : VkFrameStatus::Skipped;
}

const char* FaultName(VkDebugFault f)
{
    switch (f) {
    case VkDebugFault::FailBeginCommandBuffer: return "FailBeginCommandBuffer";
    case VkDebugFault::RejectSubmit:           return "RejectSubmit";
    case VkDebugFault::PresentOutOfDate:       return "PresentOutOfDate";
    case VkDebugFault::DeviceLostOnSubmit:     return "DeviceLostOnSubmit";
    case VkDebugFault::None:                   break;
    }
    return "None";
}

// VK_DebugInject's one-shot: true (once) when `fault` is the armed fault at
// this site, which disarms it. The caller then uses the injected result in
// place of (or on top of) the real call's, and the code after it cannot tell
// the difference.
bool TakeFault(VkContext& ctx, VkDebugFault fault)
{
    VkContextImpl* impl = ctx.impl;
    if (!impl || impl->debugFault != fault || fault == VkDebugFault::None)
        return false;
    impl->debugFault = VkDebugFault::None;
    VKC_INFO("VK_DebugInject: %s fires here", FaultName(fault));
    return true;
}

// A frame given up after a successful acquire leaves the slot's
// imageAvailable semaphore signalled with nothing to wait on it, the image
// held, and (after a rejected submit) the fence reset with no submit to
// signal it. Waiting on that fence would hang, and signalling that semaphore
// again is invalid, so the next VK_BeginFrame waits for the queue, rebuilds
// every slot's semaphore and fence, and recreates the swapchain first.
// `acquiredSlot`: the slot whose imageAvailable the successful acquire
// signalled (every abandon today comes after one); the rebuild consumes that
// signal before it destroys the semaphore (vk_swapchain.cpp).
void AbandonFrame(VkContext& ctx, const char* why, uint32_t acquiredSlot)
{
    ctx.impl->rebuildSlotSync = true;
    ctx.impl->recreatePending = true;
    ctx.impl->abandonedAcquireSlot = (int)acquiredSlot;
    VKC_WARN("%s: frame abandoned; the frame slots and swapchain are rebuilt at the next VK_BeginFrame", why);
}

// The re-entry guard of VK_BeginFrame and VK_EndFrame. A callback the module
// or the driver makes on this thread while one of them runs (the log
// callback, a window message delivered inside the present) must not start or
// end a frame in the middle of the running one: the slot's command buffer,
// fence and semaphores are half-way through their sequence.
bool ReentryRefused(const VkContext& ctx, const char* what)
{
    if (!ctx.impl || !ctx.impl->inFrameCall)
        return false;
    VKC_ERROR("%s: called while VK_BeginFrame or VK_EndFrame is running (re-entered from a callback?); refused", what);
    return true;
}

// Marks a frame call as running on every path out of it. Calling VK_Shutdown
// (or VK_Init) on the context from a callback inside a frame call is NOT
// supported: the running call would go on with destroyed objects. The null
// check on impl only keeps this guard itself from writing freed memory then.
class FrameCallScope {
public:
    explicit FrameCallScope(VkContext& ctx) : ctx_(ctx)
    {
        if (ctx_.impl)
            ctx_.impl->inFrameCall = true;
    }
    ~FrameCallScope()
    {
        if (ctx_.impl)
            ctx_.impl->inFrameCall = false;
    }
    FrameCallScope(const FrameCallScope&) = delete;
    FrameCallScope& operator=(const FrameCallScope&) = delete;

private:
    VkContext& ctx_;
};

// A recovered stale frame's command buffer may still be recorded into by its
// owner (the outer half of a re-entered frame function, which may run any
// number of inner frames before it resumes). Swapping in a fresh buffer for
// the slot means no later frame resets, records or submits the stale one;
// it is parked until VK_Shutdown frees it with the pool. False (one error
// line) when the cap is reached or the allocation fails; the stale buffer
// then stays in its slot.
bool RetireStaleCommandBuffer(VkContext& ctx, uint32_t slot)
{
    VkContextImpl& impl = *ctx.impl;
    if (impl.parkedCmdBuffers.size() >= VkContextImpl::kMaxParkedCmdBuffers) {
        VKC_ERROR("VK_BeginFrame: %zu stale command buffers retired already (the cap); this one stays in "
                  "slot %u and is reused after one frame", impl.parkedCmdBuffers.size(), slot);
        return false;
    }
    VkCommandBufferAllocateInfo cba{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
    cba.commandPool = ctx.cmdPool;
    cba.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cba.commandBufferCount = 1;
    VkCommandBuffer fresh = VK_NULL_HANDLE;
    if (!VK_CheckResult(ctx, ctx.vkAllocateCommandBuffers_(ctx.device, &cba, &fresh),
                        "VK_BeginFrame: vkAllocateCommandBuffers (replacing a stale frame's)")) {
        VKC_ERROR("VK_BeginFrame: the stale frame's command buffer could not be retired; it stays in slot %u "
                  "and is reused after one frame", slot);
        return false;
    }
    impl.parkedCmdBuffers.push_back(ctx.cmdBuffers[slot]);
    ctx.cmdBuffers[slot] = fresh;
    return true;
}

// Ends the frame's bookkeeping whatever happened to the frame.
void CloseFrameState(VkContext& ctx)
{
    VkContextImpl& impl = *ctx.impl;
    impl.frameOpen = false;
    impl.inFrame = false;
    impl.frameSerial = 0;
    impl.frameCmd = VK_NULL_HANDLE;
    impl.passOpen = false;
    impl.passOpenedThisFrame = false;
    ctx.activeColorFormat = VK_FORMAT_UNDEFINED;
    ctx.activeDepthFormat = VK_FORMAT_UNDEFINED;
    ctx.activeSamples = 0;
}

// Copy of the presented image into the readback buffer. The pass is closed
// and the image is in COLOR_ATTACHMENT_OPTIMAL; it goes back there for the
// release barrier, so the release keeps its one set of masks.
void RecordReadback(VkContext& ctx, VkCommandBuffer cmd, VkImage image)
{
    VkContextImpl::Readback& rb = ctx.impl->readback;
    VK_CmdImageBarrier(ctx, cmd, image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                       VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, 0, 1);
    VkBufferImageCopy region{};
    region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    region.imageExtent = { rb.width, rb.height, 1 };
    ctx.vkCmdCopyImageToBuffer_(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb.buffer.buffer, 1, &region);

    // The fence wait in VK_EndFrame makes the copy complete; this makes its
    // writes visible to host reads.
    VkBufferMemoryBarrier2 bb{ VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2 };
    bb.srcStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
    bb.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    bb.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
    bb.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
    bb.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    bb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    bb.buffer = rb.buffer.buffer;
    bb.offset = 0;
    bb.size = VK_WHOLE_SIZE;
    VkDependencyInfo dep{ VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
    dep.bufferMemoryBarrierCount = 1;
    dep.pBufferMemoryBarriers = &bb;
    ctx.vkCmdPipelineBarrier2_(cmd, &dep);

    VK_CmdImageBarrier(ctx, cmd, image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                       VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 0, 1);
}

// After the submit: waits for the frame's fence and hands the pixels over.
// Without a submit only the buffer is released.
void FinishReadback(VkContext& ctx, uint32_t slot, bool submitted)
{
    VkContextImpl::Readback& rb = ctx.impl->readback;
    if (!rb.requested)
        return;
    if (submitted && !ctx.deviceLost &&
        VK_CheckResult(ctx, ctx.vkWaitForFences_(ctx.device, 1, &ctx.inFlight[slot], VK_TRUE, UINT64_MAX),
                       "VK_ReadbackFrameRGBA8: vkWaitForFences") &&
        rb.buffer.mapped && rb.out && rb.w && rb.h) {
        const size_t bytes = (size_t)rb.width * rb.height * 4;
        rb.out->resize(bytes);
        std::memcpy(rb.out->data(), rb.buffer.mapped, bytes);
        if (rb.bgra) {
            uint8_t* p = rb.out->data();
            for (size_t i = 0; i < bytes; i += 4) {
                const uint8_t b = p[i];
                p[i] = p[i + 2];
                p[i + 2] = b;
            }
        }
        *rb.w = rb.width;
        *rb.h = rb.height;
    }
    VK_DestroyBuffer(ctx, rb.buffer);
    rb = VkContextImpl::Readback{};
}

} // namespace

// ---------------------------------------------------------------- frame target

VkFrameTarget VkInternal_FrameTarget(const VkContext& ctx, uint32_t imageIndex)
{
    VkFrameTarget t;
    const VkContextImpl* impl = ctx.impl;
    if (!impl || imageIndex >= impl->swapchainImages.size() || imageIndex >= impl->swapchainViews.size())
        return t;
    // While HDR output is active the frame target is the float scene image;
    // the swapchain image is then written only by the encode in VK_EndFrame.
    if (ctx.hdrActive && impl->hdrSceneView) {
        t.image = impl->hdrSceneImage;
        t.view = impl->hdrSceneView;
        t.format = kVkHdrSceneFormat;
        return t;
    }
    t.image = impl->swapchainImages[imageIndex];
    t.view = impl->swapchainViews[imageIndex];
    t.format = ctx.swapchainFormat;
    return t;
}

void VkInternal_FrameTargetAcquire(VkContext& ctx, VkCommandBuffer cmd, uint32_t imageIndex)
{
    const VkFrameTarget t = VkInternal_FrameTarget(ctx, imageIndex);
    if (ctx.hdrActive && t.image == ctx.impl->hdrSceneImage) {
        // The scene image is ONE image shared by both frames in flight, not
        // one the presentation engine hands back: the swapchain acquire masks
        // (no source access) would be wrong. Contents are discarded (the first
        // open clears), but this frame's writes must wait for the previous
        // frame's encode read (write after read) and its attachment writes
        // and resolve (write after write), both earlier on this queue.
        // Written out rather than VK_CmdImageBarrier(UNDEFINED ->
        // COLOR_ATTACHMENT): its source stage also names FRAGMENT_SHADER for
        // the encode read, which the general masks do not.
        VkImageMemoryBarrier2 b{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2 };
        b.srcStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        b.srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
        b.dstStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        b.dstAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
        b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = t.image;
        b.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        VkDependencyInfo dep{ VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
        dep.imageMemoryBarrierCount = 1;
        dep.pImageMemoryBarriers = &b;
        ctx.vkCmdPipelineBarrier2_(cmd, &dep);
        return;
    }
    // From UNDEFINED, never PRESENT_SRC: a new swapchain's images were never
    // presented, and the first open clears anyway. The swapchain acquire
    // masks, whose source stage is the stage the submit waits imageAvailable
    // at (LESSONS.md, item 2).
    VkInternal_CmdSwapchainAcquireBarrier(ctx, cmd, t.image);
}

VkImageView VK_FrameTargetView(const VkContext& ctx, uint32_t imageIndex)
{
    return VkInternal_FrameTarget(ctx, imageIndex).view;
}

VkExtent2D VK_FrameTargetExtent(const VkContext& ctx)
{
    return ctx.swapchainExtent;
}

void VkInternal_AbandonOpenFrame(VkContext& ctx)
{
    VkContextImpl* impl = ctx.impl;
    if (!impl || !impl->frameOpen)
        return;
    // Its acquire succeeded and nothing will wait on that imageAvailable
    // signal; its command buffer was never submitted (the fence is still
    // signalled). Recording the slot is all VK_Shutdown's consume step needs;
    // the rebuild flags of AbandonFrame do not matter at teardown.
    const uint32_t slot = impl->frameSlot;
    VKC_WARN("VK_Shutdown: a frame was still open (VK_EndFrame was never called); abandoning it");
    impl->abandonedAcquireSlot = (int)slot;
    CloseFrameState(ctx);
    FinishReadback(ctx, slot, false);
}

void VkInternal_ShutdownFrame(VkContext& ctx)
{
    if (!ctx.impl)
        return;
    if (ctx.impl->readback.requested) {
        VK_DestroyBuffer(ctx, ctx.impl->readback.buffer);
        ctx.impl->readback = VkContextImpl::Readback{};
    }
    if (ctx.impl->frameOpen)
        CloseFrameState(ctx);
}

// ---------------------------------------------------------------- frame

VkFrameStatus VK_BeginFrame(VkContext& ctx, VkFrame& out)
{
    // Before anything, `out` included: it may be the VkFrame the interrupted
    // call is filling, or the one the outer code still holds.
    if (ReentryRefused(ctx, "VK_BeginFrame"))
        return VkFrameStatus::Skipped;
    out = VkFrame{};
    if (ctx.deviceLost)
        return VkFrameStatus::DeviceLost;
    VkContextImpl* impl = ctx.impl;
    if (!impl || ctx.headless || !impl->present || !ctx.device)
        return VkFrameStatus::Skipped;
    FrameCallScope scope(ctx);
    if (impl->frameOpen) {
        // A missed VK_EndFrame, or a frame function re-entered between
        // VK_BeginFrame and VK_EndFrame. Refusing every later frame would
        // leave the program Skipped for ever, so the stale frame is given up
        // like any other abandoned frame: its acquire succeeded and nothing
        // will wait on that imageAvailable signal, its command buffer was
        // never submitted (the fence is still signalled), and its readback
        // buffer is released. The recreate below then consumes the signal,
        // rebuilds the frame slots and the swapchain, and this frame goes on.
        // Its serial dies with it, so the stale VkFrame is refused from now on.
        VKC_ERROR("VK_BeginFrame: the previous frame was not ended with VK_EndFrame; abandoning it");
        const uint32_t staleSlot = impl->frameSlot;
        AbandonFrame(ctx, "VK_BeginFrame (missed VK_EndFrame)", staleSlot);
        CloseFrameState(ctx);
        FinishReadback(ctx, staleSlot, false);
        // After a re-entry the outer code may still be recording into the
        // stale slot's command buffer, however many frames run before it
        // resumes; no frame may reset, record or submit it. Normally it is
        // retired (replaced in the slot). Only when that fails is the slot
        // avoided where the slot is picked, below, which protects the
        // recovering frame alone.
        if (!RetireStaleCommandBuffer(ctx, staleSlot))
            impl->staleFrameSlot = (int)staleSlot;
    }

    // Minimized: no swapchain can have a zero extent, and an acquire might
    // fail or wait. Return at once, before any wait; the restore brings a new
    // size, so the swapchain is remade then.
    int dw = 0, dh = 0;
    impl->present->GetDrawableSize(&dw, &dh);
    if (dw <= 0 || dh <= 0) {
        impl->recreatePending = true;
        return VkFrameStatus::Skipped;
    }

    if (impl->recreatePending || impl->rebuildSlotSync || impl->swapchain == VK_NULL_HANDLE) {
        if (!VkInternal_Recreate(ctx))
            return Failure(ctx);
    }

    // Fallback of a recovery whose stale command buffer could not be retired
    // (cap reached, allocation failed; here or at an earlier call that then
    // returned early): the frame goes on the OTHER slot. The recreate's slot
    // rebuild restarts at slot 0, which may be the stale one; this frame
    // would then reset, record and submit the very command buffer the outer
    // half of a re-entered frame function may still record into. On the
    // other slot, that buffer is next reset only after this frame (a second
    // inner frame would reach it: the documented limit of the fallback).
    // Safe for the deferred lists: the recreate drained every slot, and a
    // slot that is skipped has not been waited, so it sets no bit of
    // pendingSlotsWaited (VkInternal_DrainSlot).
    if (impl->staleFrameSlot >= 0 &&
        ctx.frameIndex % VkContext::kFramesInFlight == (uint32_t)impl->staleFrameSlot)
        ctx.frameIndex = (ctx.frameIndex + 1) % VkContext::kFramesInFlight;
    const uint32_t slot = ctx.frameIndex % VkContext::kFramesInFlight;
    if (!VK_CheckResult(ctx, ctx.vkWaitForFences_(ctx.device, 1, &ctx.inFlight[slot], VK_TRUE, UINT64_MAX),
                        "VK_BeginFrame: vkWaitForFences"))
        return Failure(ctx);
    // The slot's previous submit is done: what was deferred on it can go.
    VkInternal_DrainSlot(ctx, slot);

    uint32_t imageIndex = 0;
    const VkResult ar = ctx.vkAcquireNextImageKHR_(ctx.device, impl->swapchain, kAcquireTimeoutNs,
                                                   ctx.imageAvailable[slot], VK_NULL_HANDLE, &imageIndex);
    if (ar == VK_ERROR_OUT_OF_DATE_KHR) {
        // Nothing was signalled; recreate now so the next frame can run.
        impl->recreatePending = true;
        VkInternal_Recreate(ctx);
        return Failure(ctx);
    }
    if (ar == VK_TIMEOUT || ar == VK_NOT_READY) {
        VKC_WARN("VK_BeginFrame: vkAcquireNextImageKHR timed out; frame skipped");
        return VkFrameStatus::Skipped;
    }
    if (ar == VK_SUBOPTIMAL_KHR) {
        impl->recreatePending = true;   // success: the image is ours, recreate after this frame
    } else if (ar != VK_SUCCESS) {
        VK_CheckResult(ctx, ar, "VK_BeginFrame: vkAcquireNextImageKHR");
        impl->recreatePending = true;
        return Failure(ctx);
    }

    // Reset this slot's command buffer only, never the pool: the pool also
    // holds the other slot's buffer, which may still be executing
    // (LESSONS.md, item 1). The fence wait above proved this one
    // idle.
    VkCommandBuffer cmd = ctx.cmdBuffers[slot];
    VkResult r = ctx.vkResetCommandBuffer_(cmd, 0);
    if (r == VK_SUCCESS) {
        VkCommandBufferBeginInfo bi{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        // Fault injection: instead of the call, an error vkBeginCommandBuffer
        // documents. The buffer is then in the initial state (just reset), as
        // after a real failed begin.
        r = TakeFault(ctx, VkDebugFault::FailBeginCommandBuffer) ? VK_ERROR_OUT_OF_DEVICE_MEMORY
                                                                  : ctx.vkBeginCommandBuffer_(cmd, &bi);
    }
    if (!VK_CheckResult(ctx, r, "VK_BeginFrame: command buffer reset/begin")) {
        // The fence was not reset (that happens only before the submit), so
        // it stays signalled; the acquired image and semaphore are the loss.
        AbandonFrame(ctx, "VK_BeginFrame", slot);
        return Failure(ctx);
    }

    // 0 is skipped at the wrap: no frame has it, so a zeroed VkFrame never
    // matches the open frame.
    if (++impl->lastFrameSerial == 0)
        ++impl->lastFrameSerial;
    impl->frameOpen = true;
    impl->inFrame = true;
    impl->frameSerial = impl->lastFrameSerial;
    impl->frameCmd = cmd;
    impl->frameImageIndex = imageIndex;
    impl->frameSlot = slot;
    impl->passOpen = false;
    impl->passOpenedThisFrame = false;
    impl->staleFrameSlot = -1;   // a frame runs on the other slot: the avoidance is done
    out.cmd = cmd;
    out.imageIndex = imageIndex;
    out.frameIndex = slot;
    out.serial = impl->frameSerial;
    return VkFrameStatus::Ok;
}

VkFrameStatus VK_EndFrame(VkContext& ctx, const VkFrame& frame)
{
    if (ReentryRefused(ctx, "VK_EndFrame"))
        return VkFrameStatus::Skipped;
    FrameCallScope scope(ctx);
    VkContextImpl* impl = ctx.impl;
    if (!impl || !impl->frameOpen) {
        if (ctx.deviceLost)
            return VkFrameStatus::DeviceLost;
        VKC_ERROR("VK_EndFrame: no frame open");
        return VkFrameStatus::Skipped;
    }
    if (frame.serial != impl->frameSerial) {
        // The latch first: after a loss every frame call says so.
        if (ctx.deviceLost)
            return VkFrameStatus::DeviceLost;
        // A stale VkFrame: the outer half of a re-entered frame function after
        // the inner VK_BeginFrame recovered its frame, say. Ending the open
        // frame here would submit a command buffer its owner is still
        // recording into, so nothing is touched; the open frame's own
        // VK_EndFrame ends it.
        VKC_ERROR("VK_EndFrame: the VkFrame is not the open frame's (serial %u, open frame %u; a stale copy?); "
                  "ignored, the open frame stays open", frame.serial, impl->frameSerial);
        return VkFrameStatus::Skipped;
    }

    const uint32_t slot = impl->frameSlot;
    const uint32_t imageIndex = impl->frameImageIndex;
    VkCommandBuffer cmd = impl->frameCmd;

    if (ctx.deviceLost) {
        // Nothing more is recorded or submitted after a loss. The acquire's
        // imageAvailable signal is outstanding, as on every abandon path, so
        // VK_Shutdown consumes it (LESSONS.md, item 18).
        AbandonFrame(ctx, "VK_EndFrame (device lost)", slot);
        CloseFrameState(ctx);
        FinishReadback(ctx, slot, false);
        return VkFrameStatus::DeviceLost;
    }

    if (impl->passOpen) {
        if (!impl->loggedPassLeftOpen) {
            impl->loggedPassLeftOpen = true;
            VKC_INFO("VK_EndFrame: the screen pass was left open; closed here (noted once per context)");
        }
        VkInternal_CloseScreenPass(ctx);
    }
    // A frame that drew nothing still gets its clear (the screen pass
    // defaults' values) and reaches PRESENT_SRC through the normal path. It
    // always clears: with nothing drawn, "contents undefined" would be
    // presented.
    if (!impl->passOpenedThisFrame) {
        VkScreenPassInfo info = impl->passInfo;
        info.clear = true;
        VkInternal_OpenScreenPass(ctx, info);
        VkInternal_CloseScreenPass(ctx);
    }

    // HDR output: the encode reads the float scene image and writes the
    // swapchain image, leaving it in COLOR_ATTACHMENT_OPTIMAL as the code
    // below expects. After the screen pass has closed (its MSAA resolve
    // included), before the readback copy and the release barrier.
    if (ctx.hdrActive)
        VkInternal_HdrEncode(ctx, cmd, imageIndex);

    // The readback copies the swapchain image in every mode: the picture that
    // is presented (in HDR test mode the encode's output on the SDR
    // swapchain, not the float scene image).
    VkImage swapImage = impl->swapchainImages[imageIndex];
    if (impl->readback.requested)
        RecordReadback(ctx, cmd, swapImage);

    // Release: the asymmetric masks of LESSONS.md item 2 (inside
    // VK_CmdImageBarrier). The present waits on renderFinished, not on this.
    VK_CmdImageBarrier(ctx, cmd, swapImage, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                       VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, 0, 1);

    if (!VK_CheckResult(ctx, ctx.vkEndCommandBuffer_(cmd), "VK_EndFrame: vkEndCommandBuffer")) {
        AbandonFrame(ctx, "VK_EndFrame", slot);
        CloseFrameState(ctx);
        FinishReadback(ctx, slot, false);
        return Failure(ctx);
    }

    // Reset only now that a submit follows: a fence reset earlier and left
    // unsignalled by a failed frame would hang the next wait on this slot.
    if (!VK_CheckResult(ctx, ctx.vkResetFences_(ctx.device, 1, &ctx.inFlight[slot]), "VK_EndFrame: vkResetFences")) {
        AbandonFrame(ctx, "VK_EndFrame", slot);
        CloseFrameState(ctx);
        FinishReadback(ctx, slot, false);
        return Failure(ctx);
    }

    // renderFinished belongs to the IMAGE, not the slot.
    VkSemaphore renderDone = impl->renderFinished[imageIndex];
    VkCommandBufferSubmitInfo csi{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO };
    csi.commandBuffer = cmd;
    VkSemaphoreSubmitInfo wait{ VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO };
    wait.semaphore = ctx.imageAvailable[slot];
    wait.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSemaphoreSubmitInfo signal{ VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO };
    signal.semaphore = renderDone;
    signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    VkSubmitInfo2 si{ VK_STRUCTURE_TYPE_SUBMIT_INFO_2 };
    si.waitSemaphoreInfoCount = 1;
    si.pWaitSemaphoreInfos = &wait;
    si.commandBufferInfoCount = 1;
    si.pCommandBufferInfos = &csi;
    si.signalSemaphoreInfoCount = 1;
    si.pSignalSemaphoreInfos = &signal;
    // Fault injection replaces the call, it does not follow it: a submit that
    // fails executes nothing (no semaphore wait, no signal, no fence signal),
    // and that is the state the abandon path below is written for. Making the
    // real submit and then reporting failure would leave imageAvailable
    // consumed and the fence about to signal, a state no real failure
    // produces (the rebuild's consuming wait would then wait on an unsignalled
    // semaphore). A real device loss guarantees nothing about the batch, so a
    // batch that never ran is one of its real outcomes.
    VkResult sr;
    if (TakeFault(ctx, VkDebugFault::RejectSubmit))
        sr = VK_ERROR_OUT_OF_DEVICE_MEMORY;
    else if (TakeFault(ctx, VkDebugFault::DeviceLostOnSubmit))
        sr = VK_ERROR_DEVICE_LOST;   // latched by VK_CheckResult below, like a real loss
    else
        sr = ctx.vkQueueSubmit2_(ctx.gfxQueue, 1, &si, ctx.inFlight[slot]);
    if (!VK_CheckResult(ctx, sr, "VK_EndFrame: vkQueueSubmit2")) {
        // Nothing will signal renderDone, so a present waiting on it could
        // stall forever: skip it. The fence is now unsignalled with no
        // submit behind it.
        AbandonFrame(ctx, "VK_EndFrame", slot);
        CloseFrameState(ctx);
        FinishReadback(ctx, slot, false);
        return Failure(ctx);
    }

    VkPresentInfoKHR pi{ VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &renderDone;
    pi.swapchainCount = 1;
    pi.pSwapchains = &impl->swapchain;
    pi.pImageIndices = &imageIndex;
    VkResult pr = ctx.vkQueuePresentKHR_(ctx.presentQueue, &pi);
    // Fault injection AFTER the real present, not instead of it: a present
    // rejected with OUT_OF_DATE still has its semaphore wait enqueued (the
    // Vulkan spec, vkQueuePresentKHR), so renderDone is consumed. Skipping the
    // call would leave renderDone signalled with no waiter and the image never
    // handed to the presentation engine, a state a real OUT_OF_DATE does not
    // produce. What follows is the real OUT_OF_DATE branch: the semaphore
    // state is treated as undefined and the slots are rebuilt.
    if (TakeFault(ctx, VkDebugFault::PresentOutOfDate) && (pr == VK_SUCCESS || pr == VK_SUBOPTIMAL_KHR))
        pr = VK_ERROR_OUT_OF_DATE_KHR;

    VkFrameStatus status = VkFrameStatus::Ok;
    if (pr == VK_ERROR_OUT_OF_DATE_KHR) {
        // The slots' semaphores are rebuilt inside that recreate (both cores
        // needed a separate call for this, and AAE never made it).
        impl->recreatePending = true;
        impl->rebuildSlotSync = true;
    } else if (pr == VK_SUBOPTIMAL_KHR) {
        impl->recreatePending = true;
    } else if (pr != VK_SUCCESS) {
        VK_CheckResult(ctx, pr, "VK_EndFrame: vkQueuePresentKHR");
        impl->recreatePending = true;
        impl->rebuildSlotSync = true;
        status = Failure(ctx);
    }

    ctx.frameIndex = (slot + 1) % VkContext::kFramesInFlight;
    CloseFrameState(ctx);
    FinishReadback(ctx, slot, true);
    return status;
}

void VK_DebugInject(VkContext& ctx, VkDebugFault fault)
{
    if (!ctx.impl)
        return;   // never initialized: no site can run
    ctx.impl->debugFault = fault;
    if (fault != VkDebugFault::None)
        VKC_INFO("VK_DebugInject: %s armed", FaultName(fault));
}

bool VK_ReadbackFrameRGBA8(VkContext& ctx, const VkFrame& frame, std::vector<uint8_t>& out, uint32_t& w, uint32_t& h)
{
    out.clear();
    w = h = 0;
    VkContextImpl* impl = ctx.impl;
    if (!impl || !impl->frameOpen || frame.serial != impl->frameSerial || impl->inFrameCall) {
        VKC_ERROR("VK_ReadbackFrameRGBA8: no frame open, or not the open frame's VkFrame");
        return false;
    }
    if (!ctx.swapchainTransferSrc || !ctx.vkCmdCopyImageToBuffer_)
        return false;
    // The format of the image VK_EndFrame copies: always the swapchain image
    // (10-bit on an HDR10 swapchain, so refused there).
    const VkFormat fmt = ctx.swapchainFormat;
    bool bgra = false;
    switch (fmt) {
    case VK_FORMAT_B8G8R8A8_SRGB:
    case VK_FORMAT_B8G8R8A8_UNORM:
        bgra = true;
        break;
    case VK_FORMAT_R8G8B8A8_SRGB:
    case VK_FORMAT_R8G8B8A8_UNORM:
        break;
    default:
        // HDR10 is a documented, expected refusal (the picture is 10-bit PQ),
        // so a warning; any other format here is unexpected.
        if (ctx.hdrActive && !ctx.hdrSdrSwapchain)
            VKC_WARN("VK_ReadbackFrameRGBA8: refused on an HDR10 swapchain (format %d is 10-bit PQ)", (int)fmt);
        else
            VKC_ERROR("VK_ReadbackFrameRGBA8: swapchain format %d is not 8-bit RGBA/BGRA", (int)fmt);
        return false;
    }
    VkContextImpl::Readback& rb = impl->readback;
    if (!rb.requested) {
        const VkDeviceSize bytes = (VkDeviceSize)ctx.swapchainExtent.width * ctx.swapchainExtent.height * 4;
        if (!VK_CreateBuffer(ctx, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, VkMemUse::GpuToCpu, rb.buffer))
            return false;
    }
    rb.requested = true;
    rb.out = &out;
    rb.w = &w;
    rb.h = &h;
    rb.width = ctx.swapchainExtent.width;
    rb.height = ctx.swapchainExtent.height;
    rb.bgra = bgra;
    return true;
}
