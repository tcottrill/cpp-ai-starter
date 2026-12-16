// SPDX-License-Identifier: MIT
// readme_example.cpp - the frame-loop sketches of gui/README.md, copied
// verbatim below, so the test script can prove they still compile against the
// headers (compile only, never linked or run; warnings are errors). When the
// README sketch changes, copy it here again; when this file has to change to
// compile, change the README.
//
// readme_stub/gui_gl_loader.h stands in for the host's own OpenGL loader
// header, only so the GL headers can be parsed here.
#include <cstdint>

#include "MathUtils.h"
#include "rect2d.h"
#include "screen_theme.h"
#include "ui_atlas_cache.h"
#include "ui_context.h"
#include "ui_input.h"
#include "ui_platform.h"
#include "ui_renderer_gl.h"
#include "ui_renderer_vk.h"
#include "winfont.h"
#include "winfont_backend_gl.h"
#include "winfont_backend_vk.h"
#include "winfont_textbox.h"

// ---- README: "A minimal frame loop" -----------------------------------------

// The host fills one input sample per frame: pointer in client pixels, buttons,
// wheel counter, client size, modifier bits, a clock in seconds.
static UIInputSample g_sample;
static UIInputSample SampleInput(bool /*asOpenGLCoords*/) { return g_sample; }

struct Gui
{
    UIInputState input;
    UIContext    ui;
    UIFontSet    fonts;
    GameTextStyles styles;
    bool         checked = false;
};

// Steps shared by both backends. The font backend is created, Init'ed and made
// winfont's default backend by the caller first (winfont::UseVK or UseGL),
// because baking a font creates its atlas through that default backend.
static bool GuiInit(Gui& g, const char* ttf)
{
    RegisterAllScreenThemes();                 // default, windows-light, windows-dark
    SetActiveScreenTheme("windows-dark");      // fills g_screenTheme and g_uiTheme
    UIInput_SetSampler(SampleInput);           // the host's input sample

    g.fonts.CreateAll();                       // the fonts use winfont's default backend (or call SetBackendAll(&backend) here)
    g.fonts.SetYDownAll(true);                 // the UI canvas is Y-down
    g.fonts.SetQualityAll(UIFontQuality());    // the tuned text look; without it fonts keep winfont's older defaults
    if (!g.fonts.InitUI(18, ttf) || !g.fonts.InitHUD(16, ttf) ||
        !g.fonts.InitTitle(30, ttf) || !g.fonts.InitDebug(14, ttf))
        return false;
    g.styles.ResetDefaults();

    g.ui.Bind(g.input, g_uiTheme, g.fonts);
    g.ui.SetLayoutPath("ui_layout.json");      // window positions are saved here
    return true;
}

// One frame of widgets; the same for both backends. canvasW and canvasH are the
// canvas size in UI pixels (also given to SetCanvasSize and BeginFrame).
static void GuiBuild(Gui& g, int canvasW, int canvasH, float dt)
{
    g.input.BeginFrame(false, canvasW, canvasH);           // reads the sampler; maps client pixels to canvasW x canvasH
    // With the input module: UIInputMapperAdapter_Fill(g.input);
    g.ui.SetCanvasSize(Vec2((float)canvasW, (float)canvasH));
    g.ui.Begin(dt);
    if (g.ui.BeginWindow("Hello", Rect2D(40.f, 40.f, 320.f, 200.f), UIWindow_Movable))
    {
        g.ui.Label("Hello from gui");
        g.ui.Checkbox("Enabled", g.checked);
        if (g.ui.Button("Quit")) { /* the host's quit request */ }
    }
    g.ui.EndWindow();
    g.ui.End();
}

// Vulkan, once per frame: after VK_BeginFrame (f is its VkFrame), before the first
// Render of the frame. Call it exactly once; a second call after a Render resets the
// vertex write heads and the next draws overwrite vertices the first ones still read.
static void GuiBeginFrameVk(UIRendererVK& renderer, winfont::VulkanFontBackend& fontBackend,
                            VkContext& ctx, const VkFrame& f, int canvasW, int canvasH)
{
    renderer.SetFrameContext(ctx, f.cmd, f.imageIndex, f.frameIndex);
    fontBackend.SetFrameContext(ctx, f.cmd, f.imageIndex, f.frameIndex);
    renderer.SetScreenSize(canvasW, canvasH);              // the canvas size in UI pixels, not the swapchain size
    fontBackend.SetScreenSize(canvasW, canvasH);           // the canvas size again; not taken from the renderer
}

// Vulkan, once per draw list, with the screen pass open (VK_BeginScreenPass or
// VK_EnsureScreenPass). sx and sy are framebuffer pixels per canvas pixel.
static void GuiDrawVk(Gui& g, UIRendererVK& renderer, winfont::VulkanFontBackend& fontBackend,
                      int canvasW, int canvasH, float sx, float sy, float dt)
{
    renderer.SetFramebufferScale(sx, sy);
    fontBackend.SetFramebufferScale(sx, sy);
    GuiBuild(g, canvasW, canvasH, dt);
    renderer.Render(g.ui.DrawList(), g.fonts, g.styles,
                    aae::math::ortho(0.f, (float)canvasW, (float)canvasH, 0.f, -1.f, 1.f));
    renderer.SetFramebufferScale(1.f, 1.f);    // back to 1:1 for later draws in the frame
    fontBackend.SetFramebufferScale(1.f, 1.f);
}

// OpenGL, once per frame, before the first draw.
static void GuiBeginFrameGl(UIRendererGL& renderer, winfont::GLFontBackend& fontBackend, int canvasW, int canvasH)
{
    fontBackend.OnFrameBegin();                // resets the font vertex buffer tail
    renderer.SetScreenSize(canvasW, canvasH);
}

// OpenGL, once per draw list, with the host's context current.
static void GuiDrawGl(Gui& g, UIRendererGL& renderer, winfont::GLFontBackend& fontBackend,
                      int canvasW, int canvasH, float sx, float sy, float dt)
{
    renderer.SetFramebufferScale(sx, sy);
    fontBackend.SetFramebufferScale(sx, sy);
    GuiBuild(g, canvasW, canvasH, dt);
    renderer.Render(g.ui.DrawList(), g.fonts, g.styles,
                    aae::math::ortho(0.f, (float)canvasW, (float)canvasH, 0.f, -1.f, 1.f));
    renderer.SetFramebufferScale(1.f, 1.f);
    fontBackend.SetFramebufferScale(1.f, 1.f);
}

// Start-up and shutdown order, Vulkan: font backend (UseVK), renderer Init, GuiInit;
// shutdown is the reverse (UIAtlas_ShutdownAll first, then fonts.Destroy(),
// renderer.Shutdown(ctx), fontBackend.Shutdown(ctx), winfont::Shutdown(), VK_Shutdown).
// winfont's default-backend slot owns the font backend UseVK / UseGL made.
static bool StartVk(Gui& g, UIRendererVK& renderer, winfont::VulkanFontBackend*& fontBackend,
                    VkContext& ctx, const char* ttf)
{
    fontBackend = winfont::UseVK(ctx);
    return fontBackend && renderer.Init(ctx) && GuiInit(g, ttf);
}

static bool StartGl(Gui& g, UIRendererGL& renderer, winfont::GLFontBackend*& fontBackend, const char* ttf)
{
    fontBackend = winfont::UseGL();
    return fontBackend && renderer.Init() && GuiInit(g, ttf);
}

static void StopVk(Gui& g, UIRendererVK& renderer, winfont::VulkanFontBackend& fontBackend, VkContext& ctx)
{
    UIAtlas_ShutdownAll();
    g.fonts.Destroy();
    renderer.Shutdown(ctx);
    fontBackend.Shutdown(ctx);
    winfont::Shutdown();                       // deletes the backend UseVK made; fontBackend is dangling now
}

static void StopGl(Gui& g, UIRendererGL& renderer, winfont::GLFontBackend& fontBackend)
{
    UIAtlas_ShutdownAll();
    g.fonts.Destroy();
    renderer.Shutdown();
    fontBackend.Shutdown();
    winfont::Shutdown();                       // deletes the backend UseGL made; fontBackend is dangling now
}

// Keeps the example functions referenced so /W4 does not warn about unused statics.
void ReadmeExampleEntryPoints()
{
    (void)&StartVk; (void)&StartGl; (void)&StopVk; (void)&StopGl; (void)&GuiBeginFrameVk; (void)&GuiDrawVk;
    (void)&GuiBeginFrameGl; (void)&GuiDrawGl;
}
