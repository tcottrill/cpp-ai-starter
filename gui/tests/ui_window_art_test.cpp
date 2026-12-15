// SPDX-License-Identifier: MIT
// Native test for window art: ScreenTheme::windowSkin, windowTitleSkin and popupSkin
// (immediate-mode windows, popups, modals, menus and combo lists). No GPU: a fake
// UITextureBackend hands out a texture id and the test reads the draw commands.
//
// No absolute draw-list hash is pinned here. The scenes contain buttons and popups whose
// size comes from measured text, so any hash would depend on the font file (the module's
// g++ run uses another font). Instead the scene is drawn once, in the same run, with the
// theme exactly as it was before the three slots existed (every slot at its default): that
// is the REFERENCE. A slot that is off, whose art is missing, or that is disabled must
// produce a draw list equal to the reference, command by command. That the defaults still
// draw what the old code drew is carried by this equality plus the engine's screenshot gate.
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

// FNV-1a over the bytes of one command: type, stacking level, layer, z, rectangle, style, text.
uint64_t CommandHash(const UIDrawCommand& c)
{
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](const void* p, size_t n)
    {
        const unsigned char* b = static_cast<const unsigned char*>(p);
        for (size_t i = 0; i < n; ++i) { h ^= b[i]; h *= 1099511628211ull; }
    };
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
// Two draw lists are the same when they have the same number of commands and every command
// hashes equal. On a difference, the index of the first differing command is printed.
bool SameList(const UIDrawList& a, const UIDrawList& b, const char* what)
{
    if (a.Size() != b.Size())
    {
        std::printf("  %s: %zu commands against the reference's %zu\n", what, a.Size(), b.Size());
        return false;
    }
    for (size_t i = 0; i < a.Size(); ++i)
        if (CommandHash(a.Commands()[i]) != CommandHash(b.Commands()[i]))
        {
            std::printf("  %s: command %zu differs from the reference\n", what, i);
            return false;
        }
    return true;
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

// A stateful window collapsed by a click on its collapse glyph (the window then draws its title row only).
UIDrawList SceneCollapsed()
{
    Fixture f;
    f.Frame(); f.Window(kStateful); f.ui.Button("OK"); f.End();
    f.Frame(115, 115, true, true); if (f.Window(kStateful)) f.ui.Button("OK"); f.End();
    f.Frame(); if (f.Window(kStateful)) f.ui.Button("OK"); f.End();
    f.Frame(); if (f.Window(kStateful)) f.ui.Button("OK"); f.End();
    return f.ui.DrawList();
}
// A modal on its own (no window behind it); the button's rectangle is returned through `button`.
UIDrawList SceneModalOnly(Rect2D* button = nullptr)
{
    Fixture f;
    const UIId popup = f.ui.GetId("Dialog");
    for (int i = 0; i < 4; ++i)
    {
        f.Frame();
        if (i == 0) f.ui.OpenPopup(popup);
        if (f.ui.BeginPopupModal(popup, "Sure?")) { f.ui.Button("Yes"); if (button) *button = f.ui.LastItemRect(); f.ui.EndPopup(); }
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

}   // namespace

int main(int argc, char** argv)
{
    winfont::SetDefaultBackend(new TestFontBackend());
    if (argc < 2 || !Font_Init(Font_GetDefaultHandle(), 18, argv[1])) return 2;
    g_uiFonts.ui = Font_GetDefaultHandle();
    Prepare();
    Reset();

    // The reference: every scene drawn with the theme as it was before the three slots existed
    // (all slots at their defaults). Taken in this run, so it is right for whatever font is in use.
    const UIDrawList refStateful = SceneStateful(), refLegacy = SceneLegacy(), refPopup = ScenePopup(false), refModal = ScenePopup(true), refCollapsed = SceneCollapsed();
    Check(refStateful.Size() > 0 && refLegacy.Size() > 0 && refPopup.Size() > 0 && refModal.Size() > 0 && refCollapsed.Size() > 0, "the reference scenes draw something");
    {
        // The reference is the old colour-drawn look: no sprite cells at all.
        size_t sprites = 0;
        for (const UIDrawList* l : { &refStateful, &refLegacy, &refPopup, &refModal, &refCollapsed }) sprites += Sprites(*l).size();
        Check(sprites == 0, "slots at their defaults: no scene emits a sprite cell (only rectangles, borders and text)");
    }
    Check(SameList(SceneStateful(), refStateful, "stateful") && SameList(SceneLegacy(), refLegacy, "legacy") &&
          SameList(ScenePopup(false), refPopup, "popup") && SameList(ScenePopup(true), refModal, "modal") && SameList(SceneCollapsed(), refCollapsed, "collapsed"),
          "slots off: a second drawing of every scene equals the reference command by command");

    // Enabled but with the art missing (unregistered atlas, then unknown region): the same commands.
    Reset();
    g_screenTheme.windowSkin = Art("nowhere", "frame");                                      // NEWMEMBERS
    g_screenTheme.windowTitleSkin = Art("wx", "no_such_region");                             // NEWMEMBERS
    g_screenTheme.popupSkin = Art("nowhere", "popup");                                       // NEWMEMBERS
    Check(SameList(SceneStateful(), refStateful, "stateful") && SameList(SceneLegacy(), refLegacy, "legacy") &&   // NEWMEMBERS
          SameList(ScenePopup(false), refPopup, "popup") && SameList(ScenePopup(true), refModal, "modal") &&     // NEWMEMBERS
          SameList(SceneCollapsed(), refCollapsed, "collapsed"),                                                  // NEWMEMBERS
          "art missing: every scene draws exactly what the reference draws, command by command");                // NEWMEMBERS
    // Present but disabled.
    Reset();
    g_screenTheme.windowSkin = Art("wx", "frame"); g_screenTheme.windowSkin.enabled = false;  // NEWMEMBERS
    g_screenTheme.windowTitleSkin = Art("wx", "title"); g_screenTheme.windowTitleSkin.enabled = false;   // NEWMEMBERS
    g_screenTheme.popupSkin = Art("wx", "popup"); g_screenTheme.popupSkin.enabled = false;    // NEWMEMBERS
    Check(SameList(SceneStateful(), refStateful, "stateful") && SameList(ScenePopup(false), refPopup, "popup") &&   // NEWMEMBERS
          SameList(ScenePopup(true), refModal, "modal") && SameList(SceneCollapsed(), refCollapsed, "collapsed"),   // NEWMEMBERS
          "art present but the slots disabled: the same commands as the reference");                               // NEWMEMBERS
    // A contentInset on a slot whose art is missing or disabled changes nothing either.
    Reset();
    g_screenTheme.windowSkin = Art("nowhere", "frame", 9);                                   // NEWMEMBERS
    Check(SameList(SceneStateful(), refStateful, "stateful") && SameList(ScenePopup(true), refModal, "modal"),   // NEWMEMBERS
          "art missing with a contentInset: the padding is not changed");                    // NEWMEMBERS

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

    // A collapsed window: the body art covers the title row only (VisibleRect), the title strip the same row.
    {
        Reset();
        g_screenTheme.windowSkin = Art("wx", "frame");                                       // NEWMEMBERS
        g_screenTheme.windowTitleSkin = Art("wx", "title");                                  // NEWMEMBERS
        const UIDrawList art = SceneCollapsed();
        int bodyCells = 0, titleCells = 0;
        const Rect2D body = SpriteBounds(art, frameUV, &bodyCells), strip = SpriteBounds(art, titleUV, &titleCells);
        const float th = g_uiTheme.panel.titleHeight;
        Check(bodyCells == 9 && Near(body.x, 100.f) && Near(body.y, 100.f) && Near(body.width, 300.f) && Near(body.height, th), "a collapsed window: windowSkin covers the title row only");
        Check(titleCells == 9 && Near(strip.y, 100.f) && Near(strip.width, 300.f) && Near(strip.height, th), "a collapsed window: windowTitleSkin covers the same row");
        Check(!HasText(art, "OK"), "a collapsed window: the content is not drawn");
    }

    // A modal with selectedRegion: a modal always has the focused look, whatever window is behind it.
    {
        Reset();
        Rect2D panel;
        const bool hadPanel = OverlayPanel(SceneModalOnly(), panel);   // the colour-drawn panel (reference)
        g_screenTheme.windowSkin = Art("wx", "frame");                                       // NEWMEMBERS
        g_screenTheme.windowSkin.selectedRegionName = "frame_focus";                         // NEWMEMBERS
        const UIDrawList art = SceneModalOnly();
        int base = 0, focus = 0;
        SpriteBounds(art, frameUV, &base);
        const Rect2D drawn = SpriteBounds(art, focusUV, &focus);
        Check(hadPanel && focus == 9 && base == 0 && Near(drawn.x, panel.x) && Near(drawn.y, panel.y) && Near(drawn.width, panel.width) && Near(drawn.height, panel.height),
              "a modal draws selectedRegion over its panel (never the base region)");
        g_screenTheme.windowSkin.selectedRegionName.clear();                                 // NEWMEMBERS
        int onlyBase = 0;
        SpriteBounds(SceneModalOnly(), frameUV, &onlyBase);
        Check(onlyBase == 9, "a modal without a selectedRegion draws the base region");
    }

    // A modal with contentInset: the padding is 12 + inset on all four sides, and the popup grows with it.
    {
        auto modalWith = [&](int inset, Rect2D& panel, Rect2D& button)
        {
            Reset();
            g_screenTheme.windowSkin = Art("wx", "frame", inset);                            // NEWMEMBERS
            panel = SpriteBounds(SceneModalOnly(&button), frameUV);
        };
        Rect2D p0, b0, p7, b7;
        modalWith(0, p0, b0);                                                                // NEWMEMBERS
        modalWith(7, p7, b7);                                                                // NEWMEMBERS
        Check(p0.width > 0.f && Near(b0.x - p0.x, 12.f), "a modal without contentInset: the content starts 12 from the left edge");
        Check(Near(b7.x - p7.x, 19.f), "a modal with contentInset 7: the content starts 12 + 7 from the left edge");   // NEWMEMBERS
        Check(Near(p7.height, p0.height + 14.f), "a modal with contentInset 7 is 14 taller (top and bottom)");           // NEWMEMBERS
        Check(Near(b7.y - p7.y, (b0.y - p0.y) + 7.f), "a modal with contentInset 7: the content starts 7 lower below the top edge");   // NEWMEMBERS
        Check(p7.width >= p0.width - 1e-4f, "a modal with contentInset 7 is not narrower");   // NEWMEMBERS
    }

    std::printf("Window art tests: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
