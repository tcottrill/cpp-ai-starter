// SPDX-License-Identifier: MIT
// vk_hdr.cpp - HDR10 output: the encode pass (HdrOutputVK), the per-swapchain
// HDR decision, the HDR10 metadata, the encode recorded by VK_EndFrame, and
// the public VK_SetHdr* / VK_Hdr* calls. See vk_hdr.h.
//
// From the HDR output code of one of the two programs this module was
// extracted from, and the HDR parts of its Vulkan core (swapchain selection,
// setters, frame target, present encode). The state that program kept in
// file-scope statics (the HdrOutputVK object, the
// "scene drawn this frame" flag) is per context here; the flag is gone
// because VK_EndFrame always runs a screen pass before the encode.
#include "vk_internal.h"
#include "sys_window.h"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "shaders/hdr_encode_vert.spv.inc"
#include "shaders/hdr_encode_frag.spv.inc"

// ---------------------------------------------------------------- HdrOutputVK

bool HdrOutputVK::InitPass(VkContext& ctx)
{
    if (pipeLayout_ != VK_NULL_HANDLE)
        return true;

    // Nearest + clamp: the scene has the swapchain's size, so the encode is a
    // 1:1 per-pixel conversion with no filtering.
    VkSamplerCreateInfo sci{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    sci.magFilter = VK_FILTER_NEAREST;
    sci.minFilter = VK_FILTER_NEAREST;
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VkSampler sampler = VK_NULL_HANDLE;
    if (!VK_CheckResult(ctx, ctx.vkCreateSampler_(ctx.device, &sci, nullptr, &sampler), "HDR encode: vkCreateSampler")) {
        Shutdown(ctx);
        return false;
    }
    sampler_ = sampler;

    VkDescriptorSetLayoutBinding b{};
    b.binding = 0;
    b.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    b.descriptorCount = 1;
    b.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo dsl{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    dsl.bindingCount = 1;
    dsl.pBindings = &b;
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    if (!VK_CheckResult(ctx, ctx.vkCreateDescriptorSetLayout_(ctx.device, &dsl, nullptr, &setLayout),
                        "HDR encode: vkCreateDescriptorSetLayout")) {
        Shutdown(ctx);
        return false;
    }
    setLayout_ = setLayout;

    VkDescriptorPoolSize ps{ VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1 };
    VkDescriptorPoolCreateInfo dpi{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    dpi.maxSets = 1;
    dpi.poolSizeCount = 1;
    dpi.pPoolSizes = &ps;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    if (!VK_CheckResult(ctx, ctx.vkCreateDescriptorPool_(ctx.device, &dpi, nullptr, &pool), "HDR encode: vkCreateDescriptorPool")) {
        Shutdown(ctx);
        return false;
    }
    descPool_ = pool;

    VkDescriptorSetAllocateInfo dsai{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    dsai.descriptorPool = descPool_;
    dsai.descriptorSetCount = 1;
    dsai.pSetLayouts = &setLayout_;
    VkDescriptorSet set = VK_NULL_HANDLE;
    if (!VK_CheckResult(ctx, ctx.vkAllocateDescriptorSets_(ctx.device, &dsai, &set), "HDR encode: vkAllocateDescriptorSets")) {
        Shutdown(ctx);
        return false;
    }
    descSet_ = set;

    vs_ = VK_CreateShaderModule(ctx, hdr_encode_vert_spv, sizeof(hdr_encode_vert_spv));
    fs_ = VK_CreateShaderModule(ctx, hdr_encode_frag_spv, sizeof(hdr_encode_frag_spv));
    if (!vs_ || !fs_) {
        VKC_ERROR("HDR encode: shader modules from the embedded SPIR-V failed");
        Shutdown(ctx);
        return false;
    }

    VkPushConstantRange pcr{ VK_SHADER_STAGE_FRAGMENT_BIT, 0, (uint32_t)sizeof(VkHdrEncodePush) };
    VkPipelineLayoutCreateInfo pli{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    pli.setLayoutCount = 1;
    pli.pSetLayouts = &setLayout_;
    pli.pushConstantRangeCount = 1;
    pli.pPushConstantRanges = &pcr;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    if (!VK_CheckResult(ctx, ctx.vkCreatePipelineLayout_(ctx.device, &pli, nullptr, &layout), "HDR encode: vkCreatePipelineLayout")) {
        Shutdown(ctx);
        return false;
    }
    pipeLayout_ = layout;
    return true;
}

VkPipeline HdrOutputVK::Pipeline(VkContext& ctx, VkFormat target)
{
    const VkPipelineKey key{ target, VK_FORMAT_UNDEFINED, 1 };
    VkPipeline p = pipelines_.Find(key);
    if (p || pipeLayout_ == VK_NULL_HANDLE)
        return p;

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vs_;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fs_;
    stages[1].pName = "main";

    VkPipelineVertexInputStateCreateInfo vi{ VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    VkPipelineInputAssemblyStateCreateInfo ia{ VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{ VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
    vp.viewportCount = 1;
    vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{ VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms{ VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState cba{};
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                         VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo cb{ VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    cb.attachmentCount = 1;
    cb.pAttachments = &cba;
    const VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo ds{ VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
    ds.dynamicStateCount = 2;
    ds.pDynamicStates = dyn;

    // Built for the swapchain image the encode writes (an HDR10 format, or
    // the SDR format in test mode), never for the scene format.
    VkPipelineRenderingCreateInfo prci{ VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO };
    prci.colorAttachmentCount = 1;
    prci.pColorAttachmentFormats = &target;

    VkGraphicsPipelineCreateInfo gpi{ VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
    gpi.pNext = &prci;
    gpi.stageCount = 2;
    gpi.pStages = stages;
    gpi.pVertexInputState = &vi;
    gpi.pInputAssemblyState = &ia;
    gpi.pViewportState = &vp;
    gpi.pRasterizationState = &rs;
    gpi.pMultisampleState = &ms;
    gpi.pColorBlendState = &cb;
    gpi.pDynamicState = &ds;
    gpi.layout = pipeLayout_;

    VkPipeline made = VK_NULL_HANDLE;
    if (!VK_CheckResult(ctx, ctx.vkCreateGraphicsPipelines_(ctx.device, ctx.pipelineCache, 1, &gpi, nullptr, &made),
                        "HDR encode: vkCreateGraphicsPipelines"))
        return VK_NULL_HANDLE;
    if (!pipelines_.Add(key, made)) {
        VKC_ERROR("HDR encode: pipeline table full (format %d)", (int)target);
        ctx.vkDestroyPipeline_(ctx.device, made, nullptr);
        return VK_NULL_HANDLE;
    }
    return made;
}

void HdrOutputVK::BindScene(VkContext& ctx, VkImageView sceneView)
{
    if (!descSet_ || !sceneView)
        return;
    VkDescriptorImageInfo dii{ sampler_, sceneView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkWriteDescriptorSet wr{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
    wr.dstSet = descSet_;
    wr.dstBinding = 0;
    wr.descriptorCount = 1;
    wr.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    wr.pImageInfo = &dii;
    ctx.vkUpdateDescriptorSets_(ctx.device, 1, &wr, 0, nullptr);
}

void HdrOutputVK::RecordEncode(VkContext& ctx, VkCommandBuffer cmd, VkImageView targetView, VkFormat targetFormat,
                               VkExtent2D extent, const VkHdrEncodePush& push)
{
    const VkPipeline pipeline = pipelines_.Find(VkPipelineKey{ targetFormat, VK_FORMAT_UNDEFINED, 1 });
    if (!pipeline || !targetView) {
        VKC_ERROR("HDR encode: no pipeline for format %d; frame not encoded", (int)targetFormat);
        return;
    }
    VkRenderingAttachmentInfo att{ VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    att.imageView = targetView;
    att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo ri{ VK_STRUCTURE_TYPE_RENDERING_INFO };
    ri.renderArea = { { 0, 0 }, extent };
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &att;
    ctx.vkCmdBeginRendering_(cmd, &ri);

    VkViewport vp{ 0.0f, 0.0f, (float)extent.width, (float)extent.height, 0.0f, 1.0f };
    ctx.vkCmdSetViewport_(cmd, 0, 1, &vp);
    VkRect2D sc{ { 0, 0 }, extent };
    ctx.vkCmdSetScissor_(cmd, 0, 1, &sc);
    ctx.vkCmdBindPipeline_(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    ctx.vkCmdBindDescriptorSets_(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeLayout_, 0, 1, &descSet_, 0, nullptr);
    ctx.vkCmdPushConstants_(cmd, pipeLayout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, (uint32_t)sizeof(push), &push);
    ctx.vkCmdDraw_(cmd, 3, 1, 0, 0);
    ctx.vkCmdEndRendering_(cmd);
}

void HdrOutputVK::Shutdown(VkContext& ctx)
{
    if (ctx.device) {
        pipelines_.ForEach([&](VkPipeline p) { ctx.vkDestroyPipeline_(ctx.device, p, nullptr); });
        if (pipeLayout_) ctx.vkDestroyPipelineLayout_(ctx.device, pipeLayout_, nullptr);
        if (vs_) ctx.vkDestroyShaderModule_(ctx.device, vs_, nullptr);
        if (fs_) ctx.vkDestroyShaderModule_(ctx.device, fs_, nullptr);
        // Destroying the pool frees the set allocated from it.
        if (descPool_) ctx.vkDestroyDescriptorPool_(ctx.device, descPool_, nullptr);
        if (setLayout_) ctx.vkDestroyDescriptorSetLayout_(ctx.device, setLayout_, nullptr);
        if (sampler_) ctx.vkDestroySampler_(ctx.device, sampler_, nullptr);
    }
    pipelines_.Clear();
    *this = HdrOutputVK{};
}

// ---------------------------------------------------------------- decision

namespace {

// The scene format must be a blendable, sampled colour attachment with the
// TRANSFER_SRC usage VK_HdrSceneImage promises, and (for the MSAA colour
// image, which takes the frame target's format) allow ctx.screenSamples.
// ctx.screenSamples was fixed at VK_Init against the SDR format; refusing
// HDR here keeps it fixed for the life of the context.
const char* SceneFormatProblem(VkContext& ctx)
{
    if (!ctx.vkGetPhysicalDeviceFormatProperties_)
        return "the format query is unavailable";
    VkFormatProperties fp{};
    ctx.vkGetPhysicalDeviceFormatProperties_(ctx.phys, kVkHdrSceneFormat, &fp);
    const VkFormatFeatureFlags need = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT |
                                      VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
    if ((fp.optimalTilingFeatures & need) != need)
        return "RGBA16F lacks colour attachment, blend or sampling";
    VkImageFormatProperties ip{};
    if (ctx.vkGetPhysicalDeviceImageFormatProperties_(ctx.phys, kVkHdrSceneFormat, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, 0, &ip) != VK_SUCCESS)
        return "RGBA16F scene image usage unsupported";
    if (ctx.screenSamples > 1) {
        if (ctx.vkGetPhysicalDeviceImageFormatProperties_(ctx.phys, kVkHdrSceneFormat, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
                VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, 0, &ip) != VK_SUCCESS ||
            (ip.sampleCounts & ctx.screenSamples) == 0)
            return "RGBA16F does not allow the screen sample count";
    }
    return nullptr;
}

// The decision is made at every swapchain creation (a resize storm makes many)
// but is news only when it or its reason changes. The key is the level plus
// the text, so the same words at another level count as a change too.
void LogDecision(VkContext& ctx, int level, const char* text)
{
    std::string key(1, (char)('0' + level));
    key += text;
    if (key == ctx.impl->hdrDecisionLogged)
        return;
    ctx.impl->hdrDecisionLogged = key;
    if (level == 0)
        VKC_INFO("%s", text);
    else
        VKC_WARN("%s", text);
}

} // namespace

VkHdrDecision VkInternal_HdrDecide(VkContext& ctx, const std::vector<VkSurfaceFormatKHR>& fmts,
                                   const VkSurfaceFormatKHR& sdr)
{
    VkHdrDecision d;
    const int request = ctx.hdrRequest;
    ctx.hdrRequestApplied = request;
    ctx.hdrAvailable = false;

    DisplayHdrInfo di{ false, false, 0.0f };
    const bool known = ctx.impl->present && ctx.impl->present->QueryDisplayHdr(&di) && di.known;
    ctx.displayHdrKnown = known;
    ctx.displayHdrEnabled = known && di.hdrEnabled;
    ctx.displayMaxNits = (known && di.maxNits > 0.0f) ? di.maxNits : 0.0f;

    if (request == hdr::kModeOff) {
        // Off logs nothing, but it is a decision: switching back on later is
        // a change and is logged again.
        ctx.impl->hdrDecisionLogged = "off";
        return d;
    }

    // A2B10G10R10 before A2R10G10B10: either is a 10-bit UNORM surface that
    // carries PQ-encoded BT.2020. Listed only with VK_EXT_swapchain_colorspace
    // and a display path that supports HDR10.
    bool hdr10 = false;
    VkSurfaceFormatKHR hdrFmt{};
    const VkFormat wanted[2] = { VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_FORMAT_A2R10G10B10_UNORM_PACK32 };
    for (int w = 0; w < 2 && !hdr10; ++w)
        for (const VkSurfaceFormatKHR& f : fmts)
            if (f.colorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT && f.format == wanted[w]) {
                hdrFmt = f;
                hdr10 = true;
                break;
            }

    const bool test = request == hdr::kModeTest;
    const char* problem = nullptr;
    if (!test && !hdr10)
        problem = "no HDR10 surface format";
    else if (const char* p = SceneFormatProblem(ctx))
        problem = p;
    else if (request == hdr::kModeAuto && known && !di.hdrEnabled)
        problem = "display HDR is off";

    char line[256];
    if (problem) {
        // Auto finding no HDR is the normal case on an SDR display; "on" and
        // "test" not being met is worth a warning. One line either way.
        if (request == hdr::kModeAuto) {
            std::snprintf(line, sizeof(line), "swapchain: HDR %s: unavailable (%s); output is SDR",
                          hdr::ModeName(request), problem);
            LogDecision(ctx, 0, line);
        } else {
            std::snprintf(line, sizeof(line), "swapchain: HDR %s requested but unavailable (%s); output is SDR",
                          hdr::ModeName(request), problem);
            LogDecision(ctx, 1, line);
        }
        return d;
    }

    d.want = true;
    d.sdrSwapchain = test;
    d.format = test ? sdr : hdrFmt;
    ctx.hdrAvailable = true;
    std::snprintf(line, sizeof(line), "swapchain: HDR %s: %s (display HDR %s, display max %.0f nits)",
                  hdr::ModeName(request),
                  test ? "float scene image on the SDR swapchain (test mode)" : "HDR10 ST2084 surface",
                  known ? (di.hdrEnabled ? "on" : "off") : "unknown", (double)ctx.displayMaxNits);
    LogDecision(ctx, 0, line);
    return d;
}

bool VkInternal_HdrPrepare(VkContext& ctx, VkFormat target)
{
    return ctx.impl->hdr.InitPass(ctx) && ctx.impl->hdr.Pipeline(ctx, target) != VK_NULL_HANDLE;
}

// HDR10 static metadata (optional, VK_EXT_hdr_metadata): BT.2020 primaries,
// D65 white, mastering maximum and MaxCLL = the encode ceiling, MaxFALL =
// paper white. Sent at swapchain creation and again when the levels move; no
// swapchain rebuild is needed for it.
void VkInternal_HdrApplyMetadata(VkContext& ctx)
{
    if (!ctx.hdrActive || !ctx.impl || !ctx.impl->swapchain)
        return;
    const VkHdrMetadataLevels lv = VkHdrMetadataValues(ctx);
    ctx.hdrMetaCeiling = lv.maxLuminance;
    ctx.hdrMetaPaperWhite = ctx.hdrPaperWhite;
    if (ctx.hdrSdrSwapchain || !ctx.vkSetHdrMetadataEXT_)
        return;   // test mode: an SDR swapchain takes no HDR metadata

    VkHdrMetadataEXT md{ VK_STRUCTURE_TYPE_HDR_METADATA_EXT };
    md.displayPrimaryRed = { 0.708f, 0.292f };
    md.displayPrimaryGreen = { 0.170f, 0.797f };
    md.displayPrimaryBlue = { 0.131f, 0.046f };
    md.whitePoint = { 0.3127f, 0.3290f };
    md.maxLuminance = lv.maxLuminance;
    md.minLuminance = 0.0f;
    md.maxContentLightLevel = lv.maxContentLightLevel;
    md.maxFrameAverageLightLevel = lv.maxFrameAverageLightLevel;
    ctx.vkSetHdrMetadataEXT_(ctx.device, 1, &ctx.impl->swapchain, &md);
    VKC_INFO("HDR metadata: MaxCLL %.0f, MaxFALL %.0f nits (display max %.0f)", (double)md.maxContentLightLevel,
             (double)md.maxFrameAverageLightLevel, (double)ctx.displayMaxNits);
}

void VkInternal_HdrEncode(VkContext& ctx, VkCommandBuffer cmd, uint32_t imageIndex)
{
    VkContextImpl& impl = *ctx.impl;
    if (!ctx.hdrActive || !impl.hdrSceneImage || imageIndex >= impl.swapchainImages.size())
        return;
    // The screen pass's writes (its MSAA resolve included) become readable by
    // the encode's fragment shader.
    VK_CmdImageBarrier(ctx, cmd, impl.hdrSceneImage, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                       VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0, 1);
    // The swapchain image is untouched so far this frame: the acquire
    // transition, from UNDEFINED (the encode writes every pixel).
    VkInternal_CmdSwapchainAcquireBarrier(ctx, cmd, impl.swapchainImages[imageIndex]);

    const VkHdrEncodePush push = VkHdrEncodeValues(ctx);
    if (push.ceilNits != ctx.hdrMetaCeiling || ctx.hdrPaperWhite != ctx.hdrMetaPaperWhite)
        VkInternal_HdrApplyMetadata(ctx);
    impl.hdr.RecordEncode(ctx, cmd, impl.swapchainViews[imageIndex], ctx.swapchainFormat, ctx.swapchainExtent, push);
}

void VkInternal_HdrShutdown(VkContext& ctx)
{
    if (ctx.impl)
        ctx.impl->hdr.Shutdown(ctx);
}

// ---------------------------------------------------------------- public

void VK_SetHdrRequest(VkContext& ctx, int mode)
{
    ctx.hdrRequest = (mode < hdr::kModeOff || mode > hdr::kModeTest) ? hdr::kModeOff : mode;
}

void VK_SetHdrLevels(VkContext& ctx, float paperWhite, float peak, float headroom)
{
    VkHdrClampLevels(paperWhite, peak, headroom, ctx.hdrPaperWhite, ctx.hdrPeak, ctx.hdrHeadroom);
}

void VK_SetHdrSdrTone(VkContext& ctx, int tone)
{
    ctx.hdrSdrTone = (tone == hdr::kToneSrgb) ? hdr::kToneSrgb : hdr::kToneGamma22;
}

bool VK_HdrNeedsSwapchainRecreate(VkContext& ctx, bool queryDisplay)
{
    if (!ctx.impl || !ctx.device || !ctx.impl->swapchain || ctx.deviceLost)
        return false;
    if (ctx.hdrRequest != ctx.hdrRequestApplied)
        return true;
    if (!queryDisplay || ctx.hdrRequest != hdr::kModeAuto || !ctx.impl->present)
        return false;

    DisplayHdrInfo di{ false, false, 0.0f };
    const bool known = ctx.impl->present->QueryDisplayHdr(&di) && di.known;
    const bool enabled = known && di.hdrEnabled;
    if (known == ctx.displayHdrKnown && enabled == ctx.displayHdrEnabled)
        return false;
    VKC_INFO("HDR: display state changed (HDR %s -> %s); the swapchain should be recreated",
             ctx.displayHdrKnown ? (ctx.displayHdrEnabled ? "on" : "off") : "unknown",
             known ? (enabled ? "on" : "off") : "unknown");
    return true;
}

VkImage VK_HdrSceneImage(const VkContext& ctx)
{
    return (ctx.hdrActive && ctx.impl) ? ctx.impl->hdrSceneImage : VK_NULL_HANDLE;
}
