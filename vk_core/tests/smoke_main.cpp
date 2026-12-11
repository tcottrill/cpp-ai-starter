// SPDX-License-Identifier: MIT
// smoke_main.cpp - the windowed smoke test of vk_core: one scenario per run.
//
//   smoke <scenario> [--validation] [--verbose]
//
// Exit code 0 PASS, 1 FAIL, 77 SKIP; prints exactly one line
// "PASS|FAIL|SKIP <scenario>[: reason]" (a FAIL adds the captured log lines
// before it). SKIP only where the desktop refuses focus or the surface lacks
// TRANSFER_SRC (no readback, decided only by ReadbackRefused), or a device or
// platform limitation named as such in the reason (no 4x MSAA, no window
// operation, a minimized window with a non-zero drawable).
//
// --validation enables the Khronos layer with synchronization validation; any
// validation error fails the scenario, and a scenario that ran without the
// layer (not installed) is a SKIP, not a PASS. Every scenario must pass
// without it too: validation changes timing and can hide frame races.
//
// Each scenario opens one small window, checks real pixels through
// VK_ReadbackFrameRGBA8, and closes the window on every path out.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "smoke_scenarios_port.h"   // more scenarios, listed in kScenarios below
#include "smoke_support.h"
#include "sys_window.h"
#include "vk_internal.h"   // test hooks: swapchain and slot-rebuild counts, last texture sampler

using namespace smoke;

namespace {

const VkScreenPassInfo kBlack{};

void SetEnv(const char* name, const char* value)
{
#ifdef _WIN32
    _putenv_s(name, value ? value : "");
#else
    if (value) setenv(name, value, 1); else unsetenv(name);
#endif
}

std::vector<VkSurfaceFormatKHR> SurfaceFormats(const VkContext& ctx)
{
    uint32_t n = 0;
    ctx.vkGetPhysicalDeviceSurfaceFormatsKHR_(ctx.phys, ctx.surface, &n, nullptr);
    std::vector<VkSurfaceFormatKHR> f(n);
    if (n)
        ctx.vkGetPhysicalDeviceSurfaceFormatsKHR_(ctx.phys, ctx.surface, &n, f.data());
    f.resize(n);
    return f;
}

std::vector<VkPresentModeKHR> PresentModes(const VkContext& ctx)
{
    uint32_t n = 0;
    ctx.vkGetPhysicalDeviceSurfacePresentModesKHR_(ctx.phys, ctx.surface, &n, nullptr);
    std::vector<VkPresentModeKHR> m(n);
    if (n)
        ctx.vkGetPhysicalDeviceSurfacePresentModesKHR_(ctx.phys, ctx.surface, &n, m.data());
    m.resize(n);
    return m;
}

bool Offers(const std::vector<VkSurfaceFormatKHR>& fmts, VkFormat a, VkFormat b)
{
    for (const VkSurfaceFormatKHR& f : fmts)
        if ((f.format == a || f.format == b) && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
            return true;
    return false;
}

bool KeyIs(const VkContext& ctx, VkFormat c, VkFormat d, uint32_t s)
{
    const VkPipelineKey k = VK_ActivePipelineKey(ctx);
    return k.color == c && k.depth == d && k.samples == s;
}

// The depth format needs a live context; a throwaway one finds it.
VkFormat FindDepthFormat()
{
    VkContext probe;
    if (!InitContext(probe, BaseInfo()))
        return VK_FORMAT_UNDEFINED;
    const VkFormat f = VK_FindDepthFormat(probe, false);
    ShutdownContext(probe);
    if (f == VK_FORMAT_UNDEFINED)
        Fail("VK_FindDepthFormat found no depth format");
    return f;
}

// A big triangle that covers the whole viewport at depth z.
void Cover(float pos[3][3], float z)
{
    const float p[3][3] = { { -1.0f, -1.0f, z }, { 3.0f, -1.0f, z }, { -1.0f, 3.0f, z } };
    std::memcpy(pos, p, sizeof(p));
}

// Ten frames that must all return Skipped without blocking.
bool SkippedQuickly(VkContext& ctx, const char* what)
{
    for (int i = 0; i < 10; ++i) {
        VkFrame f;
        const double t0 = NowMs();
        const VkFrameStatus s = VK_BeginFrame(ctx, f);
        const double ms = NowMs() - t0;
        if (s != VkFrameStatus::Skipped) {
            if (s == VkFrameStatus::Ok)
                VK_EndFrame(ctx, f);
            Fail("%s: VK_BeginFrame returned %s while minimized", what, s == VkFrameStatus::Ok ? "Ok" : "DeviceLost");
            return false;
        }
        if (ms > 100.0) {
            Fail("%s: VK_BeginFrame blocked %.0f ms while minimized", what, ms);
            return false;
        }
        PumpFor(5);
    }
    return true;
}

// ---------------------------------------------------------------- scenarios

void ScenarioClear()
{
    if (!OpenWindow())
        return;
    const VkSdrSurfacePref prefs[2] = { VkSdrSurfacePref::Srgb, VkSdrSurfacePref::Unorm };
    for (VkSdrSurfacePref pref : prefs) {
        const bool wantSrgb = pref == VkSdrSurfacePref::Srgb;
        VkContext ctx;
        VkInitInfo info = BaseInfo();
        info.sdrSurface = pref;
        if (!InitContext(ctx, info))
            return;
        SetResizeTarget(&ctx);

        const std::vector<VkSurfaceFormatKHR> fmts = SurfaceFormats(ctx);
        const bool offered = wantSrgb ? Offers(fmts, VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_SRGB)
                                      : Offers(fmts, VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM);
        if (offered)
            Check(IsSrgb(ctx.sdrFormat) == wantSrgb, "clear: sdrFormat does not follow VkSdrSurfacePref");
        Check(ctx.swapchainFormat == ctx.sdrFormat && ctx.frameFormat == ctx.sdrFormat,
              "clear: swapchain and frame format differ from sdrFormat without HDR");

        Image img;
        bool asked = false;
        for (int i = 0; i < 30 && !Failed(); ++i) {
            VkFrame f;
            if (!BeginFrame(ctx, f))
                break;
            VkScreenPassInfo pi;
            pi.clearColor[0] = 0.25f;
            pi.clearColor[1] = 0.5f;
            pi.clearColor[2] = 0.75f;
            VK_BeginScreenPass(ctx, f, pi);
            VK_EndScreenPass(ctx, f);
            if (i == 29)
                asked = VK_ReadbackFrameRGBA8(ctx, f, img.px, img.w, img.h);
            if (!EndFrame(ctx, f))
                break;
        }
        if (!Failed()) {
            if (!asked) {
                ReadbackRefused(ctx, "clear");
            } else {
                const Rgba c = img.At(img.w / 2, img.h / 2);
                const int r = ExpectedByte(ctx, 0.25f), g = ExpectedByte(ctx, 0.5f), b = ExpectedByte(ctx, 0.75f);
                if (!Near(c, r, g, b, 2))
                    Fail("clear (%s): centre (%d,%d,%d), want (%d,%d,%d)", wantSrgb ? "Srgb" : "Unorm",
                         c.r, c.g, c.b, r, g, b);
            }
        }
        ShutdownContext(ctx);
        if (Failed() || Skipped())
            return;
    }
}

void ScenarioTriangle()
{
    if (!OpenWindow())
        return;
    VkContext ctx;
    if (!InitContext(ctx, BaseInfo()))
        return;
    SetResizeTarget(&ctx);
    Renderer r;
    if (r.Init(ctx))
        for (int i = 0; i < 10 && TriangleFrame(ctx, r, "triangle"); ++i) {}
    r.Shutdown(ctx);
    ShutdownContext(ctx);
}

void ScenarioDepth()
{
    if (!OpenWindow())
        return;
    const VkFormat depth = FindDepthFormat();
    if (depth == VK_FORMAT_UNDEFINED)
        return;
    VkContext ctx;
    VkInitInfo info = BaseInfo();
    info.screenDepthFormat = depth;
    if (!InitContext(ctx, info))
        return;
    SetResizeTarget(&ctx);
    Check(ctx.screenDepthFormat == depth, "depth: ctx.screenDepthFormat is not the requested format");
    Renderer r;
    if (r.Init(ctx)) {
        Image img;
        bool asked = false;
        for (int i = 0; i < 5 && !Failed(); ++i) {
            VkFrame f;
            if (!BeginFrame(ctx, f))
                break;
            VK_BeginScreenPass(ctx, f, kBlack);
            float pos[3][3];
            const float green[4] = { 0, 1, 0, 1 }, red[4] = { 1, 0, 0, 1 };
            Cover(pos, 0.2f);
            r.DrawTri(ctx, f.cmd, pos, green);   // near, drawn first
            Cover(pos, 0.8f);
            r.DrawTri(ctx, f.cmd, pos, red);     // far, drawn second: must lose the depth test
            VK_EndScreenPass(ctx, f);
            if (i == 4)
                asked = VK_ReadbackFrameRGBA8(ctx, f, img.px, img.w, img.h);
            EndFrame(ctx, f);
        }
        if (!Failed()) {
            if (!asked) {
                ReadbackRefused(ctx, "depth");
            } else {
                const Rgba c = img.At(img.w / 2, img.h / 2);
                if (!Near(c, 0, 255, 0, 2))
                    Fail("depth: centre (%d,%d,%d), want green (near triangle drawn first)", c.r, c.g, c.b);
            }
        }
    }
    r.Shutdown(ctx);
    ShutdownContext(ctx);
}

void ScenarioMsaa()
{
    if (!OpenWindow())
        return;
    VkContext ctx;
    VkInitInfo info = BaseInfo();
    info.screenSamples = 4;
    if (!InitContext(ctx, info))
        return;
    SetResizeTarget(&ctx);
    Renderer r;
    if (ctx.maxSamples < 4) {
        Skip("device limitation: no 4x MSAA (maxSamples %u)", ctx.maxSamples);
    } else if (Check(ctx.screenSamples == 4, "msaa: ctx.screenSamples is not 4") && r.Init(ctx)) {
        Image img;
        bool asked = false;
        for (int i = 0; i < 3 && !Failed(); ++i) {
            VkFrame f;
            if (!BeginFrame(ctx, f))
                break;
            VK_BeginScreenPass(ctx, f, kBlack);
            // The hypotenuse runs corner to corner: a long diagonal edge.
            const float pos[3][3] = { { -0.9f, -0.9f, 0.5f }, { 0.9f, -0.9f, 0.5f }, { -0.9f, 0.9f, 0.5f } };
            const float red[4] = { 1, 0, 0, 1 };
            r.DrawTri(ctx, f.cmd, pos, red);
            VK_EndScreenPass(ctx, f);
            if (i == 2)
                asked = VK_ReadbackFrameRGBA8(ctx, f, img.px, img.w, img.h);
            EndFrame(ctx, f);
        }
        if (!Failed()) {
            if (!asked) {
                ReadbackRefused(ctx, "msaa");
            } else {
                // Without a resolve every pixel is 0 or 255; an edge pixel
                // partly covered by the samples lies strictly between.
                int between = 0;
                for (uint32_t y = 0; y < img.h; ++y)
                    for (uint32_t x = 0; x < img.w; ++x) {
                        const Rgba p = img.At(x, y);
                        if (p.r >= 16 && p.r <= 239 && p.g <= 4 && p.b <= 4)
                            ++between;
                    }
                const Rgba in = img.At(img.w / 4, img.h / 4);
                if (between == 0)
                    Fail("msaa: no edge pixel between black and red (no resolve?)");
                else if (!Near(in, 255, 0, 0, 2))
                    Fail("msaa: inside pixel (%d,%d,%d), want red", in.r, in.g, in.b);
            }
        }
    }
    r.Shutdown(ctx);
    ShutdownContext(ctx);
}

void ScenarioMsaaClamped()
{
    if (!OpenWindow())
        return;
    VkContext ctx;
    VkInitInfo info = BaseInfo();
    info.screenSamples = 64;
    if (!InitContext(ctx, info))
        return;
    SetResizeTarget(&ctx);
    const uint32_t s = ctx.screenSamples;
    Check(s >= 1 && s <= ctx.maxSamples && (s & (s - 1)) == 0,
          "msaa_clamped: screenSamples is not a supported power of two");

    VkTextureDesc d;
    d.width = d.height = 4;
    d.maxAnisotropy = 1000.0f;
    std::vector<uint8_t> px(4 * 4 * 4, 200);
    VkTexture tex;
    if (Check(VK_CreateTexture(ctx, d, px.data(), px.size(), tex), "msaa_clamped: texture with anisotropy 1000")) {
        const VkSamplerCreateInfo& si = ctx.impl->testLastTextureSampler;
        Check(si.maxAnisotropy <= ctx.maxAnisotropy, "msaa_clamped: sampler anisotropy above the device limit");
        Check((si.anisotropyEnable == VK_TRUE) == (ctx.features.samplerAnisotropy == VK_TRUE),
              "msaa_clamped: anisotropy enabled without the feature");
    }
    Renderer r;
    if (!Failed() && r.Init(ctx))
        for (int i = 0; i < 3 && TriangleFrame(ctx, r, "msaa_clamped"); ++i) {}
    VK_DestroyTexture(ctx, tex);
    r.Shutdown(ctx);
    ShutdownContext(ctx);
}

// One frame of the lazy pass: Ensure, left half green, Suspend, an offscreen
// pass, Resume (must LOAD), the offscreen colour on the right half. The
// offscreen target is a program's own colour image (VK_CreateImage), cleared
// every frame from UNDEFINED: under synchronization validation the public
// UNDEFINED -> COLOR_ATTACHMENT barrier must order it after the previous
// frame's writes and reads.
bool LazyFrame(VkContext& ctx, Renderer& r, const VkImageRes& target, VkSampler sampler, Image* readback, bool& asked)
{
    VkFrame f;
    if (!BeginFrame(ctx, f))
        return false;
    const float W = (float)ctx.swapchainExtent.width, H = (float)ctx.swapchainExtent.height;
    const float half = (float)(uint32_t)(W / 2);

    VK_EnsureScreenPass(ctx, f);
    VK_EnsureScreenPass(ctx, f);   // open already: a no-op
    float pos[3][3];
    Cover(pos, 0.5f);
    const float green[4] = { 0, 1, 0, 1 };
    r.SetRect(ctx, f.cmd, 0, 0, half, H);
    r.DrawTri(ctx, f.cmd, pos, green);
    VK_SuspendScreenPass(ctx, f);
    Check(KeyIs(ctx, VK_FORMAT_UNDEFINED, VK_FORMAT_UNDEFINED, 0), "lazy_suspend: pass key not reset by suspend");

    // The program's own offscreen pass: clear the 64x64 target to blue.
    VK_CmdImageBarrier(ctx, f.cmd, target.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                       VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 0, 1);
    VkRenderingAttachmentInfo ca{ VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    ca.imageView = target.view;
    ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    ca.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    ca.clearValue.color = { { 0.0f, 0.0f, 1.0f, 1.0f } };
    VkRenderingInfo ri{ VK_STRUCTURE_TYPE_RENDERING_INFO };
    ri.renderArea = { { 0, 0 }, { 64, 64 } };
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &ca;
    ctx.vkCmdBeginRendering_(f.cmd, &ri);
    ctx.activeColorFormat = target.format;
    ctx.activeSamples = 1;
    ctx.vkCmdEndRendering_(f.cmd);
    ctx.activeColorFormat = VK_FORMAT_UNDEFINED;
    ctx.activeSamples = 0;
    VK_CmdImageBarrier(ctx, f.cmd, target.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                       VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0, 1);

    VK_ResumeScreenPass(ctx, f);
    r.DrawTextured(ctx, f.cmd, target.view, sampler, half, 0, W - half, H);
    VK_EndScreenPass(ctx, f);
    if (readback)
        asked = VK_ReadbackFrameRGBA8(ctx, f, readback->px, readback->w, readback->h);
    return EndFrame(ctx, f);
}

void LazyRun(uint32_t samples)
{
    VkContext ctx;
    VkInitInfo info = BaseInfo();
    info.screenSamples = samples;
    if (!InitContext(ctx, info))
        return;
    SetResizeTarget(&ctx);
    Check(ctx.screenSamples == samples, "lazy_suspend: screenSamples not as requested");

    VkImageDesc d;
    d.format = VK_FORMAT_R8G8B8A8_UNORM;
    d.width = d.height = 64;
    d.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    d.aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    VkImageRes target;
    VkSamplerCreateInfo si{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    si.magFilter = si.minFilter = VK_FILTER_NEAREST;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VkSampler sampler = VK_NULL_HANDLE;
    Renderer r;
    if (Check(VK_CreateImage(ctx, d, target), "lazy_suspend: offscreen target (VK_CreateImage)") &&
        Check(ctx.vkCreateSampler_(ctx.device, &si, nullptr, &sampler) == VK_SUCCESS, "lazy_suspend: sampler") &&
        r.Init(ctx)) {
        Image img;
        bool asked = false;
        for (int i = 0; i < 4 && !Failed(); ++i)
            LazyFrame(ctx, r, target, sampler, i == 3 ? &img : nullptr, asked);
        if (!Failed()) {
            if (!asked) {
                ReadbackRefused(ctx, "lazy_suspend");
            } else {
                const Rgba left = img.At(img.w / 4, img.h / 2);
                const Rgba right = img.At(img.w * 3 / 4, img.h / 2);
                if (!Near(left, 0, 255, 0, 2))
                    Fail("lazy_suspend (%ux): left (%d,%d,%d) want green: the resumed pass did not LOAD",
                         samples, left.r, left.g, left.b);
                else if (!Near(right, 0, 0, 255, 2))
                    Fail("lazy_suspend (%ux): right (%d,%d,%d) want the offscreen blue", samples,
                         right.r, right.g, right.b);
            }
        }
    }
    VK_DeferDestroy(ctx, sampler);
    VK_DestroyImage(ctx, target);
    r.Shutdown(ctx);
    ShutdownContext(ctx);
}

void ScenarioLazySuspend()
{
    if (!OpenWindow())
        return;
    LazyRun(1);
    if (Failed() || Skipped())
        return;
    // The ctx of the first run is gone; the device limit is read from a
    // fresh one inside LazyRun, so ask a probe here.
    VkContext probe;
    if (!InitContext(probe, BaseInfo()))
        return;
    const uint32_t maxSamples = probe.maxSamples;
    ShutdownContext(probe);
    if (maxSamples >= 4)
        LazyRun(4);
}

void ScenarioResize()
{
    if (!OpenWindow())
        return;
    VkContext ctx;
    if (!InitContext(ctx, BaseInfo()))
        return;
    SetResizeTarget(&ctx);
    Renderer r;
    if (r.Init(ctx) && TriangleFrame(ctx, r, "resize (start)")) {
        const int sizes[3][2] = { { 480, 270 }, { 800, 450 }, { 560, 420 } };
        for (const auto& s : sizes) {
            const PlatOp op = SetClientSize(s[0], s[1]);
            if (op == PlatOp::Unsupported) { Skip("the platform cannot resize the window"); break; }
            if (op == PlatOp::Failed) { Fail("resize: the window refused %dx%d", s[0], s[1]); break; }
            PumpFor(100);
            VK_RequestSwapchainRecreate(ctx);
            if (!EnsureFront(2000))
                break;
            char what[64];
            std::snprintf(what, sizeof(what), "resize to %dx%d", s[0], s[1]);
            if (!TriangleFrame(ctx, r, what))
                break;
            int w = 0, h = 0;
            DrawableSize(w, h);
            if (w != s[0] || h != s[1]) {
                Fail("%s: the window's drawable is %dx%d", what, w, h);
                break;
            }
            if ((int)ctx.swapchainExtent.width != w || (int)ctx.swapchainExtent.height != h) {
                Fail("%s: swapchainExtent %ux%u, drawable %dx%d", what, ctx.swapchainExtent.width,
                     ctx.swapchainExtent.height, w, h);
                break;
            }
        }
    }
    r.Shutdown(ctx);
    ShutdownContext(ctx);
}

void ScenarioRecreateStorm()
{
    if (!OpenWindow())
        return;
    VkContext ctx;
    if (!InitContext(ctx, BaseInfo()))
        return;
    SetResizeTarget(&ctx);
    Renderer r;
    if (r.Init(ctx)) {
        const uint32_t creates0 = ctx.impl->testSwapchainCreates;
        for (int i = 0; i < 60 && !Failed(); ++i) {
            VK_RequestSwapchainRecreate(ctx);
            // Every tenth recreate also rebuilds the frame slots' semaphores
            // and fences, as one after an OUT_OF_DATE present or an abandoned
            // frame does (the failures themselves are forced, through
            // VK_DebugInject, by abandon_begin, abandon_submit and
            // present_out_of_date).
            if (i % 10 == 5)
                ctx.impl->rebuildSlotSync = true;
            if (i == 59) {
                TriangleFrame(ctx, r, "recreate_storm (last frame)");
                break;
            }
            VkFrame f;
            if (!BeginFrame(ctx, f))
                break;
            VK_EnsureScreenPass(ctx, f);
            float pos[3][3];
            Cover(pos, 0.5f);
            const float red[4] = { 1, 0, 0, 1 };
            r.DrawTri(ctx, f.cmd, pos, red);
            VK_EndScreenPass(ctx, f);
            EndFrame(ctx, f);
        }
        const uint32_t made = ctx.impl->testSwapchainCreates - creates0;
        if (!Failed() && made < 60)
            Fail("recreate_storm: %u swapchains made for 60 requests", made);
    }
    r.Shutdown(ctx);
    ShutdownContext(ctx);
}

void ScenarioMinimized()
{
    // Part 1 (Review Focus 1): the window is minimized when VK_Init runs.
    if (!OpenWindow(640, 360, false))
        return;
    const PlatOp op = Minimize();
    if (op == PlatOp::Unsupported) {
        // The platform helper has normally recorded the precise reason
        // already (the first Skip wins); this one is the fallback.
        Skip("platform: the window cannot be minimized here");
        return;
    }
    if (op == PlatOp::Failed || !WaitMinimized(true, 2000)) { Fail("minimized: the window did not minimize"); return; }
    int w = 0, h = 0;
    DrawableSize(w, h);
    if (w != 0 || h != 0) { Skip("platform: the minimized (iconified) window keeps a %dx%d drawable", w, h); return; }

    VkContext ctx;
    if (!InitContext(ctx, BaseInfo()))
        return;
    SetResizeTarget(&ctx);
    Check(ctx.swapchainExtent.width == 0 && ctx.swapchainExtent.height == 0,
          "minimized: a swapchain was made for a zero extent");
    Renderer r;
    if (!Failed() && r.Init(ctx) && SkippedQuickly(ctx, "minimized at init")) {
        if (Restore() != PlatOp::Ok || !WaitMinimized(false, 2000))
            Fail("minimized: the window did not restore");
        else if (EnsureFront(3000) && TriangleFrame(ctx, r, "after restore (minimized at init)")) {
            // Part 2: minimized while running.
            if (Minimize() != PlatOp::Ok || !WaitMinimized(true, 2000))
                Fail("minimized: the window did not minimize (part 2)");
            else if (SkippedQuickly(ctx, "minimized while running")) {
                if (Restore() != PlatOp::Ok || !WaitMinimized(false, 2000))
                    Fail("minimized: the window did not restore (part 2)");
                else if (EnsureFront(3000))
                    TriangleFrame(ctx, r, "after restore (minimized while running)");
            }
        }
    }
    r.Shutdown(ctx);
    ShutdownContext(ctx);
}

void ScenarioPresentModes()
{
    if (!OpenWindow())
        return;
    const bool vsyncs[2] = { true, false };
    const VkPresentPref prefs[2] = { VkPresentPref::Strict, VkPresentPref::LowLatency };
    for (bool vsync : vsyncs)
        for (VkPresentPref pref : prefs) {
            VkContext ctx;
            VkInitInfo info = BaseInfo();
            info.vsync = vsync;
            info.presentPref = pref;
            if (!InitContext(ctx, info))
                return;
            SetResizeTarget(&ctx);
            const std::vector<VkPresentModeKHR> modes = PresentModes(ctx);
            const VkPresentModeKHR want = VK_ChoosePresentMode(vsync, pref, modes.data(), (uint32_t)modes.size());
            if (ctx.presentMode != want)
                Fail("present_modes: vsync %d pref %s chose %d, policy says %d", vsync ? 1 : 0,
                     pref == VkPresentPref::Strict ? "Strict" : "LowLatency", (int)ctx.presentMode, (int)want);
            if (!Failed() && VK_NeedsFrameLimiter(ctx) != VK_PresentModeNeedsLimiter(ctx.presentMode))
                Fail("present_modes: vsync %d pref %s mode %d: VK_NeedsFrameLimiter says %d", vsync ? 1 : 0,
                     pref == VkPresentPref::Strict ? "Strict" : "LowLatency", (int)ctx.presentMode,
                     VK_NeedsFrameLimiter(ctx) ? 1 : 0);
            Renderer r;
            if (!Failed() && r.Init(ctx))
                TriangleFrame(ctx, r, "present_modes");
            r.Shutdown(ctx);
            ShutdownContext(ctx);
            if (Failed() || Skipped())
                return;
        }
}

void ScenarioPipelineKey()
{
    if (!OpenWindow())
        return;
    const VkFormat depth = FindDepthFormat();
    if (depth == VK_FORMAT_UNDEFINED)
        return;
    VkContext ctx;
    VkInitInfo info = BaseInfo();
    info.screenDepthFormat = depth;
    info.screenSamples = 4;
    if (!InitContext(ctx, info))
        return;
    SetResizeTarget(&ctx);
    if (ctx.maxSamples < 4) {
        Skip("device limitation: no 4x MSAA (maxSamples %u)", ctx.maxSamples);
        ShutdownContext(ctx);
        return;
    }
    const VkFormat U = VK_FORMAT_UNDEFINED;
    Check(KeyIs(ctx, U, U, 0), "pipeline_key: not empty before the frame");
    VkFrame f;
    if (BeginFrame(ctx, f)) {
        Check(KeyIs(ctx, U, U, 0), "pipeline_key: not empty after VK_BeginFrame (no pass yet)");
        VK_BeginScreenPass(ctx, f, kBlack);
        Check(KeyIs(ctx, ctx.frameFormat, depth, 4), "pipeline_key: wrong inside the screen pass");
        VK_SuspendScreenPass(ctx, f);
        Check(KeyIs(ctx, U, U, 0), "pipeline_key: not empty while suspended");
        VK_ResumeScreenPass(ctx, f);
        Check(KeyIs(ctx, ctx.frameFormat, depth, 4), "pipeline_key: wrong after resume");
        VK_EndScreenPass(ctx, f);
        Check(KeyIs(ctx, U, U, 0), "pipeline_key: not empty after VK_EndScreenPass");
        VK_EnsureScreenPass(ctx, f);
        Check(KeyIs(ctx, ctx.frameFormat, depth, 4), "pipeline_key: wrong after VK_EnsureScreenPass");
        VK_EndScreenPass(ctx, f);
        EndFrame(ctx, f);
        Check(KeyIs(ctx, U, U, 0), "pipeline_key: not empty after VK_EndFrame");
    }
    ShutdownContext(ctx);
}

// VK_SetScreenPassDefaults: a non-black clear colour must reach the pixels
// through the lazy first open (VK_EnsureScreenPass) and through the pass
// VK_EndFrame runs in a frame that opened none. A clear=false default must
// not make that last pass skip its clear.
void ScenarioScreenPassDefaults()
{
    if (!OpenWindow())
        return;
    VkContext ctx;
    if (!InitContext(ctx, BaseInfo()))
        return;
    SetResizeTarget(&ctx);
    VkScreenPassInfo d;
    d.clearColor[0] = 0.25f;
    d.clearColor[1] = 0.5f;
    d.clearColor[2] = 0.75f;
    VK_SetScreenPassDefaults(ctx, d);
    const int r = ExpectedByte(ctx, 0.25f), g = ExpectedByte(ctx, 0.5f), b = ExpectedByte(ctx, 0.75f);
    const char* const kinds[3] = { "VK_EnsureScreenPass", "no screen pass", "no screen pass, clear=false default" };
    for (int i = 0; i < 9 && !Failed(); ++i) {
        const int kind = i % 3;
        if (kind == 2) {
            VkScreenPassInfo noClear = d;
            noClear.clear = false;
            VK_SetScreenPassDefaults(ctx, noClear);
        }
        VkFrame f;
        if (!BeginFrame(ctx, f))
            break;
        if (kind == 0) {
            VK_EnsureScreenPass(ctx, f);
            VK_EndScreenPass(ctx, f);
        }
        Image img;
        const bool asked = VK_ReadbackFrameRGBA8(ctx, f, img.px, img.w, img.h);
        if (!EndFrame(ctx, f))
            break;
        if (kind == 2)
            VK_SetScreenPassDefaults(ctx, d);
        if (!asked) {
            ReadbackRefused(ctx, "screen_pass_defaults");
            break;
        }
        const Rgba c = img.At(img.w / 2, img.h / 2);
        if (!Near(c, r, g, b, 2))
            Fail("screen_pass_defaults (%s): centre (%d,%d,%d), want (%d,%d,%d)", kinds[kind], c.r, c.g, c.b, r, g, b);
    }
    ShutdownContext(ctx);
}

// ---------------------------------------------------------------- HDR

bool OffersHdr10(const std::vector<VkSurfaceFormatKHR>& fmts)
{
    for (const VkSurfaceFormatKHR& f : fmts)
        if (f.colorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT &&
            (f.format == VK_FORMAT_A2B10G10R10_UNORM_PACK32 || f.format == VK_FORMAT_A2R10G10B10_UNORM_PACK32))
            return true;
    return false;
}

// Test mode with `samples`: the frame goes through the float scene image (and
// with samples > 1 through an MSAA image of the scene format, resolved into
// it) and is presented on the SDR swapchain. Clear to scene white 1.0, an
// upper-left red triangle whose hypotenuse runs corner to corner.
void TestModeRun(uint32_t samples)
{
    VkContext ctx;
    VkInitInfo info = BaseInfo();
    info.hdrRequest = 3;
    info.screenSamples = samples;
    if (!InitContext(ctx, info))
        return;
    SetResizeTarget(&ctx);
    const VkFormat sdrAtInit = ctx.sdrFormat;
    Check(ctx.hdrActive, "hdr_test_mode: hdrActive is false");
    Check(ctx.hdrSdrSwapchain, "hdr_test_mode: hdrSdrSwapchain is false");
    Check(ctx.frameFormat == kVkHdrSceneFormat, "hdr_test_mode: frameFormat is not the scene format");
    Check(ctx.swapchainFormat == ctx.sdrFormat && ctx.swapchainColorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR,
          "hdr_test_mode: the swapchain is not the SDR one");
    Check(VK_HdrSceneImage(ctx) != VK_NULL_HANDLE, "hdr_test_mode: VK_HdrSceneImage is null");
    Check(ctx.screenSamples == samples, "hdr_test_mode: screenSamples not as requested");
    Renderer r;
    if (!Failed() && r.Init(ctx)) {
        Image img;
        bool asked = false;
        for (int i = 0; i < 4 && !Failed(); ++i) {
            VkFrame f;
            if (!BeginFrame(ctx, f))
                break;
            VkScreenPassInfo pi;
            for (float& c : pi.clearColor)
                c = 1.0f;
            VK_BeginScreenPass(ctx, f, pi);
            Check(KeyIs(ctx, kVkHdrSceneFormat, VK_FORMAT_UNDEFINED, samples),
                  "hdr_test_mode: VK_ActivePipelineKey inside the screen pass is not the scene format");
            Check(VK_ActiveColorFormat(ctx) == kVkHdrSceneFormat,
                  "hdr_test_mode: VK_ActiveColorFormat inside the screen pass is not the scene format");
            const float pos[3][3] = { { -0.9f, -0.9f, 0.5f }, { 0.9f, -0.9f, 0.5f }, { -0.9f, 0.9f, 0.5f } };
            const float red[4] = { 1, 0, 0, 1 };
            r.DrawTri(ctx, f.cmd, pos, red);
            VK_EndScreenPass(ctx, f);
            if (i == 3)
                asked = VK_ReadbackFrameRGBA8(ctx, f, img.px, img.w, img.h);
            EndFrame(ctx, f);
        }
        if (!Failed()) {
            if (!asked) {
                ReadbackRefused(ctx, "hdr_test_mode");
            } else {
                const Rgba white = img.At(img.w - 3, img.h - 3);
                const Rgba in = img.At(img.w / 4, img.h / 4);
                int between = 0;
                for (uint32_t y = 0; y < img.h; ++y)
                    for (uint32_t x = 0; x < img.w; ++x) {
                        const Rgba p = img.At(x, y);
                        if (p.r >= 253 && p.g >= 16 && p.g <= 239 && std::abs(p.g - p.b) <= 2)
                            ++between;
                    }
                if (!Near(white, 255, 255, 255, 2))
                    Fail("hdr_test_mode (%ux): scene 1.0 white reads back (%d,%d,%d), want 255", samples,
                         white.r, white.g, white.b);
                else if (!Near(in, 255, 0, 0, 2))
                    Fail("hdr_test_mode (%ux): inside pixel (%d,%d,%d), want red", samples, in.r, in.g, in.b);
                else if (samples > 1 && between == 0)
                    Fail("hdr_test_mode (%ux): no edge pixel between red and white (no resolve into the scene?)",
                         samples);
            }
        }
    }
    Check(ctx.sdrFormat == sdrAtInit, "hdr_test_mode: sdrFormat changed");
    r.Shutdown(ctx);
    ShutdownContext(ctx);
}

void ScenarioHdrTestMode()
{
    if (!OpenWindow())
        return;
    TestModeRun(1);
    if (Failed() || Skipped())
        return;
    VkContext probe;
    if (!InitContext(probe, BaseInfo()))
        return;
    const uint32_t maxSamples = probe.maxSamples;
    ShutdownContext(probe);
    if (maxSamples >= 4)
        TestModeRun(4);   // MSAA + HDR test mode: resolve into the float scene image
    else
        Skip("device limitation: no 4x MSAA for the MSAA part (maxSamples %u)", maxSamples);
}

void ScenarioHdrToggle()
{
    if (!OpenWindow())
        return;
    VkContext ctx;
    if (!InitContext(ctx, BaseInfo()))
        return;
    SetResizeTarget(&ctx);
    const VkFormat sdr = ctx.sdrFormat;
    Renderer r;
    if (r.Init(ctx) && TriangleFrame(ctx, r, "hdr_toggle (off)")) {
        Check(!ctx.hdrActive && ctx.frameFormat == sdr, "hdr_toggle: HDR active with request 0");
        Check(!VK_HdrNeedsSwapchainRecreate(ctx, false), "hdr_toggle: recreate wanted before any change");
        VK_SetHdrRequest(ctx, 0);   // the same value: no change
        Check(!VK_HdrNeedsSwapchainRecreate(ctx, false), "hdr_toggle: recreate wanted after setting the same request");

        const int steps[2] = { 3, 0 };
        for (int mode : steps) {
            if (Failed())
                break;
            VK_SetHdrRequest(ctx, mode);
            Check(VK_HdrNeedsSwapchainRecreate(ctx, false), "hdr_toggle: no recreate wanted after a request change");
            VK_RequestSwapchainRecreate(ctx);
            if (!TriangleFrame(ctx, r, mode == 3 ? "hdr_toggle (test mode)" : "hdr_toggle (off again)"))
                break;
            Check(!VK_HdrNeedsSwapchainRecreate(ctx, false), "hdr_toggle: recreate still wanted after the recreate");
            Check(ctx.sdrFormat == sdr, "hdr_toggle: sdrFormat changed");
            if (mode == 3) {
                Check(ctx.hdrActive && ctx.hdrSdrSwapchain && ctx.frameFormat == kVkHdrSceneFormat,
                      "hdr_toggle: test mode not active after the recreate");
                Check(VK_HdrSceneImage(ctx) != VK_NULL_HANDLE, "hdr_toggle: no scene image in test mode");
            } else {
                Check(!ctx.hdrActive && ctx.frameFormat == sdr && ctx.swapchainFormat == sdr,
                      "hdr_toggle: HDR still active after switching it off");
                Check(VK_HdrSceneImage(ctx) == VK_NULL_HANDLE, "hdr_toggle: scene image left after switching off");
            }
        }
    }
    r.Shutdown(ctx);
    ShutdownContext(ctx);
}

void ScenarioHdrOnUnavailable()
{
    if (!OpenWindow())
        return;
    VkContext ctx;
    VkInitInfo info = BaseInfo();
    info.hdrRequest = 2;
    if (!InitContext(ctx, info))
        return;
    SetResizeTarget(&ctx);
    Renderer r;
    if (OffersHdr10(SurfaceFormats(ctx))) {
        // The display path offers HDR10: the request must have been honoured.
        // Frames run (the encode pass on the 10-bit swapchain), but a 10-bit
        // PQ picture has no 8-bit readback to compare.
        Check(ctx.swapchainColorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT,
              "hdr_on_unavailable: HDR10 offered but the swapchain is not HDR10 ST2084");
        Check(ctx.hdrActive && !ctx.hdrSdrSwapchain && ctx.frameFormat == kVkHdrSceneFormat,
              "hdr_on_unavailable: HDR10 swapchain without the scene image path");
        for (int i = 0; i < 5 && !Failed(); ++i) {
            VkFrame f;
            if (!BeginFrame(ctx, f))
                break;
            VK_BeginScreenPass(ctx, f, kBlack);
            VK_EndScreenPass(ctx, f);
            EndFrame(ctx, f);
        }
        if (!Failed())
            Skip("the surface offers HDR10 (asserted the HDR10 ST2084 swapchain instead of the fallback)");
    } else {
        Check(!ctx.hdrActive && !ctx.hdrAvailable, "hdr_on_unavailable: HDR active without an HDR10 format");
        Check(ctx.frameFormat == ctx.sdrFormat && ctx.swapchainFormat == ctx.sdrFormat &&
              ctx.swapchainColorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR,
              "hdr_on_unavailable: not on the SDR swapchain");
        Check(VK_HdrSceneImage(ctx) == VK_NULL_HANDLE, "hdr_on_unavailable: a scene image exists");
        const int lines = CountVkLog("HDR", 1);
        if (lines != 1)
            Fail("hdr_on_unavailable: %d warning lines about HDR, want exactly one", lines);
        if (!Failed() && r.Init(ctx))
            for (int i = 0; i < 5 && TriangleFrame(ctx, r, "hdr_on_unavailable"); ++i) {}
    }
    r.Shutdown(ctx);
    ShutdownContext(ctx);
}

// ---------------------------------------------------------------- forced failures
//
// VK_DebugInject makes the REAL call at one site report a failure, so these
// scenarios run the frame code's real abandon, OUT_OF_DATE and device-loss
// branches. Each injection is one-shot. The module logs the forced failure as
// an error (that is what it would do for a real one), so each scenario names
// exactly the error line it expects; any other error line still fails.

const double kMaxCallMs = 1000.0;   // "no call blocks longer than 1 s"

bool NoCallBlocked(const char* what)
{
    if (MaxFrameCallMs() > kMaxCallMs) {
        Fail("%s: a VK_BeginFrame / VK_EndFrame call took %.0f ms", what, MaxFrameCallMs());
        return false;
    }
    return true;
}

bool TriangleFrames(VkContext& ctx, Renderer& r, int n, const char* what)
{
    for (int i = 0; i < n; ++i)
        if (!TriangleFrame(ctx, r, what))
            return false;
    return NoCallBlocked(what);
}

// A warmed-up context: a renderer and three good frames, so the other frame
// slot has work behind it when the fault fires.
bool FaultSetup(VkContext& ctx, Renderer& r, const char* what)
{
    if (!OpenWindow() || !InitContext(ctx, BaseInfo()))
        return false;
    SetResizeTarget(&ctx);
    return r.Init(ctx) && TriangleFrames(ctx, r, 3, what);
}

// Records a triangle into an open frame and asks for a readback, so an
// abandoned frame also has a readback buffer to release (the leak check at
// shutdown sees it if it is not).
void RecordFaultFrame(VkContext& ctx, Renderer& r, const VkFrame& f, Image& img)
{
    VK_BeginScreenPass(ctx, f, kBlack);
    const float pos[3][3] = { { -0.6f, -0.6f, 0.5f }, { 0.6f, -0.6f, 0.5f }, { 0.0f, 0.7f, 0.5f } };
    const float green[4] = { 0, 1, 0, 1 };
    r.DrawTri(ctx, f.cmd, pos, green);
    VK_EndScreenPass(ctx, f);
    VK_ReadbackFrameRGBA8(ctx, f, img.px, img.w, img.h);
}

// After a forced abandon: the next frames must rebuild the frame slots and the
// swapchain exactly once, then 30 frames pass the triangle check.
void RecoverFromAbandon(VkContext& ctx, Renderer& r, const char* what)
{
    if (Failed())
        return;
    if (CountVkLog("frame abandoned", 1) != 1) {
        Fail("%s: %d 'frame abandoned' lines, want 1", what, CountVkLog("frame abandoned", 1));
        return;
    }
    const uint32_t rebuilds0 = ctx.impl->testSlotSyncRebuilds;
    const uint32_t creates0 = ctx.impl->testSwapchainCreates;
    if (!TriangleFrames(ctx, r, 30, what))
        return;
    if (ctx.impl->testSlotSyncRebuilds != rebuilds0 + 1)
        Fail("%s: frame slots rebuilt %u times after the abandon, want 1", what,
             ctx.impl->testSlotSyncRebuilds - rebuilds0);
    else if (ctx.impl->testSwapchainCreates < creates0 + 1)
        Fail("%s: the swapchain was not recreated after the abandon", what);
}

void ScenarioAbandonBegin()
{
    VkContext ctx;
    Renderer r;
    if (FaultSetup(ctx, r, "abandon_begin (before)")) {
        ExpectModuleError("VK_BeginFrame: command buffer reset/begin");
        ResetFrameTiming();
        VK_DebugInject(ctx, VkDebugFault::FailBeginCommandBuffer);
        VkFrame f;
        const VkFrameStatus s = TimedBeginFrame(ctx, f);
        if (s == VkFrameStatus::Ok) {
            TimedEndFrame(ctx, f);
            Fail("abandon_begin: VK_BeginFrame returned Ok with the begin forced to fail");
        } else if (s != VkFrameStatus::Skipped) {
            Fail("abandon_begin: VK_BeginFrame returned DeviceLost, want Skipped");
        } else if (CountVkLog("VK_BeginFrame: command buffer reset/begin", 2) != 1) {
            Fail("abandon_begin: the forced begin failure was not logged once");
        }
        if (NoCallBlocked("abandon_begin (abandoned frame)"))
            RecoverFromAbandon(ctx, r, "abandon_begin (after)");
    }
    r.Shutdown(ctx);
    ShutdownContext(ctx);
}

void ScenarioAbandonSubmit()
{
    VkContext ctx;
    Renderer r;
    if (FaultSetup(ctx, r, "abandon_submit (before)")) {
        ExpectModuleError("VK_EndFrame: vkQueueSubmit2");
        ResetFrameTiming();
        VkFrame f;
        if (BeginFrame(ctx, f)) {
            VK_DebugInject(ctx, VkDebugFault::RejectSubmit);
            Image img;
            RecordFaultFrame(ctx, r, f, img);
            const VkFrameStatus s = TimedEndFrame(ctx, f);
            if (s != VkFrameStatus::Skipped)
                Fail("abandon_submit: VK_EndFrame returned %s, want Skipped",
                     s == VkFrameStatus::Ok ? "Ok" : "DeviceLost");
            else if (!img.px.empty() || img.w || img.h)
                Fail("abandon_submit: the readback of a frame never submitted delivered pixels");
            else if (CountVkLog("VK_EndFrame: vkQueueSubmit2", 2) != 1)
                Fail("abandon_submit: the forced submit failure was not logged once");
        }
        if (NoCallBlocked("abandon_submit (abandoned frame)"))
            RecoverFromAbandon(ctx, r, "abandon_submit (after)");
    }
    r.Shutdown(ctx);
    ShutdownContext(ctx);
}

void ScenarioPresentOutOfDate()
{
    VkContext ctx;
    Renderer r;
    if (FaultSetup(ctx, r, "present_out_of_date (before)")) {
        ResetFrameTiming();
        const uint32_t rebuilds0 = ctx.impl->testSlotSyncRebuilds;
        const uint32_t creates0 = ctx.impl->testSwapchainCreates;
        VK_DebugInject(ctx, VkDebugFault::PresentOutOfDate);
        // The frame itself was submitted and presented: Ok, with the
        // recreate and the slot rebuild scheduled for the next VK_BeginFrame.
        if (TriangleFrame(ctx, r, "present_out_of_date (the OUT_OF_DATE frame)")) {
            Check(ctx.impl->recreatePending && ctx.impl->rebuildSlotSync,
                  "present_out_of_date: no recreate and slot rebuild scheduled");
            Check(ctx.impl->testSlotSyncRebuilds == rebuilds0 && ctx.impl->testSwapchainCreates == creates0,
                  "present_out_of_date: rebuilt before the next VK_BeginFrame");
            VkFrame f;
            if (!Failed() && BeginFrame(ctx, f)) {
                Check(ctx.impl->testSlotSyncRebuilds == rebuilds0 + 1,
                      "present_out_of_date: the next VK_BeginFrame did not rebuild the frame slots once");
                Check(ctx.impl->testSwapchainCreates == creates0 + 1,
                      "present_out_of_date: the next VK_BeginFrame did not recreate the swapchain once");
                Check(!ctx.impl->recreatePending && !ctx.impl->rebuildSlotSync,
                      "present_out_of_date: recreate still pending after the next VK_BeginFrame");
                VK_EnsureScreenPass(ctx, f);
                VK_EndScreenPass(ctx, f);
                EndFrame(ctx, f);
            }
            if (!Failed())
                TriangleFrames(ctx, r, 30, "present_out_of_date (after)");
        }
    }
    r.Shutdown(ctx);
    ShutdownContext(ctx);
}

void ScenarioDeviceLost()
{
    VkContext ctx;
    Renderer r;
    if (FaultSetup(ctx, r, "device_lost (before)")) {
        ExpectModuleError("VK_EndFrame: vkQueueSubmit2");
        ResetFrameTiming();
        VkFrame f;
        if (BeginFrame(ctx, f)) {
            VK_DebugInject(ctx, VkDebugFault::DeviceLostOnSubmit);
            Image img;
            RecordFaultFrame(ctx, r, f, img);
            const VkFrameStatus s = TimedEndFrame(ctx, f);
            if (s != VkFrameStatus::DeviceLost)
                Fail("device_lost: VK_EndFrame returned %s, want DeviceLost", s == VkFrameStatus::Ok ? "Ok" : "Skipped");
            else if (!ctx.deviceLost)
                Fail("device_lost: ctx.deviceLost not latched");
        }
        for (int i = 0; i < 20 && !Failed(); ++i) {
            VkFrame g;
            const double t0 = NowMs();
            const VkFrameStatus s = TimedBeginFrame(ctx, g);
            const double ms = NowMs() - t0;
            if (s != VkFrameStatus::DeviceLost) {
                if (s == VkFrameStatus::Ok)
                    TimedEndFrame(ctx, g);
                Fail("device_lost: VK_BeginFrame %d after the loss returned %s", i, s == VkFrameStatus::Ok ? "Ok" : "Skipped");
            } else if (ms > 50.0) {
                Fail("device_lost: VK_BeginFrame after the loss blocked %.0f ms", ms);
            }
        }
        NoCallBlocked("device_lost (lost frames)");
    }
    // Recovery is the program's: VK_Shutdown, VK_Init, its own resources.
    r.Shutdown(ctx);
    const double t0 = NowMs();
    ShutdownContext(ctx);
    const double shutdownMs = NowMs() - t0;
    if (!Failed() && shutdownMs > 5000.0)
        Fail("device_lost: VK_Shutdown of the lost context took %.0f ms", shutdownMs);
    if (Failed() || Skipped())
        return;
    if (!InitContext(ctx, BaseInfo()))
        return;
    SetResizeTarget(&ctx);
    Check(!ctx.deviceLost, "device_lost: the latch survived VK_Init");
    Renderer r2;
    ResetFrameTiming();
    if (!Failed() && r2.Init(ctx))
        TriangleFrames(ctx, r2, 30, "device_lost (after re-init)");
    // A loss latched while a frame is open (by any call the program makes
    // through VK_CheckResult): VK_EndFrame's early exit must leave the
    // acquire's semaphore signal for VK_Shutdown to consume, as every other
    // abandon path does.
    VkFrame f2;
    if (!Failed() && BeginFrame(ctx, f2)) {
        ExpectModuleError("smoke: loss latched inside the frame");
        VK_CheckResult(ctx, VK_ERROR_DEVICE_LOST, "smoke: loss latched inside the frame");
        // A VkFrame that is not the open frame's: the latch is reported first.
        VkFrame other = f2;
        other.serial += 1;
        Check(TimedEndFrame(ctx, other) == VkFrameStatus::DeviceLost,
              "device_lost: VK_EndFrame with a stale VkFrame after the loss did not return DeviceLost");
        const VkFrameStatus s = TimedEndFrame(ctx, f2);
        if (s != VkFrameStatus::DeviceLost)
            Fail("device_lost: VK_EndFrame after a loss latched in the frame returned %s, want DeviceLost",
                 s == VkFrameStatus::Ok ? "Ok" : "Skipped");
        else
            Check(ctx.impl->abandonedAcquireSlot == (int)f2.frameIndex,
                  "device_lost: the open frame's acquire was not recorded for VK_Shutdown");
    }
    r2.Shutdown(ctx);
    ShutdownContext(ctx);
}

// A program that misses VK_EndFrame: the next VK_BeginFrame logs one error,
// abandons the stale frame (the slots and swapchain are rebuilt) and goes on.
// Then 30 frames pass the triangle check; no call blocks longer than 1 s.
// Then 20 more missed frames: the retired command buffers stop at the cap,
// each recovery past it logs one cap line, and 5 frames still pass.
void ScenarioMissedEndFrame()
{
    VkContext ctx;
    Renderer r;
    if (FaultSetup(ctx, r, "missed_end_frame (before)")) {
        ExpectModuleError("the previous frame was not ended with VK_EndFrame");
        ResetFrameTiming();
        const uint32_t rebuilds0 = ctx.impl->testSlotSyncRebuilds;
        VkFrame f;
        if (BeginFrame(ctx, f)) {
            // Half a frame, with a readback asked for, and never ended.
            Image img;
            VK_BeginScreenPass(ctx, f, kBlack);
            VK_ReadbackFrameRGBA8(ctx, f, img.px, img.w, img.h);
            if (TriangleFrames(ctx, r, 30, "missed_end_frame (after)")) {
                const int errors = CountVkLog("the previous frame was not ended with VK_EndFrame", 2);
                if (errors != 1)
                    Fail("missed_end_frame: %d 'not ended' error lines, want 1", errors);
                else if (ctx.impl->testSlotSyncRebuilds != rebuilds0 + 1)
                    Fail("missed_end_frame: frame slots rebuilt %u times, want 1",
                         ctx.impl->testSlotSyncRebuilds - rebuilds0);
                else if (!img.px.empty())
                    Fail("missed_end_frame: the abandoned frame's readback delivered pixels");
            }
            // The cap on retired command buffers: 20 more missed frames park
            // up to the cap, then each falls back with one error line.
            ExpectModuleError("(the cap)");
            const size_t cap = VkContextImpl::kMaxParkedCmdBuffers;
            for (int i = 0; i < 20 && !Failed(); ++i) {
                VkFrame m;
                BeginFrame(ctx, m);
            }
            const size_t parked = ctx.impl->parkedCmdBuffers.size();
            Check(parked == cap, "missed_end_frame: the retired command buffers are not capped");
            // Recoveries: the first missed frame, then 19 (the loop's first
            // VK_BeginFrame finds no frame open); 20 in all.
            Check(CountVkLog("(the cap)", 2) == (int)(20 - cap), "missed_end_frame: not one cap line per fallback");
            if (!Failed())
                TriangleFrames(ctx, r, 5, "missed_end_frame (past the cap)");
        }
    }
    r.Shutdown(ctx);
    ShutdownContext(ctx);
}

// A frame function re-entered without a guard (a modal-loop callback that
// draws several frames, say). Frame A is open when the program calls
// VK_BeginFrame again (frame B): B recovers A as in missed_end_frame and A's
// command buffer is retired (replaced in its slot, parked). Three complete
// inner frames (B, C, D) run, so both slots come round again; none of them
// uses A's command buffer. The outer code's calls with A are refused at the
// module boundary, one error line each, and VK_EndFrame(A) returns Skipped
// without touching the open frame; recording into A.cmd afterwards stays
// valid because nothing reset or submitted it. Then 30 frames pass the
// triangle check; no call blocks longer than 1 s. Inside B's VK_BeginFrame
// the log hook calls VK_BeginFrame once more: a call that arrives while a
// frame call runs is refused and abandons nothing.
VkContext* g_reenterCtx = nullptr;
int g_reenterCalls = 0;
VkFrameStatus g_reenterStatus = VkFrameStatus::Ok;

void ReenterFromLog(int level, const char* message)
{
    if (!g_reenterCtx || level != 2 || !message ||
        !std::strstr(message, "the previous frame was not ended with VK_EndFrame"))
        return;
    VkContext& ctx = *g_reenterCtx;
    g_reenterCtx = nullptr;   // once
    ++g_reenterCalls;
    VkFrame inner;
    g_reenterStatus = VK_BeginFrame(ctx, inner);
    if (g_reenterStatus == VkFrameStatus::Ok)
        VK_EndFrame(ctx, inner);   // (a failure below either way)
}

void ScenarioReentrantFrame()
{
    VkContext ctx;
    Renderer r;
    // Four frames, not FaultSetup's three: frame A then starts on slot 0, the
    // slot the slot rebuild after the recovery hands out first.
    if (FaultSetup(ctx, r, "reentrant_frame (before)") && TriangleFrame(ctx, r, "reentrant_frame (before)")) {
        ExpectModuleError("the previous frame was not ended with VK_EndFrame");
        ExpectModuleError("is not the open frame's");
        ExpectModuleError("called while VK_BeginFrame or VK_EndFrame is running");
        ResetFrameTiming();
        const uint32_t rebuilds0 = ctx.impl->testSlotSyncRebuilds;
        const float pos[3][3] = { { -0.6f, -0.6f, 0.5f }, { 0.6f, -0.6f, 0.5f }, { 0.0f, 0.7f, 0.5f } };
        const float green[4] = { 0, 1, 0, 1 };
        const VkViewport vp{ 0.0f, 0.0f, 16.0f, 16.0f, 0.0f, 1.0f };
        VkFrame a;
        if (BeginFrame(ctx, a)) {
            // The outer frame function, half done. It records only state that
            // names no object: the recovery's swapchain recreate replaces the
            // swapchain images, and a buffer naming one of them could not be
            // recorded into afterwards (README, the re-entry rule).
            ctx.vkCmdSetViewport_(a.cmd, 0, 1, &vp);

            // The re-entered frame function.
            g_reenterCtx = &ctx;
            g_reenterCalls = 0;
            g_reenterStatus = VkFrameStatus::Ok;
            SetVkLogHook(ReenterFromLog);
            VkFrame b;
            const VkFrameStatus sb = TimedBeginFrame(ctx, b);
            SetVkLogHook(nullptr);
            g_reenterCtx = nullptr;
            if (sb != VkFrameStatus::Ok) {
                Fail("reentrant_frame: the re-entered VK_BeginFrame returned %s, want Ok",
                     sb == VkFrameStatus::Skipped ? "Skipped" : "DeviceLost");
            } else {
                Check(g_reenterCalls == 1 && g_reenterStatus == VkFrameStatus::Skipped,
                      "reentrant_frame: VK_BeginFrame called from inside VK_BeginFrame was not refused");
                Check(CountVkLog("VK_BeginFrame: called while VK_BeginFrame or VK_EndFrame is running", 2) == 1,
                      "reentrant_frame: the refused inner VK_BeginFrame did not log one error line");
                Check(b.cmd != a.cmd, "reentrant_frame: the recovering frame uses the stale frame's command buffer");
                Check(ctx.impl->parkedCmdBuffers.size() == 1 && ctx.impl->parkedCmdBuffers[0] == a.cmd,
                      "reentrant_frame: the stale frame's command buffer was not retired");

                // The outer code goes on with the stale frame A: every call is
                // refused, and B's state is untouched.
                const int stale0 = CountVkLog("is not the open frame's", 2);
                VK_BeginScreenPass(ctx, a, kBlack);
                Check(CountVkLog("is not the open frame's", 2) == stale0 + 1,
                      "reentrant_frame: VK_BeginScreenPass with the stale frame was not refused once");
                Check(ctx.activeColorFormat == VK_FORMAT_UNDEFINED && !ctx.impl->passOpen,
                      "reentrant_frame: VK_BeginScreenPass with the stale frame opened a pass");
                VK_EndScreenPass(ctx, a);
                Check(CountVkLog("is not the open frame's", 2) == stale0 + 2,
                      "reentrant_frame: VK_EndScreenPass with the stale frame was not refused once");
                const VkFrameStatus sa = TimedEndFrame(ctx, a);
                Check(sa == VkFrameStatus::Skipped, "reentrant_frame: VK_EndFrame with the stale frame did not return Skipped");
                Check(CountVkLog("is not the open frame's", 2) == stale0 + 3,
                      "reentrant_frame: VK_EndFrame with the stale frame was not refused once");
                Check(ctx.impl->frameOpen && ctx.impl->frameCmd == b.cmd,
                      "reentrant_frame: VK_EndFrame with the stale frame ended the open frame");

                // B, the inner frame function, ends normally; then two more
                // complete inner frames, so both slots come round again. None
                // may use A's command buffer.
                if (!Failed()) {
                    VK_BeginScreenPass(ctx, b, kBlack);
                    r.DrawTri(ctx, b.cmd, pos, green);
                    VK_EndScreenPass(ctx, b);
                    EndFrame(ctx, b);
                }
                for (int i = 0; i < 2 && !Failed(); ++i) {
                    VkFrame g;
                    if (!BeginFrame(ctx, g))
                        break;
                    Check(g.cmd != a.cmd, "reentrant_frame: a later inner frame uses the stale frame's command buffer");
                    VK_BeginScreenPass(ctx, g, kBlack);
                    r.DrawTri(ctx, g.cmd, pos, green);
                    VK_EndScreenPass(ctx, g);
                    if (i == 1 && !Failed()) {
                        // The outer code resumes inside the last inner frame:
                        // its own recording into A.cmd is still valid (A's
                        // buffer is neither reset nor pending), and its calls
                        // with A are refused as before.
                        ctx.vkCmdSetViewport_(a.cmd, 0, 1, &vp);
                        const int s0 = CountVkLog("is not the open frame's", 2);
                        VK_BeginScreenPass(ctx, a, kBlack);
                        VK_EndScreenPass(ctx, a);
                        Check(TimedEndFrame(ctx, a) == VkFrameStatus::Skipped,
                              "reentrant_frame: VK_EndFrame with the stale frame (later) did not return Skipped");
                        Check(CountVkLog("is not the open frame's", 2) == s0 + 3,
                              "reentrant_frame: the later stale-frame calls were not each refused once");
                        Check(ctx.impl->frameOpen && ctx.impl->frameCmd == g.cmd,
                              "reentrant_frame: a later stale-frame call touched the open frame");
                    }
                    EndFrame(ctx, g);
                }
                if (!Failed() && NoCallBlocked("reentrant_frame (the re-entered frames)") &&
                    TriangleFrames(ctx, r, 30, "reentrant_frame (after)")) {
                    const int errors = CountVkLog("the previous frame was not ended with VK_EndFrame", 2);
                    if (errors != 1)
                        Fail("reentrant_frame: %d 'not ended' error lines, want 1", errors);
                    else if (ctx.impl->testSlotSyncRebuilds != rebuilds0 + 1)
                        Fail("reentrant_frame: frame slots rebuilt %u times, want 1",
                             ctx.impl->testSlotSyncRebuilds - rebuilds0);
                }
            }
        }
    }
    r.Shutdown(ctx);
    ShutdownContext(ctx);
}

// VK_Shutdown while a frame is still open (VK_EndFrame never called), with
// the screen pass open and a triangle recorded: the open frame is abandoned
// first, so the acquire's semaphore signal is consumed before the semaphore
// is destroyed. Shutdown returns within 5 s, with no leak (ShutdownContext)
// and, under --validation, no validation error; then VK_Init on the same
// window and 10 frames pass the triangle check.
void ScenarioShutdownMidFrame()
{
    VkContext ctx;
    Renderer r;
    if (FaultSetup(ctx, r, "shutdown_mid_frame (before)")) {
        VkFrame f;
        if (BeginFrame(ctx, f)) {
            VK_BeginScreenPass(ctx, f, kBlack);
            const float pos[3][3] = { { -0.6f, -0.6f, 0.5f }, { 0.6f, -0.6f, 0.5f }, { 0.0f, 0.7f, 0.5f } };
            const float green[4] = { 0, 1, 0, 1 };
            r.DrawTri(ctx, f.cmd, pos, green);
            r.Shutdown(ctx);
            const double t0 = NowMs();
            ShutdownContext(ctx);
            const double ms = NowMs() - t0;
            if (ms > 5000.0)
                Fail("shutdown_mid_frame: VK_Shutdown with a frame open took %.0f ms", ms);
            else
                Check(CountVkLog("VK_Shutdown: a frame was still open", 1) == 1,
                      "shutdown_mid_frame: the open frame was not abandoned (one warning) by VK_Shutdown");
        }
    }
    r.Shutdown(ctx);
    ShutdownContext(ctx);
    if (Failed() || Skipped())
        return;
    if (!InitContext(ctx, BaseInfo()))
        return;
    SetResizeTarget(&ctx);
    Renderer r2;
    ResetFrameTiming();
    if (r2.Init(ctx))
        TriangleFrames(ctx, r2, 10, "shutdown_mid_frame (after re-init)");
    r2.Shutdown(ctx);
    ShutdownContext(ctx);
}

void ScenarioReinitWithWindow()
{
    if (!OpenWindow())
        return;
    // "init, 10 frames, shutdown, init, 10 frames", three times; the leak
    // check runs at every shutdown (ShutdownContext: no VMA allocation besides
    // the swapchain attachments, of which BaseInfo makes none).
    for (int cycle = 0; cycle < 6 && !Failed() && !Skipped(); ++cycle) {
        VkContext ctx;
        if (!InitContext(ctx, BaseInfo()))
            return;
        SetResizeTarget(&ctx);
        char what[64];
        std::snprintf(what, sizeof(what), "reinit_with_window (cycle %d)", cycle + 1);
        Renderer r;
        if (r.Init(ctx))
            TriangleFrames(ctx, r, 10, what);
        r.Shutdown(ctx);
        VK_FlushDeferred(ctx);
        if (!Failed() && VK_DebugLiveAllocationCount(ctx) != 0)
            Fail("%s: %u VMA allocations live before shutdown", what, VK_DebugLiveAllocationCount(ctx));
        ShutdownContext(ctx);
    }
}

struct Scenario { const char* name; void (*run)(); };
const Scenario kScenarios[] = {
    { "clear", ScenarioClear },
    { "triangle", ScenarioTriangle },
    { "depth", ScenarioDepth },
    { "msaa", ScenarioMsaa },
    { "msaa_clamped", ScenarioMsaaClamped },
    { "lazy_suspend", ScenarioLazySuspend },
    { "resize", ScenarioResize },
    { "recreate_storm", ScenarioRecreateStorm },
    { "minimized", ScenarioMinimized },
    { "present_modes", ScenarioPresentModes },
    { "pipeline_key", ScenarioPipelineKey },
    { "screen_pass_defaults", ScenarioScreenPassDefaults },
    { "hdr_test_mode", ScenarioHdrTestMode },
    { "hdr_toggle", ScenarioHdrToggle },
    { "hdr_on_unavailable", ScenarioHdrOnUnavailable },
    { "abandon_begin", ScenarioAbandonBegin },
    { "abandon_submit", ScenarioAbandonSubmit },
    { "present_out_of_date", ScenarioPresentOutOfDate },
    { "device_lost", ScenarioDeviceLost },
    { "missed_end_frame", ScenarioMissedEndFrame },
    { "reentrant_frame", ScenarioReentrantFrame },
    { "shutdown_mid_frame", ScenarioShutdownMidFrame },
    { "reinit_with_window", ScenarioReinitWithWindow },
    { "upload_mid_frame", ScenarioUploadMidFrame },                 // smoke_scenarios_port.cpp
    { "swapchain_image_accessor", ScenarioSwapchainImageAccessor }, // smoke_scenarios_port.cpp
};

} // namespace

int main(int argc, char** argv)
{
    const char* name = nullptr;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--validation") == 0) Opt().validation = true;
        else if (std::strcmp(argv[i], "--verbose") == 0) Opt().verbose = true;
        else if (std::strcmp(argv[i], "--list") == 0) {
            for (const Scenario& s : kScenarios)
                std::printf("%s\n", s.name);
            return 0;
        } else name = argv[i];
    }
    const Scenario* sc = nullptr;
    for (const Scenario& s : kScenarios)
        if (name && std::strcmp(s.name, name) == 0)
            sc = &s;
    if (!sc) {
        std::printf("usage: smoke <scenario> [--validation] [--verbose]   (smoke --list names them)\n");
        return kExitFail;
    }

    // A stray value from the caller's shell would change device choice.
    SetEnv("VK_CORE_DEVICE", nullptr);
    SetEnv("VK_CORE_TEST_FAIL", nullptr);
    // The layer reads this when the instance is created; off by default.
    if (Opt().validation)
        SetEnv("VK_KHRONOS_VALIDATION_VALIDATE_SYNC", "true");
    InstallLogCapture();

    sc->run();
    CloseWindow();

    const int moduleErrors = TakeModuleErrors();
    if (moduleErrors > 0)
        Fail("vk_core logged %d error line(s)", moduleErrors);
    if (Opt().validation && ValidationErrors() > 0)
        Fail("%u validation error(s)", ValidationErrors());
    // A run asked to validate that could not is not a pass (the run without
    // --validation covers the rest). A scenario that skipped for its own
    // reason keeps that reason.
    if (Opt().validation && !ValidationCovered())
        Skip("validation layer not installed");

    std::string extra;
    if (Opt().validation) {
        char buf[96];
        if (ValidationCovered())
            std::snprintf(buf, sizeof(buf), " (validation: %u errors, %u warnings)", ValidationErrors(), ValidationWarnings());
        else
            std::snprintf(buf, sizeof(buf), " (validation not covered)");
        extra = buf;
    }
    if (Failed()) {
        DumpLog();
        std::printf("FAIL %s: %s%s\n", sc->name, Reason().c_str(), extra.c_str());
        return kExitFail;
    }
    if (Skipped()) {
        std::printf("SKIP %s: %s%s\n", sc->name, Reason().c_str(), extra.c_str());
        return kExitSkip;
    }
    std::printf("PASS %s%s\n", sc->name, extra.c_str());
    return kExitPass;
}
