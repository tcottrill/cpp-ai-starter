// SPDX-License-Identifier: MIT
#pragma once

#ifndef UI_THEME_H
#define UI_THEME_H

#include "rect2d.h"
#include "MathUtils.h"
#include "color_srgb.h"   // SRGB / SRGBHex helpers usable program-wide

using Vec4 = aae::math::vec4;

// -----------------------------------------------------------------------------
// UIEdgeSizes
// Simple per-edge spacing values for padding and margins.
// -----------------------------------------------------------------------------
struct UIEdgeSizes
{
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;

    UIEdgeSizes() = default;

    UIEdgeSizes(float all)
        : left(all), top(all), right(all), bottom(all)
    {
    }

    UIEdgeSizes(float l, float t, float r, float b)
        : left(l), top(t), right(r), bottom(b)
    {
    }
};

// -----------------------------------------------------------------------------
// UICornerRadii
// Rounded-corner radii placeholder for future renderer support.
// -----------------------------------------------------------------------------
struct UICornerRadii
{
    float topLeft = 0.0f;
    float topRight = 0.0f;
    float bottomRight = 0.0f;
    float bottomLeft = 0.0f;

    UICornerRadii() = default;

    UICornerRadii(float all)
        : topLeft(all), topRight(all), bottomRight(all), bottomLeft(all)
    {
    }

    UICornerRadii(float tl, float tr, float br, float bl)
        : topLeft(tl), topRight(tr), bottomRight(br), bottomLeft(bl)
    {
    }
};

// -----------------------------------------------------------------------------
// UITextRole
// Semantic text role used by the backend renderer to map to actual fonts/styles.
// -----------------------------------------------------------------------------
enum class UITextRole
{
    None = 0,
    Title,
    Header,
    Body,
    BodyStrong,
    Selected,
    Disabled,
    Value,
    ValueSelected,
    Footer,
    FooterButton,
    FooterButtonSelected,
    Status,
    Tooltip,
    Debug
};

// -----------------------------------------------------------------------------
// UIVisualState
// Generic visual state for widgets and panel sub-elements.
// -----------------------------------------------------------------------------
enum class UIVisualState
{
    Normal = 0,
    Hovered,
    Pressed,
    Selected,
    Disabled,
    Capturing
};

// -----------------------------------------------------------------------------
// UIColorSet
// Fill/border/text colors for a generic visual element across common states.
// -----------------------------------------------------------------------------
struct UIColorSet
{
    Vec4 normalFill     = Vec4(0.0f, 0.0f, 0.0f, 0.0f);
    Vec4 hoveredFill    = Vec4(0.0f, 0.0f, 0.0f, 0.0f);
    Vec4 pressedFill    = Vec4(0.0f, 0.0f, 0.0f, 0.0f);
    Vec4 selectedFill   = Vec4(0.0f, 0.0f, 0.0f, 0.0f);
    Vec4 disabledFill   = Vec4(0.0f, 0.0f, 0.0f, 0.0f);
    Vec4 capturingFill  = Vec4(0.0f, 0.0f, 0.0f, 0.0f);

    Vec4 normalBorder   = Vec4(0.0f, 0.0f, 0.0f, 0.0f);
    Vec4 hoveredBorder  = Vec4(0.0f, 0.0f, 0.0f, 0.0f);
    Vec4 pressedBorder  = Vec4(0.0f, 0.0f, 0.0f, 0.0f);
    Vec4 selectedBorder = Vec4(0.0f, 0.0f, 0.0f, 0.0f);
    Vec4 disabledBorder = Vec4(0.0f, 0.0f, 0.0f, 0.0f);
    Vec4 capturingBorder= Vec4(0.0f, 0.0f, 0.0f, 0.0f);

    Vec4 normalText     = Vec4(1.0f, 1.0f, 1.0f, 1.0f);
    Vec4 hoveredText    = Vec4(1.0f, 1.0f, 1.0f, 1.0f);
    Vec4 pressedText    = Vec4(1.0f, 1.0f, 1.0f, 1.0f);
    Vec4 selectedText   = Vec4(1.0f, 1.0f, 1.0f, 1.0f);
    Vec4 disabledText   = Vec4(1.0f, 1.0f, 1.0f, 0.45f);
    Vec4 capturingText  = Vec4(1.0f, 1.0f, 1.0f, 1.0f);

    Vec4 FillFor(UIVisualState state) const
    {
        switch (state)
        {
        default:
        case UIVisualState::Normal:    return normalFill;
        case UIVisualState::Hovered:   return hoveredFill;
        case UIVisualState::Pressed:   return pressedFill;
        case UIVisualState::Selected:  return selectedFill;
        case UIVisualState::Disabled:  return disabledFill;
        case UIVisualState::Capturing: return capturingFill;
        }
    }

    Vec4 BorderFor(UIVisualState state) const
    {
        switch (state)
        {
        default:
        case UIVisualState::Normal:    return normalBorder;
        case UIVisualState::Hovered:   return hoveredBorder;
        case UIVisualState::Pressed:   return pressedBorder;
        case UIVisualState::Selected:  return selectedBorder;
        case UIVisualState::Disabled:  return disabledBorder;
        case UIVisualState::Capturing: return capturingBorder;
        }
    }

    Vec4 TextFor(UIVisualState state) const
    {
        switch (state)
        {
        default:
        case UIVisualState::Normal:    return normalText;
        case UIVisualState::Hovered:   return hoveredText;
        case UIVisualState::Pressed:   return pressedText;
        case UIVisualState::Selected:  return selectedText;
        case UIVisualState::Disabled:  return disabledText;
        case UIVisualState::Capturing: return capturingText;
        }
    }
};

// -----------------------------------------------------------------------------
// UIPanelTheme
// Theme values for panel/window-like containers.
// -----------------------------------------------------------------------------
struct UIPanelTheme
{
    UIColorSet colors;

    float borderThickness = 1.0f;
    float titleBarBorderThickness = 1.0f;
    float separatorThickness = 1.0f;

    UIEdgeSizes outerPadding = UIEdgeSizes(16.0f);
    UIEdgeSizes innerPadding = UIEdgeSizes(12.0f);

    UICornerRadii cornerRadii = UICornerRadii(0.0f);

    float titleHeight = 42.0f;
    float footerHeight = 54.0f;
    float sectionHeaderExtraHeight = 4.0f;
};

// -----------------------------------------------------------------------------
// UIRowTheme
// Theme values for list/menu/settings rows.
// -----------------------------------------------------------------------------
struct UIRowTheme
{
    UIColorSet colors;

    float height = 28.0f;
    float gap = 6.0f;
    float labelFraction = 0.58f;
    float columnGap = 14.0f;

    float borderThickness = 0.0f;
    float highlightInset = 0.0f;
};

// -----------------------------------------------------------------------------
// UIButtonTheme
// Theme values for command buttons.
// -----------------------------------------------------------------------------
struct UIButtonTheme
{
    UIColorSet colors;

    float width = 120.0f;
    float height = 30.0f;
    float gap = 10.0f;
    float borderThickness = 1.0f;

    UIEdgeSizes padding = UIEdgeSizes(12.0f, 6.0f, 12.0f, 6.0f);
    UICornerRadii cornerRadii = UICornerRadii(0.0f);
};

// -----------------------------------------------------------------------------
// UIScrollbarTheme
// Theme values for scrollbars.
// -----------------------------------------------------------------------------
struct UIScrollbarTheme
{
    UIColorSet trackColors;
    UIColorSet thumbColors;

    float width = 10.0f;
    float minThumbHeight = 22.0f;
    // Maximum proportional thumb height. 0 = no cap (legacy behavior).
    // Used together with the proportional formula when you want the thumb
    // to still shrink as content grows, but never exceed a chosen ceiling.
    float maxThumbHeight = 0.0f;
    // Fixed thumb dimensions. When non-zero, the thumb is rendered at this
    // exact size regardless of content/viewport ratio (proportional formula
    // and min/max are bypassed). Use when the scrollbar is skinned with a
    // sprite that should always read at its authored aspect, like a slider
    // knob. Setting fixedThumbWidth centers the thumb in the gutter rather
    // than spanning gutter-width minus thumbInset.
    float fixedThumbWidth  = 0.0f;
    float fixedThumbHeight = 0.0f;
    // Fixed track length. When non-zero, the scrollbar's track is shrunk
    // to this height (centered vertically within whatever rect the host
    // widget passes in) before any input/render math runs. Turns the
    // scrollbar into a slider-shaped widget that does not span the full
    // height of its container. Trade-off: thumb position becomes a pure
    // scroll-percent indicator rather than mapping naturally to "where in
    // the content I am." 0 = legacy behavior (track fills container).
    float fixedTrackHeight = 0.0f;
    // Inset on the thumb's TOP and BOTTOM edge travel range. At min scroll
    // the thumb's top edge sits this many pixels below trackRect.y instead
    // of flush with it; at max scroll the thumb's bottom edge sits this
    // many pixels above trackRect.y + trackRect.height. Drag math respects
    // the shrunk travel range so the full scroll arc is reachable. Mirrors
    // the slider's sliderThumbCenterInset (used to land the thumb on top
    // of the round end caps instead of past them). 0 = legacy flush-to-edge.
    float thumbCenterInset = 0.0f;
    float borderThickness = 1.0f;
    float thumbInset = 1.0f;
    bool showWhenNotNeeded = false;
};

// -----------------------------------------------------------------------------
// UITooltipTheme
// Theme values for tooltips.
// -----------------------------------------------------------------------------
struct UITooltipTheme
{
    UIColorSet colors;

    float borderThickness = 1.0f;
    UIEdgeSizes padding = UIEdgeSizes(8.0f);
    float maxWidth = 260.0f;
};

// -----------------------------------------------------------------------------
// UIOverlayTheme
// Theme values for screen overlays such as modal dimming.
// -----------------------------------------------------------------------------
struct UIOverlayTheme
{
    Vec4 modalDimColor = Vec4(0.0f, 0.0f, 0.0f, 0.45f);

    // Backing for things that float over a screen (popups, combos, menus,
    // movable windows) so they read apart from the panel beneath. Alpha 0 =
    // derive from the panel fill (see UITheme_FloatingFill).
    Vec4 floatingFill = Vec4(0.0f, 0.0f, 0.0f, 0.0f);
};

// -----------------------------------------------------------------------------
// UIAnimationTheme
// Timing values for small UI animation hooks.
// -----------------------------------------------------------------------------
struct UIAnimationTheme
{
    float capturePulseSpeed = 4.0f;
    float hoverFadeSpeed = 10.0f;
    float selectionFadeSpeed = 12.0f;
};

// -----------------------------------------------------------------------------
// UILayoutTheme
// Common layout defaults that panels/widgets can reuse.
// -----------------------------------------------------------------------------
struct UILayoutTheme
{
    float panelGap = 8.0f;
    float itemGap = 8.0f;
    float contentGap = 8.0f;
    float indent = 16.0f;

    float minPanelWidth = 120.0f;
    float minPanelHeight = 80.0f;

    float minButtonWidth = 90.0f;
    float minButtonHeight = 26.0f;
};

// -----------------------------------------------------------------------------
// UITheme
// Full backend-neutral theme bundle for the UI system.
// -----------------------------------------------------------------------------
struct UITheme
{
    float textScale = 1.f;
	struct TextInput
	{
		Vec4 selectionFill = SRGBHex(0x2875B8, 0.70f);
	} textInput;
    UIPanelTheme panel;
    UIRowTheme row;
    UIButtonTheme button;
    UIScrollbarTheme scrollbar;
    UITooltipTheme tooltip;
    UIOverlayTheme overlay;
    UIAnimationTheme animation;
    UILayoutTheme layout;

    Vec4 titleBarFill        = Vec4(0.08f, 0.10f, 0.14f, 0.95f);
    Vec4 titleText           = Vec4(1.0f, 1.0f, 1.0f, 1.0f);
    Vec4 bodyText            = Vec4(0.92f, 0.94f, 0.98f, 1.0f);
    Vec4 valueText           = Vec4(0.95f, 0.95f, 0.95f, 1.0f);
    Vec4 sectionHeaderText   = Vec4(0.72f, 0.82f, 1.0f, 1.0f);
    Vec4 footerText          = Vec4(0.85f, 0.88f, 0.94f, 1.0f);
    Vec4 statusText          = Vec4(0.72f, 0.92f, 0.72f, 1.0f);
    Vec4 disabledText        = Vec4(1.0f, 1.0f, 1.0f, 0.45f);
    Vec4 separatorColor      = Vec4(1.0f, 1.0f, 1.0f, 0.10f);
};

// -----------------------------------------------------------------------------
// UITheme_FloatingFill
// overlay.floatingFill when set; otherwise the panel fill darkened and made
// opaque, so floating panels stand apart from (and hide) what is beneath.
// -----------------------------------------------------------------------------
static inline Vec4 UITheme_FloatingFill(const UITheme& theme)
{
    if (theme.overlay.floatingFill.w > 0.0f)
        return theme.overlay.floatingFill;
    const Vec4& panel = theme.panel.colors.normalFill;
    const float shade = 0.78f;
    return Vec4(panel.x * shade, panel.y * shade, panel.z * shade, 1.0f);
}

// -----------------------------------------------------------------------------
// MakeDefaultUITheme
// Returns a sensible default theme for dark in-game menus.
// -----------------------------------------------------------------------------
static inline UITheme MakeDefaultUITheme()
{
    UITheme t;

    t.panel.colors.hoveredBorder = Vec4(0.75f, 0.88f, 1.0f, 1.0f);   // bright cyan-white
    t.panel.colors.pressedBorder = Vec4(0.85f, 0.95f, 1.0f, 1.0f);

    t.panel.colors.normalFill      = Vec4(0.06f, 0.07f, 0.10f, 0.94f);
    t.panel.colors.normalBorder    = Vec4(0.42f, 0.50f, 0.64f, 0.95f);
    t.panel.colors.normalText      = Vec4(0.95f, 0.96f, 0.99f, 1.0f);
    t.panel.borderThickness        = 1.0f;
    t.panel.titleBarBorderThickness= 1.0f;
    t.panel.separatorThickness     = 1.0f;
    t.panel.outerPadding           = UIEdgeSizes(16.0f);
    t.panel.innerPadding           = UIEdgeSizes(12.0f);
    t.panel.titleHeight            = 42.0f;
    t.panel.footerHeight           = 54.0f;
    t.panel.sectionHeaderExtraHeight = 4.0f;

    t.row.colors.normalFill        = Vec4(0.00f, 0.00f, 0.00f, 0.00f);
    t.row.colors.hoveredFill       = Vec4(0.20f, 0.26f, 0.36f, 0.28f);
    t.row.colors.pressedFill       = Vec4(0.28f, 0.34f, 0.46f, 0.42f);
    t.row.colors.selectedFill      = Vec4(0.22f, 0.32f, 0.50f, 0.44f);
    t.row.colors.disabledFill      = Vec4(0.00f, 0.00f, 0.00f, 0.00f);
    t.row.colors.capturingFill     = Vec4(0.45f, 0.28f, 0.08f, 0.48f);

    t.row.colors.normalBorder      = Vec4(0.00f, 0.00f, 0.00f, 0.00f);
    t.row.colors.hoveredBorder     = Vec4(0.50f, 0.65f, 0.95f, 0.25f);
    t.row.colors.pressedBorder     = Vec4(0.60f, 0.72f, 1.00f, 0.35f);
    t.row.colors.selectedBorder    = Vec4(0.62f, 0.78f, 1.00f, 0.55f);
    t.row.colors.disabledBorder    = Vec4(0.00f, 0.00f, 0.00f, 0.00f);
    t.row.colors.capturingBorder   = Vec4(1.00f, 0.74f, 0.34f, 0.78f);

    t.row.colors.normalText        = Vec4(0.92f, 0.94f, 0.98f, 1.0f);
    t.row.colors.hoveredText       = Vec4(0.96f, 0.98f, 1.0f, 1.0f);
    t.row.colors.pressedText       = Vec4(1.0f, 1.0f, 1.0f, 1.0f);
    t.row.colors.selectedText      = Vec4(1.0f, 1.0f, 1.0f, 1.0f);
    t.row.colors.disabledText      = Vec4(1.0f, 1.0f, 1.0f, 0.45f);
    t.row.colors.capturingText     = Vec4(1.0f, 0.96f, 0.84f, 1.0f);

    t.row.height                   = 28.0f;
    t.row.gap                      = 6.0f;
    t.row.labelFraction            = 0.58f;
    t.row.columnGap                = 14.0f;
    t.row.borderThickness          = 0.0f;
    t.row.highlightInset           = 1.0f;

    t.button.colors.normalFill     = Vec4(0.16f, 0.19f, 0.26f, 0.96f);
    t.button.colors.hoveredFill    = Vec4(0.24f, 0.30f, 0.42f, 0.98f);
    t.button.colors.pressedFill    = Vec4(0.32f, 0.40f, 0.54f, 0.98f);
    t.button.colors.selectedFill   = Vec4(0.25f, 0.34f, 0.50f, 0.98f);
    t.button.colors.disabledFill   = Vec4(0.12f, 0.12f, 0.12f, 0.60f);
    t.button.colors.capturingFill  = Vec4(0.42f, 0.28f, 0.10f, 0.98f);

    t.button.colors.normalBorder   = Vec4(0.48f, 0.58f, 0.74f, 0.92f);
    t.button.colors.hoveredBorder  = Vec4(0.62f, 0.76f, 0.98f, 1.0f);
    t.button.colors.pressedBorder  = Vec4(0.76f, 0.86f, 1.0f, 1.0f);
    t.button.colors.selectedBorder = Vec4(0.62f, 0.76f, 0.98f, 1.0f);
    t.button.colors.disabledBorder = Vec4(0.35f, 0.35f, 0.35f, 0.55f);
    t.button.colors.capturingBorder= Vec4(1.0f, 0.78f, 0.38f, 1.0f);

    t.button.colors.normalText     = Vec4(0.95f, 0.97f, 1.0f, 1.0f);
    t.button.colors.hoveredText    = Vec4(1.0f, 1.0f, 1.0f, 1.0f);
    t.button.colors.pressedText    = Vec4(1.0f, 1.0f, 1.0f, 1.0f);
    t.button.colors.selectedText   = Vec4(1.0f, 1.0f, 1.0f, 1.0f);
    t.button.colors.disabledText   = Vec4(1.0f, 1.0f, 1.0f, 0.45f);
    t.button.colors.capturingText  = Vec4(1.0f, 0.98f, 0.90f, 1.0f);

    t.button.width                 = 120.0f;
    t.button.height                = 30.0f;
    t.button.gap                   = 10.0f;
    t.button.borderThickness       = 1.0f;
    t.button.padding               = UIEdgeSizes(12.0f, 6.0f, 12.0f, 6.0f);

    t.scrollbar.trackColors.normalFill   = Vec4(1.0f, 1.0f, 1.0f, 0.07f);
    t.scrollbar.trackColors.normalBorder = Vec4(1.0f, 1.0f, 1.0f, 0.16f);

    t.scrollbar.thumbColors.normalFill   = Vec4(0.48f, 0.58f, 0.74f, 0.55f);
    t.scrollbar.thumbColors.hoveredFill  = Vec4(0.60f, 0.74f, 0.96f, 0.82f);
    t.scrollbar.thumbColors.pressedFill  = Vec4(0.72f, 0.84f, 1.0f, 0.92f);
    t.scrollbar.thumbColors.normalBorder = Vec4(0.78f, 0.86f, 1.0f, 0.30f);
    t.scrollbar.thumbColors.hoveredBorder= Vec4(0.90f, 0.94f, 1.0f, 0.60f);
    t.scrollbar.thumbColors.pressedBorder= Vec4(1.0f, 1.0f, 1.0f, 0.72f);

    t.scrollbar.width              = 10.0f;
    t.scrollbar.minThumbHeight     = 22.0f;
    t.scrollbar.borderThickness    = 1.0f;
    t.scrollbar.thumbInset         = 1.0f;
    t.scrollbar.showWhenNotNeeded  = false;

    t.tooltip.colors.normalFill    = Vec4(0.08f, 0.09f, 0.12f, 0.96f);
    t.tooltip.colors.normalBorder  = Vec4(0.60f, 0.68f, 0.82f, 0.90f);
    t.tooltip.colors.normalText    = Vec4(0.98f, 0.98f, 1.0f, 1.0f);
    t.tooltip.borderThickness      = 1.0f;
    t.tooltip.padding              = UIEdgeSizes(8.0f);
    t.tooltip.maxWidth             = 260.0f;

    t.overlay.modalDimColor        = Vec4(0.0f, 0.0f, 0.0f, 0.45f);

    t.animation.capturePulseSpeed  = 4.0f;
    t.animation.hoverFadeSpeed     = 10.0f;
    t.animation.selectionFadeSpeed = 12.0f;

    t.layout.panelGap              = 8.0f;
    t.layout.itemGap               = 8.0f;
    t.layout.contentGap            = 8.0f;
    t.layout.indent                = 16.0f;
    t.layout.minPanelWidth         = 120.0f;
    t.layout.minPanelHeight        = 80.0f;
    t.layout.minButtonWidth        = 90.0f;
    t.layout.minButtonHeight       = 26.0f;

    t.titleBarFill                 = Vec4(0.08f, 0.10f, 0.14f, 0.95f);
    t.titleText                    = Vec4(1.0f, 1.0f, 1.0f, 1.0f);
    t.bodyText                     = Vec4(0.92f, 0.94f, 0.98f, 1.0f);
    t.valueText                    = Vec4(0.95f, 0.95f, 0.95f, 1.0f);
    t.sectionHeaderText            = Vec4(0.72f, 0.82f, 1.0f, 1.0f);
    t.footerText                   = Vec4(0.85f, 0.88f, 0.94f, 1.0f);
    t.statusText                   = Vec4(0.72f, 0.92f, 0.72f, 1.0f);
    t.disabledText                 = Vec4(1.0f, 1.0f, 1.0f, 0.45f);
    t.separatorColor               = Vec4(1.0f, 1.0f, 1.0f, 0.10f);

    return t;
}

#endif // UI_THEME_H
