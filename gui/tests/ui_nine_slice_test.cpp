// SPDX-License-Identifier: MIT
// Native test for nine-slice chrome (UIChrome_TryDrawSkinned in ui/ui_widgets.h and
// UIDrawList::AddNinePatch in ui/ui_draw.h), in particular UIChromeSkin::cornerScale.
// No GPU: a fake UITextureBackend hands out a texture id, and the test inspects the
// sprite-rect commands the draw list holds.
//
// The hashes in kBaseline were captured from the code as it was BEFORE cornerScale
// existed (cornerScale 0 must stay byte-identical to that output): FNV-1a over the
// bytes of rect, uv, tint, brightness, command type, layer and z of every command.
// These hashes contain no text and no measured size (the test calls the nine-slice code
// directly with a fake texture backend), so they do not depend on any font file and stay
// absolute.
#include "ui_widgets.h"
#include "ui_atlas_cache.h"
#include "sys_log.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;

static int failures = 0;
static void Check(bool ok, const char* name)
{
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) ++failures;
}

struct FakeBackend : UITextureBackend
{
    bool Load(const std::string&, bool, UITextureId& outId, int& outW, int& outH) override
    {
        outId = 100; outW = 128; outH = 64; return true;
    }
    void Destroy(UITextureId) override {}
    bool FlippedV() const override { return false; }
};

static uint64_t Hash(const UIDrawList& list)
{
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](const void* p, size_t n)
    {
        const unsigned char* b = static_cast<const unsigned char*>(p);
        for (size_t i = 0; i < n; ++i) { h ^= b[i]; h *= 1099511628211ull; }
    };
    for (const auto& c : list.Commands())
    {
        const auto& s = c.spriteRect;
        const float f[13] = { s.rect.x, s.rect.y, s.rect.width, s.rect.height, s.uv.x, s.uv.y, s.uv.z, s.uv.w,
                              s.tint.x, s.tint.y, s.tint.z, s.tint.w, s.brightness };
        mix(f, sizeof f);
        const int i[3] = { (int)c.type, (int)s.layer, s.zOrder };
        mix(i, sizeof i);
    }
    return h;
}

struct Case
{
    const char* name;
    const char* region;
    int border[4];
    Rect2D rect;
    uint64_t baseline;   // output of the code before cornerScale existed
};

// 64 x 64 art, atlas region "art" (borders given by the skin) and "authored" (atlas border 8,6,10,4).
static const Case kBaseline[] = {
    { "12 px border into 300x32",       "art",      { 12, 12, 12, 12 }, Rect2D(10, 20, 300, 32),  0xc08259296a0d7c35ull },
    { "12 px border into 300x128",      "art",      { 12, 12, 12, 12 }, Rect2D(10, 20, 300, 128), 0x8cb84d479a81a39full },
    { "12 px border into 20x20",        "art",      { 12, 12, 12, 12 }, Rect2D(3, 4, 20, 20),     0xa8215707eab096e3ull },
    { "atlas-authored border",          "authored", { 0, 0, 0, 0 },     Rect2D(0, 0, 200, 50),    0xaf9a6eb5ac456e44ull },
    { "uneven border 4,8,12,16",        "art",      { 4, 8, 12, 16 },   Rect2D(7, 9, 100, 100),   0x146343b506bd28a2ull },
    { "12 px border into 64x64 (1:1)",  "art",      { 12, 12, 12, 12 }, Rect2D(0, 0, 64, 64),     0x0aa1d4f55bd522b6ull },
};

static UIChromeSkin MakeSkin(const char* region, const int border[4], float cornerScale)
{
    UIChromeSkin skin;
    skin.enabled = true;
    skin.atlasName = "fx";
    skin.regionName = region;
    skin.isNinePatch = true;
    for (int i = 0; i < 4; ++i) skin.border[i] = border[i];
    skin.cornerScale = cornerScale;
    return skin;
}

static UIDrawList Draw(const UIChromeSkin& skin, const Rect2D& rect)
{
    UIDrawList list;
    UIChrome_TryDrawSkinned(list, rect, skin, UIVisualState::Hovered, UIDrawLayer::ContentBack, 3);
    return list;
}

// Cell order from AddNinePatch: TL, top, TR, left, centre, right, BL, bottom, BR.
static const UIDrawSpriteRectCommand& Cell(const UIDrawList& list, int i) { return list.Commands()[(size_t)i].spriteRect; }

static bool SameUVs(const UIDrawList& a, const UIDrawList& b)
{
    if (a.Size() != b.Size()) return false;
    for (size_t i = 0; i < a.Size(); ++i)
        if (std::memcmp(&a.Commands()[i].spriteRect.uv, &b.Commands()[i].spriteRect.uv, sizeof(Vec4)) != 0) return false;
    return true;
}

static bool Near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

int main()
{
    const fs::path dir = fs::current_path() / "nine_slice_fixture";
    fs::create_directories(dir);
    { std::ofstream(dir / "a.png") << ""; }
    {
        std::ofstream j(dir / "a.json");
        j << "{\"frames\":[{\"filename\":\"art\",\"frame\":{\"x\":0,\"y\":0,\"w\":64,\"h\":64}},"
             "{\"filename\":\"authored\",\"frame\":{\"x\":64,\"y\":0,\"w\":64,\"h\":64},\"border\":[8,6,10,4]},"
             "{\"filename\":\"small\",\"frame\":{\"x\":0,\"y\":0,\"w\":32,\"h\":32}}],"
             "\"meta\":{\"size\":{\"w\":128,\"h\":64}}}";
    }
    FakeBackend backend;
    UIAtlas_SetTextureBackend(&backend);
    if (!UIAtlas_Register("fx", (dir / "a.png").generic_string(), (dir / "a.json").generic_string(), UIATLAS_FILTER_LINEAR))
    {
        std::printf("FAIL: the test atlas did not register\n");
        return 1;
    }

    // cornerScale 0 is today's output, byte for byte.
    for (const auto& c : kBaseline)
    {
        const UIDrawList list = Draw(MakeSkin(c.region, c.border, 0.0f), c.rect);
        char label[160];
        std::snprintf(label, sizeof label, "cornerScale 0 is byte-identical to the old output: %s", c.name);
        Check(Hash(list) == c.baseline, label);
    }

    // 64 x 64 art with 12 px borders.
    const int twelve[4] = { 12, 12, 12, 12 };
    const UIDrawList zero32  = Draw(MakeSkin("art", twelve, 0.f), Rect2D(10, 20, 300, 32));
    const UIDrawList one32   = Draw(MakeSkin("art", twelve, 1.f), Rect2D(10, 20, 300, 32));
    const UIDrawList one128  = Draw(MakeSkin("art", twelve, 1.f), Rect2D(10, 20, 300, 128));
    const UIDrawList two128  = Draw(MakeSkin("art", twelve, 2.f), Rect2D(10, 20, 300, 128));

    Check(zero32.Size() == 9 && Near(Cell(zero32, 0).rect.width, 12.f) && Near(Cell(zero32, 0).rect.height, 12.f) &&
          Near(Cell(zero32, 8).rect.width, 12.f) && Near(Cell(zero32, 8).rect.height, 12.f),
          "cornerScale 0 into 300x32: corners are 12 x 12");
    Check(one32.Size() == 9 && Near(Cell(one32, 0).rect.width, 6.f) && Near(Cell(one32, 0).rect.height, 6.f) &&
          Near(Cell(one32, 2).rect.width, 6.f) && Near(Cell(one32, 6).rect.height, 6.f) && Near(Cell(one32, 8).rect.width, 6.f),
          "cornerScale 1 into 300x32: corners are 6 x 6 (target is half the art height)");
    Check(Near(Cell(one32, 1).rect.height, 6.f) && Near(Cell(one32, 3).rect.width, 6.f) && Near(Cell(one32, 5).rect.width, 6.f) &&
          Near(Cell(one32, 7).rect.height, 6.f), "cornerScale 1 into 300x32: the edge thickness is 6 too");
    Check(Near(Cell(one32, 0).rect.x, 10.f) && Near(Cell(one32, 0).rect.y, 20.f) && Near(Cell(one32, 8).rect.x + Cell(one32, 8).rect.width, 310.f) &&
          Near(Cell(one32, 8).rect.y + Cell(one32, 8).rect.height, 52.f), "cornerScale 1 into 300x32: the cells still fill the rect");
    Check(one128.Size() == 9 && Near(Cell(one128, 0).rect.width, 12.f) && Near(Cell(one128, 0).rect.height, 12.f) &&
          Near(Cell(one128, 8).rect.width, 12.f) && Near(Cell(one128, 8).rect.height, 12.f),
          "cornerScale 1 into 300x128: corners are 12 x 12 (never enlarged above the scale)");
    Check(two128.Size() == 9 && Near(Cell(two128, 0).rect.width, 24.f) && Near(Cell(two128, 0).rect.height, 24.f) &&
          Near(Cell(two128, 8).rect.width, 24.f) && Near(Cell(two128, 8).rect.height, 24.f),
          "cornerScale 2 into 300x128: corners are 24 x 24");
    Check(SameUVs(zero32, one32) && SameUVs(zero32, one128) && SameUVs(zero32, two128),
          "the cell UVs are equal for cornerScale 0, 1 and 2");
    {
        // A scale of 1 into a rect of the art's own size changes nothing.
        const UIDrawList list = Draw(MakeSkin("art", twelve, 1.f), Rect2D(0, 0, 64, 64));
        Check(Hash(list) == kBaseline[5].baseline, "cornerScale 1 into the art's own size is the old output");
    }
    {
        // Smaller than the art on both axes: scaled by the smaller ratio (20 / 64), cells still 9.
        const UIDrawList list = Draw(MakeSkin("art", twelve, 1.f), Rect2D(3, 4, 20, 20));
        Check(list.Size() == 9 && Near(Cell(list, 0).rect.width, 3.75f) && Near(Cell(list, 0).rect.height, 3.75f),
              "cornerScale 1 into 20x20: corners are 12 * 20/64 = 3.75 and the centre survives (the old output lost it)");
    }
    {
        // Wide and short: the height ratio decides; narrow and tall: the width ratio does.
        const UIDrawList wide = Draw(MakeSkin("art", twelve, 1.f), Rect2D(0, 0, 640, 16));
        const UIDrawList tall = Draw(MakeSkin("art", twelve, 1.f), Rect2D(0, 0, 16, 640));
        Check(Near(Cell(wide, 0).rect.width, 3.f) && Near(Cell(wide, 0).rect.height, 3.f), "the smaller of the two ratios decides (640x16)");
        Check(Near(Cell(tall, 0).rect.width, 3.f) && Near(Cell(tall, 0).rect.height, 3.f), "the smaller of the two ratios decides (16x640)");
    }
    {
        // Atlas-authored borders take the scale too; uneven borders scale per edge.
        const int none[4] = { 0, 0, 0, 0 };
        const UIDrawList list = Draw(MakeSkin("authored", none, 0.5f), Rect2D(0, 0, 200, 50));
        Check(list.Size() == 9 && Near(Cell(list, 0).rect.width, 4.f) && Near(Cell(list, 0).rect.height, 3.f) &&
              Near(Cell(list, 8).rect.width, 5.f) && Near(Cell(list, 8).rect.height, 2.f),
              "an atlas-authored border 8,6,10,4 at cornerScale 0.5 draws 4,3,5,2");
    }
    {
        // A large scale is capped by the target: 30 wide / 64 art = 0.46875, so 12 px borders draw 5.625 px.
        const UIDrawList list = Draw(MakeSkin("art", twelve, 4.f), Rect2D(0, 0, 30, 400));
        Check(list.Size() == 9 && Near(Cell(list, 0).rect.width, 5.625f) && Near(Cell(list, 0).rect.height, 5.625f) &&
              Near(Cell(list, 2).rect.x + Cell(list, 2).rect.width, 30.f),
              "cornerScale 4 into 30x400: capped by the width ratio, corners 5.625 px, the cells fill the rect");
    }
    {
        // Corner scale comes from the BASE region's size for every state: hover art of another
        // source size (32 x 32 here, base 64 x 64) must not change the corner size.
        const int none[4] = { 12, 12, 12, 12 };
        UIChromeSkin skin = MakeSkin("art", none, 1.f);
        skin.hoverRegionName = "small";
        const Rect2D rect(0, 0, 300, 16);
        UIDrawList normal, hover;
        UIChrome_TryDrawSkinned(normal, rect, skin, UIVisualState::Normal, UIDrawLayer::ContentBack, 3);
        UIChrome_TryDrawSkinned(hover, rect, skin, UIVisualState::Hovered, UIDrawLayer::ContentBack, 3);
        Check(normal.Size() == 9 && hover.Size() == 9 && Near(Cell(normal, 0).rect.width, 3.f) && Near(Cell(hover, 0).rect.width, 3.f) &&
              Near(Cell(hover, 0).rect.height, 3.f) && Near(Cell(hover, 8).rect.width, 3.f),
              "corner size comes from the base region: hover art of another size draws the same corners (3 px)");
        UIDrawList pressed;
        skin.pressedRegionName = "small";
        UIChrome_TryDrawSkinned(pressed, rect, skin, UIVisualState::Pressed, UIDrawLayer::ContentBack, 3);
        Check(pressed.Size() == 9 && Near(Cell(pressed, 0).rect.width, 3.f), "pressed art of another size draws the same corners");
        // cornerScale 0 with a per-state region is the old output: corners at the authored 12 px.
        UIChromeSkin plain = MakeSkin("art", none, 0.f);
        plain.hoverRegionName = "small";
        UIDrawList plainHover;
        UIChrome_TryDrawSkinned(plainHover, Rect2D(0, 0, 300, 128), plain, UIVisualState::Hovered, UIDrawLayer::ContentBack, 3);
        Check(plainHover.Size() == 9 && Near(Cell(plainHover, 0).rect.width, 12.f), "cornerScale 0 with a hover region: corners stay 12 px");
    }
    {
        // The text inset of a skinned text field uses the border as drawn.
        const int twelve2[4] = { 12, 12, 12, 12 };
        const Rect2D wide(10, 20, 300, 32);
        Check(Near(UIChrome_TextFrameInset(MakeSkin("art", twelve2, 0.f), wide), 16.f), "text inset, cornerScale 0: border 12 + 4");
        const UIDrawList drawn = Draw(MakeSkin("art", twelve2, 1.f), wide);
        const float inset = UIChrome_TextFrameInset(MakeSkin("art", twelve2, 1.f), wide);
        Check(Near(inset, Cell(drawn, 0).rect.width + 4.f) && Near(inset, 10.f), "text inset, cornerScale 1 into 300x32: the drawn corner (6) + 4");
        Check(Near(UIChrome_TextFrameInset(MakeSkin("art", twelve2, 1.f), Rect2D(0, 0, 300, 128)), 16.f), "text inset, cornerScale 1 into a tall field: 12 + 4");
        UIChromeSkin withInset = MakeSkin("art", twelve2, 1.f);
        withInset.contentInset = 9;
        Check(Near(UIChrome_TextFrameInset(withInset, wide), 9.f), "text inset: contentInset still wins");
        UIChromeSkin off = MakeSkin("art", twelve2, 1.f);
        off.enabled = false;
        Check(UIChrome_TextFrameInset(off, wide) == 0.f, "text inset: a disabled skin has none");
        UIChromeSkin missing = MakeSkin("nope", twelve2, 1.f);
        Check(Near(UIChrome_TextFrameInset(missing, wide), 16.f), "text inset: art that does not resolve keeps the plain border");
    }
    {
        // The border authored in the regions file ("authored": 8,6,10,4), none set by the skin.
        // cornerScale 0: the inset is what the code gave before the rule (0: it looked at the
        // skin's own border only); the value is pinned from a run of the code before the change.
        const int none[4] = { 0, 0, 0, 0 };
        const Rect2D roomy(0, 0, 300, 128), flat(0, 0, 300, 32);
        Check(UIChrome_TextFrameInset(MakeSkin("authored", none, 0.f), roomy) == 0.f,
              "text inset, cornerScale 0 with a region-authored border: unchanged (0)");
        // cornerScale above 0: the inset is the border the nine-slice draws plus 4, from the same source.
        auto drawnMax = [](const UIDrawList& list)
        {
            float m = 0.f;
            const float edges[6] = { Cell(list, 0).rect.width, Cell(list, 0).rect.height, Cell(list, 2).rect.width,
                                     Cell(list, 6).rect.height, Cell(list, 8).rect.width, Cell(list, 8).rect.height };
            for (float e : edges) m = (std::max)(m, e);
            return m;
        };
        const UIChromeSkin scaled = MakeSkin("authored", none, 1.f);
        Check(Near(UIChrome_TextFrameInset(scaled, roomy), 14.f), "text inset, cornerScale 1, region border 10 at native size: 10 + 4");
        Check(Near(UIChrome_TextFrameInset(scaled, flat), 9.f), "text inset, cornerScale 1, region border 10 into a 32 high field (scale 0.5): 5 + 4");
        Check(Near(UIChrome_TextFrameInset(scaled, roomy), drawnMax(Draw(scaled, roomy)) + 4.f) &&
              Near(UIChrome_TextFrameInset(scaled, flat), drawnMax(Draw(scaled, flat)) + 4.f),
              "text inset equals the largest drawn border edge plus 4 (region border)");
        // A border set in the skin wins over the region's, for the draw and the inset alike.
        const int three[4] = { 3, 3, 3, 3 };
        const UIChromeSkin own = MakeSkin("authored", three, 1.f);
        Check(Near(UIChrome_TextFrameInset(own, roomy), 7.f) && Near(UIChrome_TextFrameInset(own, roomy), drawnMax(Draw(own, roomy)) + 4.f),
              "text inset: the skin's own border wins over the region's, as drawn");
        // Uneven skin border, scaled: the largest edge decides.
        const int uneven[4] = { 4, 8, 12, 16 };
        const UIChromeSkin unevenSkin = MakeSkin("art", uneven, 1.f);
        const Rect2D big(0, 0, 300, 200);
        Check(Near(UIChrome_TextFrameInset(unevenSkin, big), drawnMax(Draw(unevenSkin, big)) + 4.f), "text inset equals the drawn edge plus 4 (uneven skin border)");
    }

    {
        // Tiling (UIChromeSkin::tile, AddNinePatch's tile parameter). The six hashes above pin
        // tile false (the draw goes through the same call with tile false). Here: 64 x 64 art,
        // borders 16 (centre 32 x 32), into 16 + 100 + 16 by 16 + 70 + 16.
        const Vec4 full(0.f, 0.f, 1.f, 1.f), flipped(0.f, 1.f, 1.f, 0.f);
        auto patch = [](const Vec4& uv, const Rect2D& rect, bool tile, float scale, bool* fell = nullptr)
        {
            UIDrawList list;
            list.AddNinePatch(rect, 100, uv, 64, 64, 16, 16, 16, 16, Vec4(1, 1, 1, 1), 1.f, UIDrawLayer::ContentBack, 3, scale, tile, fell);
            return list;
        };
        auto same = [](const UIDrawSpriteRectCommand& a, const UIDrawSpriteRectCommand& b)
        { return std::memcmp(&a.rect, &b.rect, sizeof a.rect) == 0 && std::memcmp(&a.uv, &b.uv, sizeof a.uv) == 0; };
        const Rect2D target(0, 0, 132, 102);
        const UIDrawList stretch = patch(full, target, false, 1.f);
        const UIDrawList tiled = patch(full, target, true, 1.f);
        Check(stretch.Size() == 9, "tile false: nine cells");
        Check(tiled.Size() == 30, "tile true: 4 x 3 centre quads + 4 top + 4 bottom + 3 left + 3 right + 4 corners");
        // Order: 0 TL, 1..4 top, 5 TR, 6..8 left, 9..20 centre (row-major), 21..23 right, 24 BL, 25..28 bottom, 29 BR.
        Check(same(Cell(tiled, 0), Cell(stretch, 0)) && same(Cell(tiled, 5), Cell(stretch, 2)) &&
              same(Cell(tiled, 24), Cell(stretch, 6)) && same(Cell(tiled, 29), Cell(stretch, 8)), "tile true: the four corners are the stretch case's");
        {
            bool inside = true;
            for (int i = 9; i <= 20; ++i)
            {
                const auto& r = Cell(tiled, i).rect;
                inside = inside && r.x >= 16.f - 1e-4f && r.y >= 16.f - 1e-4f && r.x + r.width <= 116.f + 1e-4f && r.y + r.height <= 86.f + 1e-4f;
            }
            Check(inside, "tile true: every centre quad lies inside the centre cell");
        }
        const auto& c00 = Cell(tiled, 9);    // column 0, row 0
        const auto& c30 = Cell(tiled, 12);   // last column, first row
        const auto& c02 = Cell(tiled, 17);   // first column, last row
        const auto& c32 = Cell(tiled, 20);   // last column, last row
        Check(Near(c00.rect.x, 16.f) && Near(c00.rect.y, 16.f) && Near(c00.rect.width, 32.f) && Near(c00.rect.height, 32.f), "tile true: the first tile starts at the centre cell's top-left, 32 x 32");
        Check(Near(c30.rect.width, 4.f) && Near(c30.rect.height, 32.f) && Near(c30.rect.x, 112.f), "tile true: the last column is 4 wide (cut off, not squeezed)");
        Check(Near(c02.rect.height, 6.f) && Near(c02.rect.width, 32.f) && Near(c02.rect.y, 80.f), "tile true: the last row is 6 high");
        Check(Near(c32.rect.width, 4.f) && Near(c32.rect.height, 6.f), "tile true: the corner tile is 4 x 6");
        // UVs: the centre spans u 0.25..0.75 and v 0.25..0.75; trimmed in proportion.
        Check(Near(c00.uv.x, 0.25f) && Near(c00.uv.z, 0.75f) && Near(c00.uv.y, 0.25f) && Near(c00.uv.w, 0.75f), "tile true: a whole tile has the whole centre UV span");
        Check(Near(c30.uv.x, 0.25f) && Near(c30.uv.z - c30.uv.x, 0.5f * 4.f / 32.f), "tile true: the last column's u span is 4/32 of the centre's");
        Check(Near(c02.uv.y, 0.25f) && Near(c02.uv.w - c02.uv.y, 0.5f * 6.f / 32.f), "tile true: the last row's v span is 6/32 of the centre's, from the top of the art");
        // Edges: top 4 quads (widths 32, 32, 32, 4), left 3 (heights 32, 32, 6); the other axis is the border's.
        Check(Near(Cell(tiled, 1).rect.width, 32.f) && Near(Cell(tiled, 4).rect.width, 4.f) && Near(Cell(tiled, 1).rect.height, 16.f) &&
              Near(Cell(tiled, 4).uv.z - Cell(tiled, 4).uv.x, 0.5f * 4.f / 32.f), "tile true: the top edge repeats 4 times, the last 4 wide");
        Check(Near(Cell(tiled, 6).rect.height, 32.f) && Near(Cell(tiled, 8).rect.height, 6.f) && Near(Cell(tiled, 6).rect.width, 16.f) &&
              Near(Cell(tiled, 8).uv.w - Cell(tiled, 8).uv.y, 0.5f * 6.f / 32.f), "tile true: the left edge repeats 3 times, the last 6 high");
        Check(Near(Cell(tiled, 25).rect.width, 32.f) && Near(Cell(tiled, 28).rect.width, 4.f) && Near(Cell(tiled, 25).rect.y, 86.f) &&
              Near(Cell(tiled, 21).rect.height, 32.f) && Near(Cell(tiled, 23).rect.height, 6.f) && Near(Cell(tiled, 21).rect.x, 116.f),
              "tile true: the bottom and right edges repeat the same way");
        // Reversed v (the OpenGL atlas convention): same quads on screen, the trimmed row still shows the TOP of the art.
        const UIDrawList flippedStretch = patch(flipped, target, false, 1.f);
        const UIDrawList flippedTiled = patch(flipped, target, true, 1.f);
        Check(flippedTiled.Size() == 30, "reversed v: also 30 quads");
        bool sameRects = true;
        for (size_t i = 0; i < 30; ++i)
            sameRects = sameRects && std::memcmp(&Cell(flippedTiled, (int)i).rect, &Cell(tiled, (int)i).rect, sizeof(Rect2D)) == 0;
        Check(sameRects, "reversed v: the quads sit where they do with the normal direction");
        {
            const auto& whole = Cell(flippedTiled, 9);    // first tile: v from 0.75 (art top) down to 0.25
            const auto& cut = Cell(flippedTiled, 17);     // last row: trimmed, 6 of 32
            Check(Near(whole.uv.y, 0.75f) && Near(whole.uv.w, 0.25f), "reversed v: a whole tile spans v 0.75 to 0.25");
            Check(Near(cut.uv.y, 0.75f) && Near(cut.uv.w, 0.75f - 0.5f * 6.f / 32.f), "reversed v: the trimmed last row starts at the top of the art and loses its bottom");
            Check(same(Cell(flippedTiled, 0), Cell(flippedStretch, 0)) && same(Cell(flippedTiled, 29), Cell(flippedStretch, 8)), "reversed v: corners equal the stretch case's");
        }
        // The guard: more than kNinePatchMaxTileQuads quads (65536) fall back to the stretched cells.
        {
            bool fell = false;
            const Rect2D huge(0, 0, 10000, 10000);   // 311 x 311 centre tiles of 32 px
            const UIDrawList big = patch(full, huge, true, 1.f, &fell);
            const UIDrawList plain = patch(full, huge, false, 1.f);
            bool equal = big.Size() == plain.Size();
            for (size_t i = 0; equal && i < big.Size(); ++i) equal = same(Cell(big, (int)i), Cell(plain, (int)i));
            Check(fell && big.Size() == 9 && equal, "more than 65536 quads: falls back to the stretched vertices and says so");
            bool fellSmall = true;
            patch(full, target, true, 1.f, &fellSmall);
            Check(!fellSmall, "a tile that fits does not report a fallback");
            // The guard counts the centre AND the edges: a centre of exactly 255 x 255 tiles is 65025 quads,
            // with the edges (2 x 255 + 2 x 255 = 1020) it is 66045 and falls back; 250 x 250 does not.
            bool fellEdges = false, fellFits = true;
            patch(full, Rect2D(0, 0, 32 + 255 * 32, 32 + 255 * 32), true, 1.f, &fellEdges);
            const UIDrawList fits = patch(full, Rect2D(0, 0, 32 + 250 * 32, 32 + 250 * 32), true, 1.f, &fellFits);
            Check(fellEdges && !fellFits && fits.Size() == 250u * 250u + 4u * 250u + 4u, "the quad guard counts the centre plus the edges (250 x 250 tiles fit, 255 x 255 do not)");
        }
        // A 16 px texture on a full 1920 x 1080 window: about 8100 quads, and it must tile (it did not under the old 4096).
        {
            bool fell = true;
            const UIDrawList wall = patch(full, Rect2D(0, 0, 1920, 1080), true, 0.5f, &fell);   // border 8, tile 16 x 16
            Check(!fell && wall.Size() > 8000u && wall.Size() < 8500u, "a 16 px tile on a 1920 x 1080 window tiles (about 8100 quads)");
        }
        // A tiny tile (a ratio far above 2^31) cannot overflow: the count is clamped as a double, then the guard falls back.
        {
            bool fell = false;
            const UIDrawList tiny = patch(full, Rect2D(0, 0, 4000, 4000), true, 1e-9f, &fell);
            Check(fell && tiny.Size() == patch(full, Rect2D(0, 0, 4000, 4000), false, 1e-9f).Size() && tiny.Size() < 100u, "a tile of 3e-8 px on a 4000 px cell falls back (no integer overflow)");
        }
        // Neighbouring tiles share an exact coordinate: tile i's right edge is tile i+1's left edge, bit for bit,
        // also at fractional positions and sizes, and the last tile ends on the cell edge.
        {
            const Rect2D odd(10.5f, 20.25f, 333.37f, 211.11f);
            for (float scale : { 1.f, 0.7f, 0.37f })
            {
                const UIDrawList list = patch(full, odd, true, scale);
                const float cellX0 = odd.x + 16.f * scale, cellX1 = odd.x + odd.width - 16.f * scale;
                const float cellY0 = odd.y + 16.f * scale, cellY1 = odd.y + odd.height - 16.f * scale;
                // Centre quads are the ones whose left edge is at or past cellX0 and top at or past cellY0 and inside the cell.
                float prevRight = -1.f, prevBottom = -1.f, rowTop = -1.f;
                bool joined = true, rowsJoined = true, endsOnEdge = true;
                float lastRight = 0.f, lastBottom = 0.f;
                for (size_t i = 0; i < list.Size(); ++i)
                {
                    const auto& r = Cell(list, (int)i).rect;
                    if (r.x < cellX0 || r.y < cellY0 || r.x + r.width > cellX1 + 1e-3f || r.y + r.height > cellY1 + 1e-3f) continue;   // not a centre quad
                    if (r.y == rowTop) { joined = joined && r.x == prevRight; }
                    else
                    {
                        if (rowTop >= 0.f) { rowsJoined = rowsJoined && r.y == prevBottom; endsOnEdge = endsOnEdge && prevRight == cellX1; }
                        joined = joined && r.x == cellX0;
                        rowTop = r.y;
                    }
                    prevRight = r.x + r.width; prevBottom = r.y + r.height;
                    lastRight = prevRight; lastBottom = prevBottom;
                }
                endsOnEdge = endsOnEdge && lastRight == cellX1 && lastBottom == cellY1;
                char label[160];
                std::snprintf(label, sizeof label, "tile joins (scale %.2f): neighbours share their coordinate, the last tile ends on the cell edge", scale);
                Check(joined && rowsJoined && endsOnEdge, label);
            }
        }
        // The fallback is logged once per slot, not once per draw.
        {
            const std::string logPath = (fs::current_path() / "nine_slice_tile.log").string();
            Log::open(logPath);
            int onceSlotA = 0;
            const int sixteen[4] = { 16, 16, 16, 16 };
            UIChromeSkin slotA = MakeSkin("art", sixteen, 0.0f), slotB = slotA;
            slotA.tile = slotB.tile = true;
            const Rect2D huge(0, 0, 10000, 10000);
            Draw(slotA, huge); Draw(slotA, huge); Draw(slotA, huge);
            Draw(slotB, huge);
            Draw(slotA, Rect2D(0, 0, 100, 100));
            Log::flush();
            Log::close();
            std::ifstream in(logPath);
            std::string line;
            while (std::getline(in, line)) if (line.find("needs more than") != std::string::npos) ++onceSlotA;
            Check(onceSlotA == 2, "a tile fallback is logged once per slot: three draws of slot A and one of slot B give two lines");
            UIChromeSkin slotC = slotA;
            const bool first = UIChrome_NoteTileFallback(slotC), second = UIChrome_NoteTileFallback(slotC);
            Check(first && !second, "UIChrome_NoteTileFallback reports true the first time for a slot and false after");
        }
        // cornerScale 0.5 halves the tile (through the skin helper): border 8, tile 16 x 16.
        {
            const int sixteen[4] = { 16, 16, 16, 16 };
            UIChromeSkin skin = MakeSkin("art", sixteen, 0.5f);
            skin.tile = true;
            const UIDrawList half = Draw(skin, target);
            // centre cell 116 x 86 in tiles of 16: 8 columns x 6 rows; edges 8 + 8 + 6 + 6; corners 4.
            Check(half.Size() == 48u + 28u + 4u && Near(Cell(half, 16).rect.width, 16.f) && Near(Cell(half, 16).rect.height, 16.f) && Near(Cell(half, 0).rect.width, 8.f),
                  "cornerScale 0.5 with tile: border 8, tiles 16 x 16 (half of 32)");
            skin.tile = false;

            Check(Draw(skin, target).Size() == 9, "tile false through the skin helper is the nine cells");
        }
    }

    std::printf("UI nine slice tests: %d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
