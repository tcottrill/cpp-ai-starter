// SPDX-License-Identifier: MIT
// winfont_backend_gl.h
// OpenGL 4.5 (compatibility profile) implementation of winfont::IFontBackend.
//
// Replaces the previous header-only file. The class declaration lives here;
// the implementation is in winfont_backend_gl.cpp.
//
// Architecture parallels VulkanFontBackend:
//   - One shader program compiled at Init() from inline vert + the shared
//     winfont_common.glsl body (read from disk) concatenated into the frag.
//   - DSA-created VAO + persistent-mapped, host-visible VBO that grows on
//     demand. One memcpy + one glDrawArrays per DrawGeometry.
//   - GL_FRAMEBUFFER_SRGB must be enabled by the engine (already is). Text
//     coverage stays linear; the shared shader applies the same pow(1/2.2)
//     perceptual bias as the VK path.
//
// Hot-swap safety:
//   Shutdown() destroys every GL object explicitly. The instance can be
//   re-Init-ed against a fresh GL context. Teardown is idempotent.

#pragma once

#include "gui_gl_loader.h"
#include "winfont.h"

#include <string>

namespace winfont
{

struct GLFontBackendCreateInfo
{
    // Path to the shared shader body read at Init() time and concatenated
    // into the inline fragment shader source. The VK backend pulls this
    // same file in via its #include; editing it changes both backends.
    const char* commonShaderPath = "shaders/winfont_common.glsl";

    // Initial vertex buffer capacity, in FontVertex units. Grown as needed.
    uint32_t initialVertexCapacity = 4096;
};

class GLFontBackend : public IFontBackend
{
public:
    GLFontBackend() = default;
    ~GLFontBackend() override;

    GLFontBackend(const GLFontBackend&) = delete;
    GLFontBackend& operator=(const GLFontBackend&) = delete;

    // Creates the shader program, VAO, and initial VBO. Must be called
    // with a current GL context.
    bool Init(const GLFontBackendCreateInfo* ci = nullptr);

    // Destroys every GL object. Safe to call if Init was never run.
    void Shutdown();

    // -------------------------------------------------------------------------
    // Frame boundary hook.
    //
    // Resets the append-only VBO tail. The engine must call this once per
    // frame (via winfont::OnFrameBegin) so the VBO stops growing without
    // bound across frames. It's safe here because by the time the app
    // starts a new frame, SwapBuffers has happened and the GPU is done
    // reading anything from last frame.
    // -------------------------------------------------------------------------
    void OnFrameBegin() { m_byteTail = 0; }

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
    bool CreatePipeline(const GLFontBackendCreateInfo& ci);
    bool EnsureVBOCapacity(uint32_t vertCount);
    void DestroyPipeline();

    // Shader / VAO.
    GLuint m_prog = 0;
    GLuint m_vao  = 0;

    // Persistent-mapped VBO, grown on demand. Appended per draw within a
    // BeginPass..EndPass block, reset to 0 at the next BeginPass.
    //
    // The reason for append-only: glDrawArrays is asynchronous. Two
    // back-to-back DrawGeometry calls into the SAME VBO at offset 0
    // would have the second memcpy overwrite the first's bytes before
    // the GPU got a chance to read them, corrupting the first draw.
    // We instead write each batch at m_byteTail and advance, growing
    // the buffer when needed. The winfont core can't tell the
    // difference -- same IFontBackend contract -- but multi-draw
    // scenes (shadows + main, outline's 8 offsets + main) come out
    // correctly now.
    GLuint   m_vbo         = 0;
    void*    m_mapped      = nullptr;
    uint32_t m_vboCapVerts = 0;
    size_t   m_byteTail    = 0;

    // Uniform locations.
    GLint m_uMVP = -1;
    GLint m_uTex = -1;

    // Per-pass state.
    GLuint  m_currentAtlas = 0;
    bool    m_passOpen     = false;

    // Framebuffer scale (see IFontBackend::SetFramebufferScale). The GL backend
    // inherits the caller's glViewport (the compositor sets it to the full
    // window), so only the scissor needs scaling; the core hands us canvas-px
    // clip rects. 1.0 in the RT pass; window/canvas in the native-res UI pass.
    float m_fbScaleX = 1.0f;
    float m_fbScaleY = 1.0f;

    // Saved caller GL state (restored in EndPass). We manage viewport only
    // if something indicates it's needed; for font rendering we leave the
    // caller's viewport as-is.
    bool m_scissorWasEnabled = false;
    GLint m_prevScissorBox[4]{};
};

// Mirrors UseGL() from the old header-only backend. Creates a GLFontBackend,
// Init()s it, installs it as the default, and returns the raw pointer.
GLFontBackend* UseGL(const GLFontBackendCreateInfo* ci = nullptr);

} // namespace winfont
