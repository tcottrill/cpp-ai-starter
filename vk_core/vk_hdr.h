// SPDX-License-Identifier: MIT
// vk_hdr.h - module-private: the HDR10 encode pass (HdrOutputVK) and the pure
// functions that turn the context's HDR settings into the values the encode
// shader and the HDR10 metadata receive. Not for users; the public HDR API
// is in vk_core.h. Only the module's .cpp files (and the module's tests)
// include it.
//
// Merged from the HDR output code of the two programs this module was
// extracted from (one derived from AAE's). Differences:
// the shaders are embedded arrays (shaders/hdr_encode.*), the pipeline is
// kept per target format (an HDR10 format, or the SDR format in test mode)
// in a VkFormatPipelines with ctx.pipelineCache, the object lives in
// VkContextImpl instead of a file-scope static, and the float scene image is
// one of the swapchain's parts (vk_swapchain.cpp), made through VMA and
// replaced with them, so a failed recreate never leaves half of it behind.
#pragma once

#include "vk_core.h"
#include "hdr_math.h"

// Matches the push_constant block of shaders/hdr_encode.frag.
struct VkHdrEncodePush {
    float paperWhite;
    float peakNits;
    float ceilNits;
    float sdrTone;       // 0 srgb, 1 gamma22
    float passThrough;   // 1 in test mode
};

// HDR10 static metadata levels in nits.
struct VkHdrMetadataLevels {
    float maxLuminance;                // mastering maximum = the encode ceiling
    float maxContentLightLevel;        // MaxCLL = the ceiling: nothing brighter is output
    float maxFrameAverageLightLevel;   // MaxFALL = paper white (a full white screen), capped at the ceiling
};

// The values the frame code pushes to the encode shader. The level maths is
// hdr_math.h's (OutputLevels); nothing here repeats it.
inline VkHdrEncodePush VkHdrEncodeValues(const VkContext& ctx)
{
    float peak = 0.0f, ceiling = 0.0f;
    hdr::OutputLevels(ctx.hdrPaperWhite, ctx.hdrPeak, ctx.hdrHeadroom, ctx.displayMaxNits, peak, ceiling);
    VkHdrEncodePush p{};
    p.paperWhite = ctx.hdrPaperWhite;
    p.peakNits = peak;
    p.ceilNits = ceiling;
    p.sdrTone = ctx.hdrSdrTone == hdr::kToneGamma22 ? 1.0f : 0.0f;
    p.passThrough = ctx.hdrSdrSwapchain ? 1.0f : 0.0f;
    return p;
}

// The metadata follows the same ceiling as the encode, so the display is
// never told a range the picture has left.
inline VkHdrMetadataLevels VkHdrMetadataValues(const VkContext& ctx)
{
    const VkHdrEncodePush p = VkHdrEncodeValues(ctx);
    VkHdrMetadataLevels m{};
    m.maxLuminance = p.ceilNits;
    m.maxContentLightLevel = p.ceilNits;
    m.maxFrameAverageLightLevel = p.paperWhite < p.ceilNits ? p.paperWhite : p.ceilNits;
    return m;
}

// VK_SetHdrLevels' clamping: hdr_math.h's limits; headroom below 1 (or NaN)
// becomes 1.
inline void VkHdrClampLevels(float paperWhite, float peak, float headroom,
                             float& outPaperWhite, float& outPeak, float& outHeadroom)
{
    outPaperWhite = hdr::ClampPaperWhite(paperWhite);
    outPeak = hdr::ClampPeak(peak);
    outHeadroom = headroom > 1.0f ? headroom : 1.0f;
}

// -----------------------------------------------------------------------------
// The encode pass. Everything here is independent of the swapchain except the
// pipelines, which are keyed by the target format and kept across recreates
// (an HDR toggle does not rebuild them). Created on first need, destroyed by
// VK_Shutdown with the device idle.
// -----------------------------------------------------------------------------
class HdrOutputVK {
public:
    static constexpr VkFormat kSceneFormat = kVkHdrSceneFormat;

    // Sampler, descriptor set layout, pool and set, pipeline layout, and the
    // two shader modules from the embedded SPIR-V. A no-op once done; false
    // (nothing kept) on failure, logged.
    bool InitPass(VkContext& ctx);

    // The encode pipeline for a colour attachment of `target`, built on
    // first use. VK_NULL_HANDLE on failure (logged).
    VkPipeline Pipeline(VkContext& ctx, VkFormat target);

    // Points the descriptor at the scene view. No command buffer using the
    // set may be pending or recording (the swapchain code calls it with the
    // queue idle).
    void BindScene(VkContext& ctx, VkImageView sceneView);

    // Records the encode draw into `targetView` (in COLOR_ATTACHMENT_OPTIMAL;
    // the scene image already in SHADER_READ_ONLY_OPTIMAL). The draw covers
    // every pixel, so the target's old contents are not loaded.
    void RecordEncode(VkContext& ctx, VkCommandBuffer cmd, VkImageView targetView, VkFormat targetFormat,
                      VkExtent2D extent, const VkHdrEncodePush& push);

    // Destroys everything. The device must be idle.
    void Shutdown(VkContext& ctx);

private:
    VkSampler             sampler_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool      descPool_ = VK_NULL_HANDLE;
    VkDescriptorSet       descSet_ = VK_NULL_HANDLE;
    VkPipelineLayout      pipeLayout_ = VK_NULL_HANDLE;
    VkShaderModule        vs_ = VK_NULL_HANDLE;
    VkShaderModule        fs_ = VK_NULL_HANDLE;
    VkFormatPipelines     pipelines_;   // key: { target format, no depth, 1 sample }
};
