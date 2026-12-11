// SPDX-License-Identifier: MIT
// vk_texture.cpp - sampled textures (with the mip blit cascade), texture
// updates, the RGBA8 shorthands, images without pixels (VK_CreateImage, for a
// program's own attachments) and depth-format choice.
//
// The builder is the RGBA8 texture builder of one of the two programs this
// module was extracted from, generalised to any
// common colour format: the format-feature check before the blit cascade,
// one command buffer for copy and mips, and cleanup on every failure. Memory
// comes from VMA, and destruction is deferred instead of draining the device.
#include "vk_internal.h"

#include <algorithm>
#include <cstring>

namespace {

// Bytes per texel of the formats a texture may use. 0 = not supported
// (compressed, depth, packed 3-byte and planar formats are not textures here).
uint32_t TexelSize(VkFormat f)
{
    switch (f) {
    case VK_FORMAT_R8_UNORM: case VK_FORMAT_R8_SNORM: case VK_FORMAT_R8_UINT:
    case VK_FORMAT_R8_SINT: case VK_FORMAT_R8_SRGB:
        return 1;
    case VK_FORMAT_R8G8_UNORM: case VK_FORMAT_R8G8_SNORM: case VK_FORMAT_R8G8_UINT:
    case VK_FORMAT_R8G8_SINT: case VK_FORMAT_R16_UNORM: case VK_FORMAT_R16_SFLOAT:
    case VK_FORMAT_R16_UINT: case VK_FORMAT_R16_SINT:
        return 2;
    case VK_FORMAT_R8G8B8A8_UNORM: case VK_FORMAT_R8G8B8A8_SNORM: case VK_FORMAT_R8G8B8A8_UINT:
    case VK_FORMAT_R8G8B8A8_SINT: case VK_FORMAT_R8G8B8A8_SRGB: case VK_FORMAT_B8G8R8A8_UNORM:
    case VK_FORMAT_B8G8R8A8_SRGB: case VK_FORMAT_A2B10G10R10_UNORM_PACK32:
    case VK_FORMAT_A2R10G10B10_UNORM_PACK32: case VK_FORMAT_B10G11R11_UFLOAT_PACK32:
    case VK_FORMAT_E5B9G9R9_UFLOAT_PACK32: case VK_FORMAT_R16G16_UNORM: case VK_FORMAT_R16G16_SFLOAT:
    case VK_FORMAT_R16G16_UINT: case VK_FORMAT_R32_SFLOAT: case VK_FORMAT_R32_UINT: case VK_FORMAT_R32_SINT:
        return 4;
    case VK_FORMAT_R16G16B16A16_UNORM: case VK_FORMAT_R16G16B16A16_SFLOAT:
    case VK_FORMAT_R16G16B16A16_UINT: case VK_FORMAT_R16G16B16A16_SINT:
    case VK_FORMAT_R32G32_SFLOAT: case VK_FORMAT_R32G32_UINT: case VK_FORMAT_R32G32_SINT:
        return 8;
    case VK_FORMAT_R32G32B32A32_SFLOAT: case VK_FORMAT_R32G32B32A32_UINT: case VK_FORMAT_R32G32B32A32_SINT:
        return 16;
    default:
        return 0;
    }
}

// Optimal-tiling features. Without the (optional) query nothing is assumed.
bool HasFormatFeature(const VkContext& ctx, VkFormat format, VkFormatFeatureFlags need)
{
    if (!ctx.vkGetPhysicalDeviceFormatProperties_)
        return false;
    VkFormatProperties fp{};
    ctx.vkGetPhysicalDeviceFormatProperties_(ctx.phys, format, &fp);
    return (fp.optimalTilingFeatures & need) == need;
}

// The cascade blits level N-1 into level N with a linear filter, which needs
// all three features in optimal tiling. Integer formats never filter
// linearly, so they always take the one-level path.
bool CanGenerateMips(const VkContext& ctx, VkFormat format)
{
    return ctx.vkCmdBlitImage_ &&
           HasFormatFeature(ctx, format, VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT |
                                         VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT);
}

uint32_t FullChainLevels(uint32_t w, uint32_t h)
{
    uint32_t levels = 1;
    for (uint32_t d = std::max(w, h); d > 1; d >>= 1)
        ++levels;
    return levels;
}

// Level 0 from the staging buffer, the blit cascade for the rest, and every
// level left in SHADER_READ_ONLY_OPTIMAL. `from` is the layout all levels
// are in now (UNDEFINED for a new image, SHADER_READ_ONLY for an update).
void RecordUpload(VkContext& ctx, VkCommandBuffer cmd, VkImage image, VkBuffer staging,
                  uint32_t width, uint32_t height, uint32_t mipLevels, VkImageLayout from)
{
    const VkImageAspectFlags color = VK_IMAGE_ASPECT_COLOR_BIT;
    VK_CmdImageBarrier(ctx, cmd, image, color, from, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, mipLevels);

    VkBufferImageCopy bic{};
    bic.imageSubresource.aspectMask = color;
    bic.imageSubresource.mipLevel = 0;
    bic.imageSubresource.layerCount = 1;
    bic.imageExtent = { width, height, 1 };
    ctx.vkCmdCopyBufferToImage_(cmd, staging, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bic);

    // Each level becomes a blit source once written; the last one is never
    // read, so it goes straight from TRANSFER_DST to shader read below.
    int32_t mipW = (int32_t)width;
    int32_t mipH = (int32_t)height;
    for (uint32_t i = 1; i < mipLevels; ++i) {
        VK_CmdImageBarrier(ctx, cmd, image, color, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                           VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, i - 1, 1);
        const int32_t nextW = mipW > 1 ? mipW >> 1 : 1;
        const int32_t nextH = mipH > 1 ? mipH >> 1 : 1;
        VkImageBlit blit{};
        blit.srcOffsets[1] = { mipW, mipH, 1 };
        blit.srcSubresource = { color, i - 1, 0, 1 };
        blit.dstOffsets[1] = { nextW, nextH, 1 };
        blit.dstSubresource = { color, i, 0, 1 };
        ctx.vkCmdBlitImage_(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                            image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
        mipW = nextW;
        mipH = nextH;
    }

    if (mipLevels > 1)
        VK_CmdImageBarrier(ctx, cmd, image, color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0, mipLevels - 1);
    VK_CmdImageBarrier(ctx, cmd, image, color, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, mipLevels - 1, 1);
}

// Stages the pixels and records the upload into the open upload or batch,
// or into an upload of its own that it submits and waits for. The staging
// buffer is the module's own: it is freed once that upload has run.
bool UploadPixels(VkContext& ctx, VkImage image, uint32_t width, uint32_t height, uint32_t mipLevels,
                  VkImageLayout from, const void* pixels, size_t byteCount, const char* what)
{
    VkBufferRes staging;
    if (!VK_CreateBuffer(ctx, (VkDeviceSize)byteCount, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VkMemUse::CpuToGpu, staging)) {
        VKC_ERROR("%s: staging buffer of %zu bytes failed", what, byteCount);
        return false;
    }
    std::memcpy(staging.mapped, pixels, byteCount);

    const bool ownUpload = VK_UploadCmd(ctx) == VK_NULL_HANDLE;
    if (ownUpload && !VK_BeginUpload(ctx)) {
        VK_DestroyBuffer(ctx, staging);
        return false;
    }
    RecordUpload(ctx, VK_UploadCmd(ctx), image, staging.buffer, width, height, mipLevels, from);
    VkInternal_DeferOwned(ctx, staging.buffer, staging.allocation);
    return ownUpload ? VK_EndUpload(ctx) : true;
}

bool CheckPixels(const char* what, VkFormat format, uint32_t width, uint32_t height,
                 const void* pixels, size_t byteCount)
{
    const uint32_t texel = TexelSize(format);
    if (!pixels || width == 0 || height == 0) {
        VKC_ERROR("%s: no pixels or zero size (%ux%u)", what, width, height);
        return false;
    }
    if (texel == 0) {
        VKC_ERROR("%s: format %d is not supported for textures", what, (int)format);
        return false;
    }
    const unsigned long long expected = (unsigned long long)width * height * texel;
    if ((unsigned long long)byteCount != expected) {
        VKC_ERROR("%s: %zu bytes given, %ux%u format %d needs %llu", what, byteCount, width, height,
                  (int)format, expected);
        return false;
    }
    return true;
}

} // namespace

bool VK_CreateTexture(VkContext& ctx, const VkTextureDesc& desc, const void* pixels, size_t byteCount, VkTexture& out)
{
    const char* what = "VK_CreateTexture";
    VK_DestroyTexture(ctx, out);
    if (!ctx.impl || !ctx.device || !ctx.impl->allocator) {
        VKC_ERROR("%s: context not initialized", what);
        return false;
    }
    if (!CheckPixels(what, desc.format, desc.width, desc.height, pixels, byteCount))
        return false;

    uint32_t mipLevels = 1;
    if (desc.generateMips) {
        if (CanGenerateMips(ctx, desc.format))
            mipLevels = FullChainLevels(desc.width, desc.height);
        else
            VKC_INFO("%s: format %d cannot blit with a linear filter; one mip level", what, (int)desc.format);
    }
    VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | desc.extraUsage;
    if (mipLevels > 1)
        usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;   // each level is the blit source of the next

    // Ask before creating: an unsupported format/usage pair is a clean,
    // logged failure here instead of an invalid vkCreateImage.
    VkImageFormatProperties ifp{};
    const VkResult fr = ctx.vkGetPhysicalDeviceImageFormatProperties_(ctx.phys, desc.format, VK_IMAGE_TYPE_2D,
                                                                     VK_IMAGE_TILING_OPTIMAL, usage, 0, &ifp);
    if (fr != VK_SUCCESS || desc.width > ifp.maxExtent.width || desc.height > ifp.maxExtent.height) {
        VKC_ERROR("%s: format %d, usage 0x%x, %ux%u not supported by the device (VkResult=%d)", what,
                  (int)desc.format, (unsigned)usage, desc.width, desc.height, (int)fr);
        return false;
    }
    mipLevels = std::min(mipLevels, std::max(1u, ifp.maxMipLevels));

    VkImageCreateInfo ii{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = desc.format;
    ii.extent = { desc.width, desc.height, 1 };
    ii.mipLevels = mipLevels;
    ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = usage;
    ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VkImage image = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    if (!VkInternal_CreateImage(ctx, ii, image, allocation)) {
        VKC_ERROR("%s: image %ux%u, %u levels failed", what, desc.width, desc.height, mipLevels);
        return false;
    }
    VkImageView view = VK_NULL_HANDLE;

    // A half-built texture may already be recorded into an open upload, so
    // its parts wait for that upload (or, with none open, for the frames).
    auto fail = [&]() -> bool {
        VkInternal_DeferOwned(ctx, view);
        VkInternal_DeferOwned(ctx, image, allocation);
        return false;
    };

    if (!UploadPixels(ctx, image, desc.width, desc.height, mipLevels, VK_IMAGE_LAYOUT_UNDEFINED, pixels, byteCount, what))
        return fail();

    VkImageViewCreateInfo iv{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    iv.image = image;
    iv.viewType = VK_IMAGE_VIEW_TYPE_2D;
    iv.format = desc.format;
    iv.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, mipLevels, 0, 1 };
    VkImageView newView = VK_NULL_HANDLE;
    if (!VK_CheckResult(ctx, ctx.vkCreateImageView_(ctx.device, &iv, nullptr, &newView), "VK_CreateTexture: vkCreateImageView"))
        return fail();
    view = newView;

    // Sampling a format without linear filtering through a LINEAR sampler is
    // invalid at draw time (integer formats never filter), so the sampler
    // falls back to NEAREST here, where the cause is still known.
    VkFilter filter = desc.filter;
    if (filter == VK_FILTER_LINEAR && ctx.vkGetPhysicalDeviceFormatProperties_ && !HasFormatFeature(ctx, desc.format, VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT)) {
        VKC_WARN("%s: format %d cannot be filtered linearly; sampler uses NEAREST", what, (int)desc.format);
        filter = VK_FILTER_NEAREST;
    }

    // The mipmap mode follows the filter so a nearest-filtered (pixel art)
    // texture stays crisp at minified levels too.
    VkSamplerCreateInfo sp{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    sp.magFilter = filter;
    sp.minFilter = filter;
    sp.mipmapMode = filter == VK_FILTER_NEAREST ? VK_SAMPLER_MIPMAP_MODE_NEAREST : VK_SAMPLER_MIPMAP_MODE_LINEAR;
    sp.addressModeU = desc.addressMode;
    sp.addressModeV = desc.addressMode;
    sp.addressModeW = desc.addressMode;
    const float aniso = std::min(desc.maxAnisotropy, ctx.maxAnisotropy);
    sp.anisotropyEnable = (ctx.features.samplerAnisotropy && aniso > 1.0f) ? VK_TRUE : VK_FALSE;
    sp.maxAnisotropy = sp.anisotropyEnable ? aniso : 1.0f;
    sp.minLod = 0.0f;
    sp.maxLod = (float)mipLevels;
    ctx.impl->testLastTextureSampler = sp;
    VkSampler sampler = VK_NULL_HANDLE;
    if (!VK_CheckResult(ctx, ctx.vkCreateSampler_(ctx.device, &sp, nullptr, &sampler), "VK_CreateTexture: vkCreateSampler"))
        return fail();

    out.image = image;
    out.allocation = allocation;
    out.view = view;
    out.sampler = sampler;
    out.format = desc.format;
    out.width = desc.width;
    out.height = desc.height;
    out.mipLevels = mipLevels;
    return true;
}

bool VK_UpdateTexture(VkContext& ctx, VkTexture& tex, const void* pixels, size_t byteCount)
{
    const char* what = "VK_UpdateTexture";
    if (!ctx.impl || !ctx.device || !tex.image) {
        VKC_ERROR("%s: no context or no texture", what);
        return false;
    }
    if (!CheckPixels(what, tex.format, tex.width, tex.height, pixels, byteCount))
        return false;
    // Every level is rewritten, and the previous contents may still be
    // sampled by earlier submits: the barrier out of SHADER_READ_ONLY orders
    // the new writes after those reads.
    return UploadPixels(ctx, tex.image, tex.width, tex.height, tex.mipLevels,
                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, pixels, byteCount, what);
}

static bool CreateRGBA8(VkContext& ctx, VkFormat format, const void* pixels, uint32_t width, uint32_t height,
                        VkTexture& outTex, bool generateMips, bool nearestFilter)
{
    VkTextureDesc d;
    d.format = format;
    d.width = width;
    d.height = height;
    d.generateMips = generateMips;
    d.filter = nearestFilter ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
    d.addressMode = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    d.maxAnisotropy = 1.0f;
    return VK_CreateTexture(ctx, d, pixels, (size_t)width * height * 4, outTex);
}

bool VK_CreateTextureRGBA8_SRGB_FromPixels(VkContext& ctx, const void* rgba8Pixels, uint32_t width, uint32_t height,
                                           VkTexture& outTex, bool generateMips, bool nearestFilter)
{
    return CreateRGBA8(ctx, VK_FORMAT_R8G8B8A8_SRGB, rgba8Pixels, width, height, outTex, generateMips, nearestFilter);
}

bool VK_CreateTextureRGBA8_UNORM_FromPixels(VkContext& ctx, const void* rgba8Pixels, uint32_t width, uint32_t height,
                                            VkTexture& outTex, bool generateMips, bool nearestFilter)
{
    return CreateRGBA8(ctx, VK_FORMAT_R8G8B8A8_UNORM, rgba8Pixels, width, height, outTex, generateMips, nearestFilter);
}

void VK_DestroyTexture(VkContext& ctx, VkTexture& tex)
{
    VK_DeferDestroy(ctx, tex.sampler);
    VK_DeferDestroy(ctx, tex.view);
    VK_DeferDestroy(ctx, tex.image, tex.allocation);
    tex = VkTexture{};
}

// ---------------------------------------------------------------- images without pixels

namespace {

// The sample counts an attachment may have: the format's own counts for this
// usage, cut to the framebuffer limits of each attachment kind it is used as.
VkSampleCountFlags AllowedSamples(const VkContext& ctx, const VkImageFormatProperties& ifp,
                                  VkImageUsageFlags usage, VkImageAspectFlags aspect)
{
    VkSampleCountFlags ok = ifp.sampleCounts;
    VkPhysicalDeviceProperties props{};
    ctx.vkGetPhysicalDeviceProperties_(ctx.phys, &props);
    if (usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)
        ok &= props.limits.framebufferColorSampleCounts;
    if (usage & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT) {
        if (aspect & VK_IMAGE_ASPECT_DEPTH_BIT)
            ok &= props.limits.framebufferDepthSampleCounts;
        if (aspect & VK_IMAGE_ASPECT_STENCIL_BIT)
            ok &= props.limits.framebufferStencilSampleCounts;
    }
    return ok;
}

// The aspects a format has: DEPTH and/or STENCIL for the depth and stencil
// formats, COLOR for every other. A view with an aspect its format lacks is
// invalid, and some drivers accept it anyway, so the check is made here.
VkImageAspectFlags FormatAspects(VkFormat f)
{
    switch (f) {
    case VK_FORMAT_D16_UNORM:
    case VK_FORMAT_X8_D24_UNORM_PACK32:
    case VK_FORMAT_D32_SFLOAT:
        return VK_IMAGE_ASPECT_DEPTH_BIT;
    case VK_FORMAT_D16_UNORM_S8_UINT:
    case VK_FORMAT_D24_UNORM_S8_UINT:
    case VK_FORMAT_D32_SFLOAT_S8_UINT:
        return VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
    case VK_FORMAT_S8_UINT:
        return VK_IMAGE_ASPECT_STENCIL_BIT;
    default:
        return VK_IMAGE_ASPECT_COLOR_BIT;
    }
}

// The highest power of two not above `requested` that `ok` allows; 1 always is.
uint32_t PickSamples(uint32_t requested, VkSampleCountFlags ok)
{
    uint32_t s = 64;
    while (s > 1 && s > requested)
        s >>= 1;
    for (; s > 1; s >>= 1)
        if (ok & s)
            return s;
    return 1;
}

} // namespace

bool VK_CreateImage(VkContext& ctx, const VkImageDesc& desc, VkImageRes& out)
{
    const char* what = "VK_CreateImage";
    VK_DestroyImage(ctx, out);   // a live image in out is replaced, not leaked
    if (!ctx.impl || !ctx.device || !ctx.impl->allocator) {
        VKC_ERROR("%s: context not initialized", what);
        return false;
    }
    if (desc.format == VK_FORMAT_UNDEFINED || desc.width == 0 || desc.height == 0 || desc.usage == 0) {
        VKC_ERROR("%s: format %d, %ux%u, usage 0x%x: none may be 0", what, (int)desc.format,
                  desc.width, desc.height, (unsigned)desc.usage);
        return false;
    }
    // 0 means "the format's own": every aspect it has, which is the view an
    // attachment needs (a view that samples a depth-stencil image needs one
    // aspect, which the caller then names).
    const VkImageAspectFlags formatAspects = FormatAspects(desc.format);
    const VkImageAspectFlags aspect = desc.aspect ? desc.aspect : formatAspects;
    if (aspect & ~formatAspects) {
        VKC_ERROR("%s: aspect 0x%x is not an aspect of format %d (it has 0x%x); refused", what,
                  (unsigned)aspect, (int)desc.format, (unsigned)formatAspects);
        return false;
    }

    // Ask before creating: an unsupported format/usage pair is a clean,
    // logged failure here instead of an invalid vkCreateImage.
    VkImageFormatProperties ifp{};
    const VkResult fr = ctx.vkGetPhysicalDeviceImageFormatProperties_(ctx.phys, desc.format, VK_IMAGE_TYPE_2D,
                                                                     VK_IMAGE_TILING_OPTIMAL, desc.usage, 0, &ifp);
    if (fr != VK_SUCCESS || desc.width > ifp.maxExtent.width || desc.height > ifp.maxExtent.height) {
        VKC_ERROR("%s: format %d, usage 0x%x, %ux%u not supported by the device (VkResult=%d)", what,
                  (int)desc.format, (unsigned)desc.usage, desc.width, desc.height, (int)fr);
        return false;
    }

    const uint32_t wantSamples = desc.samples ? desc.samples : 1;
    const uint32_t samples = PickSamples(wantSamples, AllowedSamples(ctx, ifp, desc.usage, aspect));
    if (samples != wantSamples)
        VKC_WARN("%s: %u samples not supported for format %d, usage 0x%x; using %u", what, wantSamples,
                 (int)desc.format, (unsigned)desc.usage, samples);

    const uint32_t wantMips = desc.mipLevels ? desc.mipLevels : 1;
    const uint32_t mipLevels = std::min(wantMips, std::min(FullChainLevels(desc.width, desc.height),
                                                           std::max(1u, ifp.maxMipLevels)));
    if (mipLevels != wantMips)
        VKC_WARN("%s: %u mip levels asked for a %ux%u image; using %u", what, wantMips, desc.width, desc.height,
                 mipLevels);
    if (samples > 1 && mipLevels > 1) {
        // Vulkan allows one level only on a multisampled image.
        VKC_ERROR("%s: %u samples with %u mip levels (a multisampled image has one level)", what, samples,
                  mipLevels);
        return false;
    }

    VkImageCreateInfo ii{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = desc.format;
    ii.extent = { desc.width, desc.height, 1 };
    ii.mipLevels = mipLevels;
    ii.arrayLayers = 1;
    ii.samples = (VkSampleCountFlagBits)samples;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = desc.usage;
    ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VkImage image = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    if (!VkInternal_CreateImage(ctx, ii, image, allocation)) {
        VKC_ERROR("%s: image %ux%u, format %d, %u levels, %u samples failed", what, desc.width, desc.height,
                  (int)desc.format, mipLevels, samples);
        return false;
    }

    VkImageViewCreateInfo iv{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    iv.image = image;
    iv.viewType = VK_IMAGE_VIEW_TYPE_2D;
    iv.format = desc.format;
    iv.subresourceRange = { aspect, 0, mipLevels, 0, 1 };
    VkImageView view = VK_NULL_HANDLE;
    if (!VK_CheckResult(ctx, ctx.vkCreateImageView_(ctx.device, &iv, nullptr, &view), "VK_CreateImage: vkCreateImageView")) {
        // No command buffer has seen the image yet: it can go at once.
        VkDeferredList list;
        list.images.push_back({ image, allocation });
        VkInternal_DestroyList(ctx, list);
        return false;
    }

    out.image = image;
    out.allocation = allocation;
    out.view = view;
    out.format = desc.format;
    out.width = desc.width;
    out.height = desc.height;
    out.mipLevels = mipLevels;
    out.samples = samples;
    ctx.impl->testLastImageViewAspect = aspect;
    return true;
}

void VK_DestroyImage(VkContext& ctx, VkImageRes& img)
{
    VK_DeferDestroy(ctx, img.view);
    VK_DeferDestroy(ctx, img.image, img.allocation);
    img = VkImageRes{};
}

VkFormat VK_FindDepthFormat(const VkContext& ctx, bool needStencil)
{
    if (!ctx.phys || !ctx.vkGetPhysicalDeviceFormatProperties_)
        return VK_FORMAT_UNDEFINED;
    const VkFormat candidates[] = { VK_FORMAT_D32_SFLOAT, VK_FORMAT_D32_SFLOAT_S8_UINT, VK_FORMAT_D24_UNORM_S8_UINT };
    for (VkFormat f : candidates) {
        if (needStencil && f == VK_FORMAT_D32_SFLOAT)
            continue;
        VkFormatProperties fp{};
        ctx.vkGetPhysicalDeviceFormatProperties_(ctx.phys, f, &fp);
        if (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)
            return f;
    }
    return VK_FORMAT_UNDEFINED;
}
