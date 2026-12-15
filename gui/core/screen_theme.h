// SPDX-License-Identifier: MIT
#pragma once
#ifndef SCREEN_THEME_H
#define SCREEN_THEME_H

#include <string>

#include "ui_theme.h"
#include "ui_draw.h"   // UIDrawRotation

// -----------------------------------------------------------------------------
// UIChromeSkin
//
// Optional bitmap-skin descriptor for any rectangular widget chrome (buttons,
// dialog/panel backgrounds, tooltips, slider tracks, tab heads, scrollbar
// thumbs, ...). When .enabled is false the consumer falls back to its own
// color-drawn path (UIEmit_StatefulRect, AddRect+AddBorder, etc). When true,
// UIChrome_TryDrawSkinned (ui_widgets.h) renders the chrome as a textured
// quad -- or a 9-slice -- sampling the named atlas region, with a per-state
// brightness multiplier.
//
// Lives in ScreenTheme so the whole screen inherits one look per widget kind
// by default. Individual widgets (e.g. UIButton::skinOverride) can override.
// The struct is widget-agnostic: the same fields drive a Stardew-style wood
// dialog frame as drive a Kenney button. Caller picks which ScreenTheme slot
// to read (buttonSkin / panelSkin / tooltipSkin / etc.).
//
// ASCII-only comments.
// -----------------------------------------------------------------------------
struct UIChromeSkin
{
    bool        enabled = false;

    std::string atlasName;             // sprite-atlas asset, registered in UIAtlasCache
    std::string regionName;            // entry within the atlas (e.g. "button_wood")

    // Optional per-state atlas regions. When non-empty AND the region
    // resolves through UIAtlas_FindRegion, UIButton_Update samples this
    // region instead of regionName for the matching state. Empty strings
    // (the default) keep the legacy behavior: one base region, state
    // differentiated only by brightness. Per-state regions are useful for
    // skins where hover/press art is genuinely different (e.g. a 3D-shaded
    // button with a separate "pressed/depressed" sprite, not just a darker
    // version of the same art). Brightness still applies on top, so these
    // two systems compose -- you can have a different region AND a
    // different brightness if you want both signals.
    std::string hoverRegionName;
    std::string pressedRegionName;

    // Selected is the sticky/active sub-state used by tabs (active tab),
    // radio buttons (this is the chosen option), and option-button popups
    // (the popup is open). Buttons that have no Selected concept just leave
    // this empty -- UIChrome_TryDrawSkinned only consults it when the
    // caller resolves vs == UIVisualState::Selected.
    std::string selectedRegionName;

    float       normalBrightness   = 1.00f;
    float       hoverBrightness    = 1.15f;
    float       pressedBrightness  = 0.80f;
    float       selectedBrightness = 1.00f;

    // 9-slice support. When isNinePatch is true, UIButton_Update routes
    // through UIDrawList::AddNinePatch instead of AddSpriteRect, preserving
    // authored corner pixels at any button size. Border values are in
    // ATLAS pixels.
    //
    // If border is left at all zeros, UIButton_Update falls back to the
    // border baked into the resolved UIAtlasRegion (populated from the
    // atlas JSON's per-frame "border":[L,T,R,B] field). Set border here
    // only when you want to override the atlas-authored value for a
    // specific theme.
    bool        isNinePatch = false;
    int         border[4]   = { 0, 0, 0, 0 };   // L, T, R, B

    // Optional corner scaling for nine-slice art. 0 (the default) draws the
    // border cells at their source pixel size, as always. Greater than 0 (up
    // to 4) draws the border cells (corners and edge thickness) at
    // border * s screen pixels, s = min(cornerScale, targetH / regionSourceH,
    // targetW / regionSourceW), so 1 means "native size, shrinking in
    // proportion when the widget is smaller than the art" and never above
    // cornerScale. The source UVs do not change. Only used when isNinePatch.
    float       cornerScale = 0.0f;

    // Tiling for nine-slice art (field "<slot>.tile"). false (the default) stretches
    // the centre and the edges, exactly as always. true repeats the centre art at its
    // drawn size (source pixels times the scale the border cells use: 1 when
    // cornerScale is 0) across the centre cell, starting at its top-left, cutting off
    // the last column and row; the edge cells repeat along their own axis. The
    // repeats are quads in the draw list (UIDrawList::AddNinePatch), not sampler wrap,
    // so art in an atlas works; a linearly filtered atlas bleeds neighbouring texels
    // into tile edges, so leave a 1 to 2 pixel border of repeated edge pixels around
    // tiling art in the atlas, or register the atlas with nearest filtering. Only used
    // when isNinePatch.
    bool        tile = false;

    // Distance (canvas px) from the rect edge to where content such as text
    // may start, for art whose visible frame (bevels, inner highlights)
    // reaches past the 9-slice border. 0 = slice border + 4 px.
    int         contentInset = 0;

    // Optional quarter-turn rotation applied to the sprite UV. Use when art
    // authored for one orientation needs to render in another (e.g. the
    // slide_hangle slider knob drawn rotated 90 CW as a vertical scrollbar
    // thumb). Only honored for single-sprite skins; 9-slice rotation is
    // not currently supported and the value is ignored when isNinePatch.
    UIDrawRotation rotation = UIDrawRotation::None;
};

// -----------------------------------------------------------------------------
// ScreenTheme
//
// Single source of truth for a screen's look. Scenes choose one via
// SetActiveScreenTheme(name); the active bundle is exposed as
// g_screenTheme, and its color half is mirrored into g_uiTheme so the
// existing widget code (UIButton_Update, settings menu, etc.) picks up
// the new colors with zero call-site changes.
// -----------------------------------------------------------------------------
struct ScreenTheme
{
    std::string  name = "default";
    UITheme      colors;

    // Per-widget-kind skin slots. Each is independent: a theme can skin
    // panels only, buttons only, both, or neither (in which case all chrome
    // routes through the color-drawn fallback exactly as it does today).
    //
    // Consumed by:
    //   buttonSkin           -- UIButton (ui_button.cpp)
    //   panelSkin            -- ConfirmDialog box; available to any modal /
    //                            scroll-box / message-box chrome.
    //   sliderTrackSkin      -- UISlider track rect
    //   sliderThumbSkin      -- UISlider thumb (single sprite, isNinePatch=false typical)
    //   checkboxFrameSkin    -- UICheckbox icon box
    //   checkboxCheckSkin    -- UICheckbox tick mark inside the box (sprite, no border)
    //   radioFrameSkin       -- UIRadio outer ring
    //   radioDotSkin         -- UIRadio inner dot (sprite, drawn only when selected)
    //   tabHeadSkin          -- UITabs tab head; pass UIVisualState::Selected
    //                            for the active tab to pick selectedRegionName
    //   tabPageSkin          -- UITabs page background under the active tab
    //   tooltipSkin          -- UITooltip frame
    //   textInputSkin        -- UITextInput frame
    //   optionButtonSkin     -- UIOptionButton row + popup background
    //   scrollbarTrackSkin   -- UIScrollbar track
    //   scrollbarThumbSkin   -- UIScrollbar thumb
    //
    // Adding a new skin slot is one line here plus one UIChrome_TryDrawSkinned
    // call inside the widget's _Update / Render. See the ui_widgets.h helper.
    UIChromeSkin buttonSkin;
    UIChromeSkin panelSkin;

    UIChromeSkin sliderTrackSkin;
    UIChromeSkin sliderThumbSkin;

    UIChromeSkin checkboxFrameSkin;
    UIChromeSkin checkboxCheckSkin;

    UIChromeSkin radioFrameSkin;
    UIChromeSkin radioDotSkin;

    UIChromeSkin tabHeadSkin;
    UIChromeSkin tabPageSkin;

    UIChromeSkin tooltipSkin;
    UIChromeSkin textInputSkin;
    UIChromeSkin optionButtonSkin;

    UIChromeSkin scrollbarTrackSkin;
    UIChromeSkin scrollbarThumbSkin;

    // Window art for the immediate-mode API (UIContext). All three are off in every
    // skin that does not set them, and an enabled slot whose art cannot be found draws
    // exactly what is drawn without it. An enabled slot draws its art INSTEAD of the
    // colour fill and border of that part; text, separators, resize grips, scrollbars
    // and content are unchanged. panelSkin is NOT used for these windows: it is for
    // retained panels (confirm dialogs, boxes, documents).
    //   windowSkin       -- the whole window frame and body of BeginWindow (both the
    //                       stateful and the flags-zero form) and of a modal popup.
    //                       The focused window (and a modal) uses selectedRegionName
    //                       when it is set, else the base region. contentInset, when
    //                       greater than 0, is added to the window's inner padding on
    //                       all four sides.
    //   windowTitleSkin  -- the title bar strip, drawn over the top panel.titleHeight
    //                       of a window that has a title bar (of a modal, over its
    //                       title row), on top of the body.
    //   popupSkin        -- popups that are not modal: menus, combo lists, context
    //                       popups. Tooltips are not included (tooltipSkin).
    UIChromeSkin windowSkin;
    UIChromeSkin windowTitleSkin;
    UIChromeSkin popupSkin;

    // -------------------------------------------------------------------------
    // Per-theme widget geometry overrides. Zero = use the widget's built-in
    // default (UISliderStyle, etc.). Useful when authored skin art expects
    // a different aspect than the widget's defaults -- e.g. Kenney sliders
    // ship 32 px tall and look squashed at UISliderStyle::trackHeight = 6.
    // Currently honored by UISlider_Update.
    // -------------------------------------------------------------------------
    float sliderTrackHeight = 0.0f;
    float sliderThumbWidth  = 0.0f;
    float sliderThumbHeight = 0.0f;

    // Additional inward inset for the slider thumb's CENTER travel range.
    // Use this when the track art has prominent end caps (e.g. kenney's
    // circular caps at 16 px radius) so the thumb at min / max sits
    // CENTERED ON the cap rather than at the cap's outer edge. The track
    // visual stays where it is; only the thumb's center-position math
    // shifts. 0 keeps the legacy "thumb center flush with row edge"
    // behavior and is the default for unskinned themes.
    float sliderThumbCenterInset = 0.0f;
};

// -----------------------------------------------------------------------------
// Factory functions
//
// Adding a new built-in preset is now a two-edit change:
//   1) declare + implement a Make<Name>ScreenTheme() factory (here + .cpp)
//   2) add one RegisterScreenTheme(name, &factory) line inside
//      RegisterAllScreenThemes() in screen_theme.cpp
//
// The old enum-style switch in MakeScreenThemeByName is gone; lookup goes
// through the registry populated by RegisterAllScreenThemes() at start-up.
// -----------------------------------------------------------------------------
ScreenTheme MakeDefaultScreenTheme();
ScreenTheme MakeWindowsLightScreenTheme();
ScreenTheme MakeWindowsDarkScreenTheme();
// Art-dependent presets are the host program's: it registers them with
// RegisterScreenTheme (below).


// -----------------------------------------------------------------------------
// Registry API
//
// ScreenThemeFactory is a plain function pointer to a ScreenTheme builder.
// A host program can register custom themes alongside the built-ins by
// calling RegisterScreenTheme(name, factory) BEFORE any SetActiveScreenTheme
// call that wants to resolve to that name.
//
// RegisterAllScreenThemes() registers every built-in preset and is the
// single canonical place a host's start-up should call. Idempotent -- calling
// twice just overwrites the same name->factory entries.
// -----------------------------------------------------------------------------
using ScreenThemeFactory = ScreenTheme (*)();

void RegisterScreenTheme(const std::string& name, ScreenThemeFactory factory);

// Registers a theme value (for example one built from a skin file) under
// theme.name, replacing any earlier entry of that name, factory or value.
// MakeScreenThemeByName(name) then returns a copy of it.
void RegisterScreenThemeValue(const ScreenTheme& theme);

// True when `name` is registered, as a factory or as a value.
bool ScreenTheme_IsRegistered(const std::string& name);

void RegisterAllScreenThemes();


// Look up a theme by name through the registry.
//   * Empty name  -> MakeDefaultScreenTheme() (no log; "no theme set" is fine)
//   * Unknown name -> MakeDefaultScreenTheme() + LOG_ERROR (typo / missing
//                     registration)
//   * Known name   -> registered factory's ScreenTheme
// Case-sensitive.
ScreenTheme MakeScreenThemeByName(const std::string& name);

// -----------------------------------------------------------------------------
// Active-theme global. Defined in screen_theme.cpp.
// -----------------------------------------------------------------------------
extern ScreenTheme g_screenTheme;

// Color half of the active theme; owned by the module (screen_theme.cpp).
extern UITheme g_uiTheme;

// Swap the active theme. Reassigns g_screenTheme AND mirrors the color half
// into g_uiTheme so existing widgets transparently pick up the new colors.
// Safe to call before any scene exists.
void SetActiveScreenTheme(const std::string& name);

#endif // SCREEN_THEME_H
