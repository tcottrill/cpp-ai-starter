// SPDX-License-Identifier: MIT
#pragma once

#ifndef UI_RADIO_H
#define UI_RADIO_H

#include <string>
#include <vector>

#include "ui_draw.h"
#include "ui_theme.h"
#include "ui_input.h"
#include "ui_widgets.h"
#include "winfont.h"   // for FontHandle + Font_MeasureTextWidth
#include "rect2d.h"

// -----------------------------------------------------------------------------
// UIRadioOrientation
// -----------------------------------------------------------------------------
enum class UIRadioOrientation
{
    Vertical = 0,
    Horizontal
};

// -----------------------------------------------------------------------------
// UIRadioStyle
// Layout knobs for a radio group.
//
// Hit rect width:
//   Each option's clickable area is auto-sized to fit: indicator + labelGap
//   + measured label width + hitPaddingRight. Pass a FontHandle to
//   UIRadioGroup to enable measurement; otherwise the full row width is
//   used as a fallback (which may make the hit rect extend far past the
//   label, especially in wide container rects).
// -----------------------------------------------------------------------------
struct UIRadioStyle
{
    float optionHeight = 28.0f;
    float optionGap    = 8.0f;
    float indicatorDiameter = 18.0f;
    float labelGap = 10.0f;
    float horizontalOptionWidth = 120.0f;

    // Padding added to the right of the measured label text when computing
    // the hit rect. Makes clicks just past the label forgiving without
    // extending the hit area into empty container space.
    float hitPaddingRight = 6.0f;

    // Text scale passed through to the font when measuring label widths.
    // Should match the scale your text renderer uses for Body-role text.
    float labelScale = 1.0f;
};

// -----------------------------------------------------------------------------
// UIEmitRadioIndicator
// Draws one radio indicator (the circle + optional filled dot) at the given
// center. Uses button theme colors.
// -----------------------------------------------------------------------------
static inline void UIEmitRadioIndicator(
    UIDrawList& list,
    const Vec2& center,
    float diameter,
    bool selected,
    const UIWidgetState& state,
    const UITheme& theme)
{
    const UIVisualState vs = UIElement_ResolveVisualState(
        /*enabled*/          true,
        /*pressed*/          state.pressed,
        /*selected*/         selected,
        /*hoveredOrFocused*/ state.hovered);

    const float radius = diameter * 0.5f;

    const Vec4 fill = theme.button.colors.FillFor(vs);
    if (fill.a > 0.0f)
        list.AddCircle(center, radius, fill, UIDrawLayer::ContentBack, 0);

    if (theme.button.borderThickness > 0.0f)
    {
        list.AddCircleBorder(
            center, radius,
            theme.button.colors.BorderFor(vs),
            theme.button.borderThickness,
            UIDrawLayer::ContentFront, 1);
    }

    if (selected)
    {
        const float dotRadius = radius * 0.5f;
        list.AddCircle(center, dotRadius,
            theme.button.colors.TextFor(vs),
            UIDrawLayer::ContentFront, 2);
    }
}

// -----------------------------------------------------------------------------
// UIEmitRadioOption
// Draws one option (indicator + label) within the provided option rect. The
// caller is responsible for laying out option rects.
// -----------------------------------------------------------------------------
static inline void UIEmitRadioOption(
    UIDrawList& list,
    const Rect2D& rect,
    const std::string& label,
    bool selected,
    const UIWidgetState& state,
    const UITheme& theme,
    const UIRadioStyle& style)
{
    const float cx = rect.x + style.indicatorDiameter * 0.5f;
    const float cy = rect.y + rect.height * 0.5f;

    UIEmitRadioIndicator(list,
        Vec2(cx, cy),
        style.indicatorDiameter,
        selected, state, theme);

    if (!label.empty())
    {
        const float labelX = rect.x + style.indicatorDiameter + style.labelGap;
        const float labelW = rect.width - style.indicatorDiameter - style.labelGap;

        if (labelW > 0.0f)
        {
            UIVisualState vs = UIVisualState::Normal;
            if (state.pressed)      vs = UIVisualState::Pressed;
            else if (selected)      vs = UIVisualState::Selected;
            else if (state.hovered) vs = UIVisualState::Hovered;

            UITextStyle ts;
            ts.role = selected ? UITextRole::Selected : UITextRole::Body;
            ts.color = theme.button.colors.TextFor(vs);
            ts.align = UITextAlign::Left;
            ts.vAlign = UITextVAlign::Middle;
            ts.flags = UI_TEXT_CLIP;
            ts.scale = style.labelScale;

            Rect2D labelRect(labelX, rect.y, labelW, rect.height);
            list.AddText(labelRect, label, ts, UIDrawLayer::ContentFront, 0);
        }
    }
}

// -----------------------------------------------------------------------------
// UIRadio_ComputeOptionWidth
// Returns the snug width a single option needs to fit indicator + label.
// Uses the supplied font to measure the label. If font is null, Font_*
// falls back to the default global font; if that also can't measure, we
// return 0 and the caller falls back to its container rect's width.
// -----------------------------------------------------------------------------
static inline float UIRadio_ComputeOptionWidth(
    const std::string& label,
    const UIRadioStyle& style,
    FontHandle font)
{
    float textW = 0.0f;
    if (!label.empty())
        textW = Font_MeasureTextWidthScaled(font, label.c_str(), style.labelScale);

    if (textW < 0.0f)
        textW = 0.0f;

    return style.indicatorDiameter + style.labelGap + textW + style.hitPaddingRight;
}

// -----------------------------------------------------------------------------
// (The old inline UIRadioGroup() function that lived here was removed when
// the new UIRadioGroup struct + UIRadioGroup_Update() widget landed in
// ui_radio_group.h, which takes over the name. The drawing helpers above
// (UIEmitRadioIndicator, UIEmitRadioOption, UIRadio_ComputeOptionWidth) and
// the UIRadioStyle / UIRadioOrientation types are still here because the
// new widget uses them.)
// -----------------------------------------------------------------------------

#endif // UI_RADIO_H
