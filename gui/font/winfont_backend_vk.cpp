// SPDX-License-Identifier: MIT
#include "ui_draw_gpu_stats.h"
// winfont_backend_vk.cpp
// Vulkan implementation of winfont::IFontBackend. See header for contract.
//
// Shape of the pipeline matches the other Vulkan subsystems of the program
// this came from (bitmap fonts, sprites, polygons): one pipeline per backend, dynamic viewport/scissor,
// host-visible UBO and VBO, single descriptor set per frame-in-flight with
// binding 0 = UBO and binding 1 = sampler2D.

#include "winfont_backend_vk.h"
#include "shaders/gui_spirv.h"
#include "sys_log.h"
#include "vk_pipeline_variants.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>

namespace winfont
{

// =============================================================================
// Static helpers
// =============================================================================

// SPIR-V compiled in (shaders/gui_spirv.h) through vk_core, which checks the
// module and logs on failure. A failed creation fails Init, as before.
static VkShaderModule CreateShaderModuleFromWords(VkContext& ctx, const char* name,
                                                  const uint32_t* words, size_t wordCount)
{
    VkShaderModule mod = VK_CreateShaderModule(ctx, words, wordCount * sizeof(uint32_t));
    if (!mod)
        LOG_ERROR("winfont(VK): failed to create shader module '%s'", name);
    return mod;
}

// Releases one atlas's GPU objects through vk_core's deferred destroy: a
// submitted frame may still sample it, so nothing is destroyed until the
// frames that can use it have finished. Its descriptor sets stay in the pool
// (see DestroyAtlas).
static void ReleaseAtlasObjects(VkContext& ctx, VkImageRes& img, VkSampler& sampler)
{
    VK_DeferDestroy(ctx, sampler);
    sampler = VK_NULL_HANDLE;
    VK_DestroyImage(ctx, img);   // view, image and allocation
}

// =============================================================================
// Descriptor resources, pipeline creation
// =============================================================================

bool VulkanFontBackend::CreateDescriptorResources(VkContext& ctx)
{
    VkDescriptorSetLayoutBinding binds[2]{};

    binds[0].binding = 0;
    binds[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    binds[0].descriptorCount = 1;
    binds[0].stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    binds[1].binding = 1;
    binds[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    binds[1].descriptorCount = 1;
    binds[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo sl{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    sl.bindingCount = 2;
    sl.pBindings = binds;

    if (ctx.vkCreateDescriptorSetLayout_(ctx.device, &sl, nullptr, &m_setLayout) != VK_SUCCESS)
    {
        LOG_ERROR("winfont(VK): vkCreateDescriptorSetLayout failed");
        return false;
    }

    VkPipelineLayoutCreateInfo pl{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &m_setLayout;

    if (ctx.vkCreatePipelineLayout_(ctx.device, &pl, nullptr, &m_pipeLayout) != VK_SUCCESS)
    {
        LOG_ERROR("winfont(VK): vkCreatePipelineLayout failed");
        return false;
    }

    // Pool sized for up to kMaxAtlases * kFramesInFlight descriptor sets.
    // 64 atlases * 2 = 128. The atlas count is in practice small (one per
    // font face/size), so this is plenty without being wasteful.
    constexpr uint32_t kMaxAtlases = 64;
    const uint32_t maxSets = kMaxAtlases * VkContext::kFramesInFlight;

    VkDescriptorPoolSize sizes[2]{};
    sizes[0].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    sizes[0].descriptorCount = maxSets;
    sizes[1].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sizes[1].descriptorCount = maxSets;

    VkDescriptorPoolCreateInfo dp{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    dp.maxSets       = maxSets;
    dp.poolSizeCount = 2;
    dp.pPoolSizes    = sizes;

    if (ctx.vkCreateDescriptorPool_(ctx.device, &dp, nullptr, &m_descPool) != VK_SUCCESS)
    {
        LOG_ERROR("winfont(VK): vkCreateDescriptorPool failed");
        return false;
    }

    // Per-frame UBOs -- each holds one column-major mat4. UBO descriptors
    // are written into each atlas's descriptor sets at atlas creation time.
    const VkDeviceSize uboSize = sizeof(float) * 16;
    for (uint32_t i = 0; i < VkContext::kFramesInFlight; ++i)
    {
        if (!VK_CreateBuffer(ctx, uboSize, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                             VkMemUse::CpuToGpu, m_ubo[i]))
        {
            LOG_ERROR("winfont(VK): UBO create failed (frame %u)", i);
            return false;
        }
    }

    return true;
}

// The pipeline for the open pass; VK_NULL_HANDLE (draw skipped) outside a
// pass or when a missing variant cannot be built.
VkPipeline VulkanFontBackend::GetOrCreatePipeline(VkContext& ctx)
{
    return VKX_PipelineForActivePass(ctx, m_pipelines, "winfont(VK)", m_noPassLogged,
        [&](const VkPipelineKey* k, uint32_t n) { return BuildPipelines(ctx, k, n); });
}

VkResult VulkanFontBackend::BuildPipelines(VkContext& ctx, const VkPipelineKey* keys, uint32_t keyCount)
{
    VkShaderModule vs = CreateShaderModuleFromWords(ctx, "winfont_vk.vert", kGuiSpv_winfont_vert, kGuiSpv_winfont_vert_words);
    VkShaderModule fs = CreateShaderModuleFromWords(ctx, "winfont_vk.frag", kGuiSpv_winfont_frag, kGuiSpv_winfont_frag_words);
    if (!vs || !fs)
    {
        if (vs) ctx.vkDestroyShaderModule_(ctx.device, vs, nullptr);
        if (fs) ctx.vkDestroyShaderModule_(ctx.device, fs, nullptr);
        return VK_ERROR_INITIALIZATION_FAILED;
    }

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType  = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage  = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vs;
    stages[0].pName  = "main";

    stages[1].sType  = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage  = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fs;
    stages[1].pName  = "main";

    // FontVertex = { float x, y, u, v, r, g, b, a } = 8 floats
    VkVertexInputBindingDescription bind{};
    bind.binding   = 0;
    bind.stride    = sizeof(FontVertex);
    bind.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

    VkVertexInputAttributeDescription attrs[3]{};
    attrs[0].location = 0; // pos
    attrs[0].binding  = 0;
    attrs[0].format   = VK_FORMAT_R32G32_SFLOAT;
    attrs[0].offset   = (uint32_t)offsetof(FontVertex, x);

    attrs[1].location = 1; // uv
    attrs[1].binding  = 0;
    attrs[1].format   = VK_FORMAT_R32G32_SFLOAT;
    attrs[1].offset   = (uint32_t)offsetof(FontVertex, u);

    attrs[2].location = 2; // color (four floats)
    attrs[2].binding  = 0;
    attrs[2].format   = VK_FORMAT_R32G32B32A32_SFLOAT;
    attrs[2].offset   = (uint32_t)offsetof(FontVertex, r);

    VkPipelineVertexInputStateCreateInfo vi{ VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    vi.vertexBindingDescriptionCount = 1;
    vi.pVertexBindingDescriptions = &bind;
    vi.vertexAttributeDescriptionCount = 3;
    vi.pVertexAttributeDescriptions = attrs;

    VkPipelineInputAssemblyStateCreateInfo ia{ VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo vp{ VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
    vp.viewportCount = 1;
    vp.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rs{ VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode    = VK_CULL_MODE_NONE;
    rs.frontFace   = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth   = 1.0f;

    VkPipelineMultisampleStateCreateInfo ms{ VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    // Straight SRC_ALPHA / ONE_MINUS_SRC_ALPHA for colour; alpha blends with
    // ONE / ONE_MINUS_SRC_ALPHA (as the sprite pipelines do), so
    // text drawn into an opaque target leaves it opaque. With SRC_ALPHA for
    // alpha too, the anti-aliased glyph edges of HUD text drawn into a scene target
    // left the target's alpha below 1 there, and the compositing pass (which
    // blends the scene target with its alpha) let the screen clear through.
    // Text drawn straight into the swapchain (the UI pass) is unaffected:
    // its alpha is not presented.
    VkPipelineColorBlendAttachmentState cba{};
    cba.colorWriteMask =
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
        VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    cba.blendEnable         = VK_TRUE;
    cba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cba.colorBlendOp        = VK_BLEND_OP_ADD;
    cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cba.alphaBlendOp        = VK_BLEND_OP_ADD;

    VkPipelineColorBlendStateCreateInfo cb{ VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    cb.attachmentCount = 1;
    cb.pAttachments = &cba;

    VkDynamicState dynStates[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dyn{ VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
    dyn.dynamicStateCount = 2;
    dyn.pDynamicStates    = dynStates;

    // Formats and sample count are filled per key by VKX_CreatePipelineVariants.
    VkPipelineRenderingCreateInfo pr{ VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO };
    pr.colorAttachmentCount    = 1;

    VkGraphicsPipelineCreateInfo gp{ VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
    gp.pNext = &pr;
    gp.stageCount          = 2;
    gp.pStages             = stages;
    gp.pVertexInputState   = &vi;
    gp.pInputAssemblyState = &ia;
    gp.pViewportState      = &vp;
    gp.pRasterizationState = &rs;
    gp.pMultisampleState   = &ms;
    gp.pColorBlendState    = &cb;
    gp.pDynamicState       = &dyn;
    gp.layout              = m_pipeLayout;

    const VkResult r = VKX_CreatePipelineVariants(ctx, gp, keys, keyCount, m_pipelines, "winfont(VK)");

    ctx.vkDestroyShaderModule_(ctx.device, vs, nullptr);
    ctx.vkDestroyShaderModule_(ctx.device, fs, nullptr);
    return r;
}

// =============================================================================
// Lifecycle
// =============================================================================

VulkanFontBackend::~VulkanFontBackend()
{
    // Without a VkContext we cannot free GPU resources here. Caller must
    // have called Shutdown(ctx) while a valid ctx was still around. Log if
    // we detect leaks so the problem doesn't stay silent.
    bool anyVbo = false;
    for (uint32_t i = 0; i < VkContext::kFramesInFlight; ++i)
        if (m_vbo[i].buffer) { anyVbo = true; break; }

    if (!VKX_Empty(m_pipelines) || m_pipeLayout || m_setLayout || m_descPool ||
        anyVbo || !m_atlases.empty())
    {
        LOG_ERROR("winfont(VK): ~VulkanFontBackend() with GPU resources still alive. "
            "Call backend->Shutdown(ctx) before destroying or VK validation will complain.");
    }
    VKX_ForgetTable(m_pipelines);   // failed-key entries are keyed by table address
}

bool VulkanFontBackend::Init(VkContext& ctx, const VulkanFontBackendCreateInfo* inCI)
{
    VulkanFontBackendCreateInfo ci;
    if (inCI) ci = *inCI;

    m_flipViewportY = ci.flipViewportY;

    // Stash the context immediately. CreateAtlas is typically called during
    // Font::InitFromFile (emu_init time) -- well before the first frame and
    // therefore before SetFrameContext runs. Only the per-frame bits (cmd,
    // imageIndex, frameIndex) need to be deferred.
    m_ctx = &ctx;

    m_initialVBOCap = ci.initialVertexCapacity > 0 ? ci.initialVertexCapacity : 4096u;

    LOG_INFO("winfont(VK)::Init: shaders=compiled-in flipViewportY=%d initCap=%u",
        (int)m_flipViewportY, m_initialVBOCap);

    if (!CreateDescriptorResources(ctx))
    {
        Shutdown(ctx);
        return false;
    }

    // Prewarm every pass text meets: the SDR scene RT (HUD text) / swapchain and the HDR scene image. Shader
    // problems surface at init and nothing is compiled mid-frame.

    {
        VkPipelineKey keys[2];
        const uint32_t keyCount = VKX_PrewarmKeys(ctx, keys);
        if (BuildPipelines(ctx, keys, keyCount) != VK_SUCCESS)
        {
            Shutdown(ctx);
            return false;
        }
    }

    // Per-frame VBOs are created lazily by EnsureVBOCapacity when first
    // needed. This avoids a wasted alloc on a frame slot that hasn't run
    // yet, and means SetFrameContext on the very first frame doesn't have
    // anything to drain or reset.

    LOG_INFO("winfont(VK)::Init: success");
    return true;
}

// Never waits. Every atlas, buffer, pipeline and the descriptor pool goes
// through vk_core's deferred destroy (freed after the frames that can still
// use them); the two layouts are destroyed at once, which no submitted
// command buffer forbids.
void VulkanFontBackend::Shutdown(VkContext& ctx)
{
    // Atlases first -- each owns its own image/memory/view/sampler. The
    // descriptor sets owned by each atlas are returned to the pool when the
    // pool below is destroyed.
    for (auto& kv : m_atlases)
    {
        AtlasEntry& a = kv.second;
        ReleaseAtlasObjects(ctx, a.img, a.sampler);
        for (uint32_t i = 0; i < VkContext::kFramesInFlight; ++i)
            a.descSets[i] = VK_NULL_HANDLE;
    }
    m_atlases.clear();
    m_retiredSets.clear();
    m_currentAtlas = 0;

    // Per-frame VBOs.
    for (uint32_t i = 0; i < VkContext::kFramesInFlight; ++i)
    {
        VK_DestroyBuffer(ctx, m_vbo[i]);
        m_vboCapVerts[i] = 0;
        m_vboByteTail[i] = 0;
    }

    for (uint32_t i = 0; i < VkContext::kFramesInFlight; ++i)
        VK_DestroyBuffer(ctx, m_ubo[i]);

    VKX_DestroyAll(ctx, m_pipelines);

    if (m_pipeLayout) { ctx.vkDestroyPipelineLayout_(ctx.device, m_pipeLayout, nullptr);    m_pipeLayout = VK_NULL_HANDLE; }
    VK_DeferDestroy(ctx, m_descPool);
    m_descPool = VK_NULL_HANDLE;
    if (m_setLayout)  { ctx.vkDestroyDescriptorSetLayout_(ctx.device, m_setLayout, nullptr); m_setLayout = VK_NULL_HANDLE; }

    m_frameCtxValid = false;
    m_ctx = nullptr;
    m_cmd = VK_NULL_HANDLE;
    m_passOpen = false;
}

void VulkanFontBackend::SetFrameContext(VkContext& ctx, VkCommandBuffer cmd,
    uint32_t imageIndex, uint32_t frameIndex)
{
    m_ctx           = &ctx;
    m_cmd           = cmd;
    m_imageIndex    = imageIndex;
    m_frameIndex    = frameIndex;
    m_frameCtxValid = (cmd != VK_NULL_HANDLE) &&
                      (imageIndex < VK_SwapchainImageCount(ctx)) &&
                      (frameIndex < VkContext::kFramesInFlight);

    if (!m_frameCtxValid)
        return;

    // Now that vk_core's VK_BeginFrame has waited on this slot's fence, the
    // VBO at m_vbo[frameIndex] is no longer being read by the GPU, so we can
    // reset its append-tail back to zero. (Buffers replaced by growth are
    // vk_core's deferred destroy to free, not ours.)
    m_vboByteTail[frameIndex] = 0;
    ++m_frameCount;
}

void VulkanFontBackend::SetScreenSize(int w, int h)
{
    m_screenW = (w > 0) ? w : 0;
    m_screenH = (h > 0) ? h : 0;
}

// =============================================================================
// VBO growth and UBO write
// =============================================================================

bool VulkanFontBackend::EnsureVBOCapacity(VkContext& ctx, uint32_t frameIndex, uint32_t vertCount)
{
    if (vertCount == 0)
        return true;

    if (frameIndex >= VkContext::kFramesInFlight)
        return false;

    if (vertCount <= m_vboCapVerts[frameIndex] &&
        m_vbo[frameIndex].buffer && m_vbo[frameIndex].mapped)
    {
        return true;
    }

    uint32_t newCap = m_vboCapVerts[frameIndex] ? m_vboCapVerts[frameIndex] : m_initialVBOCap;
    while (newCap < vertCount)
        newCap *= 2u;

    LOG_INFO("winfont(VK): growing VBO[fi=%u] %u -> %u verts",
        frameIndex, m_vboCapVerts[frameIndex], newCap);

    // The currently-recording cmd buffer for this frame may already have a
    // vkCmdBindVertexBuffers call referencing the old handle, so it must not
    // be destroyed now. VK_CreateBuffer into the same VkBufferRes hands the
    // old buffer to vk_core's deferred destroy (inside a frame: freed after
    // this slot's fence at its next VK_BeginFrame, when the GPU is done).
    VkDeviceSize bytes = (VkDeviceSize)newCap * (VkDeviceSize)sizeof(FontVertex);
    m_vboCapVerts[frameIndex] = 0;
    if (!VK_CreateBuffer(ctx, bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                         VkMemUse::CpuToGpu, m_vbo[frameIndex]))
    {
        LOG_ERROR("winfont(VK): VBO create failed (fi=%u, cap=%u)", frameIndex, newCap);
        return false;
    }

    m_vboCapVerts[frameIndex] = newCap;
    return true;
}

void VulkanFontBackend::UpdateProjectionUBO(uint32_t frameIndex, const Mat4& mvp)
{
    if (frameIndex >= VkContext::kFramesInFlight || !m_ubo[frameIndex].mapped)
        return;
    memcpy(m_ubo[frameIndex].mapped, mvp.m, sizeof(float) * 16);
}

// Allocates kFramesInFlight descriptor sets for the given atlas and writes
// both bindings (UBO + sampler) into each. Called exactly once per atlas at
// CreateAtlas time. The sets are never modified again, so they are safe to
// bind from any frame's command buffer without sync concerns.
bool VulkanFontBackend::AllocateAndWriteAtlasDescriptors(VkContext& ctx, AtlasEntry& a)
{
    VkDescriptorSetLayout layouts[VkContext::kFramesInFlight];
    for (uint32_t i = 0; i < VkContext::kFramesInFlight; ++i)
        layouts[i] = m_setLayout;

    VkDescriptorSetAllocateInfo ai{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    ai.descriptorPool     = m_descPool;
    ai.descriptorSetCount = VkContext::kFramesInFlight;
    ai.pSetLayouts        = layouts;

    bool reused = false;
    if (!m_retiredSets.empty() && m_frameCount > m_retiredSets.front().frame + VkContext::kFramesInFlight)
    {
        memcpy(a.descSets, m_retiredSets.front().sets, sizeof(a.descSets));
        m_retiredSets.erase(m_retiredSets.begin());
        reused = true;
    }
    if (!reused && ctx.vkAllocateDescriptorSets_(ctx.device, &ai, a.descSets) != VK_SUCCESS)
    {
        LOG_ERROR("winfont(VK): vkAllocateDescriptorSets (atlas) failed -- pool exhausted?");
        return false;
    }

    for (uint32_t i = 0; i < VkContext::kFramesInFlight; ++i)
    {
        VkDescriptorBufferInfo bi{};
        bi.buffer = m_ubo[i].buffer;
        bi.offset = 0;
        bi.range  = sizeof(float) * 16;

        VkDescriptorImageInfo ii{};
        ii.sampler     = a.sampler;
        ii.imageView   = a.img.view;
        ii.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

        VkWriteDescriptorSet w[2]{};

        w[0].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[0].dstSet          = a.descSets[i];
        w[0].dstBinding      = 0;
        w[0].descriptorCount = 1;
        w[0].descriptorType  = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        w[0].pBufferInfo     = &bi;

        w[1].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[1].dstSet          = a.descSets[i];
        w[1].dstBinding      = 1;
        w[1].descriptorCount = 1;
        w[1].descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w[1].pImageInfo      = &ii;

        ctx.vkUpdateDescriptorSets_(ctx.device, 2, w, 0, nullptr);
    }

    return true;
}

// =============================================================================
// Atlas creation / destruction
// =============================================================================

IFontBackend::AtlasId VulkanFontBackend::CreateAtlas(const uint8_t* pixels, int width, int height)
{
    if (!m_ctx || width <= 0 || height <= 0 || !pixels)
    {
        LOG_ERROR("winfont(VK): CreateAtlas called with invalid args or no ctx");
        return 0;
    }

    LOG_INFO("winfont(VK): CreateAtlas entering (%dx%d)", width, height);

    // Single-channel coverage atlas. Matches the GL_R8 used by the GL backend
    // and matches stb_truetype output. No sRGB decode on sample.
    AtlasEntry a{};
    a.width  = (uint32_t)width;
    a.height = (uint32_t)height;

    // vk_core owns the image, its allocation and its (single-level, colour)
    // view; it starts in UNDEFINED, which the first barrier below assumes.
    VkImageDesc idesc;
    idesc.format    = VK_FORMAT_R8_UNORM;
    idesc.width     = a.width;
    idesc.height    = a.height;
    idesc.mipLevels = 1;
    idesc.samples   = 1;
    idesc.usage     = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    idesc.aspect    = 0;   // colour, from the format
    if (!VK_CreateImage(*m_ctx, idesc, a.img))
    {
        LOG_ERROR("winfont(VK): VK_CreateImage failed (%dx%d R8)", width, height);
        return 0;
    }

    // Staging buffer -> image copy through vk_core's upload command buffer.
    // This is a blocking one-shot upload (fine for atlas creation, which
    // happens during font init).
    const VkDeviceSize imgBytes = (VkDeviceSize)a.width * (VkDeviceSize)a.height;

    VkBufferRes staging;
    if (!VK_CreateBuffer(*m_ctx, imgBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                         VkMemUse::CpuToGpu, staging) || !staging.mapped)
    {
        LOG_ERROR("winfont(VK): staging buffer create failed");
        VK_DestroyBuffer(*m_ctx, staging);
        ReleaseAtlasObjects(*m_ctx, a.img, a.sampler);
        return 0;
    }
    memcpy(staging.mapped, pixels, (size_t)imgBytes);
    LOG_INFO("winfont(VK): CreateAtlas staged %llu bytes, beginning upload",
        (unsigned long long)imgBytes);

    if (!VK_BeginUpload(*m_ctx))
    {
        LOG_ERROR("winfont(VK): VK_BeginUpload failed");
        VK_DestroyBuffer(*m_ctx, staging);
        ReleaseAtlasObjects(*m_ctx, a.img, a.sampler);
        return 0;
    }
    const VkCommandBuffer upCmd = VK_UploadCmd(*m_ctx);

    // UNDEFINED -> TRANSFER_DST
    {
        VkImageMemoryBarrier2 b{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2 };
        b.srcStageMask  = VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT;
        b.srcAccessMask = 0;
        b.dstStageMask  = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
        b.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        b.oldLayout     = VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout     = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.image         = a.img.image;
        b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        b.subresourceRange.levelCount = 1;
        b.subresourceRange.layerCount = 1;

        VkDependencyInfo dep{ VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
        dep.imageMemoryBarrierCount = 1;
        dep.pImageMemoryBarriers = &b;
        m_ctx->vkCmdPipelineBarrier2_(upCmd, &dep);
    }

    VkBufferImageCopy cpy{};
    cpy.bufferRowLength   = 0;
    cpy.bufferImageHeight = 0;
    cpy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    cpy.imageSubresource.layerCount = 1;
    cpy.imageExtent = { a.width, a.height, 1 };
    m_ctx->vkCmdCopyBufferToImage_(upCmd, staging.buffer, a.img.image,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &cpy);

    // TRANSFER_DST -> SHADER_READ_ONLY
    {
        VkImageMemoryBarrier2 b{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2 };
        b.srcStageMask  = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
        b.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        b.dstStageMask  = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
        b.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
        b.oldLayout     = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.newLayout     = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        b.image         = a.img.image;
        b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        b.subresourceRange.levelCount = 1;
        b.subresourceRange.layerCount = 1;

        VkDependencyInfo dep{ VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
        dep.imageMemoryBarrierCount = 1;
        dep.pImageMemoryBarriers = &b;
        m_ctx->vkCmdPipelineBarrier2_(upCmd, &dep);
    }

    // Deferred while the upload records: vk_core frees it once the upload's
    // submit has completed.
    VK_DestroyBuffer(*m_ctx, staging);

    if (!VK_EndUpload(*m_ctx))
    {
        LOG_ERROR("winfont(VK): VK_EndUpload failed");
        // intentionally fall through, as before
    }

    LOG_INFO("winfont(VK): CreateAtlas upload complete, creating sampler");

    // The view (single level, colour aspect, identity swizzle) came with
    // VK_CreateImage.

    // Sampler. Linear min/mag matches the GL backend. No mipmaps for font
    // atlases -- glyph edges shouldn't blur.
    VkSamplerCreateInfo sp{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    sp.magFilter    = VK_FILTER_LINEAR;
    sp.minFilter    = VK_FILTER_LINEAR;
    sp.mipmapMode   = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sp.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sp.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sp.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sp.maxAnisotropy = 1.0f;
    sp.minLod = 0.0f;
    sp.maxLod = 0.0f;
    if (m_ctx->vkCreateSampler_(m_ctx->device, &sp, nullptr, &a.sampler) != VK_SUCCESS)
    {
        LOG_ERROR("winfont(VK): vkCreateSampler failed");
        a.sampler = VK_NULL_HANDLE;
        ReleaseAtlasObjects(*m_ctx, a.img, a.sampler);
        return 0;
    }

    // Allocate descriptor sets owned by this atlas. Done once, never updated
    // again, so subsequent draws can bind without sync hazards.
    if (!AllocateAndWriteAtlasDescriptors(*m_ctx, a))
    {
        ReleaseAtlasObjects(*m_ctx, a.img, a.sampler);
        return 0;
    }

    const AtlasId id = m_nextAtlasId++;
    m_atlases.emplace(id, a);

    LOG_INFO("winfont(VK): atlas created id=%llu (%dx%d)", (unsigned long long)id, width, height);
    return id;
}

void VulkanFontBackend::DestroyAtlas(AtlasId atlas)
{
    if (!m_ctx || atlas == 0)
        return;

    auto it = m_atlases.find(atlas);
    if (it == m_atlases.end())
        return;

    // Deferred, never immediate: a frame still in flight may have sampled
    // this atlas (a font re-created mid-session replaces its atlas while the
    // previous frame is on the GPU).
    AtlasEntry& a = it->second;
    ReleaseAtlasObjects(*m_ctx, a.img, a.sampler);

    // Its descriptor sets are kept for a later atlas (a UI scale change and new
    // characters replace atlases while the program runs, and the pool is fixed).
    RetiredSets retired;
    memcpy(retired.sets, a.descSets, sizeof(retired.sets));
    retired.frame = m_frameCount;
    m_retiredSets.push_back(retired);

    m_atlases.erase(it);

    if (m_currentAtlas == atlas)
        m_currentAtlas = 0;
}

void VulkanFontBackend::BindAtlas(AtlasId atlas)
{
    // Defer to BeginPass. The core always calls BindAtlas from within a pass,
    // but BeginPass also takes atlas directly and that's when we actually
    // wire up the descriptor. Tracking here is enough for the core's sanity.
    m_currentAtlas = atlas;
}

// =============================================================================
// BeginPass / DrawGeometry / EndPass
// =============================================================================

void VulkanFontBackend::BeginPass(const Mat4& mvp, AtlasId atlas)
{
    if (!m_frameCtxValid || !m_ctx)
    {
        LOG_ERROR("winfont(VK): BeginPass without valid frame context -- "
            "call SetFrameContext(ctx, cmd, imageIndex, frameIndex) once per frame "
            "after VK_BeginFrame.");
        m_passOpen = false;
        return;
    }
    if (m_imageIndex >= VK_SwapchainImageCount(*m_ctx))
    {
        LOG_ERROR("winfont(VK): BeginPass bad imageIndex %u", m_imageIndex);
        m_passOpen = false;
        return;
    }
    if (atlas == 0)
    {
        LOG_ERROR("winfont(VK): BeginPass with atlas = 0");
        m_passOpen = false;
        return;
    }

    auto it = m_atlases.find(atlas);
    if (it == m_atlases.end())
    {
        LOG_ERROR("winfont(VK): BeginPass atlas %llu not found", (unsigned long long)atlas);
        m_passOpen = false;
        return;
    }
    m_currentAtlas = atlas;

    // Upload the projection for this frame. The atlas's pre-allocated
    // descriptor set already points binding=0 at m_ubo[m_frameIndex], so
    // updating the UBO contents is sufficient -- no descriptor set write
    // needed.
    UpdateProjectionUBO(m_frameIndex, mvp);

    VkContext& ctx = *m_ctx;

    // Canvas size in UI pixels, set per frame by SetScreenSize (for example
    // 1920x1080 whatever the real target size is; the scale is applied below).
    // Reading ctx.swapchainExtent here was the previous bug -- when drawing
    // into an RT smaller than the swapchain, the viewport overflowed the
    // framebuffer and text landed at wrong pixel positions relative to the
    // mvp the caller built.
    int tw = m_screenW;
    int th = m_screenH;
    if (tw <= 0 || th <= 0)
    {
        tw = (int)ctx.swapchainExtent.width;
        th = (int)ctx.swapchainExtent.height;
    }

    // Set a winfont-specific viewport if Y-flip is requested. The frame's
    // default viewport set by VK_BeginFrame is NOT flipped; winfont wants a
    // y-up framebuffer so its y-down ortho produces upright text.
    //
    // We always set viewport+scissor here (not just on flip) because some
    // earlier subsystem may have changed them; winfont owns what it draws
    // with.
    // Scale canvas dims up to the real framebuffer. 1.0 in the RT pass (the
    // canvas IS the framebuffer); window/canvas in the native-res UI pass.
    const float fbW = (float)tw * m_fbScaleX;
    const float fbH = (float)th * m_fbScaleY;

    VkViewport vp{};
    vp.x = 0.0f;
    vp.width = fbW;
    if (m_flipViewportY)
    {
        vp.y      = fbH;
        vp.height = -fbH;
    }
    else
    {
        vp.y      = 0.0f;
        vp.height = fbH;
    }
    vp.minDepth = 0.0f;
    vp.maxDepth = 1.0f;
    ctx.vkCmdSetViewport_(m_cmd, 0, 1, &vp);

    // Default scissor = full framebuffer. SetScissor / DisableScissor below
    // override as clip rects change.
    VkRect2D sc{};
    sc.offset = { 0, 0 };
    sc.extent = { (uint32_t)(fbW + 0.5f), (uint32_t)(fbH + 0.5f) };
    ctx.vkCmdSetScissor_(m_cmd, 0, 1, &sc);

    // Bind our pipeline and the atlas-owned descriptor set for this frame.
    // The set was written once at atlas creation time and is never mutated,
    // so binding it here from a recording cmd buffer is always safe even
    // if a previous frame's submission is still in flight.
    //
    // Pipeline variant must match the active pass's color format (sRGB
    // scene RT / swapchain vs the HDR scene image).
    VkPipeline pipeline = GetOrCreatePipeline(ctx);
    if (pipeline == VK_NULL_HANDLE)
        return;
    ctx.vkCmdBindPipeline_(m_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);

    VkDescriptorSet ds = it->second.descSets[m_frameIndex];
    ctx.vkCmdBindDescriptorSets_(m_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
        m_pipeLayout, 0, 1, &ds, 0, nullptr);

    m_passOpen = true;

    // NOTE: m_vboByteTail[m_frameIndex] is intentionally NOT reset here.
    // This instance is shared across multiple Font instances (fonts.ui,
    // fonts.debug, ...) and a single frame records several Begin/End pairs
    // into it. Resetting the tail on every BeginPass would let the next
    // call's memcpy overwrite the previous draw's verts while they're
    // still pending on the GPU, silently dropping earlier text.
    //
    // SetFrameContext (called once per frame by the host) does
    // the reset. That's the one place where we know the previous frame's
    // GPU work is finished (vk_core's VK_BeginFrame waited on the slot's
    // fence before calling us).
}

void VulkanFontBackend::DrawGeometry(const FontVertex* vertices, size_t count)
{
    if (!m_passOpen || !vertices || count == 0 || !m_ctx)
        return;

    const uint32_t fi = m_frameIndex;
    if (fi >= VkContext::kFramesInFlight)
        return;

    const size_t flushBytes = count * sizeof(FontVertex);

    // Grow to cover everything appended this pass, not just this call.
    const uint32_t neededVerts =
        (uint32_t)((m_vboByteTail[fi] / sizeof(FontVertex)) + count);

    if (!EnsureVBOCapacity(*m_ctx, fi, neededVerts))
        return;

    const size_t capBytes = (size_t)m_vboCapVerts[fi] * sizeof(FontVertex);
    if (m_vboByteTail[fi] + flushBytes > capBytes)
    {
        LOG_ERROR("winfont(VK): DrawGeometry would overrun VBO[fi=%u] (tail=%zu+flush=%zu cap=%zu); dropping",
            fi, m_vboByteTail[fi], flushBytes, capBytes);
        return;
    }

    memcpy((uint8_t*)m_vbo[fi].mapped + m_vboByteTail[fi], vertices, flushBytes);

    const uint32_t firstVert = (uint32_t)(m_vboByteTail[fi] / sizeof(FontVertex));
    m_vboByteTail[fi] += flushBytes;

    VkDeviceSize off = 0;
    m_ctx->vkCmdBindVertexBuffers_(m_cmd, 0, 1, &m_vbo[fi].buffer, &off);
    m_ctx->vkCmdDraw_(m_cmd, (uint32_t)count, 1, firstVert, 0);
    UIDrawGPUStats::Draw();
}

void VulkanFontBackend::EndPass()
{
    if (!m_passOpen || !m_ctx)
        return;

    // Nothing to do here. Frame-owned render pass means no vkCmdEndRendering,
    // no barriers. Our draws have been recorded into the frame's open pass;
    // closing the pass is VK_EndFrame's responsibility.
    //
    // We could restore scissor to full-surface so a later non-winfont draw
    // isn't clipped, but every subsystem that cares already sets its own
    // scissor at BeginPass/BeginRecord time, and SetScissor/DisableScissor
    // from the winfont core are the only toggles within our pass.
    m_passOpen = false;
}

// =============================================================================
// Scissor
// =============================================================================

void VulkanFontBackend::SetScissor(int x, int y, int w, int h)
{
    if (!m_passOpen || !m_ctx)
        return;

    // The core hands us scissor in GL-style y-up framebuffer coords (already
    // converted from UI y-down by ApplyCurrentClip). Vulkan scissor is y-down
    // from the top-left of the render area, so we flip y back.
    int surfW = m_screenW;
    int surfH = m_screenH;
    if (surfW <= 0 || surfH <= 0)
    {
        surfW = (int)m_ctx->swapchainExtent.width;
        surfH = (int)m_ctx->swapchainExtent.height;
    }

    int vkY = surfH - (y + h);

    int x0 = std::max(0, x);
    int y0 = std::max(0, vkY);
    int x1 = std::min(surfW, x + w);
    int y1 = std::min(surfH, vkY + h);

    int cw = x1 - x0;
    int ch = y1 - y0;
    if (cw < 0) cw = 0;
    if (ch < 0) ch = 0;

    // Clip math is done in canvas pixels; scale the final rect up to the real
    // framebuffer (1.0 in the RT pass; window/canvas in the native-res pass).
    VkRect2D sc{};
    sc.offset.x = (int32_t)((float)x0 * m_fbScaleX + 0.5f);
    sc.offset.y = (int32_t)((float)y0 * m_fbScaleY + 0.5f);
    sc.extent.width  = (uint32_t)((float)cw * m_fbScaleX + 0.5f);
    sc.extent.height = (uint32_t)((float)ch * m_fbScaleY + 0.5f);

    m_ctx->vkCmdSetScissor_(m_cmd, 0, 1, &sc);
}

void VulkanFontBackend::DisableScissor()
{
    if (!m_passOpen || !m_ctx)
        return;

    // Full active framebuffer (canvas dims scaled to real framebuffer).
    float w = (m_screenW > 0) ? (float)m_screenW : (float)m_ctx->swapchainExtent.width;
    float h = (m_screenH > 0) ? (float)m_screenH : (float)m_ctx->swapchainExtent.height;

    VkRect2D sc{};
    sc.offset = { 0, 0 };
    sc.extent = { (uint32_t)(w * m_fbScaleX + 0.5f), (uint32_t)(h * m_fbScaleY + 0.5f) };
    m_ctx->vkCmdSetScissor_(m_cmd, 0, 1, &sc);
}

void VulkanFontBackend::SetFramebufferScale(float sx, float sy)
{
    m_fbScaleX = (sx > 0.0f) ? sx : 1.0f;
    m_fbScaleY = (sy > 0.0f) ? sy : 1.0f;
}

// =============================================================================
// UseVK convenience
// =============================================================================

VulkanFontBackend* UseVK(VkContext& ctx, const VulkanFontBackendCreateInfo* ci)
{
    auto* b = new VulkanFontBackend();
    if (!b->Init(ctx, ci))
    {
        LOG_ERROR("winfont(VK): UseVK Init failed");
        delete b;
        return nullptr;
    }
    SetDefaultBackend(b);
    return b;
}

} // namespace winfont
