// SPDX-License-Identifier: MIT
#pragma once

#ifndef UI_RENDERER_VK_H
#define UI_RENDERER_VK_H

// ASCII-only comments.

// -----------------------------------------------------------------------------
// UIRendererVK
//
// Vulkan backend for the UI draw list. Parallels UIRendererGL in structure and
// VulkanFontBackend in shape:
//   - One colored-triangle pipeline, one descriptor set layout
//   - Per-frame projection UBO, host-visible, persistently mapped
//   - Host-visible vertex buffer, persistently mapped, grown on demand
//   - Dynamic viewport/scissor
//   - Dynamic rendering
//
// IMPORTANT: the host must call SetFrameContext() once per
// frame after VK_BeginFrame so this backend has the current command buffer
// and swapchain image. Without that, Render() is a no-op.
//
// This backend opens the render pass and tells winfont's VK backend to use
// "external pass" mode for any text calls it receives, so text lands inside
// the same pass without nested vkCmdBeginRendering calls.
// -----------------------------------------------------------------------------

#include <vector>
#include <cstdint>

#include "vk_core.h"
#include "vk_frame_alloc.h"
#include "vk_pipeline_variants.h"
#include "MathUtils.h"
#include "ui_draw.h"
#include "ui_draw_order.h"
#include "winfont.h"
#include "winfont_textbox.h"   // GameFontSlot, GameTextStyles, TextStyle, UIFontSet

struct UIFontSet;
struct GameTextStyles;

struct UIRendererVKCreateInfo
{
    bool flipViewportY = true;

    uint32_t initialVertexCapacity = 8192;
};

class UIRendererVK
{
public:
    UIRendererVK() = default;
    ~UIRendererVK();

    UIRendererVK(const UIRendererVK&) = delete;
    UIRendererVK& operator=(const UIRendererVK&) = delete;

    bool Init(VkContext& ctx, const UIRendererVKCreateInfo* ci = nullptr);
    void Shutdown(VkContext& ctx);

    bool IsInitialized() const { return initialized_; }

    void SetScreenSize(int w, int h);
    int  GetScreenWidth()  const { return screenW_; }
    int  GetScreenHeight() const { return screenH_; }
    void SetFramebufferScale(float sx, float sy);

    // Smooth edges on circles, rounded rectangles and slanted lines, and straight
    // borders and thin lines of whole screen pixels at any framebuffer scale
    // (core/ui_shapes.h). Off by default: shapes are then drawn exactly as before
    // this existed. Turn it on once after Init.
    void SetSmoothShapes(bool enabled) { smoothShapes_ = enabled; }
    bool SmoothShapes() const { return smoothShapes_; }

    // Called by the host once per frame, before the first Render.
    void SetFrameContext(VkContext& ctx, VkCommandBuffer cmd,
        uint32_t imageIndex, uint32_t frameIndex);

    void Render(
        const UIDrawList& drawList,
        UIFontSet& fonts,
        const GameTextStyles& textStyles,
        const aae::math::mat4& mvp);

private:
    struct PrimitiveVertex
    {
        float x, y;
        float r, g, b, a;
    };

    // -------------------------------------------------------------------------
    // Sprite vertex + push constants for the textured-quad pipeline.
    // -------------------------------------------------------------------------
    struct SpriteVertex
    {
        float x, y;
        float u, v;
    };

    struct VkSpritePushConstants
    {
        float tintR, tintG, tintB, tintA;
        float brightness;
    };
    static_assert(sizeof(VkSpritePushConstants) == 20,
                  "ui_sprite_vk push constants are 20 bytes");

    // -------------------------------------------------------------------------
    // Primitive (colored-triangle) pipeline state.
    // -------------------------------------------------------------------------
    VkDescriptorSetLayout setLayout_  = VK_NULL_HANDLE;
    VkPipelineLayout      pipeLayout_ = VK_NULL_HANDLE;
    // One pipeline per pass format (SDR sRGB, HDR float scene): the UI is
    // drawn in the screen pass, whose format changes with HDR output.
    VkFormatPipelines     pipelines_;
    VkDescriptorPool      descPool_   = VK_NULL_HANDLE;
    VkDescriptorSet       descSets_[VkContext::kFramesInFlight]{};

    // vk_core CpuToGpu buffers, persistently mapped through .mapped.
    VkBufferRes    ubo_[VkContext::kFramesInFlight]{};

    // Per-frame vertex buffers. Replaces a previous single-buffer design
    // that hit a CPU/GPU data race: with kFramesInFlight=2, frame N writes
    // verts at offset 0 of the shared VBO while the GPU is still reading
    // frame N-1's content from the same memory. The submit then comes back
    // VK_ERROR_DEVICE_LOST. One VBO per frame slot makes each frame's
    // writes touch memory the GPU isn't currently reading -- VK_BeginFrame
    // already waited on ctx.inFlight[fi] before the host got here, so
    // the buffer at vbo_[fi] is safe to overwrite. When a slot's VBO grows,
    // the old buffer may already be referenced by vkCmdBindVertexBuffers
    // calls earlier in the same cmd buffer, so the new one is created with
    // VK_CreateBuffer into the same VkBufferRes and vk_core defers the old
    // one (freed after this slot's fence at its next VK_BeginFrame).
    VkBufferRes    vbo_[VkContext::kFramesInFlight]{};
    uint32_t       vboCapVerts_[VkContext::kFramesInFlight]{};
    size_t         vboByteTail_[VkContext::kFramesInFlight]{};

    // -------------------------------------------------------------------------
    // Sprite pipeline -- parallel set to the primitive pipeline above.
    // Adjacent compatible SpriteRects share one draw and descriptor set.
    // Sets come from vk_core's VkDescriptorRing: per frame slot a chain of
    // pools that BeginFrame (called from SetFrameContext, after VK_BeginFrame's
    // fence wait) resets, never destroys, and that grows by adding a pool
    // when one is full. It replaced per-slot pools that were destroyed and
    // recreated every frame and grown by doubling with the old pool retired
    // (vk_core LESSONS.md item 7: never destroy a pool inside a frame).
    // -------------------------------------------------------------------------
    VkDescriptorSetLayout spriteSetLayout_  = VK_NULL_HANDLE;
    VkPipelineLayout      spritePipeLayout_ = VK_NULL_HANDLE;
    VkFormatPipelines     spritePipelines_;

    VkDescriptorRing spriteDescRing_;
    bool             spriteDescRingInited_   = false;
    // One error line per frame when the ring cannot hand out a set.
    bool             spriteAllocFailLogged_  = false;

    // Per-frame sprite VBOs. Same race-safety pattern as the primitive vbo_:
    // one buffer per frame slot so the CPU's writes never alias the GPU's reads
    // from the previous frame's submission. Growth defers the old buffer
    // through vk_core exactly as for vbo_.
    VkBufferRes    spriteVbo_[VkContext::kFramesInFlight]{};
    uint32_t       spriteVboCapVerts_[VkContext::kFramesInFlight]{};
    size_t         spriteVboByteTail_[VkContext::kFramesInFlight]{};

    // Initial VBO capacity in vertices, captured at Init().
    uint32_t initialVBOCap_ = 8192;

    VkContext*      ctx_            = nullptr;
    VkCommandBuffer cmd_            = VK_NULL_HANDLE;
    uint32_t        imageIndex_     = 0;
    uint32_t        frameIndex_     = 0;
    bool            frameCtxValid_  = false;

    bool initialized_    = false;
    bool flipViewportY_  = true;
    int  screenW_        = 0;
    int  screenH_        = 0;

    // Framebuffer scale (see SetFramebufferScale). 1.0 in the RT
    // pass; window/canvas in the native-resolution UI pass. Applied to the
    // viewport (BeginRenderPass) and scissor (ApplyScissorForClip).
    bool smoothShapes_ = false;
    float PixelSize() const { return 2.0f / (fbScaleX_ + fbScaleY_); }   // a screen pixel in UI units
    float fbScaleX_      = 1.0f;
    float fbScaleY_      = 1.0f;

    std::vector<PrimitiveVertex> primitiveVerts_;
    std::vector<UIClipRect>      clipStack_;
    UIDrawOrder                  order_;      // sorted walk of the draw list, rebuilt per Render

    bool CreateDescriptorResources(VkContext& ctx);
    bool CreatePipeline(VkContext& ctx, const UIRendererVKCreateInfo& ci);
    bool EnsureVBOCapacity(VkContext& ctx, uint32_t frameIndex, uint32_t vertCount);
    void UpdateProjectionUBO(uint32_t frameIndex, const aae::math::mat4& mvp);

    // Sprite pipeline helpers.
    bool CreateSpriteDescriptorResources(VkContext& ctx);
    bool CreateSpritePipeline(VkContext& ctx, const UIRendererVKCreateInfo& ci);
    bool EnsureSpriteVBOCapacity(VkContext& ctx, uint32_t frameIndex, uint32_t vertCount);
    VkDescriptorSet AllocateSpriteDescriptorSet(VkContext& ctx, uint32_t frameIndex,
                                                const VkTexture& tex);
    void DrawSpriteRect(const UIDrawList& list, size_t start, size_t count);
    void DestroySpriteResources(VkContext& ctx);

    void BeginRenderPass();
    void EndRenderPass();
    void ApplyScissorForClip();
    void DisableScissor();

    void FlushPrimitives();
    void AddFilledRect(const Rect2D& rect, const Vec4& color);
    void AddFilledRectGradient(const Rect2D& rect, const Vec4& top, const Vec4& bottom);
    void AddFilledRoundRect(const Rect2D& rect, const Vec4& top, const Vec4& bottom, float radius);
    void AddRoundRectBorder(const Rect2D& rect, const Vec4& color, float thickness, float radius);
    void AddBorderRect(const Rect2D& rect, const Vec4& color, float thickness);
    void AddLineRect(const Vec2& p0, const Vec2& p1, const Vec4& color, float thickness);
    void AddFilledCircle(const Vec2& center, float radius, const Vec4& color, int segments);
    void AddCircleBorder(const Vec2& center, float radius, const Vec4& color, float thickness, int segments);

    void ResetClipState();
    void PushClipRect(const UIClipRect& clip);
    void PopClipRect();

    static int PickCircleSegments(float radius, int requested);

    static GameFontSlot MapTextRoleToFontSlot(UITextRole role);
    static TextStyle MapTextCommandToStyle(const UIDrawTextCommand& cmd, const GameTextStyles& styles);
};

#endif // UI_RENDERER_VK_H
