// SPDX-License-Identifier: MIT
// winfont_backend_vk.h
// Vulkan implementation of winfont::IFontBackend.
//
// Architecture:
//   - One pipeline, one descriptor set layout, kFramesInFlight descriptor sets.
//   - Per-frame projection UBO, host-visible, persistently mapped.
//   - Host-visible vertex buffer, persistently mapped, grown on demand.
//   - Dynamic viewport/scissor (set per pass).
//   - Dynamic rendering (no render pass / framebuffer object).
//
// The host must call SetFrameContext(ctx, cmd, imageIndex, frameIndex)
// once per frame AFTER VK_BeginFrame() and BEFORE any winfont draw calls.
// Not doing so will log an error and drop every draw until it's set.
//
// Hot-swap safety:
//   Shutdown(ctx) releases every GPU resource explicitly (through vk_core's
//   deferred destroy where a submitted frame could still use it, so it
//   never waits for the device). After that the
//   backend is reusable via a fresh Init(ctx). All member handles are
//   nulled, all cached atlas ids are invalidated. The same instance may
//   be Init/Shutdown repeatedly.

#pragma once

#include "vk_core.h"
#include "winfont.h"

#include <unordered_map>
#include <vector>
#include <cstdint>
#include <string>

namespace winfont
{

// -----------------------------------------------------------------------------
// VulkanFontBackendCreateInfo
// Mirrors the bitmap-font renderer's create info. The shaders are compiled in.
// -----------------------------------------------------------------------------
struct VulkanFontBackendCreateInfo
{
    // Flip the viewport Y so the winfont core's y-down ortho produces the
    // expected image orientation on a Vulkan framebuffer.
    bool flipViewportY = true;

    // Initial vertex buffer capacity, in FontVertex units. Grows as needed.
    uint32_t initialVertexCapacity = 4096;
};

// -----------------------------------------------------------------------------
// VulkanFontBackend
//
// Implements the IFontBackend contract. The Font core calls:
//   CreateAtlas / DestroyAtlas   -- atlas lifecycle
//   BindAtlas                     -- (no-op here; BeginPass re-binds)
//   BeginPass -> DrawGeometry* -> EndPass     -- one pass per Font::Begin/End
//   SetScissor / DisableScissor   -- mid-pass dynamic state
//
// The Vulkan-specific host plumbing goes through SetFrameContext().
// -----------------------------------------------------------------------------
class VulkanFontBackend : public IFontBackend
{
public:
    VulkanFontBackend() = default;
    ~VulkanFontBackend() override;

    VulkanFontBackend(const VulkanFontBackend&) = delete;
    VulkanFontBackend& operator=(const VulkanFontBackend&) = delete;

    // -------------------------------------------------------------------------
    // Lifecycle
    // -------------------------------------------------------------------------

    // One-time setup. Creates descriptor layout, pipeline, UBO, initial VBO.
    // Must be called after VK_Init(ctx) and a successful swapchain.
    bool Init(VkContext& ctx, const VulkanFontBackendCreateInfo* ci = nullptr);

    // Tears down every GPU resource. Safe to call if Init was never run.
    // After this returns, the instance can be Init-ed again (hot-swap).
    void Shutdown(VkContext& ctx);

    // Called from emu_update() once per frame, AFTER VK_BeginFrame() succeeds
    // and BEFORE any winfont::g_font draws. Carries the per-frame command
    // buffer and image index that DrawGeometry will record into.
    void SetFrameContext(VkContext& ctx, VkCommandBuffer cmd,
        uint32_t imageIndex, uint32_t frameIndex);

    // Called per-frame to tell the backend what framebuffer the upcoming
    // draws will rasterize into. Used to size the viewport and scissor in
    // BeginPass. The host calls it once per frame with the CANVAS size in UI
    // pixels (the size the projection is built for), not the real target size:
    // the viewport and scissor are this size times SetFramebufferScale.
    void SetScreenSize(int w, int h);

    // -------------------------------------------------------------------------
    // External pass mode (DEPRECATED -- now a no-op)
    //
    // Historically this toggled whether BeginPass opened its own render pass
    // or assumed an outer caller had one open. The whole frame now uses a
    // single host-owned render pass (opened by VK_BeginFrame, closed by
    // VK_EndFrame) and no subsystem opens its own pass. These setters are
    // kept as no-ops so existing callers compile; they can be removed from
    // call sites at leisure.
    // -------------------------------------------------------------------------
    void SetExternalPass(bool) {}
    bool GetExternalPass() const { return true; }

    // -------------------------------------------------------------------------
    // IFontBackend contract
    // -------------------------------------------------------------------------

    AtlasId CreateAtlas(const uint8_t* pixels, int width, int height) override;
    void    DestroyAtlas(AtlasId atlas) override;
    void    BindAtlas(AtlasId atlas) override;

    void BeginPass(const Mat4& mvp, AtlasId atlas) override;
    void DrawGeometry(const FontVertex* vertices, size_t count) override;
    void EndPass() override;

    void SetScissor(int x, int y, int w, int h) override;
    void DisableScissor() override;
    void SetFramebufferScale(float sx, float sy) override;

private:
    // -------------------------------------------------------------------------
    // Internal state
    // -------------------------------------------------------------------------

    // One VkTexture-like bundle per atlas. AtlasId is a plain uint64_t that
    // keys into this map; lifetime matches the Font that owns the atlas.
    //
    // Each atlas owns its own descriptor sets (one per frame in flight). This
    // is the correct Vulkan idiom for "many small textures with shared
    // pipeline layout": allocate the sets at atlas creation time, write them
    // once, and bind the right one per draw. We never have to update a
    // descriptor set after creation, which sidesteps the entire class of
    // "modifying a descriptor that is in use by a pending command buffer"
    // races that bit the bitmap-font renderer.
    struct AtlasEntry
    {
        // R8_UNORM image, its allocation and its view (vk_core VK_CreateImage);
        // released with VK_DestroyImage, deferred like the sampler.
        VkImageRes     img{};
        VkSampler      sampler = VK_NULL_HANDLE;
        uint32_t       width   = 0;
        uint32_t       height  = 0;

        // One descriptor set per frame-in-flight. Allocated and written
        // once at CreateAtlas() time, never mutated after.
        VkDescriptorSet descSets[VkContext::kFramesInFlight]{};
    };

    // Descriptor resources. set=0 with binding=0 (UBO) + binding=1 (combined
    // image sampler). The pool is sized to allow N atlases * kFramesInFlight
    // descriptor sets; if we exceed that we will need to recreate the pool.
    VkDescriptorSetLayout m_setLayout  = VK_NULL_HANDLE;
    VkPipelineLayout      m_pipeLayout = VK_NULL_HANDLE;
    VkDescriptorPool      m_descPool   = VK_NULL_HANDLE;

    // Sets of destroyed atlases. They go to a later atlas once every frame that
    // could still use them has finished: kFramesInFlight frame contexts later.
    struct RetiredSets
    {
        VkDescriptorSet sets[VkContext::kFramesInFlight]{};
        uint64_t        frame = 0;
    };
    std::vector<RetiredSets> m_retiredSets;
    uint64_t                 m_frameCount = 0;

    // Pipeline variants keyed on the open pass (VK_ActivePipelineKey): text
    // draws in the sRGB scene-RT pass (HUD text), the swapchain
    // and the HDR scene image. Init prewarms the two screen keys; any
    // other is built at first use (one "pipeline created mid-frame" info
    // line). Destroyed only at Shutdown.
    VkFormatPipelines m_pipelines;
    bool              m_noPassLogged = false;

    // Per-frame projection UBO. Each atlas's descSets[fi] points at m_ubo[fi]
    // for binding 0 (this is the same across all atlases).
    // vk_core CpuToGpu buffer, persistently mapped through .mapped.
    VkBufferRes    m_ubo[VkContext::kFramesInFlight]{};

    // Host-visible vertex buffers, ONE PER FRAME-IN-FLIGHT.
    //
    // The previous design used a single shared m_vbo with an append-only
    // tail reset at frame start. That was a data race: while the CPU was
    // resetting the tail and writing frame N's verts at offset 0, the GPU
    // was still reading frame N-1's verts from the same memory. Switching
    // to one VBO per frame-in-flight makes each frame's writes hit memory
    // the GPU isn't currently reading -- vk_core's VK_BeginFrame waits on
    // slot fi's fence, which guarantees frame fi's previous use is done.
    //
    // When a VBO grows mid-frame (capacity exceeded), the old buffer cannot
    // be destroyed immediately -- earlier vkCmdBindVertexBuffers in the same
    // cmd buffer reference its handle. Growth creates the new buffer with
    // VK_CreateBuffer into the same VkBufferRes, which hands the old one to
    // vk_core's deferred destroy (freed after this slot's fence at its next
    // VK_BeginFrame, when the GPU has finished with it).
    VkBufferRes    m_vbo[VkContext::kFramesInFlight]{};
    uint32_t       m_vboCapVerts[VkContext::kFramesInFlight]{};
    size_t         m_vboByteTail[VkContext::kFramesInFlight]{};

    // Atlas table. AtlasId returned to the core is just a monotonically
    // increasing handle; the core stores it opaquely.
    std::unordered_map<AtlasId, AtlasEntry> m_atlases;
    AtlasId m_nextAtlasId = 1;

    // Currently bound atlas for this pass (just for tracking; binding
    // happens via the atlas's descriptor set in BeginPass).
    AtlasId m_currentAtlas = 0;

    // Per-frame context (set by SetFrameContext).
    VkContext*      m_ctx        = nullptr;
    VkCommandBuffer m_cmd        = VK_NULL_HANDLE;
    uint32_t        m_imageIndex = 0;
    uint32_t        m_frameIndex = 0;
    bool            m_frameCtxValid = false;

    // Canvas size in UI pixels, set by SetScreenSize each frame. Read by
    // BeginPass to size the viewport/scissor (times the framebuffer scale).
    // Falls back to swapchainExtent if unset, which is only right when the
    // canvas is the swapchain at scale 1.
    int m_screenW = 0;
    int m_screenH = 0;

    // Framebuffer scale (see IFontBackend::SetFramebufferScale). 1.0 = draw the
    // canvas 1:1 into its framebuffer (the scene-RT pass). >1 = the canvas is
    // being rasterized straight onto a larger framebuffer (the native-res UI
    // pass); viewport and scissor are multiplied by this so canvas coords land
    // on the real window pixels.
    float m_fbScaleX = 1.0f;
    float m_fbScaleY = 1.0f;

    // Pass state.
    bool m_passOpen = false;

    // Config.
    bool m_flipViewportY = true;

    // Initial VBO capacity (in vertices), captured at Init() time so that
    // EnsureVBOCapacity has a sensible starting size when growing for the
    // first time on a frame slot that's never been used.
    uint32_t m_initialVBOCap = 4096;

    // -------------------------------------------------------------------------
    // Internal helpers
    // -------------------------------------------------------------------------
    bool CreateDescriptorResources(VkContext& ctx);
    VkResult BuildPipelines(VkContext& ctx, const VkPipelineKey* keys, uint32_t keyCount);
    VkPipeline GetOrCreatePipeline(VkContext& ctx);
    bool EnsureVBOCapacity(VkContext& ctx, uint32_t frameIndex, uint32_t vertCount);
    void UpdateProjectionUBO(uint32_t frameIndex, const Mat4& mvp);

    // Allocates and writes the kFramesInFlight descriptor sets owned by an
    // atlas. Called from CreateAtlas. Sets a.descSets[i] for each i.
    bool AllocateAndWriteAtlasDescriptors(VkContext& ctx, AtlasEntry& a);
};

// -----------------------------------------------------------------------------
// UseVK
// Convenience mirror of UseGL(). Creates a VulkanFontBackend, Init()s it
// against the host's VkContext, installs it as the default backend, and
// returns the raw pointer so the caller can keep SetFrameContext()'ing it.
//
// The returned pointer is owned by the winfont default-backend slot and is
// destroyed when another SetDefaultBackend() call replaces it.
//
// NOTE: You must call backend->SetFrameContext(...) once per frame after
// VK_BeginFrame. UseVK() cannot do that for you -- it doesn't know about
// your frame loop.
// -----------------------------------------------------------------------------
VulkanFontBackend* UseVK(VkContext& ctx,
    const VulkanFontBackendCreateInfo* ci = nullptr);

} // namespace winfont
