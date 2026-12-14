// SPDX-License-Identifier: MIT
#pragma once

#ifndef UI_BUTTON_H
#define UI_BUTTON_H

#include <functional>
#include <string>

#include "ui_element.h"
#include "screen_theme.h"        // UIChromeSkin (per-button override slot)
#include "ui_widget_visual.h"    // UIWidgetHoverStyle (shared with other widgets)

class UIDrawList;
struct UIInputState;
struct UITheme;


// -----------------------------------------------------------------------------
// UIButtonHoverStyle
//
// Backwards-compatible alias for UIWidgetHoverStyle. The hover-style enum
// graduated to ui_widget_visual.h once other widgets (checkbox icon, etc.)
// started wanting the same feedback shape. Existing UIButtonHoverStyle::*
// call sites keep working unchanged; new code should prefer UIWidgetHoverStyle
// directly so the shared origin is obvious.
// -----------------------------------------------------------------------------
using UIButtonHoverStyle = UIWidgetHoverStyle;


// -----------------------------------------------------------------------------
// UIButton
//
// Clickable button widget built on UIElement. Holds a label, theme styling,
// and five optional callbacks. Fires callbacks on the corresponding edge
// events detected by UIElement_Update.
//
// Callback signature:
//   void(const UIButton& self)
// Callbacks receive a const reference to the button so they can read its
// element.id, element.name, label, or any other field to identify which
// button fired. This is the "one handler across many buttons, switch on id"
// pattern that our earlier settings-menu callbacks used.
//
// Usage (typical):
//
//   static UIButton btnStart;
//   // once:
//   btnStart.element.rect = Rect2D(100, 200, 220, 34);
//   btnStart.element.name = "start";
//   btnStart.label = "Start Game";
//   btnStart.onClick = [](const UIButton& self){ StartGame(); };
//
//   // each frame:
//   UIButton_Update(btnStart, g_uiDrawList, g_uiInput, g_uiTheme);
//
// The visual is theme-drawn (Mode 1). Sprite-skinning (Mode 2) will come
// later when the draw list supports sprite commands.
// -----------------------------------------------------------------------------
struct UIButton
{
	// Shared base state: rect, id, name, enabled, hover, press, focus, etc.
	UIElement element;

	// Visible label drawn centered in the button rect.
	std::string label;

	// ---- Callbacks (all optional; any may be left as an empty std::function) ----

	using Callback = std::function<void(const UIButton&)>;

	Callback onHoverEnter;
	Callback onHoverExit;
	Callback onMouseDown;    // fires when a new press starts on this button
	Callback onMouseUp;      // fires when the press releases (anywhere)
	Callback onClick;        // fires on proper press-inside + release-inside

	// Optional per-button skin override. When .enabled is false the button
	// falls back to g_screenTheme.buttonSkin (and if THAT is also disabled,
	// the theme-color fill+border path). Lets one button on a screen wear
	// a unique skin while the rest follow the screen-wide theme.
	UIChromeSkin skinOverride;

	// Which hover/press feedback channel this button uses. Brightness is
	// the legacy default (color/brightness swap per state, no size change).
	// Expand uses size-only feedback and pins colors/brightness to the
	// Normal state. See UIButtonHoverStyle above for the full contract.
	UIButtonHoverStyle hoverStyle = UIButtonHoverStyle::Brightness;

	// Size of the expand effect when hoverStyle == Expand. Fraction of
	// width/height to grow outward from the rect's center while the
	// button is hovered, keyboard-focused, or pressed. Default 0.10f
	// = 10% larger when active. Ignored entirely when hoverStyle is
	// Brightness. The hit-test rect (element.rect) never changes, so
	// the mouse keeps tracking the original bounds even when the
	// visual is grown.
	float activeExpandPercent = 0.10f;

	// When true and expandBounds has positive width AND height, the
	// expanded draw rect is intersected with expandBounds so the visual
	// cannot bleed outside its container (typical use: a button inside a
	// modal dialog -- ConfirmDialog sets this to the dialog box rect).
	// When expandBounds is left empty (default), the clamp is a no-op
	// regardless of this flag, so screen-level buttons opt out simply by
	// not assigning bounds. Note: clamping breaks the "from center"
	// symmetry when the button is hard against a bound -- it will grow
	// only toward the open side, which is the intended trade for keeping
	// the visual inside its container.
	bool   clampExpandToBounds = true;
	Rect2D expandBounds        = Rect2D(0.0f, 0.0f, 0.0f, 0.0f);
};


// -----------------------------------------------------------------------------
// UIButton_Update
//
// Per-frame processing for a button:
//   1. Run UIElement_Update against the current rect + input.
//   2. Fire any relevant callbacks based on edge events.
//   3. Emit the button's visual into the draw list (theme-drawn background,
//      border, and centered label).
//
// Pass dt (seconds since last frame) so the hover/press transients can ease
// rather than pop. When dt is 0 (default for legacy callers that have not
// migrated yet) the visual snaps as before -- no animation, no regression.
//
// Call once per frame per button.
// -----------------------------------------------------------------------------
void UIButton_Update(UIButton& btn,
	UIDrawList& drawList,
	const UIInputState& ui,
	const UITheme& theme,
	float dt = 0.0f);


#endif // UI_BUTTON_H
