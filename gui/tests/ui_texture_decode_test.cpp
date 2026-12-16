// SPDX-License-Identifier: MIT
// Native test for the texture loaders' GPU-free part: PNG decode to RGBA8 and
// the row order each backend uploads, plus the Linux platform file. No GPU,
// no window, no OpenGL loader, no Vulkan device.
//
// The backends themselves (ui_texture_gl.cpp, ui_texture_vk.cpp) need a
// context to run; what they decide before touching one is in
// ui_texture_rows.h, which is what this test calls.
#include "ui_texture_rows.h"
#include "ui_platform_linux.h"
#include "ui_platform.h"
#include "png_loader.h"

#include <cstdio>
#include <string>
#include <vector>

static int failures = 0;
static void Check(bool ok, const char* name)
{
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) ++failures;
}

namespace
{
    // 4x2 RGBA. Every pixel is distinct, and the two rows differ, so a wrong
    // row order cannot pass by accident. Row 0 (top) is reds, row 1 is greens.
    std::vector<unsigned char> MakeImage()
    {
        std::vector<unsigned char> px;
        for (int y = 0; y < 2; ++y)
            for (int x = 0; x < 4; ++x)
            {
                px.push_back((unsigned char)(y == 0 ? 10 + 20 * x : 3 + x));
                px.push_back((unsigned char)(y == 0 ? 1 + x : 100 + 30 * x));
                px.push_back((unsigned char)(50 + 7 * x + 60 * y));
                px.push_back((unsigned char)(255 - 10 * x - 40 * y));
            }
        return px;
    }

    bool SameBytes(const unsigned char* a, const unsigned char* b, size_t n)
    {
        for (size_t i = 0; i < n; ++i)
            if (a[i] != b[i]) return false;
        return true;
    }
}

int main()
{
    // ---- RGBA decode ---------------------------------------------------------
    const std::vector<unsigned char> src = MakeImage();
    const size_t rowBytes = 4 * 4;
    Check(png_loader::write_png("tex_test_rgba.png", 4, 2, 4, src.data()), "test PNG written (4x2 RGBA)");

    UITextureImage img;
    std::string reason;
    Check(UITextureRows_Decode("tex_test_rgba.png", img, reason), "RGBA PNG decodes");
    Check(img.width == 4 && img.height == 2, "decoded size is 4x2");
    Check(img.rgba.size() == src.size(), "decoded buffer is width*height*4 bytes");
    Check(img.rgba.size() == src.size() && SameBytes(img.rgba.data(), src.data(), src.size()),
          "decoded pixels equal the written pixels, top row first");

    // ---- row order -----------------------------------------------------------
    std::vector<unsigned char> scratch;
    const unsigned char* gl = UITextureRows_Order(img.rgba.data(), img.width, img.height, true, scratch);
    Check(gl != img.rgba.data(), "GL order is a separate buffer");
    Check(gl == scratch.data() && scratch.size() == src.size(), "GL order fills the scratch buffer");
    Check(SameBytes(gl, src.data() + rowBytes, rowBytes), "GL upload starts with the image's bottom row");
    Check(SameBytes(gl + rowBytes, src.data(), rowBytes), "GL upload ends with the image's top row");
    Check(!SameBytes(src.data(), src.data() + rowBytes, rowBytes), "test image rows differ (order is observable)");

    std::vector<unsigned char> scratch2;
    const unsigned char* vk = UITextureRows_Order(img.rgba.data(), img.width, img.height, false, scratch2);
    Check(vk == img.rgba.data() && scratch2.empty(), "Vulkan order uses the decoded buffer as is");
    Check(SameBytes(vk, src.data(), rowBytes), "Vulkan upload starts with the image's top row");
    Check(SameBytes(vk + rowBytes, src.data() + rowBytes, rowBytes), "Vulkan upload ends with the image's bottom row");

    // The decoded image is not modified by preparing GL rows.
    Check(SameBytes(img.rgba.data(), src.data(), src.size()), "GL order leaves the decoded image unchanged");

    // A one-row image: both orders are the same.
    const unsigned char one[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    std::vector<unsigned char> scratch3;
    const unsigned char* oneGl = UITextureRows_Order(one, 2, 1, true, scratch3);
    Check(SameBytes(oneGl, one, 8), "one-row image keeps its pixels in GL order");

    // ---- greyscale PNG expands to RGBA ----------------------------------------
    const unsigned char grey[8] = { 0, 64, 128, 255, 255, 128, 64, 0 };
    Check(png_loader::write_png("tex_test_grey.png", 4, 2, 1, grey), "test PNG written (4x2 grey)");
    UITextureImage g;
    Check(UITextureRows_Decode("tex_test_grey.png", g, reason), "grey PNG decodes");
    bool greyOk = g.width == 4 && g.height == 2 && g.rgba.size() == 32;
    for (int i = 0; greyOk && i < 8; ++i)
        greyOk = g.rgba[i * 4 + 0] == grey[i] && g.rgba[i * 4 + 1] == grey[i] &&
                 g.rgba[i * 4 + 2] == grey[i] && g.rgba[i * 4 + 3] == 255;
    Check(greyOk, "grey PNG becomes RGBA with r = g = b = grey and alpha 255");

    // Grey + alpha keeps its alpha.
    const unsigned char ga[8] = { 10, 200, 20, 150, 30, 100, 40, 0 };
    Check(png_loader::write_png("tex_test_ga.png", 2, 2, 2, ga), "test PNG written (2x2 grey+alpha)");
    UITextureImage a;
    Check(UITextureRows_Decode("tex_test_ga.png", a, reason), "grey+alpha PNG decodes");
    bool gaOk = a.width == 2 && a.height == 2 && a.rgba.size() == 16;
    for (int i = 0; gaOk && i < 4; ++i)
        gaOk = a.rgba[i * 4 + 0] == ga[i * 2] && a.rgba[i * 4 + 1] == ga[i * 2] &&
               a.rgba[i * 4 + 2] == ga[i * 2] && a.rgba[i * 4 + 3] == ga[i * 2 + 1];
    Check(gaOk, "grey+alpha PNG becomes RGBA with its alpha kept");

    // ---- failures are clean -------------------------------------------------
    UITextureImage bad;
    bad.width = 7;
    std::string why;
    Check(!UITextureRows_Decode("tex_test_does_not_exist.png", bad, why), "a missing file fails");
    Check(!why.empty(), "a missing file gives a reason");
    Check(bad.width == 0 && bad.height == 0 && bad.rgba.empty(), "a failed decode leaves the image empty");

    // A file that is not a PNG.
    {
        std::FILE* f = std::fopen("tex_test_notpng.png", "wb");
        if (f) { std::fputs("this is not a png file at all", f); std::fclose(f); }
    }
    UITextureImage notPng;
    std::string why2;
    Check(!UITextureRows_Decode("tex_test_notpng.png", notPng, why2) && !why2.empty() && notPng.rgba.empty(),
          "a file that is not a PNG fails with a reason");

    // ---- the Linux platform file ---------------------------------------------
    UIPlatform_Set(nullptr);
    UIPlatformLinux_Install();
    UIPlatform* p = UIPlatform_Get();
    Check(p != nullptr, "UIPlatformLinux_Install leaves a platform installed");
    std::string clip;
    Check(p->SetClipboardText("linux clip \xCE\xBB"), "clipboard set succeeds");
    Check(p->GetClipboardText(clip) && clip == "linux clip \xCE\xBB", "clipboard get returns the text that was set");
    p->SetMouseCursor(UIMouseCursor::TextBeam);   // must be harmless
    Check(p->DoubleClickSeconds() == 0.5f, "double-click time is 0.5 seconds");

    // With a cursor function: the shapes reach it, everything else is as before.
    static UIMouseCursor lastCursor;
    static int cursorCalls;
    lastCursor = UIMouseCursor::Arrow;
    cursorCalls = 0;
    UIPlatformLinux_Install([](UIMouseCursor cursor) { lastCursor = cursor; ++cursorCalls; });
    p = UIPlatform_Get();
    p->SetMouseCursor(UIMouseCursor::ResizeNWSE);
    Check(cursorCalls == 1 && lastCursor == UIMouseCursor::ResizeNWSE, "the host's cursor function gets the shape");
    Check(p->GetClipboardText(clip) && clip == "linux clip \xCE\xBB" && p->DoubleClickSeconds() == 0.5f,
          "with a cursor function the clipboard text and the double-click time are kept");
    UIPlatformLinux_Install();
    UIPlatform_Get()->SetMouseCursor(UIMouseCursor::Move);
    Check(cursorCalls == 1, "installing without a function ends the cursor calls");
    UIPlatform_Set(nullptr);

    for (const char* f : { "tex_test_rgba.png", "tex_test_grey.png", "tex_test_ga.png", "tex_test_notpng.png" })
        std::remove(f);
    std::printf("UI texture decode tests: %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
