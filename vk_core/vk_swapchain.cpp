// SPDX-License-Identifier: MIT
// vk_swapchain.cpp - surface format and present mode choice, swapchain create
// and recreate, the screen pass's depth and MSAA images, and the rebuild of
// the frame slots' semaphores and fences.
//
// Merged from the two programs this module was extracted from: one program's
// swapchain create (sRGB preference, extent from
// the drawable when the surface leaves it open, zero extent deferred,
// TRANSFER_SRC only when the surface allows it, renderFinished per image) and
// AAE's CreateSwapchain (the UNORM preference, here the other branch of
// VkSdrSurfacePref). What both cores did with a device-wide idle and two
// separate calls (VK_RecreateSwapchain + VK_RecreateSyncObjects, the second
// of which AAE forgot) is one recreate here, ordered on the graphics queue.
#include "vk_internal.h"
#include "sys_window.h"

#include <vector>

namespace {

// ---------------------------------------------------------------- queries

std::vector<VkSurfaceFormatKHR> SurfaceFormats(VkContext& ctx)
{
    std::vector<VkSurfaceFormatKHR> out;
    uint32_t n = 0;
    if (!VK_CheckResult(ctx, ctx.vkGetPhysicalDeviceSurfaceFormatsKHR_(ctx.phys, ctx.surface, &n, nullptr),
                        "swapchain: vkGetPhysicalDeviceSurfaceFormatsKHR") || n == 0)
        return out;
    out.resize(n);
    const VkResult r = ctx.vkGetPhysicalDeviceSurfaceFormatsKHR_(ctx.phys, ctx.surface, &n, out.data());
    if (r != VK_SUCCESS && r != VK_INCOMPLETE) {
        VK_CheckResult(ctx, r, "swapchain: vkGetPhysicalDeviceSurfaceFormatsKHR");
        out.clear();
    } else {
        out.resize(n);
    }
    return out;
}

std::vector<VkPresentModeKHR> PresentModes(VkContext& ctx)
{
    std::vector<VkPresentModeKHR> out;
    uint32_t n = 0;
    if (ctx.vkGetPhysicalDeviceSurfacePresentModesKHR_(ctx.phys, ctx.surface, &n, nullptr) != VK_SUCCESS || n == 0)
        return out;
    out.resize(n);
    const VkResult r = ctx.vkGetPhysicalDeviceSurfacePresentModesKHR_(ctx.phys, ctx.surface, &n, out.data());
    if (r != VK_SUCCESS && r != VK_INCOMPLETE)
        out.clear();
    else
        out.resize(n);
    return out;
}

// Srgb asks for an _SRGB format (linear-light blending) and
// falls back to UNORM; Unorm does the reverse (AAE blends sRGB-encoded bytes
// like its GL path, and an _SRGB swapchain made every mid tone brighter).
// Within one family the surface's own order decides between BGRA and RGBA.
bool ChooseSurfaceFormat(const std::vector<VkSurfaceFormatKHR>& fmts, VkSdrSurfacePref pref, VkSurfaceFormatKHR& out)
{
    const VkFormat srgb[2] = { VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_SRGB };
    const VkFormat unorm[2] = { VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM };
    const VkFormat* order[2] = { pref == VkSdrSurfacePref::Srgb ? srgb : unorm,
                                 pref == VkSdrSurfacePref::Srgb ? unorm : srgb };

    // A lone UNDEFINED entry means the surface takes any format.
    if (fmts.size() == 1 && fmts[0].format == VK_FORMAT_UNDEFINED) {
        out = { order[0][0], VK_COLOR_SPACE_SRGB_NONLINEAR_KHR };
        return true;
    }
    for (const VkFormat* family : order)
        for (const VkSurfaceFormatKHR& f : fmts)
            if (f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR && (f.format == family[0] || f.format == family[1])) {
                out = f;
                return true;
            }
    return false;
}

// The format ctx.sdrFormat was fixed to, when the surface still offers it;
// otherwise the preference again (logged: offscreen targets built for the
// old format no longer match the swapchain).
bool KeepSdrFormat(VkContext& ctx, const std::vector<VkSurfaceFormatKHR>& fmts, VkSurfaceFormatKHR& out)
{
    for (const VkSurfaceFormatKHR& f : fmts)
        if (f.format == ctx.sdrFormat && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            out = f;
            return true;
        }
    if (fmts.size() == 1 && fmts[0].format == VK_FORMAT_UNDEFINED) {
        out = { ctx.sdrFormat, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR };
        return true;
    }
    if (!ChooseSurfaceFormat(fmts, ctx.impl->sdrSurface, out))
        return false;
    VKC_ERROR("swapchain: the surface no longer offers format %d; using %d (sdrFormat stays %d)",
              (int)ctx.sdrFormat, (int)out.format, (int)ctx.sdrFormat);
    return true;
}

// currentExtent, or the drawable size clamped to the surface limits when the
// surface leaves it to the swapchain (Wayland). 0 x 0 for a minimized window.
VkExtent2D SurfaceExtent(const VkContext& ctx, const VkSurfaceCapabilitiesKHR& caps)
{
    VkExtent2D e = caps.currentExtent;
    if (e.width != 0xFFFFFFFFu && e.height != 0xFFFFFFFFu)
        return e;
    int w = 0, h = 0;
    ctx.impl->present->GetDrawableSize(&w, &h);
    if (w <= 0 || h <= 0)
        return VkExtent2D{ 0, 0 };
    e.width = (uint32_t)w;
    e.height = (uint32_t)h;
    if (e.width < caps.minImageExtent.width) e.width = caps.minImageExtent.width;
    if (e.height < caps.minImageExtent.height) e.height = caps.minImageExtent.height;
    if (caps.maxImageExtent.width > 0 && e.width > caps.maxImageExtent.width) e.width = caps.maxImageExtent.width;
    if (caps.maxImageExtent.height > 0 && e.height > caps.maxImageExtent.height) e.height = caps.maxImageExtent.height;
    return e;
}

// ---------------------------------------------------------------- screen attachments

VkImageAspectFlags DepthAspect(VkFormat f)
{
    return VK_FormatHasStencil(f) ? (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT) : VK_IMAGE_ASPECT_DEPTH_BIT;
}

bool IsDepthAttachmentFormat(VkContext& ctx, VkFormat f)
{
    if (f == VK_FORMAT_S8_UINT)
        return false;   // stencil only: no depth aspect to test against
    VkImageFormatProperties ip{};
    return ctx.vkGetPhysicalDeviceImageFormatProperties_(ctx.phys, f, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
                                                          VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, 0, &ip) == VK_SUCCESS;
}

// Sample counts an optimal 2D attachment of this format allows (0 when the
// format is not usable that way).
VkSampleCountFlags AttachmentSampleCounts(VkContext& ctx, VkFormat f, VkImageUsageFlags usage)
{
    VkImageFormatProperties ip{};
    if (ctx.vkGetPhysicalDeviceImageFormatProperties_(ctx.phys, f, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
                                                       usage, 0, &ip) != VK_SUCCESS)
        return 0;
    return ip.sampleCounts;
}

// The highest power of two not above `requested` that the device supports for
// the colour format and (with depth) the depth format.
uint32_t ClampSamples(VkContext& ctx, uint32_t requested, VkFormat color, VkFormat depth)
{
    uint32_t want = requested ? requested : 1;
    if (want > 64)
        want = 64;
    VkPhysicalDeviceProperties props{};
    ctx.vkGetPhysicalDeviceProperties_(ctx.phys, &props);
    VkSampleCountFlags ok = props.limits.framebufferColorSampleCounts &
                            AttachmentSampleCounts(ctx, color, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
    if (depth != VK_FORMAT_UNDEFINED)
        ok &= props.limits.framebufferDepthSampleCounts &
              AttachmentSampleCounts(ctx, depth, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
    uint32_t s = 64;
    while (s > want)
        s >>= 1;
    for (; s > 1; s >>= 1)
        if (ok & s)
            return s;
    return 1;
}

// Everything one swapchain owns. Built into a local and swapped in only when
// complete, so a failure leaves nothing half-made in the context.
struct Parts {
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    std::vector<VkImage> images;            // owned by the swapchain
    std::vector<VkImageView> views;
    std::vector<VkSemaphore> renderFinished;
    VkImage depthImage = VK_NULL_HANDLE;
    VmaAllocation depthAllocation = nullptr;
    VkImageView depthView = VK_NULL_HANDLE;
    VkImage msaaImage = VK_NULL_HANDLE;
    VmaAllocation msaaAllocation = nullptr;
    VkImageView msaaView = VK_NULL_HANDLE;
    VkImage sceneImage = VK_NULL_HANDLE;    // HDR float scene image
    VmaAllocation sceneAllocation = nullptr;
    VkImageView sceneView = VK_NULL_HANDLE;
};

Parts TakeParts(VkContextImpl& impl)
{
    Parts p;
    p.swapchain = impl.swapchain;
    p.images.swap(impl.swapchainImages);
    p.views.swap(impl.swapchainViews);
    p.renderFinished.swap(impl.renderFinished);
    p.depthImage = impl.screenDepthImage;
    p.depthAllocation = impl.screenDepthAllocation;
    p.depthView = impl.screenDepthView;
    p.msaaImage = impl.screenMsaaImage;
    p.msaaAllocation = impl.screenMsaaAllocation;
    p.msaaView = impl.screenMsaaView;
    p.sceneImage = impl.hdrSceneImage;
    p.sceneAllocation = impl.hdrSceneAllocation;
    p.sceneView = impl.hdrSceneView;
    impl.swapchain = VK_NULL_HANDLE;
    impl.screenDepthImage = VK_NULL_HANDLE;
    impl.screenDepthAllocation = nullptr;
    impl.screenDepthView = VK_NULL_HANDLE;
    impl.screenMsaaImage = VK_NULL_HANDLE;
    impl.screenMsaaAllocation = nullptr;
    impl.screenMsaaView = VK_NULL_HANDLE;
    impl.hdrSceneImage = VK_NULL_HANDLE;
    impl.hdrSceneAllocation = nullptr;
    impl.hdrSceneView = VK_NULL_HANDLE;
    return p;
}

void PutParts(VkContextImpl& impl, Parts& p)
{
    impl.swapchain = p.swapchain;
    impl.swapchainImages.swap(p.images);
    impl.swapchainViews.swap(p.views);
    impl.renderFinished.swap(p.renderFinished);
    impl.screenDepthImage = p.depthImage;
    impl.screenDepthAllocation = p.depthAllocation;
    impl.screenDepthView = p.depthView;
    impl.screenMsaaImage = p.msaaImage;
    impl.screenMsaaAllocation = p.msaaAllocation;
    impl.screenMsaaView = p.msaaView;
    impl.hdrSceneImage = p.sceneImage;
    impl.hdrSceneAllocation = p.sceneAllocation;
    impl.hdrSceneView = p.sceneView;
    p = Parts{};
}

// Only after the graphics queue (or the device) is idle: nothing recorded
// may still reference these.
void DestroyParts(VkContext& ctx, Parts& p)
{
    VkDeferredList list;
    for (VkImageView v : p.views)
        list.views.push_back(v);
    if (p.depthView) list.views.push_back(p.depthView);
    if (p.msaaView) list.views.push_back(p.msaaView);
    if (p.sceneView) list.views.push_back(p.sceneView);
    if (p.depthImage || p.depthAllocation) list.images.push_back({ p.depthImage, p.depthAllocation });
    if (p.msaaImage || p.msaaAllocation) list.images.push_back({ p.msaaImage, p.msaaAllocation });
    if (p.sceneImage || p.sceneAllocation) list.images.push_back({ p.sceneImage, p.sceneAllocation });
    VkInternal_DestroyList(ctx, list);
    for (VkSemaphore s : p.renderFinished)
        if (s) ctx.vkDestroySemaphore_(ctx.device, s, nullptr);
    if (p.swapchain)
        ctx.vkDestroySwapchainKHR_(ctx.device, p.swapchain, nullptr);
    p = Parts{};
}

bool MakeView(VkContext& ctx, VkImage image, VkFormat format, VkImageAspectFlags aspect, VkImageView& out, const char* what)
{
    VkImageViewCreateInfo vi{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    vi.image = image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = format;
    vi.subresourceRange = { aspect, 0, 1, 0, 1 };
    VkImageView view = VK_NULL_HANDLE;
    if (!VK_CheckResult(ctx, ctx.vkCreateImageView_(ctx.device, &vi, nullptr, &view), what))
        return false;
    out = view;
    return true;
}

// A core-owned attachment of the swapchain extent. STORE/LOAD, not transient:
// a suspended screen pass is a real end/begin pair and must find it again.
bool MakeAttachment(VkContext& ctx, VkFormat format, VkExtent2D extent, uint32_t samples, VkImageUsageFlags usage,
                    VkImageAspectFlags aspect, VkImage& image, VmaAllocation& allocation, VkImageView& view,
                    const char* what)
{
    VkImageCreateInfo ii{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = format;
    ii.extent = { extent.width, extent.height, 1 };
    ii.mipLevels = 1;
    ii.arrayLayers = 1;
    ii.samples = (VkSampleCountFlagBits)samples;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = usage;
    ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (!VkInternal_CreateImage(ctx, ii, image, allocation)) {
        VKC_ERROR("%s: image %ux%u, format %d, %u samples failed", what, extent.width, extent.height, (int)format, samples);
        return false;
    }
    return MakeView(ctx, image, format, aspect, view, what);
}

enum class Built { Made, ZeroExtent, Failed };

// Creates a swapchain (retiring impl.swapchain through oldSwapchain) with its
// views, per-image semaphores and the screen attachments. The caller has
// made the graphics queue idle when a swapchain already exists.
Built BuildSwapchain(VkContext& ctx, const VkSurfaceCapabilitiesKHR& caps)
{
    VkContextImpl& impl = *ctx.impl;
    const VkExtent2D extent = SurfaceExtent(ctx, caps);
    if (extent.width == 0 || extent.height == 0)
        return Built::ZeroExtent;   // checked before anything is retired

    const std::vector<VkSurfaceFormatKHR> fmts = SurfaceFormats(ctx);
    VkSurfaceFormatKHR chosen{};
    if (!KeepSdrFormat(ctx, fmts, chosen)) {
        VKC_ERROR("swapchain: no 8-bit RGBA/BGRA surface format");
        return Built::Failed;
    }
    // HDR is decided again at every creation: the request, the display under
    // the window and the formats the surface lists can all have changed.
    const VkHdrDecision hd = VkInternal_HdrDecide(ctx, fmts, chosen);

    const std::vector<VkPresentModeKHR> modes = PresentModes(ctx);
    const VkPresentModeKHR presentMode =
        VK_ChoosePresentMode(impl.vsync, impl.presentPref, modes.data(), (uint32_t)modes.size());

    uint32_t imageCount = caps.minImageCount + 1;
    if (caps.maxImageCount > 0 && imageCount > caps.maxImageCount)
        imageCount = caps.maxImageCount;

    // TRANSFER_SRC is queried, never assumed: a surface that does not list it
    // would make the create invalid.
    const bool transferSrc = (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
    VkCompositeAlphaFlagBitsKHR alpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if (!(caps.supportedCompositeAlpha & alpha))
        for (uint32_t bit = 1; bit <= VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR; bit <<= 1)
            if (caps.supportedCompositeAlpha & bit) {
                alpha = (VkCompositeAlphaFlagBitsKHR)bit;
                break;
            }

    VkSwapchainCreateInfoKHR sci{ VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR };
    sci.surface = ctx.surface;
    sci.minImageCount = imageCount;
    sci.imageFormat = chosen.format;
    sci.imageColorSpace = chosen.colorSpace;
    sci.imageExtent = extent;
    sci.imageArrayLayers = 1;
    sci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | (transferSrc ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0);
    sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    sci.preTransform = caps.currentTransform;
    sci.compositeAlpha = alpha;
    sci.presentMode = presentMode;
    sci.clipped = VK_TRUE;
    sci.oldSwapchain = impl.swapchain;

    Parts old = TakeParts(impl);
    Parts made;
    ctx.hdrActive = false;   // the old scene image goes with the old parts
    ctx.hdrSdrSwapchain = false;

    // HDR output: the encode pass and the float scene image are made BEFORE
    // the swapchain, because the swapchain's format depends on them working.
    // Any failure falls back to SDR with one warning; frames keep working.
    bool hdrOn = hd.want;
    if (hdrOn) {
        const bool ready = VkInternal_HdrPrepare(ctx, hd.format.format) &&
            MakeAttachment(ctx, kVkHdrSceneFormat, extent, 1,
                           VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                           VK_IMAGE_ASPECT_COLOR_BIT, made.sceneImage, made.sceneAllocation, made.sceneView,
                           "swapchain: HDR scene image");
        if (!ready) {
            VKC_WARN("swapchain: HDR output setup failed (encode pass or scene image); falling back to SDR");
            DestroyParts(ctx, made);
            hdrOn = false;
            ctx.hdrAvailable = false;   // the request cannot be met here after all
        }
    }
    VkSurfaceFormatKHR fmt = hdrOn ? hd.format : chosen;
    sci.imageFormat = fmt.format;
    sci.imageColorSpace = fmt.colorSpace;

    // The old swapchain is retired by this call even when it fails, so from
    // here on the old parts are destroyed on every path.
    VkSwapchainKHR sc = VK_NULL_HANDLE;
    VkResult r = ctx.vkCreateSwapchainKHR_(ctx.device, &sci, nullptr, &sc);
    if (r != VK_SUCCESS && r != VK_ERROR_DEVICE_LOST && hdrOn && !hd.sdrSwapchain) {
        // An HDR10 swapchain the surface listed but would not make: try once
        // more as SDR. The failed call retired the old swapchain already, so
        // the retry names none.
        VKC_WARN("swapchain: HDR10 swapchain creation failed (VkResult=%d); falling back to SDR", (int)r);
        DestroyParts(ctx, made);
        hdrOn = false;
        ctx.hdrAvailable = false;
        fmt = chosen;
        sci.imageFormat = fmt.format;
        sci.imageColorSpace = fmt.colorSpace;
        sci.oldSwapchain = VK_NULL_HANDLE;
        sc = VK_NULL_HANDLE;
        r = ctx.vkCreateSwapchainKHR_(ctx.device, &sci, nullptr, &sc);
    }
    if (!VK_CheckResult(ctx, r, "swapchain: vkCreateSwapchainKHR")) {
        VKC_ERROR("swapchain: create failed (%ux%u, format %d, present mode %d)", extent.width, extent.height,
                  (int)fmt.format, (int)presentMode);
        DestroyParts(ctx, old);
        DestroyParts(ctx, made);
        return Built::Failed;
    }
    made.swapchain = sc;
    const VkFormat frameFormat = hdrOn ? kVkHdrSceneFormat : fmt.format;

    bool ok = true;
    uint32_t n = 0;
    ok = VK_CheckResult(ctx, ctx.vkGetSwapchainImagesKHR_(ctx.device, sc, &n, nullptr), "swapchain: vkGetSwapchainImagesKHR") && n > 0;
    if (ok) {
        made.images.resize(n);
        ok = VK_CheckResult(ctx, ctx.vkGetSwapchainImagesKHR_(ctx.device, sc, &n, made.images.data()),
                            "swapchain: vkGetSwapchainImagesKHR");
        made.images.resize(n);
    }
    VkSemaphoreCreateInfo si{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    for (uint32_t i = 0; ok && i < n; ++i) {
        VkImageView v = VK_NULL_HANDLE;
        ok = MakeView(ctx, made.images[i], fmt.format, VK_IMAGE_ASPECT_COLOR_BIT, v, "swapchain: vkCreateImageView");
        if (ok)
            made.views.push_back(v);
        VkSemaphore s = VK_NULL_HANDLE;
        if (ok && (ok = VK_CheckResult(ctx, ctx.vkCreateSemaphore_(ctx.device, &si, nullptr, &s),
                                       "swapchain: vkCreateSemaphore (renderFinished)")))
            made.renderFinished.push_back(s);
    }
    if (ok && ctx.screenDepthFormat != VK_FORMAT_UNDEFINED)
        ok = MakeAttachment(ctx, ctx.screenDepthFormat, extent, ctx.screenSamples,
                            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, DepthAspect(ctx.screenDepthFormat),
                            made.depthImage, made.depthAllocation, made.depthView, "swapchain: screen depth");
    // The MSAA colour image resolves into the frame target, so it has the
    // frame target's format: the float scene format while HDR is active.
    if (ok && ctx.screenSamples > 1)
        ok = MakeAttachment(ctx, frameFormat, extent, ctx.screenSamples, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                            VK_IMAGE_ASPECT_COLOR_BIT, made.msaaImage, made.msaaAllocation, made.msaaView,
                            "swapchain: screen MSAA colour");

    DestroyParts(ctx, old);
    if (!ok) {
        DestroyParts(ctx, made);
        return Built::Failed;
    }
    PutParts(impl, made);

    ctx.swapchainFormat = fmt.format;
    ctx.swapchainColorSpace = fmt.colorSpace;
    ctx.frameFormat = frameFormat;
    ctx.hdrActive = hdrOn;
    ctx.hdrSdrSwapchain = hdrOn && hd.sdrSwapchain;
    ctx.swapchainExtent = extent;
    ctx.presentMode = presentMode;
    ctx.swapchainTransferSrc = transferSrc;
    if (hdrOn) {
        // The queue is idle (or nothing was ever submitted): no command
        // buffer still uses the descriptor set. A new swapchain carries no
        // metadata, so it is always sent.
        impl.hdr.BindScene(ctx, impl.hdrSceneView);
        VkInternal_HdrApplyMetadata(ctx);
    }
    impl.testSwapchainCreates++;
    VKC_INFO("swapchain: %ux%u, %u images, format %d, colour space %d, frame format %d, present mode %d%s%s",
             extent.width, extent.height, n, (int)fmt.format, (int)fmt.colorSpace, (int)frameFormat, (int)presentMode,
             transferSrc ? ", transfer-src" : "",
             !hdrOn ? "" : (ctx.hdrSdrSwapchain ? ", HDR test mode" : ", HDR10"));
    return Built::Made;
}

// New imageAvailable semaphores and fences (signalled, like VK_Init's) for
// every frame slot; the old ones are destroyed only when all new ones exist.
// The queue is idle, so no submit references the old ones; an acquire that
// signalled an old semaphore which nothing waited on is why this exists.
bool RebuildSlotSync(VkContext& ctx)
{
    VkSemaphore sems[VkContext::kFramesInFlight]{};
    VkFence fences[VkContext::kFramesInFlight]{};
    VkSemaphoreCreateInfo si{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    VkFenceCreateInfo fi{ VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    fi.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    bool ok = true;
    for (uint32_t i = 0; ok && i < VkContext::kFramesInFlight; ++i) {
        VkSemaphore s = VK_NULL_HANDLE;
        VkFence f = VK_NULL_HANDLE;
        ok = VK_CheckResult(ctx, ctx.vkCreateSemaphore_(ctx.device, &si, nullptr, &s), "frame slots: vkCreateSemaphore");
        if (ok)
            sems[i] = s;
        ok = ok && VK_CheckResult(ctx, ctx.vkCreateFence_(ctx.device, &fi, nullptr, &f), "frame slots: vkCreateFence");
        if (ok)
            fences[i] = f;
    }
    if (!ok) {
        for (uint32_t i = 0; i < VkContext::kFramesInFlight; ++i) {
            if (sems[i]) ctx.vkDestroySemaphore_(ctx.device, sems[i], nullptr);
            if (fences[i]) ctx.vkDestroyFence_(ctx.device, fences[i], nullptr);
        }
        return false;
    }
    for (uint32_t i = 0; i < VkContext::kFramesInFlight; ++i) {
        if (ctx.imageAvailable[i]) ctx.vkDestroySemaphore_(ctx.device, ctx.imageAvailable[i], nullptr);
        if (ctx.inFlight[i]) ctx.vkDestroyFence_(ctx.device, ctx.inFlight[i], nullptr);
        ctx.imageAvailable[i] = sems[i];
        ctx.inFlight[i] = fences[i];
    }
    // Every slot is fresh, as right after VK_Init.
    ctx.frameIndex = 0;
    ctx.impl->testSlotSyncRebuilds++;
    VKC_INFO("frame slots: semaphores and fences rebuilt");
    return true;
}

} // namespace

// ---------------------------------------------------------------- module-private

bool VkInternal_InitSwapchain(VkContext& ctx)
{
    VkContextImpl& impl = *ctx.impl;

    // sdrFormat is fixed here, from the format list (which does not depend on
    // the extent), so it is known even when the window starts minimized.
    VkSurfaceFormatKHR chosen{};
    if (!ChooseSurfaceFormat(SurfaceFormats(ctx), impl.sdrSurface, chosen)) {
        VKC_ERROR("VK_Init: the surface offers no 8-bit RGBA/BGRA format with the sRGB colour space");
        return false;
    }
    ctx.sdrFormat = chosen.format;
    ctx.swapchainFormat = chosen.format;
    ctx.swapchainColorSpace = chosen.colorSpace;
    ctx.frameFormat = chosen.format;

    ctx.screenDepthFormat = VK_FORMAT_UNDEFINED;
    if (impl.screenDepthFormat != VK_FORMAT_UNDEFINED) {
        if (IsDepthAttachmentFormat(ctx, impl.screenDepthFormat))
            ctx.screenDepthFormat = impl.screenDepthFormat;
        else
            VKC_WARN("VK_Init: screenDepthFormat %d is not a depth attachment format here; no screen depth",
                     (int)impl.screenDepthFormat);
    }
    // Clamped against the SDR frame format, once: the sample count never
    // changes for the life of the context. HDR (which makes the MSAA image
    // the float scene format) is refused at a swapchain creation when that
    // format does not allow this count (VkInternal_HdrDecide).
    ctx.screenSamples = ClampSamples(ctx, impl.screenSamples, ctx.frameFormat, ctx.screenDepthFormat);
    if (ctx.screenSamples != impl.screenSamples)
        VKC_WARN("VK_Init: screenSamples %u is not supported; using %u", impl.screenSamples, ctx.screenSamples);

    VkSurfaceCapabilitiesKHR caps{};
    if (!VK_CheckResult(ctx, ctx.vkGetPhysicalDeviceSurfaceCapabilitiesKHR_(ctx.phys, ctx.surface, &caps),
                        "VK_Init: vkGetPhysicalDeviceSurfaceCapabilitiesKHR"))
        return false;
    switch (BuildSwapchain(ctx, caps)) {
    case Built::Made:
        return true;
    case Built::ZeroExtent:
        // A minimized window: VK_BeginFrame makes the swapchain once it has area.
        impl.recreatePending = true;
        VKC_INFO("VK_Init: the window has no area (minimized?); the swapchain is made by the first frame after it has");
        return true;
    case Built::Failed:
        break;
    }
    return false;
}

void VkInternal_DestroySwapchain(VkContext& ctx)
{
    if (!ctx.impl || !ctx.device)
        return;
    Parts p = TakeParts(*ctx.impl);
    DestroyParts(ctx, p);
    ctx.hdrActive = false;
    VkInternal_HdrShutdown(ctx);   // the encode pass outlives recreates, not the context
}

// The signal an abandoned frame's acquire left on imageAvailable comes from
// the presentation engine, which a queue idle does not order, so destroying
// the semaphore after an idle alone could destroy it with the signal still
// pending. An empty batch that waits on it consumes the signal on the queue,
// and the caller's idle then covers it. Once per abandon.
void VkInternal_ConsumeAbandonedAcquire(VkContext& ctx, bool logFailure)
{
    VkContextImpl* impl = ctx.impl;
    if (!impl || impl->abandonedAcquireSlot < 0 || !ctx.device || !ctx.gfxQueue || !ctx.vkQueueSubmit2_)
        return;
    const uint32_t s = (uint32_t)impl->abandonedAcquireSlot % VkContext::kFramesInFlight;
    impl->abandonedAcquireSlot = -1;
    if (!ctx.imageAvailable[s])
        return;
    VkSemaphoreSubmitInfo wait{ VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO };
    wait.semaphore = ctx.imageAvailable[s];
    wait.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    VkSubmitInfo2 si{ VK_STRUCTURE_TYPE_SUBMIT_INFO_2 };
    si.waitSemaphoreInfoCount = 1;
    si.pWaitSemaphoreInfos = &wait;
    const VkResult r = ctx.vkQueueSubmit2_(ctx.gfxQueue, 1, &si, VK_NULL_HANDLE);
    // A failure is logged for the recreate (the rebuild goes on; the device is
    // probably lost then anyway). VK_Shutdown passes false: on a really lost
    // device the submit fails at once, and that is no news at teardown.
    if (logFailure)
        VK_CheckResult(ctx, r, "frame slots: vkQueueSubmit2 (consume the abandoned acquire)");
}

bool VkInternal_Recreate(VkContext& ctx)
{
    VkContextImpl* impl = ctx.impl;
    if (!impl || ctx.headless || !ctx.device || !ctx.surface || ctx.deviceLost)
        return false;
    if (impl->frameOpen) {
        VKC_ERROR("VK_RecreateSwapchain: not inside a frame (between VK_BeginFrame and VK_EndFrame)");
        return false;
    }
    impl->recreatePending = true;   // cleared only by success

    VkSurfaceCapabilitiesKHR caps{};
    if (!VK_CheckResult(ctx, ctx.vkGetPhysicalDeviceSurfaceCapabilitiesKHR_(ctx.phys, ctx.surface, &caps),
                        "swapchain: vkGetPhysicalDeviceSurfaceCapabilitiesKHR"))
        return false;
    const VkExtent2D extent = SurfaceExtent(ctx, caps);
    if (extent.width == 0 || extent.height == 0)
        return false;   // minimized: keep what exists, try again when it has area

    // The one queue, not the whole device: the retired swapchain's images,
    // views and per-image semaphores, the screen attachments and the slots'
    // sync objects are only used by work submitted to it. (Strictly only
    // VK_EXT_swapchain_maintenance1 present fences prove the presentation
    // engine is done with a renderFinished semaphore; a queue idle is the
    // common practice. Known gap, see LESSONS.md.)
    //
    // An abandoned frame's acquire signalled imageAvailable and nothing waited
    // on it; consume that signal before the idle (see the function).
    VkInternal_ConsumeAbandonedAcquire(ctx, true);
    if (ctx.deviceLost)
        return false;
    if (!VK_CheckResult(ctx, ctx.vkQueueWaitIdle_(ctx.gfxQueue), "swapchain: vkQueueWaitIdle"))
        return false;
    // Everything deferred on any slot is idle now.
    for (uint32_t s = 0; s < VkContext::kFramesInFlight; ++s)
        VkInternal_DrainSlot(ctx, s);

    if (impl->rebuildSlotSync) {
        if (!RebuildSlotSync(ctx))
            return false;
        impl->rebuildSlotSync = false;
    }

    switch (BuildSwapchain(ctx, caps)) {
    case Built::Made:
        impl->recreatePending = false;
        return true;
    case Built::ZeroExtent:
        return false;
    case Built::Failed:
        break;
    }
    return false;
}

// ---------------------------------------------------------------- public

void VK_RequestSwapchainRecreate(VkContext& ctx)
{
    if (ctx.impl && !ctx.headless)
        ctx.impl->recreatePending = true;
}

bool VK_RecreateSwapchain(VkContext& ctx)
{
    if (!ctx.impl || ctx.headless)
        return false;
    // From a callback inside VK_BeginFrame (before its frame opens) the
    // frame-open check below would not catch it, and the swapchain would be
    // replaced under the running call.
    if (ctx.impl->inFrameCall) {
        VKC_ERROR("VK_RecreateSwapchain: called while VK_BeginFrame or VK_EndFrame is running; refused");
        return false;
    }
    return VkInternal_Recreate(ctx);
}

// Readback and capture code reads the images the core already tracks; the
// list is empty on a headless context and until the first swapchain exists.
uint32_t VK_SwapchainImageCount(const VkContext& ctx)
{
    return ctx.impl ? (uint32_t)ctx.impl->swapchainImages.size() : 0u;
}

VkImage VK_SwapchainImage(const VkContext& ctx, uint32_t imageIndex)
{
    if (!ctx.impl || imageIndex >= ctx.impl->swapchainImages.size())
        return VK_NULL_HANDLE;
    return ctx.impl->swapchainImages[imageIndex];
}

// Without a swapchain nothing is presented, so there is nothing to pace.
bool VK_NeedsFrameLimiter(const VkContext& ctx)
{
    return ctx.impl && ctx.impl->swapchain != VK_NULL_HANDLE &&
           VK_PresentModeNeedsLimiter(ctx.presentMode);
}
