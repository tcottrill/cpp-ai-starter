// SPDX-License-Identifier: MIT
#pragma once

#ifndef UI_DRAW_H
#define UI_DRAW_H

#include <string>
#include <vector>
#include <cstdint>
#include <cmath>
#include <algorithm>

#include "rect2d.h"
#include "MathUtils.h"
#include "ui_theme.h"

// Opaque texture handle. The SpriteRect command carries one, resolved by the
// caller (typically via UIAtlasCache). The UI renderer turns it back into the
// backend's GPU handle at draw time. 0 = none.
//   GL: the texture name.  VK: (uintptr_t)const VkTexture*.
using UITextureId = uint64_t;

using Vec2 = aae::math::vec2;
using Vec4 = aae::math::vec4;

// Rounded-rect perimeter points, clockwise (screen y-down), starting at the top
// edge. segPerCorner arc samples per corner (>=1). Shared by both renderer
// backends for rounded fills and borders so the corner math lives in one place.
inline void UIBuildRoundRectPerimeter(const Rect2D& r, float radius,
    int segPerCorner, std::vector<Vec2>& out)
{
    const float maxR = 0.5f * (r.width < r.height ? r.width : r.height);
    float rad = radius; if (rad > maxR) rad = maxR; if (rad < 0.0f) rad = 0.0f;
    if (segPerCorner < 1) segPerCorner = 1;

    const float x0 = r.x, y0 = r.y, x1 = r.x + r.width, y1 = r.y + r.height;
    const float q  = 1.57079633f;  // quarter turn
    // Corner arc centres and start angle, ordered TR -> BR -> BL -> TL so the
    // path runs clockwise and closes cleanly.
    const float ccx[4] = { x1 - rad, x1 - rad, x0 + rad, x0 + rad };
    const float ccy[4] = { y0 + rad, y1 - rad, y1 - rad, y0 + rad };
    const float a0 [4] = { -q,       0.0f,     q,        2.0f * q };

    for (int c = 0; c < 4; ++c)
        for (int s = 0; s <= segPerCorner; ++s)
        {
            const float a = a0[c] + q * ((float)s / (float)segPerCorner);
            out.push_back(Vec2(ccx[c] + std::cos(a) * rad, ccy[c] + std::sin(a) * rad));
        }
}

// -----------------------------------------------------------------------------
// UITextAlign
// -----------------------------------------------------------------------------
enum class UITextAlign
{
    Left = 0,
    Center,
    Right
};

enum class UITextVAlign
{
    Top = 0,
    Middle,
    Bottom
};

// -----------------------------------------------------------------------------
// UIDrawCommandType
// -----------------------------------------------------------------------------
enum class UIDrawCommandType
{
    None = 0,
    Rect,
    Border,
    Line,
    Text,
    Circle,
    CircleBorder,
    ClipPush,
    ClipPop,
    SpriteRect
};

// -----------------------------------------------------------------------------
// UIDrawLayer
// Generic layering hints for UI rendering.
// -----------------------------------------------------------------------------
enum class UIDrawLayer
{
    Background = 0,
    PanelBack,
    PanelChrome,
    ContentBack,
    Content,
    ContentFront,
    Overlay,
    Tooltip,
    Debug
};

// -----------------------------------------------------------------------------
// UITextFlags
// -----------------------------------------------------------------------------
enum UITextFlags : uint32_t
{
    UI_TEXT_NONE = 0,
    UI_TEXT_WRAP = 1u << 0,
    UI_TEXT_CLIP = 1u << 1,
    UI_TEXT_DROP_SHADOW = 1u << 2,
    UI_TEXT_OUTLINE = 1u << 3,
    UI_TEXT_NO_SNAP = 1u << 4
};

// -----------------------------------------------------------------------------
// UIRectStyle
// -----------------------------------------------------------------------------
struct UIRectStyle
{
    Vec4 fillColor = Vec4(0.0f, 0.0f, 0.0f, 0.0f);
    Vec4 fillColorBottom = Vec4(0.0f, 0.0f, 0.0f, 0.0f);  // only when gradient=true
    bool gradient = false;                                 // vertical: fillColor(top) -> fillColorBottom
    float cornerRadius = 0.0f;
};

// -----------------------------------------------------------------------------
// UIBorderStyle
// -----------------------------------------------------------------------------
struct UIBorderStyle
{
    Vec4 color = Vec4(1.0f, 1.0f, 1.0f, 1.0f);
    float thickness = 1.0f;
    float cornerRadius = 0.0f;
};

// -----------------------------------------------------------------------------
// UILineStyle
// -----------------------------------------------------------------------------
struct UILineStyle
{
    Vec4 color = Vec4(1.0f, 1.0f, 1.0f, 1.0f);
    float thickness = 1.0f;
};

// -----------------------------------------------------------------------------
// UITextStyle
// -----------------------------------------------------------------------------
struct UITextStyle
{
    UITextRole role = UITextRole::Body;
    Vec4 color = Vec4(1.0f, 1.0f, 1.0f, 1.0f);

    UITextAlign align = UITextAlign::Left;
    UITextVAlign vAlign = UITextVAlign::Top;

    float scale = 1.0f;
    uint32_t flags = UI_TEXT_NONE;

    Vec4 shadowColor = Vec4(0.0f, 0.0f, 0.0f, 0.60f);
    Vec2 shadowOffset = Vec2(1.0f, 1.0f);

    Vec4 outlineColor = Vec4(0.0f, 0.0f, 0.0f, 0.75f);
    float outlineThickness = 1.0f;
};

// -----------------------------------------------------------------------------
// UIClipRect
// -----------------------------------------------------------------------------
struct UIClipRect
{
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;

    UIClipRect() = default;

    UIClipRect(int inX, int inY, int inW, int inH)
        : x(inX), y(inY), w(inW), h(inH)
    {
    }

    explicit UIClipRect(const Rect2D& r)
        : x((int)r.x), y((int)r.y), w((int)r.width), h((int)r.height)
    {
    }
};

// -----------------------------------------------------------------------------
// UIDrawRectCommand
// -----------------------------------------------------------------------------
struct UIDrawRectCommand
{
    Rect2D rect;
    UIRectStyle style;
    UIDrawLayer layer = UIDrawLayer::Content;
    int zOrder = 0;
};

// -----------------------------------------------------------------------------
// UIDrawBorderCommand
// -----------------------------------------------------------------------------
struct UIDrawBorderCommand
{
    Rect2D rect;
    UIBorderStyle style;
    UIDrawLayer layer = UIDrawLayer::ContentFront;
    int zOrder = 0;
};

// -----------------------------------------------------------------------------
// UIDrawLineCommand
// -----------------------------------------------------------------------------
struct UIDrawLineCommand
{
    Vec2 p0;
    Vec2 p1;
    UILineStyle style;
    UIDrawLayer layer = UIDrawLayer::ContentFront;
    int zOrder = 0;
};

// -----------------------------------------------------------------------------
// UIDrawTextCommand
// -----------------------------------------------------------------------------
struct UIDrawTextCommand
{
    Rect2D rect;
    std::string text;
    UITextStyle style;
    UIDrawLayer layer = UIDrawLayer::ContentFront;
    int zOrder = 0;
};

// -----------------------------------------------------------------------------
// UIDrawCircleCommand
// Filled circle. Radius is in pixels. segments is the tessellation count
// (8..64). segments == 0 lets the renderer auto-pick based on radius.
// -----------------------------------------------------------------------------
struct UIDrawCircleCommand
{
    Vec2 center;
    float radius = 0.0f;
    int segments = 0;
    UIRectStyle style;
    UIDrawLayer layer = UIDrawLayer::Content;
    int zOrder = 0;
};

// -----------------------------------------------------------------------------
// UIDrawCircleBorderCommand
// Ring (circular border). Drawn as a filled annulus between radius-thickness
// and radius.
// -----------------------------------------------------------------------------
struct UIDrawCircleBorderCommand
{
    Vec2 center;
    float radius = 0.0f;
    int segments = 0;
    UIBorderStyle style;
    UIDrawLayer layer = UIDrawLayer::ContentFront;
    int zOrder = 0;
};

// -----------------------------------------------------------------------------
// UIDrawSpriteRectCommand
// Textured quad with per-channel tint and a brightness multiplier. Used by
// skinned widgets (e.g. UIButton with a sprite-atlas skin).
//
// texture : opaque handle; the resolved id comes from UIAtlasCache and
//           stays valid as long as the atlas remains registered.
// uv      : (u0, v0, u1, v1) in normalized atlas coords.
// tint    : multiplied per-channel by the sampled texel (typically white).
// brightness: shader multiplier applied to RGB after the tint (alpha kept
//           intact so glyph/AA edges in the bitmap survive). 1.0 = no change.
// -----------------------------------------------------------------------------
// -----------------------------------------------------------------------------
// UIDrawRotation
//
// Quarter-turn rotations of the source UV in the destination rect. Used by
// AddSpriteRect (and downstream skin helpers) for sprites authored in one
// orientation that need to be drawn at another -- e.g. slide_hangle is the
// horizontal slider knob; the vertical scrollbar uses the same art rotated
// 90 degrees clockwise so the grip detail reads sideways. Rotation is in
// the viewer's perspective (y-down screen-space CW). None is the natural
// vertex mapping (source TL -> dest TL).
// -----------------------------------------------------------------------------
enum class UIDrawRotation : uint8_t
{
    None  = 0,
    CW90  = 1,   // source TL -> dest TR
    CW180 = 2,   // source TL -> dest BR
    CW270 = 3    // source TL -> dest BL  (== CCW90)
};

// Returns the UV value to assign to each of the four quad corners (TL, TR,
// BR, BL in that order) given a source uv rect (u0,v0,u1,v1) and a
// rotation. The mapping is "what source pixel ends up at each dest corner
// after the rotation is applied to the SOURCE in the destination rect."
// Used by both UI sprite backends so the GL and VK paths produce the same
// rotated output.
struct UIDrawRotationUVs
{
    Vec2 tl;
    Vec2 tr;
    Vec2 br;
    Vec2 bl;
};

static inline UIDrawRotationUVs UIDraw_ComputeRotatedUVs(const Vec4& uv,
    UIDrawRotation r)
{
    const float u0 = uv.x;
    const float v0 = uv.y;
    const float u1 = uv.z;
    const float v1 = uv.w;

    UIDrawRotationUVs out;
    switch (r)
    {
    default:
    case UIDrawRotation::None:
        out.tl = Vec2(u0, v0);
        out.tr = Vec2(u1, v0);
        out.br = Vec2(u1, v1);
        out.bl = Vec2(u0, v1);
        break;
    case UIDrawRotation::CW90:
        // source TL -> dest TR, so dest TL samples source BL, etc.
        out.tl = Vec2(u0, v1);
        out.tr = Vec2(u0, v0);
        out.br = Vec2(u1, v0);
        out.bl = Vec2(u1, v1);
        break;
    case UIDrawRotation::CW180:
        out.tl = Vec2(u1, v1);
        out.tr = Vec2(u0, v1);
        out.br = Vec2(u0, v0);
        out.bl = Vec2(u1, v0);
        break;
    case UIDrawRotation::CW270:
        out.tl = Vec2(u1, v0);
        out.tr = Vec2(u1, v1);
        out.br = Vec2(u0, v1);
        out.bl = Vec2(u0, v0);
        break;
    }
    return out;
}

struct UIDrawSpriteRectCommand
{
    Rect2D         rect;
    UITextureId    texture = 0;
    Vec4           uv = Vec4(0.0f, 0.0f, 1.0f, 1.0f);
    Vec4           tint = Vec4(1.0f, 1.0f, 1.0f, 1.0f);
    float          brightness = 1.0f;
    UIDrawLayer    layer = UIDrawLayer::Content;
    int            zOrder = 0;
    UIDrawRotation rotation = UIDrawRotation::None;
};

// -----------------------------------------------------------------------------
// UIDrawClipPushCommand
// -----------------------------------------------------------------------------
struct UIDrawClipPushCommand
{
    UIClipRect clipRect;
    UIDrawLayer layer = UIDrawLayer::Content;
    int zOrder = 0;
};

// -----------------------------------------------------------------------------
// UIDrawClipPopCommand
// -----------------------------------------------------------------------------
struct UIDrawClipPopCommand
{
    UIDrawLayer layer = UIDrawLayer::Content;
    int zOrder = 0;
};

// -----------------------------------------------------------------------------
// UIDrawCommand
// Tagged union-style generic command container.
// -----------------------------------------------------------------------------
struct UIDrawCommand
{
    UIDrawCommandType type = UIDrawCommandType::None;

    // Stacking scope, stamped by UIDrawList from its open UIDrawStackScope.
    // Render order (ui_draw_order.h): scope level, then scope creation order,
    // then the per-type layer, then zOrder, then emission order.
    UIDrawLayer stackLevel = UIDrawLayer::Background;
    uint32_t    stackSeq   = 0;

    UIDrawRectCommand rect;
    UIDrawBorderCommand border;
    UIDrawLineCommand line;
    UIDrawTextCommand text;
    UIDrawCircleCommand circle;
    UIDrawCircleBorderCommand circleBorder;
    UIDrawClipPushCommand clipPush;
    UIDrawClipPopCommand clipPop;
    UIDrawSpriteRectCommand spriteRect;
};

// -----------------------------------------------------------------------------
// UIDrawList
// Generic backend-neutral list of UI drawing commands.
//
// Ordering: layer and zOrder order commands within a stacking scope; ties keep
// emission order. Everything a popup / modal / tooltip emits belongs in its
// own UIDrawStackScope, so it paints above the screen beneath it as a unit
// regardless of the layers its widgets use internally. Clip push/pop scopes
// are resolved in emission order, so reordering never changes what a command
// is clipped by.
// -----------------------------------------------------------------------------
// The most quads one tiled nine-patch may emit (centre, edges); above it the stretched form is drawn.
inline constexpr long long kNinePatchMaxTileQuads = 65536;

class UIDrawList
{
public:
    void Clear()
    {
        commands_.clear();
        inspectionTags_.clear();
        stack_.clear();
        nextStackSeq_ = 1;
    }

    // Opens a stacking scope. It paints above every scope of a lower level and
    // every earlier scope of the same level. A nested scope never sits below
    // its parent. Prefer UIDrawStackScope.
    void PushStack(UIDrawLayer level)
    {
        Scope s{ level, nextStackSeq_++ };
        if (!stack_.empty() && s.level < stack_.back().level)
            s.level = stack_.back().level;
        stack_.push_back(s);
    }

    void PopStack()
    {
        if (!stack_.empty()) stack_.pop_back();
    }

    // Persistent windows supply their focus rank instead of submission order.
    // Layer/clip resolution is otherwise identical to ordinary stacking scopes.
    void PushStack(UIDrawLayer level, uint32_t rank)
    {
        Scope s{ level, rank };
        if (!stack_.empty() && s.level < stack_.back().level)
            s.level = stack_.back().level;
        stack_.push_back(s);
    }

    bool Empty() const
    {
        return commands_.empty();
    }

    size_t Size() const
    {
        return commands_.size();
    }

    const std::vector<UIDrawCommand>& Commands() const
    {
        return commands_;
    }

    std::vector<UIDrawCommand>& CommandsMutable()
    {
        return commands_;
    }
    // Optional inspector metadata. Ordinary command submission never touches
    // this vector; the first enabled record allocates the sidecar.
    void MarkInspection(size_t first, size_t end, uint64_t tag)
    {
        inspectionTags_.resize(commands_.size(), 0);
        end = std::min(end, commands_.size());
        for (size_t i = first; i < end; ++i)
            if (!inspectionTags_[i]) inspectionTags_[i] = tag;
    }
    uint64_t InspectionTagAt(size_t index) const
    {
        return index < inspectionTags_.size() ? inspectionTags_[index] : 0;
    }
    size_t InspectionStorageCapacity() const { return inspectionTags_.capacity(); }
    void Append(const UIDrawList& source)
    {
        const size_t first = commands_.size();
        commands_.insert(commands_.end(), source.commands_.begin(), source.commands_.end());
        if (inspectionTags_.empty() && source.inspectionTags_.empty()) return;
        inspectionTags_.resize(commands_.size(), 0);
        for (size_t i = 0; i < source.inspectionTags_.size(); ++i)
            inspectionTags_[first + i] = source.inspectionTags_[i];
    }

    void Reserve(size_t count)
    {
        commands_.reserve(count);
    }

    // Drops commands emitted after `count` (e.g. a popup's hidden measuring
    // frame). The caller keeps clip push/pop balanced across the cut.
    void Truncate(size_t count)
    {
        if (count < commands_.size()) commands_.resize(count);
        if (count < inspectionTags_.size()) inspectionTags_.resize(count);
    }

    void AddRect(const Rect2D& rect,
        const Vec4& fillColor,
        UIDrawLayer layer = UIDrawLayer::Content,
        int zOrder = 0,
        float cornerRadius = 0.0f)
    {
        UIDrawCommand cmd;
        cmd.type = UIDrawCommandType::Rect;
        cmd.rect.rect = rect;
        cmd.rect.style.fillColor = fillColor;
        cmd.rect.style.cornerRadius = cornerRadius;
        cmd.rect.layer = layer;
        cmd.rect.zOrder = zOrder;
        Push_(cmd);
    }

    // Vertical-gradient filled rect: topColor at the top edge, bottomColor at
    // the bottom, interpolated per vertex. Used for beveled buttons (the
    // Wayfinder compass). No shader change -- primitive verts carry colour.
    void AddRectGradient(const Rect2D& rect,
        const Vec4& topColor,
        const Vec4& bottomColor,
        UIDrawLayer layer = UIDrawLayer::Content,
        int zOrder = 0,
        float cornerRadius = 0.0f)
    {
        UIDrawCommand cmd;
        cmd.type = UIDrawCommandType::Rect;
        cmd.rect.rect = rect;
        cmd.rect.style.fillColor = topColor;
        cmd.rect.style.fillColorBottom = bottomColor;
        cmd.rect.style.gradient = true;
        cmd.rect.style.cornerRadius = cornerRadius;
        cmd.rect.layer = layer;
        cmd.rect.zOrder = zOrder;
        Push_(cmd);
    }

    void AddBorder(const Rect2D& rect,
        const Vec4& color,
        float thickness = 1.0f,
        UIDrawLayer layer = UIDrawLayer::ContentFront,
        int zOrder = 0,
        float cornerRadius = 0.0f)
    {
        UIDrawCommand cmd;
        cmd.type = UIDrawCommandType::Border;
        cmd.border.rect = rect;
        cmd.border.style.color = color;
        cmd.border.style.thickness = thickness;
        cmd.border.style.cornerRadius = cornerRadius;
        cmd.border.layer = layer;
        cmd.border.zOrder = zOrder;
        Push_(cmd);
    }

    void AddLine(const Vec2& p0,
        const Vec2& p1,
        const Vec4& color,
        float thickness = 1.0f,
        UIDrawLayer layer = UIDrawLayer::ContentFront,
        int zOrder = 0)
    {
        UIDrawCommand cmd;
        cmd.type = UIDrawCommandType::Line;
        cmd.line.p0 = p0;
        cmd.line.p1 = p1;
        cmd.line.style.color = color;
        cmd.line.style.thickness = thickness;
        cmd.line.layer = layer;
        cmd.line.zOrder = zOrder;
        Push_(cmd);
    }

    void AddText(const Rect2D& rect,
        const std::string& text,
        const UITextStyle& style,
        UIDrawLayer layer = UIDrawLayer::ContentFront,
        int zOrder = 0)
    {
        UIDrawCommand cmd;
        cmd.type = UIDrawCommandType::Text;
        cmd.text.rect = rect;
        cmd.text.text = text;
        cmd.text.style = style;
        cmd.text.layer = layer;
        cmd.text.zOrder = zOrder;
        Push_(cmd);
    }

    void AddText(const Rect2D& rect,
        const char* text,
        const UITextStyle& style,
        UIDrawLayer layer = UIDrawLayer::ContentFront,
        int zOrder = 0)
    {
        UIDrawCommand cmd;
        cmd.type = UIDrawCommandType::Text;
        cmd.text.rect = rect;
        cmd.text.text = text ? text : "";
        cmd.text.style = style;
        cmd.text.layer = layer;
        cmd.text.zOrder = zOrder;
        Push_(cmd);
    }

    // -------------------------------------------------------------------------
    // AddCircle
    // Filled circle. segments=0 lets the renderer auto-pick based on radius.
    // -------------------------------------------------------------------------
    void AddCircle(const Vec2& center,
        float radius,
        const Vec4& fillColor,
        UIDrawLayer layer = UIDrawLayer::Content,
        int zOrder = 0,
        int segments = 0)
    {
        UIDrawCommand cmd;
        cmd.type = UIDrawCommandType::Circle;
        cmd.circle.center = center;
        cmd.circle.radius = radius;
        cmd.circle.segments = segments;
        cmd.circle.style.fillColor = fillColor;
        cmd.circle.layer = layer;
        cmd.circle.zOrder = zOrder;
        Push_(cmd);
    }

    // -------------------------------------------------------------------------
    // AddCircleBorder
    // Ring drawn as an annulus: outer radius = radius, inner radius =
    // radius - thickness.
    // -------------------------------------------------------------------------
    void AddCircleBorder(const Vec2& center,
        float radius,
        const Vec4& color,
        float thickness = 1.0f,
        UIDrawLayer layer = UIDrawLayer::ContentFront,
        int zOrder = 0,
        int segments = 0)
    {
        UIDrawCommand cmd;
        cmd.type = UIDrawCommandType::CircleBorder;
        cmd.circleBorder.center = center;
        cmd.circleBorder.radius = radius;
        cmd.circleBorder.segments = segments;
        cmd.circleBorder.style.color = color;
        cmd.circleBorder.style.thickness = thickness;
        cmd.circleBorder.layer = layer;
        cmd.circleBorder.zOrder = zOrder;
        Push_(cmd);
    }

    // -------------------------------------------------------------------------
    // AddSpriteRect
    // Textured quad rendered by the new UI sprite-rect pipeline. texture must
    // stay valid for the draw (typically owned by UIAtlasCache). uv is normalized
    // atlas coords (u0, v0, u1, v1). tint is multiplied per-channel; pass
    // white to disable. brightness scales RGB only (alpha is preserved so
    // bitmap edges/AA survive).
    // -------------------------------------------------------------------------
    void AddSpriteRect(const Rect2D& rect,
        UITextureId texture,
        const Vec4& uv,
        const Vec4& tint = Vec4(1.0f, 1.0f, 1.0f, 1.0f),
        float brightness = 1.0f,
        UIDrawLayer layer = UIDrawLayer::Content,
        int zOrder = 0,
        UIDrawRotation rotation = UIDrawRotation::None)
    {
        UIDrawCommand cmd;
        cmd.type = UIDrawCommandType::SpriteRect;
        cmd.spriteRect.rect = rect;
        cmd.spriteRect.texture = texture;
        cmd.spriteRect.uv = uv;
        cmd.spriteRect.tint = tint;
        cmd.spriteRect.brightness = brightness;
        cmd.spriteRect.layer = layer;
        cmd.spriteRect.zOrder = zOrder;
        cmd.spriteRect.rotation = rotation;
        Push_(cmd);
    }

    // -------------------------------------------------------------------------
    // AddNinePatch
    //
    // 9-slice textured quad. Expands CPU-side into nine AddSpriteRect calls
    // sharing one atlas region. The four corners draw at their authored
    // pixel size and never stretch; the four edges stretch along one axis
    // only (verticals stretch vertically, horizontals stretch horizontally);
    // the center stretches both ways. This preserves authored corner radius
    // and bevel pixels for skinned buttons / panels at any target size.
    //
    //   rect      -- destination rect on screen
    //   texture   -- atlas texture id (typically from UIAtlas_FindRegion)
    //   uv        -- region UVs (u0, v0, u1, v1), normalized
    //   regionPxW -- atlas-pixel width of the source region (UIAtlasRegion::pxWidth)
    //   regionPxH -- atlas-pixel height of the source region (UIAtlasRegion::pxHeight)
    //   borderL/T/R/B -- 9-slice borders in ATLAS pixels (same space as
    //                    regionPxW/H). If borderL+borderR >= regionPxW or
    //                    borderT+borderB >= regionPxH, the helper proportionally
    //                    scales borders down so the math stays valid. If the
    //                    target rect is smaller than the authored border sum
    //                    on either axis, borders are further scaled to fit so
    //                    corners do not overlap.
    //   tint, brightness, layer, zOrder -- same semantics as AddSpriteRect.
    //   drawScale -- multiplies the SCREEN size of the border cells only; the
    //                source UVs are unchanged. 1.0 (default) is the behaviour
    //                described above. The target-side shrink above still
    //                applies after the scale.
    //   tile      -- false (the default): the centre and the four edges are
    //                stretched, as described above, and not one vertex differs
    //                from the call without this parameter. True: the centre cell
    //                is filled by repeating the centre art at its drawn size
    //                (source pixels times drawScale), starting at the cell's
    //                top-left; the last column and row are cut off by trimming
    //                the quad and its UVs in proportion, never squeezed. The top
    //                and bottom edge cells repeat along x and the left and right
    //                edge cells along y the same way. The corners are the same
    //                as without tiling. It works with either direction of v (the
    //                OpenGL atlas convention stores v reversed): the trimmed last
    //                row cuts the BOTTOM of the art on screen in both. No sampler
    //                wrap is used (the art lives in an atlas): the repeats are
    //                quads. If the repeat would need more than
    //                kNinePatchMaxTileQuads quads, the call draws the stretched
    //                form instead and sets *tileFellBack (when given) to true.
    //
    // When all four borders are zero the call degenerates to a single
    // AddSpriteRect, so callers can route everything through this entry
    // point without a per-call branch.
    // -------------------------------------------------------------------------
    void AddNinePatch(const Rect2D& rect,
        UITextureId texture,
        const Vec4& uv,
        int regionPxW,
        int regionPxH,
        int borderL,
        int borderT,
        int borderR,
        int borderB,
        const Vec4& tint = Vec4(1.0f, 1.0f, 1.0f, 1.0f),
        float brightness = 1.0f,
        UIDrawLayer layer = UIDrawLayer::Content,
        int zOrder = 0,
        float drawScale = 1.0f,
        bool tile = false,
        bool* tileFellBack = nullptr)
    {
        if (tileFellBack) *tileFellBack = false;
        if (!texture || regionPxW <= 0 || regionPxH <= 0 ||
            rect.width <= 0.0f || rect.height <= 0.0f)
        {
            return;
        }

        // Clamp borders to non-negative.
        if (borderL < 0) borderL = 0;
        if (borderT < 0) borderT = 0;
        if (borderR < 0) borderR = 0;
        if (borderB < 0) borderB = 0;

        // Degenerate to a single AddSpriteRect when there is no slice at all.
        if (borderL == 0 && borderT == 0 && borderR == 0 && borderB == 0)
        {
            AddSpriteRect(rect, texture, uv, tint, brightness, layer, zOrder);
            return;
        }

        // Source-side clamp: corners cannot overlap inside the atlas region.
        // If they would, scale both opposing borders proportionally so the
        // center column/row keeps at least 1 pixel.
        float bL = (float)borderL;
        float bT = (float)borderT;
        float bR = (float)borderR;
        float bB = (float)borderB;
        const float rW = (float)regionPxW;
        const float rH = (float)regionPxH;

        if (bL + bR >= rW)
        {
            const float s = (rW - 1.0f) / (bL + bR);
            bL *= s;
            bR *= s;
        }
        if (bT + bB >= rH)
        {
            const float s = (rH - 1.0f) / (bT + bB);
            bT *= s;
            bB *= s;
        }

        // Target-side clamp: if the destination rect is smaller than the
        // authored border sum on either axis, shrink borders proportionally.
        // This keeps corners visible (just smaller) on a tiny button rather
        // than overlapping into a visual mess.
        float dL = bL * drawScale;
        float dT = bT * drawScale;
        float dR = bR * drawScale;
        float dB = bB * drawScale;
        if (dL + dR > rect.width)
        {
            const float s = rect.width / (dL + dR);
            dL *= s;
            dR *= s;
        }
        if (dT + dB > rect.height)
        {
            const float s = rect.height / (dT + dB);
            dT *= s;
            dB *= s;
        }

        // Source UV math: convert atlas-pixel borders to UV-space offsets
        // inside the region's uv rect.
        const float uW = uv.z - uv.x;   // region width in UV space
        const float vH = uv.w - uv.y;
        const float uL = uW * (bL / rW);
        const float uR = uW * (bR / rW);
        const float vT = vH * (bT / rH);
        const float vB = vH * (bB / rH);

        const float u0 = uv.x;
        const float u1 = uv.x + uL;
        const float u2 = uv.z - uR;
        const float u3 = uv.z;
        const float v0 = uv.y;
        const float v1 = uv.y + vT;
        const float v2 = uv.w - vB;
        const float v3 = uv.w;

        // Destination math: same 4-column / 4-row grid, in screen space.
        const float x0 = rect.x;
        const float x1 = rect.x + dL;
        const float x2 = rect.x + rect.width - dR;
        const float x3 = rect.x + rect.width;
        const float y0 = rect.y;
        const float y1 = rect.y + dT;
        const float y2 = rect.y + rect.height - dB;
        const float y3 = rect.y + rect.height;

        // Helper lambda: emit one cell only if it has positive area on the
        // destination side and non-zero area on the source side.
        //
        // The destination check is one-sided: negative dst dimensions are
        // never valid (caller never produces them after the border clamps).
        //
        // The source check is symmetric: reject only zero-area sub-UVs.
        // Negative-direction sub-UVs (sv1 < sv0 or su1 < su0) are LEGITIMATE
        // when the atlas loader emits flipped-GL UVs (uv.y stores the LARGER
        // v that samples the region top in GL's stbi-flipped texture, so
        // vH = uv.w - uv.y is negative and each cell's sv1 < sv0). The cell
        // still renders right-side-up because AddSpriteRect's vertex layout
        // puts the cell's sv0 at TL and sv1 at BL -- if sv0 is the larger v
        // (image top) then TL correctly samples image top. Rejecting these
        // as "degenerate" was a bug that made 9-slice widgets vanish on GL.
        auto emit = [&](float dx0, float dy0, float dx1, float dy1,
                        float su0, float sv0, float su1, float sv1)
        {
            const float dw = dx1 - dx0;
            const float dh = dy1 - dy0;
            if (dw <= 0.0f || dh <= 0.0f) return;
            if (su0 == su1 || sv0 == sv1) return;
            AddSpriteRect(Rect2D(dx0, dy0, dw, dh),
                          texture,
                          Vec4(su0, sv0, su1, sv1),
                          tint, brightness, layer, zOrder);
        };

        // Tiling: counts first, so the guard can fall back before anything is emitted.
        bool tileX = false, tileY = false;
        float tw = 0.0f, th = 0.0f;
        long long cols = 0, rows = 0;
        if (tile && drawScale > 0.0f)
        {
            tw = (rW - bL - bR) * drawScale;   // the centre art at its drawn size
            th = (rH - bT - bB) * drawScale;
            // The counts are made in double and clamped BEFORE they become an integer, so a
            // tiny tile (a huge ratio) cannot overflow; a clamped count is over the guard.
            const double limit = (double)kNinePatchMaxTileQuads + 1.0;
            auto countOf = [&](float cell, float tile1) -> long long
            {
                const double n = std::ceil((double)cell / (double)tile1 - 1e-4);
                return n > limit ? (long long)limit : (n < 1.0 ? 1LL : (long long)n);
            };
            const float cellW = x2 - x1, cellH = y2 - y1;
            if (tw > 0.0f && cellW > 0.0f)
            {
                tileX = true;
                cols = countOf(cellW, tw);
            }
            if (th > 0.0f && cellH > 0.0f)
            {
                tileY = true;
                rows = countOf(cellH, th);
            }
            const long long quads = (tileX && tileY ? cols * rows : 0LL) +
                (tileX ? 2LL * cols : 0LL) + (tileY ? 2LL * rows : 0LL);
            if (quads > kNinePatchMaxTileQuads)
            {
                tileX = tileY = false;
                if (tileFellBack) *tileFellBack = true;
            }
        }

        // The edges of the tiles of one run: the position of edge i (0 .. n) is computed from
        // its index, `start + i * size`, so tile i's right edge and tile i+1's left edge are the
        // same number and no gap or overlap of one ulp can appear. Edge 0 is the cell's own
        // edge and the last edge is the cell's far edge exactly.
        auto edgeAt = [](float start, float end, float size, long long n, long long i) -> float
        {
            if (i <= 0) return start;
            if (i >= n) return end;
            return (std::min)(start + (float)i * size, end);
        };
        // A run of cells along x inside [x1, x2] or along y inside [y1, y2]: each repeat
        // is one tile wide (tall); the last is trimmed, with its UVs in proportion. The
        // trim is a fraction of the tile's UV span, so a reversed span (v1 > v2, the
        // OpenGL atlas convention) cuts the same end of the art on screen.
        auto fractionOf = [](float from, float to, float size, long long i, long long n) -> float
        {
            if (i + 1 < n) return 1.0f;   // a whole tile
            const float f = (to - from) / size;
            return f > 1.0f ? 1.0f : f;
        };
        auto alongX = [&](float dy0, float dy1, float sv0, float sv1)
        {
            for (long long i = 0; i < cols; ++i)
            {
                const float dx0 = edgeAt(x1, x2, tw, cols, i), dx1 = edgeAt(x1, x2, tw, cols, i + 1);
                if (dx1 <= dx0) break;
                emit(dx0, dy0, dx1, dy1, u1, sv0, u1 + (u2 - u1) * fractionOf(dx0, dx1, tw, i, cols), sv1);
            }
        };
        auto alongY = [&](float dx0, float dx1, float su0, float su1)
        {
            for (long long j = 0; j < rows; ++j)
            {
                const float dy0 = edgeAt(y1, y2, th, rows, j), dy1 = edgeAt(y1, y2, th, rows, j + 1);
                if (dy1 <= dy0) break;
                emit(dx0, dy0, dx1, dy1, su0, v1, su1, v1 + (v2 - v1) * fractionOf(dy0, dy1, th, j, rows));
            }
        };

        // Row 0 (top edge)
        emit(x0, y0, x1, y1,  u0, v0, u1, v1);   // top-left corner
        if (tileX) alongX(y0, y1, v0, v1);
        else       emit(x1, y0, x2, y1,  u1, v0, u2, v1);   // top edge
        emit(x2, y0, x3, y1,  u2, v0, u3, v1);   // top-right corner

        // Row 1 (middle)
        if (tileY) alongY(x0, x1, u0, u1);
        else       emit(x0, y1, x1, y2,  u0, v1, u1, v2);   // left edge
        if (tileX && tileY)
        {
            for (long long j = 0; j < rows; ++j)   // centre: row by row
            {
                const float dy0 = edgeAt(y1, y2, th, rows, j), dy1 = edgeAt(y1, y2, th, rows, j + 1);
                if (dy1 <= dy0) break;
                const float sv1 = v1 + (v2 - v1) * fractionOf(dy0, dy1, th, j, rows);
                for (long long i = 0; i < cols; ++i)
                {
                    const float dx0 = edgeAt(x1, x2, tw, cols, i), dx1 = edgeAt(x1, x2, tw, cols, i + 1);
                    if (dx1 <= dx0) break;
                    emit(dx0, dy0, dx1, dy1, u1, v1, u1 + (u2 - u1) * fractionOf(dx0, dx1, tw, i, cols), sv1);
                }
            }
        }
        else
            emit(x1, y1, x2, y2,  u1, v1, u2, v2);   // center
        if (tileY) alongY(x2, x3, u2, u3);
        else       emit(x2, y1, x3, y2,  u2, v1, u3, v2);   // right edge

        // Row 2 (bottom edge)
        emit(x0, y2, x1, y3,  u0, v2, u1, v3);   // bottom-left corner
        if (tileX) alongX(y2, y3, v2, v3);
        else       emit(x1, y2, x2, y3,  u1, v2, u2, v3);   // bottom edge
        emit(x2, y2, x3, y3,  u2, v2, u3, v3);   // bottom-right corner
    }

    void PushClip(const Rect2D& rect,
        UIDrawLayer layer = UIDrawLayer::Content,
        int zOrder = 0)
    {
        UIDrawCommand cmd;
        cmd.type = UIDrawCommandType::ClipPush;
        cmd.clipPush.clipRect = UIClipRect(rect);
        cmd.clipPush.layer = layer;
        cmd.clipPush.zOrder = zOrder;
        Push_(cmd);
    }

    void PushClip(int x, int y, int w, int h,
        UIDrawLayer layer = UIDrawLayer::Content,
        int zOrder = 0)
    {
        UIDrawCommand cmd;
        cmd.type = UIDrawCommandType::ClipPush;
        cmd.clipPush.clipRect = UIClipRect(x, y, w, h);
        cmd.clipPush.layer = layer;
        cmd.clipPush.zOrder = zOrder;
        Push_(cmd);
    }

    void PopClip(UIDrawLayer layer = UIDrawLayer::Content, int zOrder = 0)
    {
        UIDrawCommand cmd;
        cmd.type = UIDrawCommandType::ClipPop;
        cmd.clipPop.layer = layer;
        cmd.clipPop.zOrder = zOrder;
        Push_(cmd);
    }

private:
    struct Scope
    {
        UIDrawLayer level;
        uint32_t    seq;
    };

    void Push_(UIDrawCommand& cmd)
    {
        if (!stack_.empty())
        {
            cmd.stackLevel = stack_.back().level;
            cmd.stackSeq   = stack_.back().seq;
        }
        commands_.push_back(cmd);
    }

    std::vector<UIDrawCommand> commands_;
    std::vector<uint64_t> inspectionTags_;
    std::vector<Scope>         stack_;
    uint32_t                   nextStackSeq_ = 1;  // 0 = the base scope
};

// -----------------------------------------------------------------------------
// UIDrawStackScope
// RAII stacking scope: popups, modals and tooltips open one around everything
// they emit (backdrop, panel, child widgets).
//
//   UIDrawStackScope popup(list, UIDrawLayer::Overlay);
// -----------------------------------------------------------------------------
class UIDrawStackScope
{
public:
    UIDrawStackScope(UIDrawList& list, UIDrawLayer level) : list_(list) { list_.PushStack(level); }
    ~UIDrawStackScope() { list_.PopStack(); }
    UIDrawStackScope(const UIDrawStackScope&) = delete;
    UIDrawStackScope& operator=(const UIDrawStackScope&) = delete;

private:
    UIDrawList& list_;
};

// -----------------------------------------------------------------------------
// UIHelpers_MakeTextStyle
// Small helper for building a text style quickly.
// -----------------------------------------------------------------------------
static inline UITextStyle UIHelpers_MakeTextStyle(
    UITextRole role,
    const Vec4& color,
    UITextAlign align = UITextAlign::Left,
    UITextVAlign vAlign = UITextVAlign::Top,
    float scale = 1.0f,
    uint32_t flags = UI_TEXT_NONE)
{
    UITextStyle s;
    s.role = role;
    s.color = color;
    s.align = align;
    s.vAlign = vAlign;
    s.scale = scale;
    s.flags = flags;
    return s;
}

// -----------------------------------------------------------------------------
// UIHelpers_ExpandRect
// Returns a rectangle expanded equally on all sides.
// -----------------------------------------------------------------------------
static inline Rect2D UIHelpers_ExpandRect(const Rect2D& r, float amount)
{
    return Rect2D(
        r.x - amount,
        r.y - amount,
        r.width + amount * 2.0f,
        r.height + amount * 2.0f
    );
}

// -----------------------------------------------------------------------------
// UIHelpers_InsetRect
// Returns a rectangle inset equally on all sides.
// -----------------------------------------------------------------------------
static inline Rect2D UIHelpers_InsetRect(const Rect2D& r, float amount)
{
    float w = r.width - amount * 2.0f;
    float h = r.height - amount * 2.0f;
    if (w < 0.0f) w = 0.0f;
    if (h < 0.0f) h = 0.0f;

    return Rect2D(
        r.x + amount,
        r.y + amount,
        w,
        h
    );
}

// -----------------------------------------------------------------------------
// UIHelpers_ApplyPadding
// Returns a rectangle reduced by per-edge padding.
// -----------------------------------------------------------------------------
static inline Rect2D UIHelpers_ApplyPadding(const Rect2D& r, const UIEdgeSizes& p)
{
    float w = r.width - (p.left + p.right);
    float h = r.height - (p.top + p.bottom);
    if (w < 0.0f) w = 0.0f;
    if (h < 0.0f) h = 0.0f;

    return Rect2D(
        r.x + p.left,
        r.y + p.top,
        w,
        h
    );
}

// -----------------------------------------------------------------------------
// UIHelpers_AddHLine
// -----------------------------------------------------------------------------
static inline void UIHelpers_AddHLine(UIDrawList& list,
    float x,
    float y,
    float w,
    const Vec4& color,
    float thickness = 1.0f,
    UIDrawLayer layer = UIDrawLayer::ContentFront,
    int zOrder = 0)
{
    list.AddLine(Vec2(x, y), Vec2(x + w, y), color, thickness, layer, zOrder);
}

// -----------------------------------------------------------------------------
// UIHelpers_AddVLine
// -----------------------------------------------------------------------------
static inline void UIHelpers_AddVLine(UIDrawList& list,
    float x,
    float y,
    float h,
    const Vec4& color,
    float thickness = 1.0f,
    UIDrawLayer layer = UIDrawLayer::ContentFront,
    int zOrder = 0)
{
    list.AddLine(Vec2(x, y), Vec2(x, y + h), color, thickness, layer, zOrder);
}

#endif // UI_DRAW_H
