// SPDX-License-Identifier: MIT
#include "ui_draw_gpu_stats.h"
// winfont_backend_gl.cpp
// OpenGL 4.5 (compatibility profile) implementation of winfont::IFontBackend.
//
// DSA throughout (glCreateBuffers / glNamedBufferStorage / etc). Persistent-
// mapped host-visible VBO that grows on demand; one memcpy + one draw per
// DrawGeometry. The inline fragment shader includes the shared
// winfont_common.glsl body so GL and VK shade text identically.

#include "winfont_backend_gl.h"
#include "winfont_common_glsl.h"
#include "sys_log.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace winfont
{

// =============================================================================
// Inline shader sources. The fragment shader is assembled at Init() time by
// concatenating version + declarations + the shared common.glsl + main().
// =============================================================================

static const char* s_glVertSrc = R"GLSL(
#version 450 compatibility

layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUV;
layout(location = 2) in vec4 aColor;

out vec2 vUV;
out vec4 vColor;

uniform mat4 uMVP;

void main()
{
    vUV = aUV;
    vColor = aColor;
    gl_Position = uMVP * vec4(aPos, 0.0, 1.0);
}
)GLSL";

// Declarations that go BEFORE the shared common.glsl. These match the names
// common.glsl uses (uTex as a sampler2D parameter, etc) when it's called
// from main(). The VK frag sets up its own equivalent declarations.
static const char* s_glFragPrelude = R"GLSL(
#version 450 compatibility

in vec2 vUV;
in vec4 vColor;

uniform sampler2D uTex;

out vec4 outColor;
)GLSL";

// Epilogue: main() invokes the shared winfont_shade() provided by common.glsl.
static const char* s_glFragEpilogue = R"GLSL(
void main()
{
    outColor = winfont_shade(uTex, vUV, vColor);
}
)GLSL";

// =============================================================================
// Small helpers
// =============================================================================

static GLuint CompileStage(GLenum type, const char* src, const char* tag)
{
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);

    GLint ok = GL_FALSE;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok)
    {
        GLint len = 0;
        glGetShaderiv(s, GL_INFO_LOG_LENGTH, &len);
        std::vector<char> log((size_t)(len > 0 ? len : 1));
        glGetShaderInfoLog(s, (GLsizei)log.size(), nullptr, log.data());
        LOG_ERROR("winfont(GL): %s shader compile failed:\n%s", tag, log.data());
        glDeleteShader(s);
        return 0;
    }
    return s;
}

static GLuint LinkProgram(GLuint vs, GLuint fs)
{
    GLuint p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glLinkProgram(p);

    GLint ok = GL_FALSE;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok)
    {
        GLint len = 0;
        glGetProgramiv(p, GL_INFO_LOG_LENGTH, &len);
        std::vector<char> log((size_t)(len > 0 ? len : 1));
        glGetProgramInfoLog(p, (GLsizei)log.size(), nullptr, log.data());
        LOG_ERROR("winfont(GL): shader link failed:\n%s", log.data());
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

// =============================================================================
// Pipeline / VBO setup
// =============================================================================

bool GLFontBackend::CreatePipeline(const GLFontBackendCreateInfo& /*ci*/)
{
    // Shared shader body is embedded via winfont_common_glsl.h -- no disk
    // read, no file to ship. The ci.commonShaderPath field is unused now
    // but kept for API compat in case you want to flip back to the disk
    // version for shader hot-reload during development.
    const std::string commonSrc = winfont::kShadeBodyGLSL;

    // Assemble fragment source: prelude + embedded common body + epilogue.
    std::string fragSrc;
    fragSrc.reserve(strlen(s_glFragPrelude) + commonSrc.size() + strlen(s_glFragEpilogue) + 32);
    fragSrc += s_glFragPrelude;
    fragSrc += "\n";
    fragSrc += commonSrc;
    fragSrc += "\n";
    fragSrc += s_glFragEpilogue;

    GLuint vs = CompileStage(GL_VERTEX_SHADER, s_glVertSrc, "vert");
    if (!vs)
        return false;

    GLuint fs = CompileStage(GL_FRAGMENT_SHADER, fragSrc.c_str(), "frag");
    if (!fs)
    {
        glDeleteShader(vs);
        return false;
    }

    m_prog = LinkProgram(vs, fs);
    glDeleteShader(vs);
    glDeleteShader(fs);
    if (!m_prog)
        return false;

    m_uMVP = glGetUniformLocation(m_prog, "uMVP");
    m_uTex = glGetUniformLocation(m_prog, "uTex");

    // DSA VAO + vertex format.
    glCreateVertexArrays(1, &m_vao);

    glEnableVertexArrayAttrib(m_vao, 0);
    glVertexArrayAttribFormat(m_vao, 0, 2, GL_FLOAT, GL_FALSE,
        (GLuint)offsetof(FontVertex, x));
    glVertexArrayAttribBinding(m_vao, 0, 0);

    glEnableVertexArrayAttrib(m_vao, 1);
    glVertexArrayAttribFormat(m_vao, 1, 2, GL_FLOAT, GL_FALSE,
        (GLuint)offsetof(FontVertex, u));
    glVertexArrayAttribBinding(m_vao, 1, 0);

    glEnableVertexArrayAttrib(m_vao, 2);
    glVertexArrayAttribFormat(m_vao, 2, 4, GL_FLOAT, GL_FALSE,
        (GLuint)offsetof(FontVertex, r));
    glVertexArrayAttribBinding(m_vao, 2, 0);

    return true;
}

bool GLFontBackend::EnsureVBOCapacity(uint32_t vertCount)
{
    if (vertCount == 0)
        return true;

    if (vertCount <= m_vboCapVerts && m_vbo != 0 && m_mapped != nullptr)
        return true;

    uint32_t newCap = m_vboCapVerts ? m_vboCapVerts : 4096u;
    while (newCap < vertCount)
        newCap *= 2u;

    LOG_INFO("winfont(GL): growing VBO %u -> %u verts", m_vboCapVerts, newCap);

    // Tear down the old persistent-mapped buffer. Unmap first; storage gets
    // freed on glDeleteBuffers.
    if (m_vbo != 0)
    {
        if (m_mapped)
        {
            glUnmapNamedBuffer(m_vbo);
            m_mapped = nullptr;
        }
        glDeleteBuffers(1, &m_vbo);
        m_vbo = 0;
    }

    glCreateBuffers(1, &m_vbo);

    const GLsizeiptr bytes = (GLsizeiptr)newCap * (GLsizeiptr)sizeof(FontVertex);
    const GLbitfield storageFlags =
        GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT |
        GL_DYNAMIC_STORAGE_BIT;
    const GLbitfield mapFlags =
        GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;

    glNamedBufferStorage(m_vbo, bytes, nullptr, storageFlags);
    m_mapped = glMapNamedBufferRange(m_vbo, 0, bytes, mapFlags);
    if (!m_mapped)
    {
        LOG_ERROR("winfont(GL): glMapNamedBufferRange failed");
        glDeleteBuffers(1, &m_vbo);
        m_vbo = 0;
        return false;
    }

    // Re-bind the (new) VBO as the vertex source for the VAO.
    glVertexArrayVertexBuffer(m_vao, 0, m_vbo, 0, (GLsizei)sizeof(FontVertex));

    m_vboCapVerts = newCap;
    return true;
}

void GLFontBackend::DestroyPipeline()
{
    if (m_vbo != 0)
    {
        if (m_mapped)
        {
            glUnmapNamedBuffer(m_vbo);
            m_mapped = nullptr;
        }
        glDeleteBuffers(1, &m_vbo);
        m_vbo = 0;
    }
    if (m_vao != 0)
    {
        glDeleteVertexArrays(1, &m_vao);
        m_vao = 0;
    }
    if (m_prog != 0)
    {
        glDeleteProgram(m_prog);
        m_prog = 0;
    }
    m_uMVP = -1;
    m_uTex = -1;
    m_vboCapVerts = 0;
    m_byteTail = 0;
}

// =============================================================================
// Lifecycle
// =============================================================================

GLFontBackend::~GLFontBackend()
{
    // Without a guaranteed-current GL context we can't safely free objects
    // here. Warn if the caller forgot Shutdown().
    if (m_prog || m_vao || m_vbo || m_mapped)
    {
        LOG_ERROR("winfont(GL): ~GLFontBackend() with live GL objects. "
            "Call backend->Shutdown() before destroying.");
    }
}

bool GLFontBackend::Init(const GLFontBackendCreateInfo* inCI)
{
    GLFontBackendCreateInfo ci;
    if (inCI) ci = *inCI;

    LOG_INFO("winfont(GL)::Init: common='%s' initCap=%u",
        ci.commonShaderPath ? ci.commonShaderPath : "(null)",
        ci.initialVertexCapacity);

    if (!CreatePipeline(ci))
    {
        Shutdown();
        return false;
    }

    const uint32_t initCap = ci.initialVertexCapacity > 0 ? ci.initialVertexCapacity : 4096u;
    if (!EnsureVBOCapacity(initCap))
    {
        Shutdown();
        return false;
    }

    LOG_INFO("winfont(GL)::Init: success");
    return true;
}

void GLFontBackend::Shutdown()
{
    // Atlases are plain GL textures keyed by their name. The Font core owns
    // the lifetime contract -- it calls DestroyAtlas when the font goes
    // away. If we get here with the caller still holding AtlasIds, those
    // textures are leaked. We can't track them from here without knowing
    // which names are ours vs other subsystems'.
    DestroyPipeline();
    m_currentAtlas = 0;
    m_passOpen = false;
}

// =============================================================================
// Atlas
// =============================================================================

IFontBackend::AtlasId GLFontBackend::CreateAtlas(const uint8_t* pixels, int width, int height)
{
    if (!pixels || width <= 0 || height <= 0)
    {
        LOG_ERROR("winfont(GL): CreateAtlas invalid args");
        return 0;
    }

    GLuint tex = 0;
    glCreateTextures(GL_TEXTURE_2D, 1, &tex);
    if (!tex)
    {
        LOG_ERROR("winfont(GL): glCreateTextures failed");
        return 0;
    }

    // Single-channel coverage storage. No sRGB decode; coverage is linear.
    glTextureStorage2D(tex, 1, GL_R8, width, height);

    GLint prevUnpack = 0;
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &prevUnpack);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

    glTextureSubImage2D(tex, 0, 0, 0, width, height,
        GL_RED, GL_UNSIGNED_BYTE, pixels);

    glPixelStorei(GL_UNPACK_ALIGNMENT, prevUnpack);

    glTextureParameteri(tex, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTextureParameteri(tex, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTextureParameteri(tex, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTextureParameteri(tex, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    LOG_INFO("winfont(GL): atlas created tex=%u (%dx%d)", tex, width, height);
    return (AtlasId)tex;
}

void GLFontBackend::DestroyAtlas(AtlasId atlas)
{
    GLuint t = (GLuint)atlas;
    if (t != 0)
        glDeleteTextures(1, &t);
    if ((AtlasId)m_currentAtlas == atlas)
        m_currentAtlas = 0;
}

void GLFontBackend::BindAtlas(AtlasId atlas)
{
    // Deferred until BeginPass; track the most recent request so the pass
    // binding lines up with what the core expects.
    m_currentAtlas = (GLuint)atlas;
}

// =============================================================================
// Begin / Draw / End
// =============================================================================

void GLFontBackend::BeginPass(const Mat4& mvp, AtlasId atlas)
{
    if (!m_prog || !m_vao)
    {
        LOG_ERROR("winfont(GL): BeginPass called before Init");
        m_passOpen = false;
        return;
    }

    m_currentAtlas = (GLuint)atlas;

    // NOTE: m_byteTail is intentionally NOT reset here. The backend is
    // shared across multiple Font instances and can see several
    // Begin/End pairs per frame (one per font/role). Resetting the tail
    // on every BeginPass would let the next call's memcpy overwrite
    // the previous draw's verts while they're still in-flight on the
    // GPU, silently dropping earlier text.
    //
    // Instead we append forever within the buffer. EnsureVBOCapacity()
    // grows the buffer when we'd overrun; after a few frames the
    // capacity stabilizes at the worst-case frame size and stays
    // there. The GPU has flushed everything by the time we wrap
    // conceptually (which we don't even do -- the tail just keeps
    // climbing within the lifetime-sized buffer).

    glUseProgram(m_prog);
    glUniformMatrix4fv(m_uMVP, 1, GL_FALSE, mvp.m);
    glUniform1i(m_uTex, 0);

    glBindTextureUnit(0, m_currentAtlas);

    glBindVertexArray(m_vao);

    glDisable(GL_DEPTH_TEST);
    // Alpha blends with ONE / ONE_MINUS_SRC_ALPHA, as the Vulkan winfont
    // pipeline does: text drawn into the opaque scene target (the
    // platformer's HUD) leaves it opaque.
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

    // Save caller's scissor state so EndPass() can restore it. winfont only
    // ever toggles scissor, never viewport, so we leave the viewport alone.
    m_scissorWasEnabled = (glIsEnabled(GL_SCISSOR_TEST) == GL_TRUE);
    glGetIntegerv(GL_SCISSOR_BOX, m_prevScissorBox);

    m_passOpen = true;
}

void GLFontBackend::DrawGeometry(const FontVertex* vertices, size_t count)
{
    if (!m_passOpen || !vertices || count == 0)
        return;

    const size_t flushBytes = count * sizeof(FontVertex);

    // How many verts would live in the VBO after we append this batch?
    // Grow to cover that so we don't clobber in-flight data from earlier
    // DrawGeometry calls within the same BeginPass..EndPass.
    const uint32_t neededVerts =
        (uint32_t)((m_byteTail / sizeof(FontVertex)) + count);

    if (!EnsureVBOCapacity(neededVerts))
        return;

    const size_t capBytes = (size_t)m_vboCapVerts * sizeof(FontVertex);
    if (m_byteTail + flushBytes > capBytes)
    {
        LOG_ERROR("winfont(GL): DrawGeometry would overrun VBO (tail=%zu+flush=%zu cap=%zu); dropping",
            m_byteTail, flushBytes, capBytes);
        return;
    }

    memcpy((uint8_t*)m_mapped + m_byteTail, vertices, flushBytes);

    const GLint firstVert = (GLint)(m_byteTail / sizeof(FontVertex));
    m_byteTail += flushBytes;

    glDrawArrays(GL_TRIANGLES, firstVert, (GLsizei)count);
    UIDrawGPUStats::Draw();
}

void GLFontBackend::EndPass()
{
    if (!m_passOpen)
        return;

    glBindVertexArray(0);
    glUseProgram(0);

    // Restore the caller's scissor state so subsequent non-winfont rendering
    // isn't surprised by a leftover scissor we left enabled.
    if (m_scissorWasEnabled)
    {
        glEnable(GL_SCISSOR_TEST);
        glScissor(m_prevScissorBox[0], m_prevScissorBox[1],
                  m_prevScissorBox[2], m_prevScissorBox[3]);
    }
    else
    {
        glDisable(GL_SCISSOR_TEST);
    }

    m_passOpen = false;
}

// =============================================================================
// Scissor
// =============================================================================

void GLFontBackend::SetScissor(int x, int y, int w, int h)
{
    // Core hands us y-up GL-style coords already, in canvas pixels. Scale to
    // the real framebuffer (1.0 in the RT pass; window/canvas in the native-res
    // UI pass, where the compositor's glViewport already covers the window).
    if (w < 0) w = 0;
    if (h < 0) h = 0;

    glEnable(GL_SCISSOR_TEST);
    glScissor((GLint)((float)x * m_fbScaleX + 0.5f),
              (GLint)((float)y * m_fbScaleY + 0.5f),
              (GLsizei)((float)w * m_fbScaleX + 0.5f),
              (GLsizei)((float)h * m_fbScaleY + 0.5f));
}

void GLFontBackend::DisableScissor()
{
    glDisable(GL_SCISSOR_TEST);
}

void GLFontBackend::SetFramebufferScale(float sx, float sy)
{
    m_fbScaleX = (sx > 0.0f) ? sx : 1.0f;
    m_fbScaleY = (sy > 0.0f) ? sy : 1.0f;
}

// =============================================================================
// UseGL convenience
// =============================================================================

GLFontBackend* UseGL(const GLFontBackendCreateInfo* ci)
{
    auto* b = new GLFontBackend();
    if (!b->Init(ci))
    {
        LOG_ERROR("winfont(GL): UseGL Init failed");
        delete b;
        return nullptr;
    }
    SetDefaultBackend(b);
    return b;
}

} // namespace winfont
