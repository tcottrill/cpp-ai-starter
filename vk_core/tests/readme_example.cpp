// SPDX-License-Identifier: MIT
// readme_example.cpp - the "Frame loop" example of vk_core/README.md, copied
// verbatim below this comment, so the test scripts can prove it still
// compiles against vk_core.h and sys_window.h (warnings are errors). It is
// compiled only, never linked or run: AppMain is the function a program's
// entry file calls (window/README.md). When the README example changes, copy
// it here again; when this file has to change to compile, change the README.
#include <chrono>
#include <cstdio>
#include <thread>

#include "sys_window.h"
#include "vk_core.h"

static void Log(int level, const char* text) { std::fprintf(stderr, "[%d] %s\n", level, text); }

struct App : IWindowEvents {
    VkContext ctx;
    bool ready = false;     // VK_Init succeeded
    bool lost = false;      // the device was lost
    bool inFrame = false;   // guards RunFrame against re-entry

    // Required on Wayland, which reports no OUT_OF_DATE on a resize.
    void OnResize(int, int) override { if (ready) VK_RequestSwapchainRecreate(ctx); }
    // Windows runs a modal loop while the window is dragged or resized; draw
    // from it too, or the picture freezes until the mouse is released.
    void OnModalFrame() override { RunFrame(); }

    // One frame. Skipped: nothing drawn (minimized, swapchain just rebuilt).
    VkFrameStatus RunFrame()
    {
        if (!ready || lost || inFrame)
            return VkFrameStatus::Skipped;
        inFrame = true;
        VkFrame f;
        VkFrameStatus s = VK_BeginFrame(ctx, f);
        if (s == VkFrameStatus::Ok) {
            VkScreenPassInfo pass;
            pass.clearColor[0] = 0.25f;
            pass.clearColor[1] = 0.5f;
            pass.clearColor[2] = 0.75f;
            VK_BeginScreenPass(ctx, f, pass);
            // Draw into f.cmd here, with pipelines built for VK_ActivePipelineKey(ctx).
            VK_EndScreenPass(ctx, f);
            s = VK_EndFrame(ctx, f);
        }
        if (s == VkFrameStatus::DeviceLost)
            lost = true;    // or recover: see "Device loss"
        inFrame = false;
        return s;
    }
};

int AppMain(int, char**)
{
    VK_SetLogCallback(Log);
    Window_SetLogCallback(Log);
    ISystemWindow& window = GetSystemWindow();
    App app;
    WindowConfig cfg;
    cfg.title = "vk_core example";
    if (!window.Create(cfg, &app))
        return 1;

    VkInitInfo info;
    info.surface = window.Presentation();
    info.appName = "vk_core example";
    if (!VK_Init(app.ctx, info)) {
        window.Destroy();
        return 1;
    }
    app.ready = true;

    while (window.PumpEvents() && !app.lost) {
        if (app.RunFrame() == VkFrameStatus::Skipped)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));   // minimized: do not spin
    }

    app.ready = false;
    VK_Shutdown(app.ctx);
    window.Destroy();
    return window.ExitCode();
}
