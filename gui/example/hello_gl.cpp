// SPDX-License-Identifier: MIT
// hello_gl.cpp - the OpenGL 4.5 backend of hello_gui. The platform file
// (hello_platform.h) makes the context and chooses an sRGB-capable default
// framebuffer: WGL on Windows, the window module's GLX or EGL context on Linux.
// This file checks what it got, turns on debug output and the sRGB conversion,
// and drives the gui module's OpenGL renderer, font backend and texture loader
// with the generated loader (aae_gl). It includes no OS header.
#include "gui_gl_loader.h"   // the generated loader; must precede any other GL header

#include <cstdint>
#include <cstdio>
#include <cstring>

#include "hello_backend.h"
#include "hello_platform.h"

#include "MathUtils.h"
#include "sys_log.h"
#include "sys_window.h"
#include "ui_renderer_gl.h"
#include "ui_texture_gl.h"
#include "winfont_backend_gl.h"

namespace
{
    class OpenGLBackend final : public IHelloBackend
    {
    public:
        const char* Name() const override { return "gl"; }

        bool Init(ISystemWindow& window, bool /*validation*/) override
        {
            window_ = &window;
            if (!CreateContext(window))
                return false;
            // The context is current: the font backend, then the renderer.
            // UseGL makes the font backend the process-wide default (see hello_vk.cpp).
            fontBackend_ = winfont::UseGL();
            if (!fontBackend_ || !renderer_.Init())
                return false;
            renderer_.SetSmoothShapes(true);
            contextUp_ = true;
            return true;
        }

        UITextureBackend* TextureBackend() override { return UITextureGL_Backend(); }
        void OnResize() override {}   // the default framebuffer follows the window by itself

        bool BeginFrame(int canvasW, int canvasH, int targetW, int targetH) override
        {
            if (!contextUp_ || canvasW <= 0 || canvasH <= 0)
                return false;   // minimized: there is no framebuffer to draw into
            width_ = targetW;
            height_ = targetH;

            // The viewport is the real size of the target in pixels; the renderer
            // never sets it. The canvas is this size divided by the UI scale.
            glViewport(0, 0, targetW, targetH);
            glEnable(GL_FRAMEBUFFER_SRGB);   // colours are linear; the framebuffer encodes
            glDisable(GL_SCISSOR_TEST);
            glClearColor(0.012f, 0.016f, 0.028f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);

            fontBackend_->OnFrameBegin();     // once per frame, before any text
            renderer_.SetScreenSize(canvasW, canvasH);
            const float sx = static_cast<float>(targetW) / static_cast<float>(canvasW);
            const float sy = static_cast<float>(targetH) / static_cast<float>(canvasH);
            renderer_.SetFramebufferScale(sx, sy);
            fontBackend_->SetFramebufferScale(sx, sy);
            frameOpen_ = true;
            return true;
        }

        void Render(UIDrawList& list, UIFontSet& fonts, const GameTextStyles& styles,
                    float spanW, float spanH) override
        {
            if (!frameOpen_)
                return;
            renderer_.Render(list, fonts, styles, aae::math::ortho(0.f, spanW, spanH, 0.f, -1.f, 1.f));
        }

        bool EndFrame(HelloImage* shot) override
        {
            if (!frameOpen_)
                return false;
            frameOpen_ = false;

            bool ok = true;
            if (shot)
                ok = Capture(*shot);
            CountGlErrors();
            window_->Presentation()->SwapBuffers();
            return ok;
        }

        void Shutdown() override
        {
            if (!haveContext_)
                return;
            // The context must still be current while the GL objects go.
            renderer_.Shutdown();
            if (fontBackend_)
                fontBackend_->Shutdown();
            fontBackend_ = nullptr;
            winfont::Shutdown();   // deletes the default backend UseGL installed
            CountGlErrors();
            hello_platform::DestroyGlContext();
            haveContext_ = false;
            contextUp_ = false;
        }

        int ProblemCount() const override { return problems_; }
        const char* Describe() const override { return describe_; }

    private:
        // ---- context creation ------------------------------------------------
        bool CreateContext(ISystemWindow& window)
        {
            // The platform makes the context current (and, on Windows, picks the
            // pixel format) and loads the generated loader for it.
            hello_platform::GlContextInfo info;
            if (!hello_platform::CreateGlContext(window, info))
            {
                LOG_ERROR("%s", info.error.c_str());
                return false;
            }
            haveContext_ = true;
            if (!AAEGL_AT_LEAST(4, 5))
            {
                const char* renderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
                LOG_ERROR("OpenGL 4.5 is required, the driver gave %d.%d (%s)", aaegl_major, aaegl_minor,
                          renderer ? renderer : "unknown renderer");
                return false;
            }
            hello_platform::SetSwapInterval(1);

            bool debugOn = false;
            if (glDebugMessageCallback)
            {
                glEnable(GL_DEBUG_OUTPUT);
                glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
                glDebugMessageCallback(&OpenGLBackend::DebugThunk, this);
                debugOn = true;
            }
            if (!info.srgbCapable)
                LOG_WARN("OpenGL: the default framebuffer is not sRGB-capable; the output will be too dark");
            std::snprintf(describe_, sizeof(describe_), "OpenGL %s, %s, sRGB framebuffer %s, debug output %s",
                          reinterpret_cast<const char*>(glGetString(GL_VERSION)),
                          reinterpret_cast<const char*>(glGetString(GL_RENDERER)),
                          info.srgbCapable ? "capable" : "NOT capable", debugOn ? "on" : "off");
            return true;
        }

        static void AAEGL_APIENTRY DebugThunk(GLenum /*source*/, GLenum type, GLuint id, GLenum severity,
                                        GLsizei /*length*/, const GLchar* message, const void* user)
        {
            if (severity == GL_DEBUG_SEVERITY_NOTIFICATION)
                return;
            auto* self = static_cast<OpenGLBackend*>(const_cast<void*>(user));
            const bool error = type == GL_DEBUG_TYPE_ERROR || severity == GL_DEBUG_SEVERITY_HIGH;
            if (error)
            {
                ++self->problems_;
                LOG_ERROR("OpenGL debug message %u: %s", id, message);
            }
            else if (type == GL_DEBUG_TYPE_PERFORMANCE)
            {
                // The screenshot read-back stalls the pipeline on purpose.
                LOG_INFO("OpenGL performance note %u: %s", id, message);
            }
            else
            {
                LOG_WARN("OpenGL debug message %u: %s", id, message);
            }
        }

        void CountGlErrors()
        {
            for (int guard = 0; guard < 16; ++guard)
            {
                const GLenum err = glGetError();
                if (err == GL_NO_ERROR)
                    break;
                ++problems_;
                LOG_ERROR("glGetError returned 0x%04X", static_cast<unsigned>(err));
            }
        }

        // The back buffer, flipped to top row first. Reading is done with the sRGB
        // write conversion off so the bytes are the ones the framebuffer holds.
        bool Capture(HelloImage& out)
        {
            std::vector<uint8_t> bottomUp(static_cast<size_t>(width_) * height_ * 4);
            glDisable(GL_FRAMEBUFFER_SRGB);
            glReadBuffer(GL_BACK);
            glPixelStorei(GL_PACK_ALIGNMENT, 1);
            glReadPixels(0, 0, width_, height_, GL_RGBA, GL_UNSIGNED_BYTE, bottomUp.data());
            glEnable(GL_FRAMEBUFFER_SRGB);
            const GLenum readError = glGetError();
            if (readError != GL_NO_ERROR)
            {
                ++problems_;
                LOG_ERROR("the back buffer could not be read (glGetError 0x%04X)", static_cast<unsigned>(readError));
                return false;
            }
            out.w = width_;
            out.h = height_;
            out.rgba.resize(bottomUp.size());
            const size_t row = static_cast<size_t>(width_) * 4;
            for (int y = 0; y < height_; ++y)
                std::memcpy(&out.rgba[static_cast<size_t>(y) * row],
                            &bottomUp[static_cast<size_t>(height_ - 1 - y) * row], row);
            return true;
        }

        ISystemWindow* window_ = nullptr;
        bool haveContext_ = false;     // the platform made a context; Shutdown destroys it
        UIRendererGL renderer_;
        winfont::GLFontBackend* fontBackend_ = nullptr;   // owned by winfont's default slot
        bool contextUp_ = false;
        bool frameOpen_ = false;
        int width_ = 0, height_ = 0;
        int problems_ = 0;
        char describe_[256] = "OpenGL";
    };
}

std::unique_ptr<IHelloBackend> CreateOpenGLBackend()
{
    return std::make_unique<OpenGLBackend>();
}
