// SPDX-License-Identifier: MIT
#include "ui_renderer_gl.h"
#include "ui_shapes.h"
#include "ui_draw_batch.h"
#include "ui_draw_gpu_stats.h"

#include <algorithm>
#include <cstddef>
#include <cmath>
#include <cstring>

#include "sys_log.h"

// -----------------------------------------------------------------------------
// File-static shader helpers (compile and link with log output), so this
// file stands alone.
// -----------------------------------------------------------------------------
static GLuint CompileShader(GLenum type, const char* src, const char* label = nullptr)
{
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &src, nullptr);
    glCompileShader(shader);

    GLint success = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &success);

    if (!success) {
        char log[512];
        glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
        LOG_ERROR("CompileShader FAILED (%s):\n%s", label ? label : "unnamed", log);
    }
    else {
        LOG_INFO("CompileShader OK (%s)", label ? label : "unnamed");
    }

    return shader;
}

static GLuint LinkShaderProgram(GLuint vertexShader, GLuint fragmentShader)
{
    GLuint program = glCreateProgram();
    glAttachShader(program, vertexShader);
    glAttachShader(program, fragmentShader);
    glLinkProgram(program);

    GLint success = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &success);

    if (!success) {
        char log[512];
        glGetProgramInfoLog(program, sizeof(log), nullptr, log);
        LOG_ERROR("LinkShaderProgram FAILED:\n%s", log);
    }
    else {
        LOG_INFO("LinkShaderProgram OK");
    }

    glDeleteShader(vertexShader);
    glDeleteShader(fragmentShader);

    return program;
}

// =============================================================================
// Shaders
// =============================================================================

static const char* s_uiVertSrc = R"GLSL(
#version 450 core

layout(location = 0) in vec2 aPos;
layout(location = 1) in vec4 aColor;

uniform mat4 uMVP;

out vec4 vColor;

void main()
{
    vColor = aColor;
    gl_Position = uMVP * vec4(aPos, 0.0, 1.0);
}
)GLSL";

static const char* s_uiFragSrc = R"GLSL(
#version 450 core

in vec4 vColor;
out vec4 outColor;

void main()
{
    outColor = vColor;
}
)GLSL";

// Sprite pipeline shaders: textured quad with per-call tint + brightness.
// uTint multiplies per-channel; uBrightness scales RGB only so bitmap
// alpha edges survive at values other than 1.0.
static const char* kSpriteVS =
    "#version 450 core\n"
    "layout(location=0) in vec2 aPos;\n"
    "layout(location=1) in vec2 aUV;\n"
    "uniform mat4 uMVP;\n"
    "out vec2 vUV;\n"
    "void main() {\n"
    "    vUV = aUV;\n"
    "    gl_Position = uMVP * vec4(aPos, 0.0, 1.0);\n"
    "}\n";

static const char* kSpriteFS =
    "#version 450 core\n"
    "in vec2 vUV;\n"
    "uniform sampler2D uTex;\n"
    "uniform vec4 uTint;\n"
    "uniform float uBrightness;\n"
    "out vec4 outColor;\n"
    "void main() {\n"
    "    vec4 tex = texture(uTex, vUV);\n"
    "    outColor = vec4(tex.rgb * uBrightness * uTint.rgb, tex.a * uTint.a);\n"
    "}\n";

// =============================================================================
// Lifecycle
// =============================================================================

UIRendererGL::UIRendererGL() = default;

UIRendererGL::~UIRendererGL()
{
    Shutdown();
}

bool UIRendererGL::Init()
{
    Shutdown();

    if (!CreatePipeline())
        return false;

    if (!EnsureVBOCapacity(4096))
    {
        DestroyPipeline();
        return false;
    }

    if (!CreateSpritePipeline())
    {
        DestroyPipeline();
        return false;
    }

    initialized_ = true;
    LOG_INFO("UIRendererGL::Init: success");
    return true;
}

void UIRendererGL::Shutdown()
{
    if (!WaitForUploads() && uploadFence_)
    {
        glFinish();
        glDeleteSync(uploadFence_);
        uploadFence_ = nullptr;
    }
    DestroySpritePipeline();
    DestroyPipeline();
    initialized_ = false;
    primitiveVerts_.clear();
    clipStack_.clear();
}

bool UIRendererGL::WaitForUploads()
{
    if (!uploadFence_) return true;
    for (int attempt = 0; attempt < 5; ++attempt)
    {
        const GLenum status = glClientWaitSync(uploadFence_, GL_SYNC_FLUSH_COMMANDS_BIT,
            1000000000ULL);
        if (status == GL_ALREADY_SIGNALED || status == GL_CONDITION_SATISFIED)
        {
            glDeleteSync(uploadFence_);
            uploadFence_ = nullptr;
            return true;
        }
        if (status == GL_WAIT_FAILED) break;
    }
    LOG_ERROR("UIRendererGL: upload fence wait failed; retaining in-flight buffers");
    return false;
}

bool UIRendererGL::CreatePipeline()
{
    GLuint vs = CompileShader(GL_VERTEX_SHADER, s_uiVertSrc, "UIRendererGL VS");
    if (!vs)
    {
        LOG_ERROR("UIRendererGL: vertex shader compile failed");
        return false;
    }

    GLuint fs = CompileShader(GL_FRAGMENT_SHADER, s_uiFragSrc, "UIRendererGL FS");
    if (!fs)
    {
        LOG_ERROR("UIRendererGL: fragment shader compile failed");
        glDeleteShader(vs);
        return false;
    }

    program_ = LinkShaderProgram(vs, fs);
    glDeleteShader(vs);
    glDeleteShader(fs);

    if (!program_)
    {
        LOG_ERROR("UIRendererGL: program link failed");
        return false;
    }

    uMVP_ = glGetUniformLocation(program_, "uMVP");

    // DSA VAO + vertex format.
    glCreateVertexArrays(1, &vao_);

    glEnableVertexArrayAttrib(vao_, 0);
    glVertexArrayAttribFormat(vao_, 0, 2, GL_FLOAT, GL_FALSE,
        (GLuint)offsetof(PrimitiveVertex, x));
    glVertexArrayAttribBinding(vao_, 0, 0);

    glEnableVertexArrayAttrib(vao_, 1);
    glVertexArrayAttribFormat(vao_, 1, 4, GL_FLOAT, GL_FALSE,
        (GLuint)offsetof(PrimitiveVertex, r));
    glVertexArrayAttribBinding(vao_, 1, 0);

    return true;
}

void UIRendererGL::DestroyPipeline()
{
    if (vbo_ != 0)
    {
        if (mapped_)
        {
            glUnmapNamedBuffer(vbo_);
            mapped_ = nullptr;
        }
        glDeleteBuffers(1, &vbo_);
        vbo_ = 0;
    }
    if (vao_ != 0)
    {
        glDeleteVertexArrays(1, &vao_);
        vao_ = 0;
    }
    if (program_ != 0)
    {
        glDeleteProgram(program_);
        program_ = 0;
    }
    uMVP_ = -1;
    vboCapVerts_ = 0;
    byteTail_ = 0;
}

bool UIRendererGL::EnsureVBOCapacity(uint32_t vertCount)
{
    if (vertCount == 0)
        return true;
    if (vertCount <= vboCapVerts_ && vbo_ != 0 && mapped_ != nullptr)
        return true;

    uint32_t newCap = vboCapVerts_ ? vboCapVerts_ : 4096u;
    while (newCap < vertCount)
        newCap *= 2u;

    LOG_INFO("UIRendererGL: growing VBO %u -> %u verts", vboCapVerts_, newCap);

    if (vbo_ != 0)
    {
        if (mapped_)
        {
            glUnmapNamedBuffer(vbo_);
            mapped_ = nullptr;
        }
        glDeleteBuffers(1, &vbo_);
        vbo_ = 0;
    }

    glCreateBuffers(1, &vbo_);

    const GLsizeiptr bytes = (GLsizeiptr)newCap * (GLsizeiptr)sizeof(PrimitiveVertex);
    const GLbitfield storageFlags =
        GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT |
        GL_DYNAMIC_STORAGE_BIT;
    const GLbitfield mapFlags =
        GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;

    glNamedBufferStorage(vbo_, bytes, nullptr, storageFlags);
    mapped_ = glMapNamedBufferRange(vbo_, 0, bytes, mapFlags);
    if (!mapped_)
    {
        LOG_ERROR("UIRendererGL: glMapNamedBufferRange failed");
        glDeleteBuffers(1, &vbo_);
        vbo_ = 0;
        return false;
    }

    // VAO binds against the whole VBO; per-flush offsets are passed to
    // glDrawArrays via the 'first' argument, not re-bound here.
    glVertexArrayVertexBuffer(vao_, 0, vbo_, 0, (GLsizei)sizeof(PrimitiveVertex));
    vboCapVerts_ = newCap;
    return true;
}

// =============================================================================
// Sprite pipeline -- create / destroy / grow / draw
// =============================================================================

bool UIRendererGL::CreateSpritePipeline()
{
    GLuint vs = CompileShader(GL_VERTEX_SHADER, kSpriteVS, "UIRendererGL Sprite VS");
    if (!vs)
    {
        LOG_ERROR("UIRendererGL: sprite vertex shader compile failed");
        return false;
    }

    GLuint fs = CompileShader(GL_FRAGMENT_SHADER, kSpriteFS, "UIRendererGL Sprite FS");
    if (!fs)
    {
        LOG_ERROR("UIRendererGL: sprite fragment shader compile failed");
        glDeleteShader(vs);
        return false;
    }

    spriteProgram_ = LinkShaderProgram(vs, fs);
    glDeleteShader(vs);
    glDeleteShader(fs);

    if (!spriteProgram_)
    {
        LOG_ERROR("UIRendererGL: sprite program link failed");
        return false;
    }

    uSpriteMVP_        = glGetUniformLocation(spriteProgram_, "uMVP");
    uSpriteTex_        = glGetUniformLocation(spriteProgram_, "uTex");
    uSpriteTint_       = glGetUniformLocation(spriteProgram_, "uTint");
    uSpriteBrightness_ = glGetUniformLocation(spriteProgram_, "uBrightness");

    // DSA VAO: attrib 0 = vec2 pos, attrib 1 = vec2 uv, both from binding 0.
    glCreateVertexArrays(1, &spriteVao_);

    glEnableVertexArrayAttrib(spriteVao_, 0);
    glVertexArrayAttribFormat(spriteVao_, 0, 2, GL_FLOAT, GL_FALSE,
        (GLuint)offsetof(SpriteVertex, x));
    glVertexArrayAttribBinding(spriteVao_, 0, 0);

    glEnableVertexArrayAttrib(spriteVao_, 1);
    glVertexArrayAttribFormat(spriteVao_, 1, 2, GL_FLOAT, GL_FALSE,
        (GLuint)offsetof(SpriteVertex, u));
    glVertexArrayAttribBinding(spriteVao_, 1, 0);

    // Initial VBO -- 256 verts (~42 sprites before a regrow).
    if (!EnsureSpriteVBOCapacity(256))
    {
        glDeleteVertexArrays(1, &spriteVao_);
        spriteVao_ = 0;
        glDeleteProgram(spriteProgram_);
        spriteProgram_ = 0;
        return false;
    }

    return true;
}

void UIRendererGL::DestroySpritePipeline()
{
    if (spriteVbo_ != 0)
    {
        if (spriteMapped_)
        {
            glUnmapNamedBuffer(spriteVbo_);
            spriteMapped_ = nullptr;
        }
        glDeleteBuffers(1, &spriteVbo_);
        spriteVbo_ = 0;
    }
    if (spriteVao_ != 0)
    {
        glDeleteVertexArrays(1, &spriteVao_);
        spriteVao_ = 0;
    }
    if (spriteProgram_ != 0)
    {
        glDeleteProgram(spriteProgram_);
        spriteProgram_ = 0;
    }
    uSpriteMVP_        = -1;
    uSpriteTex_        = -1;
    uSpriteTint_       = -1;
    uSpriteBrightness_ = -1;
    spriteVboCapVerts_ = 0;
    spriteByteTail_    = 0;
}

bool UIRendererGL::EnsureSpriteVBOCapacity(uint32_t vertCount)
{
    if (vertCount == 0)
        return true;
    if (vertCount <= spriteVboCapVerts_ && spriteVbo_ != 0 && spriteMapped_ != nullptr)
        return true;

    uint32_t newCap = spriteVboCapVerts_ ? spriteVboCapVerts_ : 256u;
    while (newCap < vertCount)
        newCap *= 2u;

    LOG_INFO("UIRendererGL: growing sprite VBO %u -> %u verts", spriteVboCapVerts_, newCap);

    if (spriteVbo_ != 0)
    {
        if (spriteMapped_)
        {
            glUnmapNamedBuffer(spriteVbo_);
            spriteMapped_ = nullptr;
        }
        glDeleteBuffers(1, &spriteVbo_);
        spriteVbo_ = 0;
    }

    glCreateBuffers(1, &spriteVbo_);

    const GLsizeiptr bytes = (GLsizeiptr)newCap * (GLsizeiptr)sizeof(SpriteVertex);
    const GLbitfield storageFlags =
        GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT |
        GL_DYNAMIC_STORAGE_BIT;
    const GLbitfield mapFlags =
        GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;

    glNamedBufferStorage(spriteVbo_, bytes, nullptr, storageFlags);
    spriteMapped_ = glMapNamedBufferRange(spriteVbo_, 0, bytes, mapFlags);
    if (!spriteMapped_)
    {
        LOG_ERROR("UIRendererGL: glMapNamedBufferRange (sprite) failed");
        glDeleteBuffers(1, &spriteVbo_);
        spriteVbo_ = 0;
        return false;
    }

    // VAO vertex buffer binding tracks offset 0; per-draw offsets are passed
    // via the 'first' argument to glDrawArrays, same as the primitive pipeline.
    glVertexArrayVertexBuffer(spriteVao_, 0, spriteVbo_, 0, (GLsizei)sizeof(SpriteVertex));
    spriteVboCapVerts_ = newCap;
    return true;
}

void UIRendererGL::DrawSpriteRect(const UIDrawList& list, size_t start, size_t count,
                                   const aae::math::mat4& mvp)
{
    const auto& cmd = order_.At(list, start).spriteRect;
    if (!cmd.texture)
        return;

    const uint32_t vertexCount = (uint32_t)count * 6u;

    // Reserve the complete batch before uploading so a grow cannot discard
    // vertices already copied into this batch's range.
    const uint32_t neededTotalVerts =
        (uint32_t)(spriteByteTail_ / sizeof(SpriteVertex)) + vertexCount;

    if (!EnsureSpriteVBOCapacity(neededTotalVerts))
        return;

    // Defensive overrun guard -- mirrors FlushPrimitives.
    const size_t appendBytes = vertexCount * sizeof(SpriteVertex);
    const size_t capBytes    = (size_t)spriteVboCapVerts_ * sizeof(SpriteVertex);
    if (spriteByteTail_ + appendBytes > capBytes)
    {
        LOG_ERROR("UIRendererGL: sprite draw would overrun VBO; dropping");
        return;
    }

    const GLint firstVertex = (GLint)(spriteByteTail_ / sizeof(SpriteVertex));
    for (size_t n = 0; n < count; ++n)
    {
        const auto& sprite = order_.At(list, start + n).spriteRect;
        const float x  = sprite.rect.x;
        const float y  = sprite.rect.y;
        const float x1 = x + sprite.rect.width;
        const float y1 = y + sprite.rect.height;

        // Rotation-aware corner UVs. See UIDraw_ComputeRotatedUVs in ui_draw.h --
        // VK uses the same helper so the two backends produce matching output.
        const UIDrawRotationUVs r = UIDraw_ComputeRotatedUVs(sprite.uv, sprite.rotation);

        // Two CCW triangles covering the rect:
        //   p0 = top-left, p1 = top-right, p2 = bottom-right, p3 = bottom-left
        SpriteVertex verts[6] =
        {
            { x,  y,  r.tl.x, r.tl.y },   // p0
            { x1, y,  r.tr.x, r.tr.y },   // p1
            { x1, y1, r.br.x, r.br.y },   // p2
            { x,  y,  r.tl.x, r.tl.y },   // p0
            { x1, y1, r.br.x, r.br.y },   // p2
            { x,  y1, r.bl.x, r.bl.y },   // p3
        };

        memcpy((uint8_t*)spriteMapped_ + spriteByteTail_ + n * sizeof(verts), verts, sizeof(verts));
    }
    glUseProgram(spriteProgram_);
    glUniformMatrix4fv(uSpriteMVP_, 1, GL_FALSE, mvp.m);
    glUniform1i(uSpriteTex_, 0);
    glUniform4f(uSpriteTint_,
        cmd.tint.x, cmd.tint.y, cmd.tint.z, cmd.tint.w);
    glUniform1f(uSpriteBrightness_, cmd.brightness);
    glBindTextureUnit(0, static_cast<GLuint>(cmd.texture));
    glBindVertexArray(spriteVao_);

    // The factors of the Vulkan UI sprite pipeline (SRC_ALPHA /
    // ONE_MINUS_SRC_ALPHA for colour and alpha; see FlushPrimitives), set
    // here rather than inherited, and the standard function the rest of the
    // frame uses put back after the draw.
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDrawArrays(GL_TRIANGLES, firstVertex, (GLsizei)vertexCount);
    UIDrawGPUStats::Draw();
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

    glBindVertexArray(0);
    glUseProgram(0);

    spriteByteTail_ += appendBytes;
    // The next FlushPrimitives() call will re-bind the primitive program/VAO.
}

// =============================================================================
// Screen size / clip stack
// =============================================================================

void UIRendererGL::SetScreenSize(int w, int h)
{
    screenW_ = (w > 0) ? w : 0;
    screenH_ = (h > 0) ? h : 0;
}

void UIRendererGL::SetFramebufferScale(float sx, float sy)
{
    fbScaleX_ = (sx > 0.0f) ? sx : 1.0f;
    fbScaleY_ = (sy > 0.0f) ? sy : 1.0f;
}

void UIRendererGL::ResetClipState()
{
    clipStack_.clear();
    glDisable(GL_SCISSOR_TEST);
}

void UIRendererGL::PushClipRect(const UIClipRect& clip)
{
    UIClipRect next = clip;

    if (!clipStack_.empty())
    {
        const UIClipRect& top = clipStack_.back();

        const int x0 = (next.x > top.x) ? next.x : top.x;
        const int y0 = (next.y > top.y) ? next.y : top.y;
        const int x1 = ((next.x + next.w) < (top.x + top.w)) ? (next.x + next.w) : (top.x + top.w);
        const int y1 = ((next.y + next.h) < (top.y + top.h)) ? (next.y + next.h) : (top.y + top.h);

        next.x = x0;
        next.y = y0;
        next.w = x1 - x0;
        next.h = y1 - y0;

        if (next.w < 0) next.w = 0;
        if (next.h < 0) next.h = 0;
    }

    clipStack_.push_back(next);
    ApplyCurrentClip();
}

void UIRendererGL::PopClipRect()
{
    if (!clipStack_.empty())
        clipStack_.pop_back();

    ApplyCurrentClip();
}

void UIRendererGL::ApplyCurrentClip()
{
    if (clipStack_.empty() || screenW_ <= 0 || screenH_ <= 0)
    {
        glDisable(GL_SCISSOR_TEST);
        return;
    }

    const UIClipRect& r = clipStack_.back();

    // Clip is computed in canvas pixels (y-down UI space flipped to GL y-up
    // here). Scale up to the real framebuffer -- the host's glViewport
    // already covers the window. 1.0 in the RT pass; window/canvas natively.
    int sx = r.x;
    int sy = screenH_ - (r.y + r.h);
    int sw = r.w;
    int sh = r.h;

    if (sw < 0) sw = 0;
    if (sh < 0) sh = 0;

    glEnable(GL_SCISSOR_TEST);
    glScissor((GLint)((float)sx * fbScaleX_ + 0.5f),
              (GLint)((float)sy * fbScaleY_ + 0.5f),
              (GLsizei)((float)sw * fbScaleX_ + 0.5f),
              (GLsizei)((float)sh * fbScaleY_ + 0.5f));
}

// =============================================================================
// Primitive builders
// =============================================================================

void UIRendererGL::AddFilledRect(const Rect2D& asked, const Vec4& color)
{
    const Rect2D rect = smoothShapes_ ? UIShapes::SnapThinRect(asked, PixelSize()) : asked;
    const float x0 = rect.x;
    const float y0 = rect.y;
    const float x1 = rect.x + rect.width;
    const float y1 = rect.y + rect.height;

    PrimitiveVertex a{ x0, y0, color.r, color.g, color.b, color.a };
    PrimitiveVertex b{ x1, y0, color.r, color.g, color.b, color.a };
    PrimitiveVertex c{ x1, y1, color.r, color.g, color.b, color.a };
    PrimitiveVertex d{ x0, y1, color.r, color.g, color.b, color.a };

    primitiveVerts_.push_back(a);
    primitiveVerts_.push_back(b);
    primitiveVerts_.push_back(c);

    primitiveVerts_.push_back(c);
    primitiveVerts_.push_back(d);
    primitiveVerts_.push_back(a);
}

void UIRendererGL::AddFilledRectGradient(const Rect2D& rect, const Vec4& top, const Vec4& bottom)
{
    const float x0 = rect.x;
    const float y0 = rect.y;
    const float x1 = rect.x + rect.width;
    const float y1 = rect.y + rect.height;

    PrimitiveVertex a{ x0, y0, top.r,    top.g,    top.b,    top.a };
    PrimitiveVertex b{ x1, y0, top.r,    top.g,    top.b,    top.a };
    PrimitiveVertex c{ x1, y1, bottom.r, bottom.g, bottom.b, bottom.a };
    PrimitiveVertex d{ x0, y1, bottom.r, bottom.g, bottom.b, bottom.a };

    primitiveVerts_.push_back(a);
    primitiveVerts_.push_back(b);
    primitiveVerts_.push_back(c);

    primitiveVerts_.push_back(c);
    primitiveVerts_.push_back(d);
    primitiveVerts_.push_back(a);
}

void UIRendererGL::AddFilledRoundRect(const Rect2D& rect, const Vec4& top,
                                      const Vec4& bottom, float radius)
{
    if (rect.width <= 0.0f || rect.height <= 0.0f) return;
    if (radius <= 0.5f) { AddFilledRectGradient(rect, top, bottom); return; }
    if (smoothShapes_) { UIShapes::RoundRect(primitiveVerts_, UIShapes::SnapFrame(rect, PixelSize()), top, bottom, radius, PixelSize()); return; }

    std::vector<Vec2> p;
    UIBuildRoundRectPerimeter(rect, radius, 4, p);
    const size_t n = p.size();
    if (n < 3) return;

    const float y0 = rect.y;
    const float h  = (rect.height > 0.0f) ? rect.height : 1.0f;
    auto colAt = [&](float y) -> Vec4 {
        float t = (y - y0) / h; if (t < 0.0f) t = 0.0f; if (t > 1.0f) t = 1.0f;
        return Vec4(top.r + (bottom.r - top.r) * t, top.g + (bottom.g - top.g) * t,
                    top.b + (bottom.b - top.b) * t, top.a + (bottom.a - top.a) * t);
    };
    auto V = [&](const Vec2& v) {
        const Vec4 col = colAt(v.y);
        return PrimitiveVertex{ v.x, v.y, col.r, col.g, col.b, col.a };
    };

    const Vec2 cen(rect.x + rect.width * 0.5f, rect.y + rect.height * 0.5f);
    const PrimitiveVertex center = V(cen);
    for (size_t i = 0; i < n; ++i)
    {
        primitiveVerts_.push_back(center);
        primitiveVerts_.push_back(V(p[i]));
        primitiveVerts_.push_back(V(p[(i + 1) % n]));
    }
}

void UIRendererGL::AddRoundRectBorder(const Rect2D& rect, const Vec4& color,
                                      float thickness, float radius)
{
    if (thickness <= 0.0f || rect.width <= 0.0f || rect.height <= 0.0f) return;
    if (radius <= 0.5f) { AddBorderRect(rect, color, thickness); return; }
    if (smoothShapes_) { UIShapes::RoundRectBorder(primitiveVerts_, UIShapes::SnapFrame(rect, PixelSize()), color, UIShapes::SnapThickness(thickness, PixelSize()), radius, PixelSize()); return; }

    const float t = thickness;
    Rect2D ir(rect.x + t, rect.y + t, rect.width - 2.0f * t, rect.height - 2.0f * t);
    if (ir.width <= 0.0f || ir.height <= 0.0f) { AddFilledRoundRect(rect, color, color, radius); return; }

    float irad = radius - t; if (irad < 0.0f) irad = 0.0f;
    std::vector<Vec2> outer, inner;
    UIBuildRoundRectPerimeter(rect, radius, 4, outer);
    UIBuildRoundRectPerimeter(ir,   irad,   4, inner);
    const size_t n = outer.size();
    if (inner.size() != n || n < 2) return;

    auto V = [&](const Vec2& v) { return PrimitiveVertex{ v.x, v.y, color.r, color.g, color.b, color.a }; };
    for (size_t i = 0; i < n; ++i)
    {
        const size_t j = (i + 1) % n;
        primitiveVerts_.push_back(V(outer[i])); primitiveVerts_.push_back(V(inner[i])); primitiveVerts_.push_back(V(outer[j]));
        primitiveVerts_.push_back(V(inner[i])); primitiveVerts_.push_back(V(inner[j])); primitiveVerts_.push_back(V(outer[j]));
    }
}

void UIRendererGL::AddBorderRect(const Rect2D& asked, const Vec4& color, float thickness)
{
    const Rect2D rect = smoothShapes_ ? UIShapes::SnapFrame(asked, PixelSize()) : asked;
    if (thickness <= 0.0f || rect.width <= 0.0f || rect.height <= 0.0f)
        return;

    const float t = smoothShapes_ ? UIShapes::SnapThickness(thickness, PixelSize()) : thickness;

    Rect2D top(rect.x, rect.y, rect.width, t);
    Rect2D bottom(rect.x, rect.y + rect.height - t, rect.width, t);
    Rect2D left(rect.x, rect.y + t, t, rect.height - t * 2.0f);
    Rect2D right(rect.x + rect.width - t, rect.y + t, t, rect.height - t * 2.0f);

    if (top.width    > 0.0f && top.height    > 0.0f) AddFilledRect(top, color);
    if (bottom.width > 0.0f && bottom.height > 0.0f) AddFilledRect(bottom, color);
    if (left.width   > 0.0f && left.height   > 0.0f) AddFilledRect(left, color);
    if (right.width  > 0.0f && right.height  > 0.0f) AddFilledRect(right, color);
}

void UIRendererGL::AddLineRect(const Vec2& p0, const Vec2& p1, const Vec4& color, float thickness)
{
    if (thickness <= 0.0f)
        return;

    if (smoothShapes_ && UIShapes::IsSlanted(p0, p1))
    {
        UIShapes::Line(primitiveVerts_, p0, p1, color, thickness, PixelSize());
        return;
    }

    Vec2 d = p1 - p0;
    const float len2 = d.x * d.x + d.y * d.y;
    if (len2 <= 0.000001f)
        return;

    const float len = std::sqrt(len2);
    d /= len;

    Vec2 n(-d.y, d.x);
    n *= (thickness * 0.5f);

    const Vec2 a  = p0 - n;
    const Vec2 b  = p1 - n;
    const Vec2 c  = p1 + n;
    const Vec2 d2 = p0 + n;

    PrimitiveVertex v0{ a.x,  a.y,  color.r, color.g, color.b, color.a };
    PrimitiveVertex v1{ b.x,  b.y,  color.r, color.g, color.b, color.a };
    PrimitiveVertex v2{ c.x,  c.y,  color.r, color.g, color.b, color.a };
    PrimitiveVertex v3{ d2.x, d2.y, color.r, color.g, color.b, color.a };

    primitiveVerts_.push_back(v0);
    primitiveVerts_.push_back(v1);
    primitiveVerts_.push_back(v2);

    primitiveVerts_.push_back(v2);
    primitiveVerts_.push_back(v3);
    primitiveVerts_.push_back(v0);
}

int UIRendererGL::PickCircleSegments(float radius, int requested)
{
    if (requested > 0)
    {
        if (requested < 8)  return 8;
        if (requested > 64) return 64;
        return requested;
    }
    float est = 6.283185f * radius * 0.5f;
    int n = (int)(est + 0.5f);
    if (n < 12) n = 12;
    if (n > 64) n = 64;
    return n;
}

void UIRendererGL::AddFilledCircle(const Vec2& center, float radius, const Vec4& color, int segments)
{
    if (radius <= 0.0f)
        return;

    if (smoothShapes_) { UIShapes::Circle(primitiveVerts_, center, radius, color, segments > 0 ? PickCircleSegments(radius, segments) : 0, PixelSize()); return; }
    const int n = PickCircleSegments(radius, segments);
    const float twoPi = 6.2831853f;
    const float step = twoPi / (float)n;

    PrimitiveVertex c{ center.x, center.y, color.r, color.g, color.b, color.a };

    float prevX = center.x + radius;
    float prevY = center.y;

    for (int i = 1; i <= n; ++i)
    {
        const float a = (float)i * step;
        const float nx = center.x + std::cos(a) * radius;
        const float ny = center.y + std::sin(a) * radius;

        PrimitiveVertex p0{ prevX, prevY, color.r, color.g, color.b, color.a };
        PrimitiveVertex p1{ nx,    ny,    color.r, color.g, color.b, color.a };

        primitiveVerts_.push_back(c);
        primitiveVerts_.push_back(p0);
        primitiveVerts_.push_back(p1);

        prevX = nx;
        prevY = ny;
    }
}

void UIRendererGL::AddCircleBorder(const Vec2& center, float radius, const Vec4& color, float thickness, int segments)
{
    if (radius <= 0.0f || thickness <= 0.0f)
        return;

    const float inner = (thickness >= radius) ? 0.0f : (radius - thickness);
    if (smoothShapes_) { UIShapes::CircleBorder(primitiveVerts_, center, radius, color, thickness, segments > 0 ? PickCircleSegments(radius, segments) : 0, PixelSize()); return; }
    const int n = PickCircleSegments(radius, segments);
    const float twoPi = 6.2831853f;
    const float step = twoPi / (float)n;

    float prevInnerX = center.x + inner;
    float prevInnerY = center.y;
    float prevOuterX = center.x + radius;
    float prevOuterY = center.y;

    for (int i = 1; i <= n; ++i)
    {
        const float a = (float)i * step;
        const float ca = std::cos(a);
        const float sa = std::sin(a);
        const float innerX = center.x + ca * inner;
        const float innerY = center.y + sa * inner;
        const float outerX = center.x + ca * radius;
        const float outerY = center.y + sa * radius;

        PrimitiveVertex iPrev{ prevInnerX, prevInnerY, color.r, color.g, color.b, color.a };
        PrimitiveVertex oPrev{ prevOuterX, prevOuterY, color.r, color.g, color.b, color.a };
        PrimitiveVertex iCurr{ innerX, innerY, color.r, color.g, color.b, color.a };
        PrimitiveVertex oCurr{ outerX, outerY, color.r, color.g, color.b, color.a };

        primitiveVerts_.push_back(iPrev);
        primitiveVerts_.push_back(oPrev);
        primitiveVerts_.push_back(oCurr);

        primitiveVerts_.push_back(iPrev);
        primitiveVerts_.push_back(oCurr);
        primitiveVerts_.push_back(iCurr);

        prevInnerX = innerX;
        prevInnerY = innerY;
        prevOuterX = outerX;
        prevOuterY = outerY;
    }
}

// =============================================================================
// Flush -- upload + draw
// =============================================================================

void UIRendererGL::FlushPrimitives(const aae::math::mat4& mvp)
{
    if (!initialized_ || primitiveVerts_.empty())
        return;

    const size_t flushVerts = primitiveVerts_.size();
    const size_t flushBytes = flushVerts * sizeof(PrimitiveVertex);

    // How many verts would we need TOTAL in the VBO after this flush,
    // given we're appending? Grow the VBO to cover that so we don't
    // clobber in-flight data from earlier flushes this frame.
    const uint32_t neededVerts =
        (uint32_t)((byteTail_ / sizeof(PrimitiveVertex)) + flushVerts);

    if (!EnsureVBOCapacity(neededVerts))
        return;

    // Defensive: if somehow we couldn't grow (shouldn't happen), just
    // skip this flush rather than corrupt memory. One missed frame is
    // far better than a GPU read-after-write on the VBO.
    const size_t capBytes = (size_t)vboCapVerts_ * sizeof(PrimitiveVertex);
    if (byteTail_ + flushBytes > capBytes)
    {
        LOG_ERROR("UIRendererGL: flush would overrun VBO (tail=%zu+flush=%zu cap=%zu); dropping",
            byteTail_, flushBytes, capBytes);
        primitiveVerts_.clear();
        return;
    }

    // Append this batch's verts at the current tail.
    memcpy((uint8_t*)mapped_ + byteTail_, primitiveVerts_.data(), flushBytes);

    const GLint firstVert = (GLint)(byteTail_ / sizeof(PrimitiveVertex));
    byteTail_ += flushBytes;

    glUseProgram(program_);
    glUniformMatrix4fv(uMVP_, 1, GL_FALSE, mvp.m);

    glBindVertexArray(vao_);

    // The factors of the Vulkan UI pipeline: SRC_ALPHA / ONE_MINUS_SRC_ALPHA
    // for colour and alpha alike. The UI pass draws into the default
    // framebuffer (Vulkan: the swapchain), whose alpha is not presented, so
    // the alpha factor changes no visible pixel; it is kept equal to Vulkan.
    // Put back the standard function the rest of the frame uses (alpha ONE /
    // ONE_MINUS_SRC_ALPHA) after the draw.
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    // Draw this batch's range only.
    glDrawArrays(GL_TRIANGLES, firstVert, (GLsizei)flushVerts);
    UIDrawGPUStats::Draw();

    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

    glBindVertexArray(0);
    glUseProgram(0);

    primitiveVerts_.clear();
}

// =============================================================================
// Role/style mapping -- identical to the old UIRendererOGL
// =============================================================================

GameFontSlot UIRendererGL::MapTextRoleToFontSlot(UITextRole role)
{
    switch (role)
    {
    case UITextRole::Title: return GAME_FONT_TITLE;
    case UITextRole::Debug: return GAME_FONT_DEBUG;
    case UITextRole::Footer:
    case UITextRole::Status:
    case UITextRole::Body:
    case UITextRole::BodyStrong:
    case UITextRole::Selected:
    case UITextRole::Disabled:
    case UITextRole::Value:
    case UITextRole::ValueSelected:
    case UITextRole::FooterButton:
    case UITextRole::FooterButtonSelected:
    case UITextRole::Tooltip:
    case UITextRole::Header:
    default:
        return GAME_FONT_UI;
    }
}

TextStyle UIRendererGL::MapTextCommandToStyle(const UIDrawTextCommand& cmd, const GameTextStyles& styles)
{
    TextStyle s = styles.body;

    switch (cmd.style.role)
    {
    case UITextRole::Title:                s = styles.title;        break;
    case UITextRole::Header:               s = styles.menuSelected; break;
    case UITextRole::Body:                 s = styles.body;         break;
    case UITextRole::BodyStrong:           s = styles.menu;         break;
    case UITextRole::Selected:             s = styles.menuSelected; break;
    case UITextRole::Disabled:             s = styles.body;         break;
    case UITextRole::Value:                s = styles.menu;         break;
    case UITextRole::ValueSelected:        s = styles.menuSelected; break;
    case UITextRole::Footer:               s = styles.body;         break;
    case UITextRole::FooterButton:         s = styles.menu;         break;
    case UITextRole::FooterButtonSelected: s = styles.menuSelected; break;
    case UITextRole::Status:               s = styles.body;         break;
    case UITextRole::Tooltip:              s = styles.tooltip;      break;
    case UITextRole::Debug:                s = styles.debug;        break;
    case UITextRole::None:
    default:                               s = styles.body;         break;
    }

    switch (cmd.style.role)
    {
    case UITextRole::BodyStrong:
    case UITextRole::Selected:
    case UITextRole::Value:
    case UITextRole::ValueSelected:
    case UITextRole::FooterButton:
    case UITextRole::FooterButtonSelected:
    case UITextRole::Header:
        // Keep the color that came from GameTextStyles for menu-like UI text.
        break;

    default:
        s.color = cmd.style.color;
        break;
    }

    switch (cmd.style.align)
    {
    case UITextAlign::Left:   s.align = FONT_ALIGN_LEFT;   break;
    case UITextAlign::Center: s.align = FONT_ALIGN_CENTER; break;
    case UITextAlign::Right:  s.align = FONT_ALIGN_RIGHT;  break;
    }

    switch (cmd.style.vAlign)
    {
    case UITextVAlign::Top:    s.vAlign = FONT_VALIGN_TOP;    break;
    case UITextVAlign::Middle: s.vAlign = FONT_VALIGN_MIDDLE; break;
    case UITextVAlign::Bottom: s.vAlign = FONT_VALIGN_BOTTOM; break;
    }

    s.useScaleOverride = true;
    s.scale = (cmd.style.scale > 0.0f) ? cmd.style.scale : 1.0f;

    s.useShadow   = (cmd.style.flags & UI_TEXT_DROP_SHADOW) != 0;
    s.shadowColor = cmd.style.shadowColor;
    s.shadowDx    = cmd.style.shadowOffset.x;
    s.shadowDy    = cmd.style.shadowOffset.y;

    s.useOutline       = (cmd.style.flags & UI_TEXT_OUTLINE) != 0;
    s.outlineColor     = cmd.style.outlineColor;
    s.outlineThickness = cmd.style.outlineThickness;

    if ((cmd.style.flags & UI_TEXT_WRAP) == 0)
        s.wrapWidth = 0.0f;
    else
        s.wrapWidth = cmd.rect.width;

    return s;
}

// =============================================================================
// Render
// =============================================================================

void UIRendererGL::Render(
    const UIDrawList& drawList,
    UIFontSet& fonts,
    const GameTextStyles& textStyles,
    const aae::math::mat4& mvp)
{
    UIDrawGPUStats::RenderScope drawCounter;
    if (!initialized_ || !WaitForUploads())
        return;

    // The host must call SetScreenSize before Render. If it never did, warn
    // once and draw nothing this frame (there is no fallback).
    if (screenW_ <= 0 || screenH_ <= 0)
    {
        static bool warned = false;
        if (!warned)
        {
            warned = true;
            LOG_WARN("UIRendererGL::Render: SetScreenSize was never called; drawing nothing");
        }
        return;
    }

    fonts.SetScreenSizeAll(screenW_, screenH_);

    // The fence wait above proves that the previous Render no longer reads
    // these mappings. Append within this Render to preserve earlier flushes.
    byteTail_       = 0;
    spriteByteTail_ = 0;

    primitiveVerts_.clear();
    ResetClipState();

    // Layer / zOrder / stacking-scope order with clip scopes preserved.
    order_.Build(drawList);
    UIDrawOrder_AuditFrame(drawList, order_);

    FontHandle activeFont = nullptr;
    auto endText = [&]() {
        if (!activeFont) return;
        EndTextMode(activeFont);
        Font_ClearClipRects(activeFont);
        activeFont = nullptr;
        ApplyCurrentClip();
    };

    for (size_t i = 0; i < order_.Size(); ++i)
    {
        const UIDrawCommand& cmd = order_.At(drawList, i);
        const FontHandle nextFont = cmd.type == UIDrawCommandType::Text
            ? GameTextGetFont(fonts, MapTextRoleToFontSlot(cmd.text.style.role)) : nullptr;
        if (!UIDrawGPUStats::BatchingEnabled() ||
            !UIDrawTextBatchContinues(activeFont, nextFont, cmd.type))
            endText();

        switch (cmd.type)
        {
        case UIDrawCommandType::Rect:
            if (cmd.rect.style.cornerRadius > 0.5f)
                AddFilledRoundRect(cmd.rect.rect, cmd.rect.style.fillColor,
                    cmd.rect.style.gradient ? cmd.rect.style.fillColorBottom : cmd.rect.style.fillColor,
                    cmd.rect.style.cornerRadius);
            else if (cmd.rect.style.gradient)
                AddFilledRectGradient(cmd.rect.rect, cmd.rect.style.fillColor, cmd.rect.style.fillColorBottom);
            else
                AddFilledRect(cmd.rect.rect, cmd.rect.style.fillColor);
            break;

        case UIDrawCommandType::Border:
            if (cmd.border.style.cornerRadius > 0.5f)
                AddRoundRectBorder(cmd.border.rect, cmd.border.style.color, cmd.border.style.thickness, cmd.border.style.cornerRadius);
            else
                AddBorderRect(cmd.border.rect, cmd.border.style.color, cmd.border.style.thickness);
            break;

        case UIDrawCommandType::Line:
            AddLineRect(cmd.line.p0, cmd.line.p1, cmd.line.style.color, cmd.line.style.thickness);
            break;

        case UIDrawCommandType::ClipPush:
            FlushPrimitives(mvp);
            PushClipRect(cmd.clipPush.clipRect);
            break;

        case UIDrawCommandType::ClipPop:
            FlushPrimitives(mvp);
            PopClipRect();
            break;

        case UIDrawCommandType::Text:
        {
            FlushPrimitives(mvp);

            FontHandle font = GameTextGetFont(fonts, MapTextRoleToFontSlot(cmd.text.style.role));
            TextStyle style = MapTextCommandToStyle(cmd.text, textStyles);

            if (font)
            {
                if (!activeFont)
                {
                    Font_ClearClipRects(font);
                    StartTextMode(font, mvp);
                    activeFont = font;
                    if (!clipStack_.empty())
                    {
                        const UIClipRect& clip = clipStack_.back();
                        Font_PushClipRect(font, clip.x, clip.y, clip.w, clip.h);
                    }
                }

                Font_DrawStyledInBox(
                    font,
                    (int)cmd.text.rect.x,
                    (int)cmd.text.rect.y,
                    (int)cmd.text.rect.width,
                    (int)cmd.text.rect.height,
                    style,
                    cmd.text.text.c_str()
                );
            }
            break;
        }

        case UIDrawCommandType::Circle:
            AddFilledCircle(
                cmd.circle.center,
                cmd.circle.radius,
                cmd.circle.style.fillColor,
                cmd.circle.segments);
            break;

        case UIDrawCommandType::CircleBorder:
            AddCircleBorder(
                cmd.circleBorder.center,
                cmd.circleBorder.radius,
                cmd.circleBorder.style.color,
                cmd.circleBorder.style.thickness,
                cmd.circleBorder.segments);
            break;

        case UIDrawCommandType::SpriteRect:
        {
            // Drain any accumulated solid-color geometry before switching
            // to the sprite pipeline (different program + VAO).
            FlushPrimitives(mvp);
            const size_t count = UIDrawGPUStats::BatchingEnabled()
                ? UIDrawSpriteBatchCount(drawList, order_, i) : 1;
            DrawSpriteRect(drawList, i, count, mvp);
            i += count - 1;
            break;
        }

        default:
            break;
        }
    }

    endText();
    FlushPrimitives(mvp);

    ResetClipState();
    glDisable(GL_SCISSOR_TEST);
    uploadFence_ = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    // A failed fence must not leave the next Render free to overwrite data.
    if (!uploadFence_) glFinish();
}
