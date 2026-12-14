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

// Steps shared by both backends. The font backend is created and Init'ed by
// the caller first, because baking a font creates its atlas through it.
static bool GuiInit(Gui& g, winfont::IFontBackend& fontBackend, const char* ttf)
{
    RegisterAllScreenThemes();                 // default, windows-light, windows-dark
    SetActiveScreenTheme("windows-dark");      // fills g_screenTheme and g_uiTheme
    UIInput_SetSampler(SampleInput);           // the host's input sample

    g.fonts.CreateAll();
    g.fonts.SetBackendAll(&fontBackend);
    g.fonts.SetYDownAll(true);                 // the UI canvas is Y-down
    if (!g.fonts.InitUI(18, ttf) || !g.fonts.InitHUD(16, ttf) ||
        !g.fonts.InitTitle(30, ttf) || !g.fonts.InitDebug(14, ttf))
        return false;
    g.styles.ResetDefaults();

    g.ui.Bind(g.input, g_uiTheme, g.fonts);
    g.ui.SetLayoutPath("ui_layout.json");      // window positions are saved here
    return true;
}

// One frame of widgets; the same for both backends. w and h are the canvas
// size in UI pixels.
static void GuiBuild(Gui& g, int w, int h, float dt)
{
    g.input.BeginFrame(false, w, h);           // reads the sampler; maps client pixels to w x h
    // With the input module: UIInputMapperAdapter_Fill(g.input);
    g.ui.SetCanvasSize(Vec2((float)w, (float)h));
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

// Vulkan. ctx is the vk_core context, f the VkFrame from VK_BeginFrame, and the
// screen pass is already open (VK_BeginScreenPass or VK_EnsureScreenPass).
static void GuiFrameVk(Gui& g, UIRendererVK& renderer, winfont::VulkanFontBackend& fontBackend,
                       VkContext& ctx, const VkFrame& f, int w, int h, float dt)
{
    renderer.SetFrameContext(ctx, f.cmd, f.imageIndex, f.frameIndex);
    fontBackend.SetFrameContext(ctx, f.cmd, f.imageIndex, f.frameIndex);
    renderer.SetScreenSize(w, h);
    renderer.SetFramebufferScale(1.f, 1.f);    // framebuffer pixels per canvas pixel
    fontBackend.SetFramebufferScale(1.f, 1.f);
    GuiBuild(g, w, h, dt);
    renderer.Render(g.ui.DrawList(), g.fonts, g.styles,
                    aae::math::ortho(0.f, (float)w, (float)h, 0.f, -1.f, 1.f));
}

// OpenGL, with the host's context current.
static void GuiFrameGl(Gui& g, UIRendererGL& renderer, winfont::GLFontBackend& fontBackend,
                       int w, int h, float dt)
{
    fontBackend.OnFrameBegin();                // resets the font vertex buffer tail
    renderer.SetScreenSize(w, h);
    renderer.SetFramebufferScale(1.f, 1.f);
    fontBackend.SetFramebufferScale(1.f, 1.f);
    GuiBuild(g, w, h, dt);
    renderer.Render(g.ui.DrawList(), g.fonts, g.styles,
                    aae::math::ortho(0.f, (float)w, (float)h, 0.f, -1.f, 1.f));
}

// Start-up and shutdown order, Vulkan: font backend Init, renderer Init, GuiInit;
// shutdown is the reverse (UIAtlas_ShutdownAll first, then fonts.Destroy(),
// renderer.Shutdown(ctx), fontBackend.Shutdown(ctx), VK_Shutdown).
static bool StartVk(Gui& g, UIRendererVK& renderer, winfont::VulkanFontBackend& fontBackend,
                    VkContext& ctx, const char* ttf)
{
    return fontBackend.Init(ctx) && renderer.Init(ctx) && GuiInit(g, fontBackend, ttf);
}

static bool StartGl(Gui& g, UIRendererGL& renderer, winfont::GLFontBackend& fontBackend, const char* ttf)
{
    return fontBackend.Init() && renderer.Init() && GuiInit(g, fontBackend, ttf);
}

static void StopVk(Gui& g, UIRendererVK& renderer, winfont::VulkanFontBackend& fontBackend, VkContext& ctx)
{
    UIAtlas_ShutdownAll();
    g.fonts.Destroy();
    renderer.Shutdown(ctx);
    fontBackend.Shutdown(ctx);
}

// Keeps the example functions referenced so /W4 does not warn about unused statics.
void ReadmeExampleEntryPoints()
{
    (void)&StartVk; (void)&StartGl; (void)&StopVk; (void)&GuiFrameVk; (void)&GuiFrameGl;
}
