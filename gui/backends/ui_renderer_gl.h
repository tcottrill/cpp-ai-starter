// SPDX-License-Identifier: MIT
#pragma once

#ifndef UI_RENDERER_GL_H
#define UI_RENDERER_GL_H

// -----------------------------------------------------------------------------
// UIRendererGL
// OpenGL 4.5 (core profile shaders) backend for the UI draw list. A host program
// either calls it directly or wraps it in its own facade that owns one
// of these internally.
//
// Uses DSA everywhere (glCreateBuffers, glNamedBufferStorage,
// glVertexArrayAttribFormat) and a persistent-mapped, growable VBO. Text
// commands are routed through winfont, whichever backend that currently
// has installed.
// -----------------------------------------------------------------------------

#include <vector>
#include <cstdint>

#include "gui_gl_loader.h"
#include "MathUtils.h"
#include "ui_draw.h"
#include "ui_draw_order.h"
#include "winfont.h"
#include "winfont_textbox.h"   // GameFontSlot, GameTextStyles, TextStyle, UIFontSet

class UIRendererGL
{
public:
    UIRendererGL();
    ~UIRendererGL();

    UIRendererGL(const UIRendererGL&) = delete;
    UIRendererGL& operator=(const UIRendererGL&) = delete;

    bool Init();
    void Shutdown();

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

    void Render(
        const UIDrawList& drawList,
        UIFontSet& fonts,
        const GameTextStyles& textStyles,
        const aae::math::mat4& mvp);

private:
    struct PrimitiveVertex
    {
        float x = 0.0f;
        float y = 0.0f;
        float r = 1.0f;
        float g = 1.0f;
        float b = 1.0f;
        float a = 1.0f;
    };

    struct SpriteVertex
    {
        float x, y;
        float u, v;
    };

    GLuint program_ = 0;
    GLuint vao_     = 0;

    // Persistent-mapped VBO, grows on demand. Parallels UIRendererVK and
    // GLFontBackend.
    //
    // IMPORTANT: because glDrawArrays is asynchronous and the VBO memory
    // is the SAME pointer between flushes within a frame, we must NOT
    // overwrite bytes that a previous in-flight draw is still reading
    // from. Instead we append: each flush copies its verts to byteTail_
    // and issues a draw against that offset. byteTail_ resets to 0 at
    // the top of Render() (i.e. once per frame).
    GLuint   vbo_         = 0;
    void*    mapped_      = nullptr;
    uint32_t vboCapVerts_ = 0;
    size_t   byteTail_    = 0;   // current append offset within mapped_

    // Coherent mapping does not wait for GPU reads. Protect reuse on the
    // next Render, including callers that render more than once per frame.
    GLsync uploadFence_ = nullptr;
    bool WaitForUploads();

    GLint uMVP_ = -1;

    // Sprite pipeline: textured quad with per-call tint and brightness.
    // Uses a separate VBO (different vertex format from PrimitiveVertex)
    // with the same persistent-mapped append discipline. spriteByteTail_
    // resets to 0 at the top of Render(), same as byteTail_.
    GLuint   spriteProgram_     = 0;
    GLuint   spriteVao_         = 0;
    GLuint   spriteVbo_         = 0;
    void*    spriteMapped_      = nullptr;
    uint32_t spriteVboCapVerts_ = 0;
    size_t   spriteByteTail_    = 0;

    GLint uSpriteMVP_        = -1;
    GLint uSpriteTex_        = -1;
    GLint uSpriteTint_       = -1;
    GLint uSpriteBrightness_ = -1;

    bool initialized_ = false;
    int  screenW_     = 0;
    int  screenH_     = 0;

    // Framebuffer scale (see SetFramebufferScale). The GL backend
    // inherits the host's window glViewport, so only glScissor needs
    // scaling. 1.0 in the RT pass; window/canvas in the native-res UI pass.
    bool smoothShapes_ = false;
    float PixelSize() const { return 2.0f / (fbScaleX_ + fbScaleY_); }   // a screen pixel in UI units
    float fbScaleX_   = 1.0f;
    float fbScaleY_   = 1.0f;

    std::vector<PrimitiveVertex> primitiveVerts_;
    std::vector<UIClipRect>      clipStack_;
    UIDrawOrder                  order_;      // sorted walk of the draw list, rebuilt per Render

    bool CreatePipeline();
    void DestroyPipeline();
    bool EnsureVBOCapacity(uint32_t vertCount);

    bool CreateSpritePipeline();
    void DestroySpritePipeline();
    bool EnsureSpriteVBOCapacity(uint32_t vertCount);
    void DrawSpriteRect(const UIDrawList& list, size_t start, size_t count, const aae::math::mat4& mvp);

    void ResetClipState();
    void PushClipRect(const UIClipRect& clip);
    void PopClipRect();
    void ApplyCurrentClip();

    void FlushPrimitives(const aae::math::mat4& mvp);
    void AddFilledRect(const Rect2D& rect, const Vec4& color);
    void AddFilledRectGradient(const Rect2D& rect, const Vec4& top, const Vec4& bottom);
    void AddFilledRoundRect(const Rect2D& rect, const Vec4& top, const Vec4& bottom, float radius);
    void AddRoundRectBorder(const Rect2D& rect, const Vec4& color, float thickness, float radius);
    void AddBorderRect(const Rect2D& rect, const Vec4& color, float thickness);
    void AddLineRect(const Vec2& p0, const Vec2& p1, const Vec4& color, float thickness);
    void AddFilledCircle(const Vec2& center, float radius, const Vec4& color, int segments);
    void AddCircleBorder(const Vec2& center, float radius, const Vec4& color, float thickness, int segments);

    static int PickCircleSegments(float radius, int requested);

    static GameFontSlot MapTextRoleToFontSlot(UITextRole role);
    static TextStyle MapTextCommandToStyle(const UIDrawTextCommand& cmd, const GameTextStyles& styles);
};

#endif // UI_RENDERER_GL_H
