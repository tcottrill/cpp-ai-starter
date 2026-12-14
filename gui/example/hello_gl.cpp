// SPDX-License-Identifier: MIT
// hello_gl.cpp - the OpenGL 4.5 backend of hello_gui. The window module gives a
// window with a private device context; this file picks an sRGB-capable pixel
// format, makes a 4.5 core debug context through WGL, loads the functions with
// the generated loader (aae_gl, aae_wgl) and drives the gui module's OpenGL
// renderer, font backend and texture loader. Windows only.
#include "gui_gl_loader.h"   // the generated loader; must precede any other GL header
#include "aae_wgl.h"

#include <cstdint>
#include <cstdio>
#include <cstring>

#include "hello_backend.h"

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
            if (!CreateContext(static_cast<HWND>(window.NativeHandle())))
                return false;
            // The context is current: the font backend, then the renderer.
            // UseGL makes the font backend the process-wide default (see hello_vk.cpp).
            fontBackend_ = winfont::UseGL();
            if (!fontBackend_ || !renderer_.Init())
                return false;
            contextUp_ = true;
            return true;
        }

        UITextureBackend* TextureBackend() override { return UITextureGL_Backend(); }
        void OnResize() override {}   // the default framebuffer follows the window by itself

        bool BeginFrame(int canvasW, int canvasH) override
        {
            if (!contextUp_ || canvasW <= 0 || canvasH <= 0)
                return false;   // minimized: there is no framebuffer to draw into
            width_ = canvasW;
            height_ = canvasH;

            // The viewport is the real size of the target in pixels; the renderer
            // never sets it. Here canvas and target are the same size.
            glViewport(0, 0, canvasW, canvasH);
            glEnable(GL_FRAMEBUFFER_SRGB);   // colours are linear; the framebuffer encodes
            glDisable(GL_SCISSOR_TEST);
            glClearColor(0.012f, 0.016f, 0.028f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);

            fontBackend_->OnFrameBegin();     // once per frame, before any text
            renderer_.SetScreenSize(canvasW, canvasH);
            renderer_.SetFramebufferScale(1.f, 1.f);
            fontBackend_->SetFramebufferScale(1.f, 1.f);
            frameOpen_ = true;
            return true;
        }

        void Render(UIDrawList& list, UIFontSet& fonts, const GameTextStyles& styles,
                    int canvasW, int canvasH) override
        {
            if (!frameOpen_)
                return;
            renderer_.Render(list, fonts, styles,
                             aae::math::ortho(0.f, static_cast<float>(canvasW),
                                              static_cast<float>(canvasH), 0.f, -1.f, 1.f));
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
            if (hglrc_ == nullptr)
                return;
            // The context must still be current while the GL objects go.
            renderer_.Shutdown();
            if (fontBackend_)
                fontBackend_->Shutdown();
            fontBackend_ = nullptr;
            winfont::Shutdown();   // deletes the default backend UseGL installed
            CountGlErrors();
            wglMakeCurrent(nullptr, nullptr);
            wglDeleteContext(hglrc_);
            hglrc_ = nullptr;
            contextUp_ = false;
        }

        int ProblemCount() const override { return problems_; }
        const char* Describe() const override { return describe_; }

    private:
        // ---- context creation ------------------------------------------------
        bool CreateContext(HWND hwnd)
        {
            hdc_ = GetDC(hwnd);   // the class owns its DC, so this is the one DC
            if (!hdc_)
            {
                LOG_ERROR("OpenGL: no device context for the window");
                return false;
            }

            // The WGL extension functions can only be fetched with a context
            // current, and a window's pixel format can be set only once. So a
            // throwaway window (a built-in "STATIC" control, no window procedure of
            // ours) carries a legacy context that is used to look the functions up.
            HWND dummy = CreateWindowExA(0, "STATIC", "gl probe", WS_OVERLAPPED, 0, 0, 16, 16,
                                         nullptr, nullptr, GetModuleHandleA(nullptr), nullptr);
            if (!dummy)
            {
                LOG_ERROR("OpenGL: cannot create the probe window");
                return false;
            }
            HDC dummyDc = GetDC(dummy);
            PIXELFORMATDESCRIPTOR legacy{};
            legacy.nSize = sizeof(legacy);
            legacy.nVersion = 1;
            legacy.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
            legacy.iPixelType = PFD_TYPE_RGBA;
            legacy.cColorBits = 32;
            legacy.cAlphaBits = 8;
            legacy.iLayerType = PFD_MAIN_PLANE;
            const int legacyFormat = ChoosePixelFormat(dummyDc, &legacy);
            HGLRC probe = nullptr;
            if (legacyFormat != 0 && SetPixelFormat(dummyDc, legacyFormat, &legacy))
                probe = wglCreateContext(dummyDc);
            if (probe && wglMakeCurrent(dummyDc, probe))
                aaewgl_load(dummyDc);
            const bool haveArb = wglChoosePixelFormatARB != nullptr && wglCreateContextAttribsARB != nullptr;
            // The ARB and EXT names of this extension share one attribute value
            // (0x20A9); some drivers list only the EXT name.
            const bool haveSrgb = haveArb && (aaewgl_has_extension("WGL_ARB_framebuffer_sRGB") ||
                                              aaewgl_has_extension("WGL_EXT_framebuffer_sRGB"));
            int format = 0;
            if (haveArb)
            {
                const int attribs[] = {
                    WGL_DRAW_TO_WINDOW_ARB, 1, WGL_SUPPORT_OPENGL_ARB, 1, WGL_DOUBLE_BUFFER_ARB, 1,
                    WGL_ACCELERATION_ARB, WGL_FULL_ACCELERATION_ARB,
                    WGL_PIXEL_TYPE_ARB, WGL_TYPE_RGBA_ARB, WGL_COLOR_BITS_ARB, 32, WGL_ALPHA_BITS_ARB, 8,
                    haveSrgb ? WGL_FRAMEBUFFER_SRGB_CAPABLE_ARB : 0, haveSrgb ? 1 : 0,
                    0 };
                UINT count = 0;
                if (!wglChoosePixelFormatARB(dummyDc, attribs, nullptr, 1, &format, &count) || count == 0)
                    format = 0;
            }
            wglMakeCurrent(nullptr, nullptr);
            if (probe)
                wglDeleteContext(probe);
            ReleaseDC(dummy, dummyDc);
            DestroyWindow(dummy);

            if (!haveArb || format == 0)
            {
                LOG_ERROR("OpenGL: WGL_ARB_pixel_format / WGL_ARB_create_context are not available");
                return false;
            }
            PIXELFORMATDESCRIPTOR chosen{};
            DescribePixelFormat(hdc_, format, sizeof(chosen), &chosen);
            if (!SetPixelFormat(hdc_, format, &chosen))
            {
                LOG_ERROR("OpenGL: SetPixelFormat failed (error %lu)", GetLastError());
                return false;
            }

            const int contextAttribs[] = {
                WGL_CONTEXT_MAJOR_VERSION_ARB, 4, WGL_CONTEXT_MINOR_VERSION_ARB, 5,
                WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_CORE_PROFILE_BIT_ARB,
                WGL_CONTEXT_FLAGS_ARB, WGL_CONTEXT_DEBUG_BIT_ARB,
                0 };
            hglrc_ = wglCreateContextAttribsARB(hdc_, nullptr, contextAttribs);
            if (!hglrc_ || !wglMakeCurrent(hdc_, hglrc_))
            {
                LOG_ERROR("OpenGL: cannot make an OpenGL 4.5 core context (error %lu)", GetLastError());
                return false;
            }
            aaegl_load_default();
            if (!AAEGL_AT_LEAST(4, 5))
            {
                LOG_ERROR("OpenGL 4.5 is required, the driver gave %d.%d", aaegl_major, aaegl_minor);
                return false;
            }
            if (wglSwapIntervalEXT)
                wglSwapIntervalEXT(1);

            bool debugOn = false;
            if (glDebugMessageCallback)
            {
                glEnable(GL_DEBUG_OUTPUT);
                glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
                glDebugMessageCallback(&OpenGLBackend::DebugThunk, this);
                debugOn = true;
            }
            if (!haveSrgb)
                LOG_WARN("OpenGL: the default framebuffer is not sRGB-capable; the output will be too dark");
            std::snprintf(describe_, sizeof(describe_), "OpenGL %s, %s, sRGB framebuffer %s, debug output %s",
                          reinterpret_cast<const char*>(glGetString(GL_VERSION)),
                          reinterpret_cast<const char*>(glGetString(GL_RENDERER)),
                          haveSrgb ? "capable" : "NOT capable", debugOn ? "on" : "off");
            return true;
        }

        static void APIENTRY DebugThunk(GLenum /*source*/, GLenum type, GLuint id, GLenum severity,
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
        HDC hdc_ = nullptr;
        HGLRC hglrc_ = nullptr;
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
