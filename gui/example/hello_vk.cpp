// SPDX-License-Identifier: MIT
// hello_vk.cpp - the Vulkan backend of hello_gui: vk_core device, swapchain and
// frame loop, with the gui module's Vulkan renderer, font backend and texture
// loader drawing into the screen pass.
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <utility>

#include "hello_backend.h"
#include "hello_frame_limiter.h"

#include "MathUtils.h"
#include "display_refresh.h"
#include "sys_log.h"
#include "sys_window.h"
#include "ui_renderer_vk.h"
#include "ui_texture_vk.h"
#include "vk_core.h"
#include "winfont_backend_vk.h"

namespace
{
    // The present mode in words, for the log.
    const char* PresentModeName(VkPresentModeKHR mode)
    {
        switch (mode)
        {
        case VK_PRESENT_MODE_IMMEDIATE_KHR:    return "IMMEDIATE";
        case VK_PRESENT_MODE_MAILBOX_KHR:      return "MAILBOX";
        case VK_PRESENT_MODE_FIFO_KHR:         return "FIFO";
        case VK_PRESENT_MODE_FIFO_RELAXED_KHR: return "FIFO_RELAXED";
        default:                               return "another mode";
        }
    }

    class VulkanBackend final : public IHelloBackend
    {
    public:
        const char* Name() const override { return "vk"; }

        bool Init(ISystemWindow& window, bool validation) override
        {
            VkInitInfo info;
            info.surface = window.Presentation();
            info.appName = "hello_gui";
            info.validation = validation;
            // Low latency: MAILBOX where the surface offers it, so the newest frame is the one
            // shown and the UI does not trail the mouse by the frames FIFO would queue. Such a
            // mode never blocks, so PaceFrame runs a frame limiter while vk_core says it is needed.
            info.vsync = true;
            info.presentPref = VkPresentPref::LowLatency;
            if (!VK_Init(ctx_, info))
                return false;
            deviceUp_ = true;
            window_ = &window;
            NotePresentMode();
            if (validation && !ctx_.validationEnabled)
            {
                // A run that asked for validation must not pass without it.
                LOG_ERROR("Vulkan validation was requested (--validation) but the validation layer is not installed");
                validationMissing_ = true;
                return false;
            }
            std::snprintf(describe_, sizeof(describe_), validation ? "Vulkan, validation layer active" : "Vulkan, validation off");

            // The font backend first: baking a font creates its atlas through it.
            // UseVK makes it the process-wide default backend; a font set to a
            // backend of its own would lose it when the font is baked (see
            // the example README).
            fontBackend_ = winfont::UseVK(ctx_);
            if (!fontBackend_ || !renderer_.Init(ctx_))
                return false;
            renderer_.SetSmoothShapes(true);
            return true;
        }

        UITextureBackend* TextureBackend() override { return UITextureVK_Backend(ctx_); }

        void OnResize() override
        {
            if (deviceUp_)
                VK_RequestSwapchainRecreate(ctx_);
        }

        bool BeginFrame(int canvasW, int canvasH, int targetW, int targetH) override
        {
            if (!deviceUp_ || ctx_.deviceLost)
                return false;
            const VkFrameStatus s = VK_BeginFrame(ctx_, frame_);
            NotePresentMode();   // a swapchain recreate can change the mode
            if (s != VkFrameStatus::Ok)
                return false;   // Skipped: minimized or the swapchain was just rebuilt
            if (canvasW <= 0 || canvasH <= 0)
            {
                // A frame was opened for a window with no client area: close it
                // without drawing (a canvas of zero pixels is nothing to draw into).
                VK_EndFrame(ctx_, frame_);
                return false;
            }

            VkScreenPassInfo pass;
            pass.clearColor[0] = 0.012f;   // linear; the swapchain format is sRGB
            pass.clearColor[1] = 0.016f;
            pass.clearColor[2] = 0.028f;
            VK_BeginScreenPass(ctx_, frame_, pass);

            // Exactly once per frame, before the first Render.
            renderer_.SetFrameContext(ctx_, frame_.cmd, frame_.imageIndex, frame_.frameIndex);
            fontBackend_->SetFrameContext(ctx_, frame_.cmd, frame_.imageIndex, frame_.frameIndex);
            // The canvas size, not the swapchain size; the scale below carries the ratio.
            renderer_.SetScreenSize(canvasW, canvasH);
            fontBackend_->SetScreenSize(canvasW, canvasH);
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
            VK_EndScreenPass(ctx_, frame_);

            bool asked = true;
            std::vector<uint8_t> pixels;
            uint32_t w = 0, h = 0;
            if (shot)
                asked = VK_ReadbackFrameRGBA8(ctx_, frame_, pixels, w, h);

            const VkFrameStatus s = VK_EndFrame(ctx_, frame_);
            if (s != VkFrameStatus::Ok)
                return false;
            if (shot)
            {
                if (!asked || pixels.empty())
                {
                    LOG_ERROR("the frame could not be read back (swapchain without TRANSFER_SRC?)");
                    return false;
                }
                shot->w = static_cast<int>(w);
                shot->h = static_cast<int>(h);
                shot->rgba = std::move(pixels);
            }
            return true;
        }

        void PaceFrame() override
        {
            // Asked every frame: FIFO paces the loop itself (no limiter, never two pacers); MAILBOX
            // and IMMEDIATE do not block.
            if (!VK_NeedsFrameLimiter(ctx_))
            {
                limiter_.Reset();
                limiterOn_ = false;
                return;
            }
            const auto now = std::chrono::steady_clock::now();
            if (!limiterOn_ || now >= nextRefreshPoll_)
            {
                // The display's refresh rate, read again about once a second so the rate follows the
                // window to another monitor; 60 when the platform does not know it.
                const double hz = window_ ? Display_QueryRefreshHz(window_->NativeHandle()) : 0.0;
                const double rate = HelloFrameLimiter::RateForRefresh(hz);
                if (!limiterOn_ || rate != limiter_.Rate())
                    LOG_INFO("frame limiter on at %.2f Hz (display refresh %.2f Hz)", rate, hz);
                limiter_.SetRate(rate);
                nextRefreshPoll_ = now + std::chrono::seconds(1);
                limiterOn_ = true;
            }
            limiter_.Throttle();
            ++limitedFrames_;
        }

        const char* PacingNote() const override
        {
            std::snprintf(note_, sizeof(note_), "present mode %s, frame limiter %s",
                          PresentModeName(ctx_.presentMode),
                          limitedFrames_ > 0 ? "ran" : "did not run");
            return note_;
        }

        void Shutdown() override
        {
            if (!deviceUp_)
                return;
            renderer_.Shutdown(ctx_);
            if (fontBackend_)
                fontBackend_->Shutdown(ctx_);
            fontBackend_ = nullptr;
            winfont::Shutdown();   // deletes the default backend UseVK installed
            VK_FlushDeferred(ctx_);
            VK_Shutdown(ctx_);
            deviceUp_ = false;
        }

        int ProblemCount() const override
        {
            return static_cast<int>(ctx_.validationErrorCount + ctx_.validationWarningCount);
        }
        bool DeviceLost() const override { return ctx_.deviceLost; }
        bool ValidationMissing() const override { return validationMissing_; }
        const char* Describe() const override { return describe_; }

    private:
        // Logs the present mode in use once at start and again when it changes.
        void NotePresentMode()
        {
            if (!deviceUp_ || ctx_.presentMode == loggedMode_)
                return;
            loggedMode_ = ctx_.presentMode;
            LOG_INFO("present mode: %s (%s)", PresentModeName(loggedMode_),
                     VK_NeedsFrameLimiter(ctx_) ? "does not block, a frame limiter paces the loop"
                                                : "the display paces the loop, no frame limiter");
        }

        VkContext ctx_;
        ISystemWindow* window_ = nullptr;
        HelloFrameLimiter limiter_;
        VkPresentModeKHR loggedMode_ = VK_PRESENT_MODE_MAX_ENUM_KHR;
        bool limiterOn_ = false;
        int limitedFrames_ = 0;
        std::chrono::steady_clock::time_point nextRefreshPoll_{};
        mutable char note_[160] = "";
        VkFrame frame_{};
        UIRendererVK renderer_;
        winfont::VulkanFontBackend* fontBackend_ = nullptr;   // owned by winfont's default slot
        bool deviceUp_ = false;
        bool validationMissing_ = false;
        bool frameOpen_ = false;
        char describe_[160] = "Vulkan";
    };
}

std::unique_ptr<IHelloBackend> CreateVulkanBackend()
{
    return std::make_unique<VulkanBackend>();
}
