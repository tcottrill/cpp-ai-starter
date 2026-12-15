// SPDX-License-Identifier: MIT
// Native test for window art: ScreenTheme::windowSkin, windowTitleSkin and popupSkin
// (immediate-mode windows, popups, modals, menus and combo lists). No GPU: a fake
// UITextureBackend hands out a texture id and the test reads the draw commands.
//
// The hashes in kBaseline were captured from the code as it was BEFORE the three slots
// existed (a slot that is off, or whose art is missing, must draw exactly that): FNV-1a
// over the bytes of every command's type, stacking level, layer, z, rectangle, style and
// text. Lines ending in "// NEWMEMBERS" use a member added by the same change; the
// capture was made from this file with those lines removed.
#define UI_TEST_REAL_SKIN_SOURCES
#define main windows_test_main
#include "ui_context_windows_test.cpp"
#undef main

#include "ui_atlas_cache.h"
#include "ui_widgets.h"

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace
{
struct FakeBackend : UITextureBackend
{
    bool Load(const std::string&, bool, UITextureId& outId, int& outW, int& outH) override { outId = 100; outW = 128; outH = 64; return true; }
    void Destroy(UITextureId) override {}
    bool FlippedV() const override { return false; }
};

uint64_t Hash(const UIDrawList& list)
{
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](const void* p, size_t n)
    {
        const unsigned char* b = static_cast<const unsigned char*>(p);
        for (size_t i = 0; i < n; ++i) { h ^= b[i]; h *= 1099511628211ull; }
    };
    for (const auto& c : list.Commands())
    {
        const int head[4] = { (int)c.type, (int)c.stackLevel, (int)c.stackSeq, 0 };
        mix(head, sizeof head);
        switch (c.type)
        {
        case UIDrawCommandType::Rect:
            mix(&c.rect.rect, sizeof(Rect2D)); mix(&c.rect.style.fillColor, sizeof(Vec4)); mix(&c.rect.style.fillColorBottom, sizeof(Vec4));
            mix(&c.rect.style.cornerRadius, sizeof(float)); { const int g = c.rect.style.gradient ? 1 : 0; mix(&g, sizeof g); }
            { const int i[2] = { (int)c.rect.layer, c.rect.zOrder }; mix(i, sizeof i); }
            break;
        case UIDrawCommandType::Border:
            mix(&c.border.rect, sizeof(Rect2D)); mix(&c.border.style.color, sizeof(Vec4));
            mix(&c.border.style.thickness, sizeof(float)); mix(&c.border.style.cornerRadius, sizeof(float));
            { const int i[2] = { (int)c.border.layer, c.border.zOrder }; mix(i, sizeof i); }
            break;
        case UIDrawCommandType::Text:
            mix(&c.text.rect, sizeof(Rect2D)); mix(c.text.text.data(), c.text.text.size());
            { const int i[2] = { (int)c.text.layer, c.text.zOrder }; mix(i, sizeof i); }
            break;
        case UIDrawCommandType::SpriteRect:
            mix(&c.spriteRect.rect, sizeof(Rect2D)); mix(&c.spriteRect.uv, sizeof(Vec4));
            { const int i[2] = { (int)c.spriteRect.layer, c.spriteRect.zOrder }; mix(i, sizeof i); }
            break;
        case UIDrawCommandType::ClipPush:
            mix(&c.clipPush.clipRect, sizeof c.clipPush.clipRect);
            break;
        default:
            break;
        }
    }
    return h;
}

constexpr unsigned kStateful = UIWindow_Movable | UIWindow_Resizable | UIWindow_Collapsible | UIWindow_NoSavedLayout;
const Rect2D kWindowRect(100, 100, 300, 250);

// The scenes: the draw list of the last of a few frames.
UIDrawList SceneStateful()
{
    Fixture f;
    for (int i = 0; i < 3; ++i) { f.Frame(); f.Window(kStateful); f.ui.Button("OK"); f.End(); }
    return f.ui.DrawList();
}
UIDrawList SceneLegacy()
{
    Fixture f;
    for (int i = 0; i < 3; ++i) { f.Frame(); f.Window(0); f.ui.Button("OK"); f.End(); }
    return f.ui.DrawList();
}
UIDrawList ScenePopup(bool modal)
{
    Fixture f;
    const UIId popup = f.ui.GetId(modal ? "Dialog" : "Menu");
    for (int i = 0; i < 4; ++i)
    {
        f.Frame(); f.Window(kStateful);
        if (i == 0) f.ui.OpenPopup(popup);
        if (modal ? f.ui.BeginPopupModal(popup, "Sure?") : f.ui.BeginPopup(popup)) { f.ui.Button("Yes"); f.ui.EndPopup(); }
        f.End();
    }
    return f.ui.DrawList();
}
// Two windows; the second one is clicked, so it is the focused one.
UIDrawList SceneTwoWindows()
{
    Fixture f;
    for (int i = 0; i < 3; ++i)
    {
        if (i == 2) f.Frame(560, 160, true, true, false); else f.Frame();
        f.ui.BeginWindow("First", Rect2D(100, 100, 300, 250), kStateful); f.ui.Button("A"); f.ui.EndWindow();
        f.ui.BeginWindow("Second", Rect2D(500, 100, 300, 250), kStateful); f.ui.Button("B"); f.ui.EndWindow();
        f.ui.End();
    }
    return f.ui.DrawList();
}

std::vector<const UIDrawSpriteRectCommand*> Sprites(const UIDrawList& list)
{
    std::vector<const UIDrawSpriteRectCommand*> out;
    for (const auto& c : list.Commands())
        if (c.type == UIDrawCommandType::SpriteRect) out.push_back(&c.spriteRect);
    return out;
}
// The union rectangle of sprite cells whose texture is `texture` and whose UVs lie inside `uv`
// (so the cells of one region), or an empty rect.
Rect2D SpriteBounds(const UIDrawList& list, const Vec4& uv, int* count = nullptr)
{
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    int n = 0;
    const float lo = (std::min)(uv.y, uv.w), hi = (std::max)(uv.y, uv.w);
    for (const auto* s : Sprites(list))
    {
        const float sl = (std::min)(s->uv.y, s->uv.w), sh = (std::max)(s->uv.y, s->uv.w);
        if (s->uv.x < uv.x - 1e-5f || s->uv.z > uv.z + 1e-5f || (std::max)(s->uv.x, s->uv.z) > uv.z + 1e-5f ||
            (std::min)(s->uv.x, s->uv.z) < uv.x - 1e-5f || sl < lo - 1e-5f || sh > hi + 1e-5f)
            continue;
        x0 = (std::min)(x0, s->rect.x); y0 = (std::min)(y0, s->rect.y);
        x1 = (std::max)(x1, s->rect.x + s->rect.width); y1 = (std::max)(y1, s->rect.y + s->rect.height);
        ++n;
    }
    if (count) *count = n;
    return n ? Rect2D(x0, y0, x1 - x0, y1 - y0) : Rect2D(0, 0, 0, 0);
}
bool HasRectOrBorderAt(const UIDrawList& list, const Rect2D& r)
{
    for (const auto& c : list.Commands())
    {
        if (c.type == UIDrawCommandType::Rect && Near(c.rect.rect.x, r.x) && Near(c.rect.rect.y, r.y) && Near(c.rect.rect.width, r.width) && Near(c.rect.rect.height, r.height)) return true;
        if (c.type == UIDrawCommandType::Border && Near(c.border.rect.x, r.x) && Near(c.border.rect.y, r.y) && Near(c.border.rect.width, r.width) && Near(c.border.rect.height, r.height)) return true;
    }
    return false;
}
bool HasText(const UIDrawList& list, const char* text)
{
    for (const auto& c : list.Commands())
        if (c.type == UIDrawCommandType::Text && c.text.text == text) return true;
    return false;
}
// The largest Rect fill in the overlay scope: the popup's panel.
bool OverlayPanel(const UIDrawList& list, Rect2D& out)
{
    float best = 0;
    for (const auto& c : list.Commands())
        if (c.type == UIDrawCommandType::Rect && c.stackLevel == UIDrawLayer::Overlay && c.rect.layer == UIDrawLayer::PanelBack &&
            c.rect.rect.width * c.rect.rect.height > best && c.rect.rect.width < 1000.f)
        { best = c.rect.rect.width * c.rect.rect.height; out = c.rect.rect; }
    return best > 0;
}

void Prepare()
{
    namespace fs = std::filesystem;
    const fs::path dir = fs::current_path() / "window_art_fixture";
    fs::create_directories(dir);
    { std::ofstream(dir / "a.png") << ""; }
    {
        std::ofstream j(dir / "a.json");
        // frame / frame_focus: 48 x 48, border 12; popup: 32 x 32, border 8; title: 64 x 16, border 4.
        j << "{\"frames\":["
             "{\"filename\":\"frame\",\"frame\":{\"x\":0,\"y\":0,\"w\":48,\"h\":48},\"border\":[12,12,12,12]},"
             "{\"filename\":\"frame_focus\",\"frame\":{\"x\":48,\"y\":0,\"w\":48,\"h\":48},\"border\":[12,12,12,12]},"
             "{\"filename\":\"popup\",\"frame\":{\"x\":96,\"y\":0,\"w\":32,\"h\":32},\"border\":[8,8,8,8]},"
             "{\"filename\":\"title\",\"frame\":{\"x\":0,\"y\":48,\"w\":64,\"h\":16},\"border\":[4,4,4,4]}],"
             "\"meta\":{\"size\":{\"w\":128,\"h\":64}}}";
    }
    static FakeBackend backend;
    UIAtlas_SetTextureBackend(&backend);
    if (!UIAtlas_Register("wx", (dir / "a.png").generic_string(), (dir / "a.json").generic_string(), UIATLAS_FILTER_LINEAR))
    { std::printf("FAIL: the test atlas did not register\n"); std::exit(2); }
}

UIChromeSkin Art(const char* atlas, const char* region, int contentInset = 0)
{
    UIChromeSkin s;
    s.enabled = true; s.atlasName = atlas; s.regionName = region; s.isNinePatch = true; s.contentInset = contentInset;
    return s;
}
Vec4 UVOf(const char* region)
{
    UIAtlasRegion r;
    UIAtlas_FindRegion("wx", region, r);
    return r.uv;
}
void Reset() { g_screenTheme = MakeDefaultScreenTheme(); g_uiTheme = g_screenTheme.colors; }

// Pinned from the code before the three slots existed (see the top of the file).
const uint64_t kBaseline[4] = { 0x7ef2f3619a02c97dull, 0xcb16a1083dae53d5ull, 0xf8c4dcbde66db0d7ull, 0xbbcfa816c8db3600ull };   // stateful, legacy, popup, modal

}   // namespace

int main(int argc, char** argv)
{
    winfont::SetDefaultBackend(new TestFontBackend());
    if (argc < 2 || !Font_Init(Font_GetDefaultHandle(), 18, argv[1])) return 2;
    g_uiFonts.ui = Font_GetDefaultHandle();
    Prepare();
    Reset();

    const uint64_t now[4] = { Hash(SceneStateful()), Hash(SceneLegacy()), Hash(ScenePopup(false)), Hash(ScenePopup(true)) };
    if (argc > 2 && std::string(argv[2]) == "--print")
    {
        for (int i = 0; i < 4; ++i) std::printf("0x%016llxull,\n", (unsigned long long)now[i]);
        return 0;
    }
    Check(now[0] == kBaseline[0], "slots off: a stateful window draws what it drew before the slots existed");
    Check(now[1] == kBaseline[1], "slots off: a flags-zero window draws what it drew before");
    Check(now[2] == kBaseline[2], "slots off: a popup draws what it drew before");
    Check(now[3] == kBaseline[3], "slots off: a modal draws what it drew before");

    // Enabled but with the art missing (unregistered atlas, then unknown region): the same commands.
    Reset();
    g_screenTheme.windowSkin = Art("nowhere", "frame");                                      // NEWMEMBERS
    g_screenTheme.windowTitleSkin = Art("wx", "no_such_region");                             // NEWMEMBERS
    g_screenTheme.popupSkin = Art("nowhere", "popup");                                       // NEWMEMBERS
    Check(Hash(SceneStateful()) == kBaseline[0] && Hash(SceneLegacy()) == kBaseline[1] &&    // NEWMEMBERS
          Hash(ScenePopup(false)) == kBaseline[2] && Hash(ScenePopup(true)) == kBaseline[3], // NEWMEMBERS
          "art missing: every scene draws exactly what it drew with the slots off");         // NEWMEMBERS
    // Present but disabled.
    Reset();
    g_screenTheme.windowSkin = Art("wx", "frame"); g_screenTheme.windowSkin.enabled = false;  // NEWMEMBERS
    g_screenTheme.popupSkin = Art("wx", "popup"); g_screenTheme.popupSkin.enabled = false;    // NEWMEMBERS
    Check(Hash(SceneStateful()) == kBaseline[0] && Hash(ScenePopup(false)) == kBaseline[2],   // NEWMEMBERS
          "art present but the slot disabled: the same commands");                           // NEWMEMBERS

    const Vec4 frameUV = UVOf("frame"), focusUV = UVOf("frame_focus"), popupUV = UVOf("popup"), titleUV = UVOf("title");

    // windowSkin on a stateful window and on a flags-zero window.
    for (int legacy = 0; legacy < 2; ++legacy)
    {
        Reset();
        const UIDrawList plain = legacy ? SceneLegacy() : SceneStateful();
        g_screenTheme.windowSkin = Art("wx", "frame");                                       // NEWMEMBERS
        const UIDrawList art = legacy ? SceneLegacy() : SceneStateful();
        int cells = 0;
        const Rect2D body = SpriteBounds(art, frameUV, &cells);
        const std::string who = legacy ? "flags-zero window: " : "stateful window: ";
        Check(cells == 9 && Near(body.x, 100.f) && Near(body.y, 100.f) && Near(body.width, 300.f) && Near(body.height, 250.f), (who + "windowSkin draws a nine-slice over the window rect").c_str());
        Check(HasRectOrBorderAt(plain, kWindowRect) && !HasRectOrBorderAt(art, kWindowRect), (who + "the colour fill and the border are gone").c_str());
        Check(HasText(art, "Window") && HasText(art, "OK"), (who + "the title text and the content are still drawn").c_str());
    }

    // windowTitleSkin: art over the top titleHeight; the body keeps its colours.
    {
        Reset();
        g_screenTheme.windowTitleSkin = Art("wx", "title");                                  // NEWMEMBERS
        const UIDrawList art = SceneStateful();
        int cells = 0;
        const Rect2D strip = SpriteBounds(art, titleUV, &cells);
        Check(cells == 9 && Near(strip.x, 100.f) && Near(strip.y, 100.f) && Near(strip.width, 300.f) && Near(strip.height, g_uiTheme.panel.titleHeight), "windowTitleSkin draws a nine-slice over the top titleHeight of the window");
        Check(HasRectOrBorderAt(art, kWindowRect) && HasText(art, "Window"), "windowTitleSkin alone leaves the body's colours and the title text");
        // No title bar: no strip.
        Fixture f;
        for (int i = 0; i < 3; ++i) { f.Frame(); f.Window(kStateful | UIWindow_NoTitleBar); f.End(); }
        int none = 0;
        SpriteBounds(f.ui.DrawList(), titleUV, &none);
        Check(none == 0, "a window without a title bar gets no title strip");
    }

    // popupSkin on a menu-like popup; the modal uses windowSkin and windowTitleSkin instead.
    {
        Reset();
        const UIDrawList plain = ScenePopup(false);
        g_screenTheme.popupSkin = Art("wx", "popup");                                        // NEWMEMBERS
        g_screenTheme.windowSkin = Art("wx", "frame");                                       // NEWMEMBERS
        const UIDrawList art = ScenePopup(false);
        Rect2D panel;
        const bool hadPanel = OverlayPanel(plain, panel);
        int cells = 0;
        const Rect2D drawn = SpriteBounds(art, popupUV, &cells);
        Check(hadPanel && cells == 9 && Near(drawn.x, panel.x) && Near(drawn.y, panel.y) && Near(drawn.width, panel.width) && Near(drawn.height, panel.height), "popupSkin draws a nine-slice over the popup's rectangle");
        Rect2D left;
        Check(!OverlayPanel(art, left), "popupSkin: the popup's colour fill is gone");
        int windowCells = 0;
        SpriteBounds(art, frameUV, &windowCells);
        Check(windowCells == 9, "a popup does not use windowSkin (only the window behind it does)");
        Check(HasText(art, "Yes"), "popup contents are still drawn");

        Reset();
        g_screenTheme.windowSkin = Art("wx", "frame");                                       // NEWMEMBERS
        g_screenTheme.windowTitleSkin = Art("wx", "title");                                  // NEWMEMBERS
        g_screenTheme.popupSkin = Art("wx", "popup");                                        // NEWMEMBERS
        const UIDrawList modal = ScenePopup(true);
        int popupCells = 0, titleCells = 0, bodyCells = 0;
        SpriteBounds(modal, popupUV, &popupCells);
        const Rect2D strip = SpriteBounds(modal, titleUV, &titleCells);
        SpriteBounds(modal, frameUV, &bodyCells);
        Check(popupCells == 0 && bodyCells == 18 && titleCells == 18, "a modal uses windowSkin and windowTitleSkin, not popupSkin (the window behind it draws its own art too)");
        Check(strip.height >= g_uiTheme.panel.titleHeight && HasText(modal, "Sure?") && HasText(modal, "Yes"), "the modal's title text and content are still drawn");
    }

    // The focused window uses selectedRegion.
    {
        Reset();
        g_screenTheme.windowSkin = Art("wx", "frame");                                       // NEWMEMBERS
        g_screenTheme.windowSkin.selectedRegionName = "frame_focus";                         // NEWMEMBERS
        const UIDrawList art = SceneTwoWindows();
        int base = 0, focus = 0;
        const Rect2D first = SpriteBounds(art, frameUV, &base), second = SpriteBounds(art, focusUV, &focus);
        Check(base == 9 && focus == 9 && Near(first.x, 100.f) && Near(second.x, 500.f), "the clicked window draws selectedRegion, the other the base region");
        g_screenTheme.windowSkin.selectedRegionName.clear();                                 // NEWMEMBERS
        int onlyBase = 0;
        SpriteBounds(SceneTwoWindows(), frameUV, &onlyBase);
        Check(onlyBase == 18, "without a selectedRegion both windows draw the base region");
    }

    // contentInset of windowSkin is added to the inner padding on all four sides; 0 changes nothing.
    {
        Reset();
        auto firstButton = [](int legacy)
        {
            Fixture f;
            Rect2D r;
            for (int i = 0; i < 3; ++i) { f.Frame(); if (legacy) f.Window(0); else f.Window(kStateful); f.ui.Button("OK"); r = f.ui.LastItemRect(); f.End(); }
            return r;
        };
        for (int legacy = 0; legacy < 2; ++legacy)
        {
            Reset();
            const Rect2D plain = firstButton(legacy);
            g_screenTheme.windowSkin = Art("wx", "frame", 0);                                // NEWMEMBERS
            const Rect2D zero = firstButton(legacy);                                         // NEWMEMBERS
            g_screenTheme.windowSkin = Art("wx", "frame", 7);                                // NEWMEMBERS
            const Rect2D inset = firstButton(legacy);                                        // NEWMEMBERS
            const std::string who = legacy ? "flags-zero window: " : "stateful window: ";
            Check(std::memcmp(&plain, &zero, sizeof plain) == 0, (who + "contentInset 0 leaves the padding as it was").c_str());   // NEWMEMBERS
            Check(Near(inset.x, plain.x + 7.f) && Near(inset.y, plain.y + 7.f), (who + "contentInset 7 moves the content in by 7 on the left and the top").c_str());   // NEWMEMBERS
        }
    }

    // The right and bottom padding too: an auto-sized window grows by 14 in both directions.
    {
        auto autoSized = [](int inset)
        {
            Reset();
            g_screenTheme.windowSkin = Art("wx", "frame", inset);                            // NEWMEMBERS
            Fixture f;
            for (int i = 0; i < 4; ++i) { f.Frame(); f.ui.BeginWindow("Window", kWindowRect, kStateful | UIWindow_AutoSize); f.ui.Button("OK"); f.ui.EndWindow(); f.ui.End(); }
            return SpriteBounds(f.ui.DrawList(), UVOf("frame"));
        };
        const Rect2D zero = autoSized(0), seven = autoSized(7);                              // NEWMEMBERS
        Check(zero.width > 0.f && Near(seven.width, zero.width + 14.f) && Near(seven.height, zero.height + 14.f), "contentInset 7: an auto-sized window is 14 wider and 14 taller (all four sides)");   // NEWMEMBERS
    }

    std::printf("Window art tests: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
