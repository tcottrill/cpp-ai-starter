// SPDX-License-Identifier: MIT
// hello_backend.h - what hello_gui needs from a graphics backend. The OpenGL
// and Vulkan implementations are in hello_gl.cpp and hello_vk.cpp; the demo and
// the main loop use only this interface.
#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "ui_atlas_cache.h"
#include "ui_draw.h"
#include "winfont.h"
#include "winfont_textbox.h"

class ISystemWindow;

// A captured frame: RGBA8, tightly packed, top row first.
struct HelloImage
{
    int w = 0;
    int h = 0;
    std::vector<uint8_t> rgba;
};

class IHelloBackend
{
public:
    virtual ~IHelloBackend() = default;

    virtual const char* Name() const = 0;

    // Device or context, the font backend and the UI renderer. validation asks
    // the Vulkan backend for the Khronos layer (ignored by OpenGL, which turns
    // on its debug output instead).
    virtual bool Init(ISystemWindow& window, bool validation) = 0;

    virtual UITextureBackend* TextureBackend() = 0;

    // The window was resized.
    virtual void OnResize() = 0;

    // Opens a frame. canvasW x canvasH is the size in UI pixels, targetW x targetH the
    // client area in real pixels; their ratio is the framebuffer scale. False means
    // nothing can be drawn now (minimized, swapchain being rebuilt, device
    // lost): the caller builds no UI and calls neither Render nor EndFrame.
    virtual bool BeginFrame(int canvasW, int canvasH, int targetW, int targetH) = 0;

    // Draws one UI draw list into the open frame. spanW x spanH is what the projection
    // covers in UI pixels: target / UI scale, not rounded, so glyphs baked at the UI
    // scale land exactly on the screen's pixels.
    virtual void Render(UIDrawList& list, UIFontSet& fonts, const GameTextStyles& styles,
                        float spanW, float spanH) = 0;

    // Closes the frame and presents it. With a non-null shot, the presented
    // image is copied into it first. False when the frame was not presented
    // or the capture failed.
    virtual bool EndFrame(HelloImage* shot) = 0;

    // Called once after each frame that was presented. A backend whose present
    // does not block (Vulkan with a MAILBOX or IMMEDIATE present mode) paces the
    // loop here; the others do nothing.
    virtual void PaceFrame() {}

    // What presentation did, for the one summary line at exit: the present mode
    // and whether a frame limiter ran. Valid until the next call.
    virtual const char* PacingNote() const { return "present mode not applicable (swap interval 1), frame limiter not used"; }

    // Orderly teardown: renderer, font backend, then device or context.
    // The caller has already shut the demo down (atlas, fonts).
    virtual void Shutdown() = 0;

    // Problems the backend counted: Vulkan validation errors and warnings, GL
    // debug messages of error severity and glGetError results. Zero is clean.
    virtual int  ProblemCount() const = 0;
    virtual bool DeviceLost() const { return false; }
    // Init failed because validation was requested and the layer is not installed.
    virtual bool ValidationMissing() const { return false; }

    // One line saying what ran (validation layer active or not, GL version).
    virtual const char* Describe() const = 0;
};

std::unique_ptr<IHelloBackend> CreateVulkanBackend();
std::unique_ptr<IHelloBackend> CreateOpenGLBackend();
