// SPDX-License-Identifier: MIT
// -----------------------------------------------------------------------------
// vk_pipeline_variants.h - program-side helpers over vk_core's VkFormatPipelines.
//
// With dynamic rendering a pipeline is tied to the attachment formats and the
// sample count of the pass it draws into. A subsystem that builds its pipeline
// once at init fills its VkGraphicsPipelineCreateInfo as before and calls
// VKX_CreatePipelineVariants with the keys it can meet (VKX_ScreenKeys for the
// two every screen-drawing subsystem prewarms: the 8-bit SDR format and the HDR
// float scene image). At draw time it binds VKX_ForActivePass(ctx, table),
// which is VK_NULL_HANDLE when no variant matches the open pass (the caller
// skips its draw; binding a pipeline built for another format is undefined
// behaviour). Everything is built up front, so nothing is compiled mid-frame
// and an HDR on/off switch needs no rebuild.
//
// Subsystems that can also meet a pass nobody predicted (sprite, winfont,
// debug draw, fast poly, the screen-quad rect path, the platformer backend)
// prewarm VKX_PrewarmKeys at init and look up with VKX_PipelineForActivePass,
// which builds a missing variant on the spot and logs one info line
// "pipeline created mid-frame" naming the subsystem and the key, so a gap in
// the prewarm set shows in the log.
//
// No subsystem selects or builds a pipeline while no pass is open
// (VK_ActivePipelineKey(ctx).color == UNDEFINED): VKX_PassOpen logs one error
// naming the subsystem and the caller skips its draw.
//
// ASCII-only comments.
// -----------------------------------------------------------------------------
#pragma once

#include "vk_core.h"
#include "sys_log.h"

// -----------------------------------------------------------------------------
// Keys that cannot be built. A key whose pipeline failed to build (at init or
// mid-frame) or did not fit in its table is recorded here against that table,
// logged once with the subsystem name and the key, and from then on
// VKX_PipelineForActivePass returns null for it at once and
// VKX_CreatePipelineVariants skips it. Without this a failed key was built
// again on every draw: a SPIR-V reload from disk, a pipeline compile and an
// error line, every frame. VKX_DestroyAll forgets a table's failed keys (a
// re-init may succeed).
//
// One fixed list for the process, keyed by the table's address: every table
// gets it without a member of its own. Like the context, one owner thread. A
// table must go through VKX_DestroyAll before its storage is reused (every
// subsystem's Shutdown does), or a new table at the same address would
// inherit its entries.
// -----------------------------------------------------------------------------
struct VKX_FailedKey
{
    const VkFormatPipelines* table;
    VkPipelineKey            key;
};
constexpr uint32_t kVKX_MaxFailedKeys = 32;
inline VKX_FailedKey g_vkxFailedKeys[kVKX_MaxFailedKeys] = {};
inline uint32_t      g_vkxFailedKeyCount = 0;
inline bool          g_vkxFailedKeysFullLogged = false;

inline bool VKX_KeyFailed(const VkFormatPipelines& table, const VkPipelineKey& key)
{
    for (uint32_t i = 0; i < g_vkxFailedKeyCount; ++i)
        if (g_vkxFailedKeys[i].table == &table && g_vkxFailedKeys[i].key == key)
            return true;
    return false;
}

// Records `key` as failed for `table` and logs it once. A key already
// recorded is not logged again.
inline void VKX_MarkKeyFailed(const VkFormatPipelines& table, const VkPipelineKey& key, const char* who)
{
    if (VKX_KeyFailed(table, key))
        return;
    if (g_vkxFailedKeyCount >= kVKX_MaxFailedKeys)
    {
        if (!g_vkxFailedKeysFullLogged)
        {
            g_vkxFailedKeysFullLogged = true;
            LOG_ERROR("%s: failed-pipeline-key list full (%u); color format %d, depth %d, samples %u "
                      "will be retried at each use", who, kVKX_MaxFailedKeys,
                      (int)key.color, (int)key.depth, key.samples);
        }
        return;
    }
    g_vkxFailedKeys[g_vkxFailedKeyCount++] = VKX_FailedKey{ &table, key };
    LOG_ERROR("%s: no pipeline for color format %d, depth %d, samples %u; draws with this key are "
              "skipped from now on (logged once)", who, (int)key.color, (int)key.depth, key.samples);
}

// Forgets every failed key of `table` (VKX_DestroyAll calls it).
inline void VKX_ForgetFailedKeys(const VkFormatPipelines& table)
{
    uint32_t kept = 0;
    for (uint32_t i = 0; i < g_vkxFailedKeyCount; ++i)
        if (g_vkxFailedKeys[i].table != &table)
            g_vkxFailedKeys[kept++] = g_vkxFailedKeys[i];
    g_vkxFailedKeyCount = kept;
}

// For destructors: drops `table`'s failed-key entries and touches no
// pipeline. The list is keyed by table address, so an owner destroyed
// without VKX_DestroyAll (no Shutdown) would otherwise leave entries that a
// later table at the same address inherits. Every type that owns a
// VkFormatPipelines calls this from its destructor.
inline void VKX_ForgetTable(const VkFormatPipelines& table)
{
    VKX_ForgetFailedKeys(table);
}

// Builds one pipeline per key from `base`, overwriting the attachment formats
// and the sample count: the colour format of the single colour attachment in
// the VkPipelineRenderingCreateInfo that must be first in base.pNext, its
// depth format (and stencil format when the depth format has stencil), and
// base.pMultisampleState->rasterizationSamples. Uses ctx.pipelineCache. Each
// pipeline is added to `out`; a key already present is skipped.
//
// Returns the VkResult of the first key: that variant is required. A failure
// of a later key is logged and tolerated (that pass then has no variant, which
// VKX_ForActivePass reports as null). Every key that fails to build or does
// not fit in `out` is recorded as failed (VKX_MarkKeyFailed); a key already
// recorded is skipped without a build (and counts as a failure for key 0).
inline VkResult VKX_CreatePipelineVariants(VkContext& ctx, const VkGraphicsPipelineCreateInfo& base,
                                           const VkPipelineKey* keys, uint32_t keyCount,
                                           VkFormatPipelines& out, const char* who)
{
    const VkPipelineRenderingCreateInfo* src =
        static_cast<const VkPipelineRenderingCreateInfo*>(base.pNext);
    if (!src || src->sType != VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO ||
        src->colorAttachmentCount != 1 || !base.pMultisampleState || !keys || keyCount == 0)
    {
        LOG_ERROR("%s: pipeline create info has no single-attachment rendering info first in pNext "
                  "(or no multisample state / no keys)", who);
        return VK_ERROR_INITIALIZATION_FAILED;
    }

    for (uint32_t i = 0; i < keyCount; ++i)
    {
        const VkPipelineKey& k = keys[i];
        if (out.Find(k) != VK_NULL_HANDLE)
            continue;   // duplicate key (SDR format equal to the scene format): nothing to add
        if (VKX_KeyFailed(out, k))
        {
            if (i == 0) return VK_ERROR_INITIALIZATION_FAILED;
            continue;   // failed before (logged then): not built again
        }

        VkPipelineRenderingCreateInfo rendering = *src;
        rendering.pColorAttachmentFormats = &k.color;
        rendering.depthAttachmentFormat   = k.depth;
        rendering.stencilAttachmentFormat = VK_FormatHasStencil(k.depth) ? k.depth : VK_FORMAT_UNDEFINED;

        VkPipelineMultisampleStateCreateInfo ms = *base.pMultisampleState;
        ms.rasterizationSamples = (VkSampleCountFlagBits)(k.samples ? k.samples : 1u);

        // A pass with a depth attachment requires a depth-stencil state. The
        // 2D subsystems leave it null (no depth); give them one that neither
        // tests nor writes, which is what they draw with today.
        VkPipelineDepthStencilStateCreateInfo noDepth{ VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
        noDepth.depthCompareOp = VK_COMPARE_OP_ALWAYS;

        VkGraphicsPipelineCreateInfo info = base;
        info.pNext = &rendering;
        info.pMultisampleState = &ms;
        if (k.depth != VK_FORMAT_UNDEFINED && !info.pDepthStencilState)
            info.pDepthStencilState = &noDepth;

        VkPipeline p = VK_NULL_HANDLE;
        const VkResult r = ctx.vkCreateGraphicsPipelines_(ctx.device, ctx.pipelineCache, 1, &info, nullptr, &p);
        if (r != VK_SUCCESS || p == VK_NULL_HANDLE)
        {
            LOG_ERROR("%s: vkCreateGraphicsPipelines failed for color format %d, depth %d, samples %u (VkResult=%d)",
                      who, (int)k.color, (int)k.depth, k.samples, (int)r);
            VKX_MarkKeyFailed(out, k, who);
            if (i == 0) return (r != VK_SUCCESS) ? r : VK_ERROR_INITIALIZATION_FAILED;
            continue;
        }
        if (!out.Add(k, p))
        {
            ctx.vkDestroyPipeline_(ctx.device, p, nullptr);
            LOG_ERROR("%s: pipeline variant table full (color format %d, depth %d, samples %u)",
                      who, (int)k.color, (int)k.depth, k.samples);
            VKX_MarkKeyFailed(out, k, who);
            if (i == 0) return VK_ERROR_INITIALIZATION_FAILED;
        }
    }
    return VK_SUCCESS;
}

// The two keys every screen-drawing subsystem prewarms:
// {VK_SdrFormat, UNDEFINED, 1} and {kVkHdrSceneFormat, UNDEFINED, 1}.
// Returns the number written (always 2).
inline uint32_t VKX_ScreenKeys(const VkContext& ctx, VkPipelineKey out[2])
{
    out[0] = VkPipelineKey{ VK_SdrFormat(ctx), VK_FORMAT_UNDEFINED, 1u };
    out[1] = VkPipelineKey{ kVkHdrSceneFormat, VK_FORMAT_UNDEFINED, 1u };
    return 2u;
}

// The keys a lazily filled subsystem prewarms: VKX_ScreenKeys (every pass
// the program opens today has one of those two formats; the platformer's own
// R8G8B8A8_UNORM targets, which needed a third key, were removed when it moved
// to linear light). Returns the number written (2).
inline uint32_t VKX_PrewarmKeys(const VkContext& ctx, VkPipelineKey out[2])
{
    return VKX_ScreenKeys(ctx, out);
}

// True when a pass is open (VK_ActivePipelineKey has a colour format). When
// none is, nothing may select or build a pipeline: logs one error naming `who`
// the first time per `logged` flag (the caller keeps it) and returns false;
// the caller skips its draw.
inline bool VKX_PassOpen(const VkContext& ctx, const char* who, bool& logged)
{
    if (VK_ActivePipelineKey(ctx).color != VK_FORMAT_UNDEFINED)
        return true;
    if (!logged)
    {
        LOG_ERROR("%s: draw recorded with no render pass open (no active pipeline key); "
                  "draw skipped (logged once)", who);
        logged = true;
    }
    return false;
}

// The pipeline for the open pass from `table`. On a miss calls
// build(&key, 1), which must add the variant for that key to `table` (normally
// through VKX_CreatePipelineVariants, which uses ctx.pipelineCache), and logs
// one info line "pipeline created mid-frame" with `who` and the key: every
// such line means the key is missing from the subsystem's prewarm set.
// VK_NULL_HANDLE (caller skips its draw) when no pass is open (VKX_PassOpen),
// when the key is recorded as failed (at once, no build, no log), or when the
// build leaves no variant for the key in `table` now (the key is then recorded
// and logged once). A build that reports failure but added this table's
// variant (a pair whose other member failed) counts as built.
template <class BuildFn>
inline VkPipeline VKX_PipelineForActivePass(VkContext& ctx, VkFormatPipelines& table, const char* who,
                                            bool& noPassLogged, BuildFn&& build)
{
    if (!VKX_PassOpen(ctx, who, noPassLogged))
        return VK_NULL_HANDLE;
    const VkPipelineKey key = VK_ActivePipelineKey(ctx);
    VkPipeline p = table.Find(key);
    if (p != VK_NULL_HANDLE)
        return p;
    if (VKX_KeyFailed(table, key))
        return VK_NULL_HANDLE;
    // The table decides, not the result: a pair's build fails when only its
    // other member failed, and this table's variant is then still there.
    (void)build(&key, 1u);
    p = table.Find(key);
    if (p == VK_NULL_HANDLE)
    {
        VKX_MarkKeyFailed(table, key, who);
        return VK_NULL_HANDLE;
    }
    LOG_INFO("%s: pipeline created mid-frame for color format %d, depth %d, samples %u "
             "(key not prewarmed)", who, (int)key.color, (int)key.depth, key.samples);
    return p;
}

// The variant for the pass being recorded (VK_ActivePipelineKey), or
// VK_NULL_HANDLE when there is none.
inline VkPipeline VKX_ForActivePass(const VkContext& ctx, const VkFormatPipelines& table)
{
    return table.Find(VK_ActivePipelineKey(ctx));
}

// VKX_ForActivePass for the tables built up front (no lazy build). When the
// open pass has no variant, logs one error naming `who` the first time per
// `missLogged` flag (the caller keeps it) and returns VK_NULL_HANDLE; the
// caller skips its draw.
inline VkPipeline VKX_ForActivePassLogged(const VkContext& ctx, const VkFormatPipelines& table,
                                          const char* who, bool& missLogged)
{
    const VkPipeline p = table.Find(VK_ActivePipelineKey(ctx));
    if (p == VK_NULL_HANDLE && !missLogged)
    {
        missLogged = true;
        LOG_ERROR("%s: no pipeline for color format %d; draws skipped (logged once)",
                  who, (int)VK_ActiveColorFormat(ctx));
    }
    return p;
}

// For a subsystem that binds two pipelines of the same key in one batch
// (points and lines, rect and tri): true when both are present; otherwise
// logs one error naming `who` the first time per `pairLogged` flag when one
// of the two is present (an incomplete pair; both missing is already logged
// per table) and returns false, and the caller skips the batch.
inline bool VKX_PairComplete(const VkContext& ctx, VkPipeline first, VkPipeline second,
                             const char* who, bool& pairLogged)
{
    if (first != VK_NULL_HANDLE && second != VK_NULL_HANDLE)
        return true;
    if ((first != VK_NULL_HANDLE || second != VK_NULL_HANDLE) && !pairLogged)
    {
        pairLogged = true;
        LOG_ERROR("%s: only one pipeline of the pair exists for color format %d; batches skipped "
                  "(logged once)", who, (int)VK_ActiveColorFormat(ctx));
    }
    return false;
}

// True when the table holds no pipeline (the old VkFormatPipelines::Empty).
inline bool VKX_Empty(const VkFormatPipelines& table)
{
    bool empty = true;
    table.ForEach([&empty](VkPipeline) { empty = false; });
    return empty;
}

// Hands every pipeline in the table to VK_DeferDestroy (never waits for the
// device), then empties the table and forgets its failed keys (a re-init may
// succeed). Safe on an empty table and on a context that has no device.
inline void VKX_DestroyAll(VkContext& ctx, VkFormatPipelines& table)
{
    if (ctx.device != VK_NULL_HANDLE)
        table.ForEach([&ctx](VkPipeline p) { VK_DeferDestroy(ctx, p); });
    table.Clear();
    VKX_ForgetFailedKeys(table);
}
