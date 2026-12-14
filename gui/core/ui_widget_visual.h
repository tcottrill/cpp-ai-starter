// SPDX-License-Identifier: MIT
#pragma once

#ifndef UI_WIDGET_VISUAL_H
#define UI_WIDGET_VISUAL_H

#include <cstdint>

#include "rect2d.h"
#include "ui_element.h"
#include "ui_theme.h"   // UIVisualState

// -----------------------------------------------------------------------------
// ui_widget_visual
//
// Shared visual-computation helpers used by multiple widgets:
//
//   * UIElement_ResolveVisualState  -- canonical state ladder
//   * UIWidgetHoverStyle            -- enum: how a widget signals hover/press
//   * UIWidget_ComputeActiveDrawRect-- center-expansion math for Expand mode,
//                                      with optional clamp-to-bounds
//
// The widgets keep their per-widget _Update functions; these helpers are the
// shared pieces that previously got copy-pasted across button, checkbox,
// option-button, etc.
//
// ASCII-only comments per project house style.
// -----------------------------------------------------------------------------


// -----------------------------------------------------------------------------
// UIElement_ResolveVisualState
//
// The single canonical priority ladder used by every interactive widget:
//
//     Disabled  > Pressed > Selected > Hovered (incl. focused) > Normal
//
// "Selected" is a widget-extra state most widgets do not have. It is wired
// to whatever the widget considers a sticky/active sub-state:
//
//     OptionButton  -- ob.open_           (popup is showing)
//     RadioOption   -- this is the chosen radio button
//     Tabs          -- this is the active tab
//
// Widgets that have no notion of Selected pass false (or the no-arg overload).
//
// The 4-bool primary form is callable from non-UIElement contexts too
// (the stateless ui_widgets.h emit helpers, future test fixtures, etc.).
// -----------------------------------------------------------------------------
inline UIVisualState UIElement_ResolveVisualState(
	bool enabled,
	bool pressed,
	bool selected,
	bool hoveredOrFocused)
{
	if (!enabled)         return UIVisualState::Disabled;
	if (pressed)          return UIVisualState::Pressed;
	if (selected)         return UIVisualState::Selected;
	if (hoveredOrFocused) return UIVisualState::Hovered;
	return UIVisualState::Normal;
}

inline UIVisualState UIElement_ResolveVisualState(const UIElement& e,
	bool selectedExtra = false)
{
	return UIElement_ResolveVisualState(
		e.enabled,
		e.pressed,
		selectedExtra,
		e.hovered || e.focused);
}


// -----------------------------------------------------------------------------
// UIWidgetHoverStyle
//
// How a widget signals Hovered / Pressed visual states. Mutually exclusive.
// Disabled is unaffected: a disabled widget still draws greyed-out regardless.
//
//   Brightness  -- legacy default. Skinned widgets swap to per-state
//                  brightness; theme-color widgets swap fill/border/text
//                  colors per state. No size change.
//
//   Expand      -- widget visual grows outward from rect center by
//                  activeExpandPercent while active. Colors/brightness
//                  pin to Normal so SIZE is the only positive-state cue.
//                  Disabled still greys.
//
// First lifted out of UIButton when it became clear other widgets (checkbox
// icon, option-button chevron, slider thumb, tab heads) would want the same
// feedback shape.
// -----------------------------------------------------------------------------
enum class UIWidgetHoverStyle : uint8_t
{
	Brightness = 0,
	Expand     = 1,
};


// -----------------------------------------------------------------------------
// UIWidget_ShouldExpandForState
//
// Convenience: returns true when the widget is in an "active" state that
// should drive the Expand size change. Hovered or Pressed qualify; Disabled
// / Normal / Selected do not.
// -----------------------------------------------------------------------------
inline bool UIWidget_ShouldExpandForState(UIVisualState vs)
{
	return vs == UIVisualState::Hovered
	    || vs == UIVisualState::Pressed;
}


// -----------------------------------------------------------------------------
// UIWidget_ComputeActiveDrawRect
//
// Center-expansion math shared by any widget that wants the "grow outward
// on hover/press" effect. Returns the expanded draw rect; the caller's hit-
// test rect is unaffected (cursor still tracks the original).
//
//   originalRect       -- the widget's authored rect (also the hit-test rect)
//   percent            -- fraction of width/height to grow by at full active
//                         (e.g. 0.10f for +10% on each axis)
//   activeAmount       -- 0..1 multiplier on percent. Use 1.0f for an
//                         instant pop, 0.0f for no grow at all, or the
//                         element's hoverT_ for an eased grow that ramps
//                         in/out as the widget gains/loses hover.
//   clampToBounds      -- when true AND bounds has positive size, intersect
//                         the grown rect with bounds (keeps the visual
//                         inside a container like a modal dialog)
//   bounds             -- optional container clamp; pass an empty rect to
//                         disable clamping
//   outBoundsCollapsed -- optional: set to true if clamping produced a
//                         zero-area rect (a sign the bounds were misconfigured
//                         smaller than the widget). Callers can log a warning
//                         based on this without re-deriving the math.
//
// percent * activeAmount <= 0 short-circuits to originalRect, so callers
// can pass the helper unconditionally and let it decide.
// -----------------------------------------------------------------------------
inline Rect2D UIWidget_ComputeActiveDrawRect(const Rect2D& originalRect,
	float percent,
	float activeAmount,
	bool clampToBounds = true,
	const Rect2D& bounds = Rect2D(0.0f, 0.0f, 0.0f, 0.0f),
	bool* outBoundsCollapsed = nullptr)
{
	if (outBoundsCollapsed) *outBoundsCollapsed = false;

	// Clamp activeAmount into [0,1] defensively. Negative inputs make no
	// sense; >1 would over-grow past the intended percent. Callers driving
	// it from hoverT_ are already in range but better to be safe.
	if (activeAmount < 0.0f) activeAmount = 0.0f;
	else if (activeAmount > 1.0f) activeAmount = 1.0f;

	const float effective = percent * activeAmount;
	if (effective <= 0.0f)
		return originalRect;

	const float dw = originalRect.width  * effective;
	const float dh = originalRect.height * effective;
	Rect2D grown(
		originalRect.x - dw * 0.5f,
		originalRect.y - dh * 0.5f,
		originalRect.width  + dw,
		originalRect.height + dh);

	if (clampToBounds && bounds.width > 0.0f && bounds.height > 0.0f)
	{
		const float bx0 = bounds.x;
		const float by0 = bounds.y;
		const float bx1 = bx0 + bounds.width;
		const float by1 = by0 + bounds.height;

		const float gx1 = grown.x + grown.width;
		const float gy1 = grown.y + grown.height;

		const float cx0 = (grown.x > bx0) ? grown.x : bx0;
		const float cy0 = (grown.y > by0) ? grown.y : by0;
		const float cx1 = (gx1 < bx1) ? gx1 : bx1;
		const float cy1 = (gy1 < by1) ? gy1 : by1;

		// Guard against an inverted result (bounds smaller than widget).
		const float cw = (cx1 > cx0) ? (cx1 - cx0) : 0.0f;
		const float ch = (cy1 > cy0) ? (cy1 - cy0) : 0.0f;

		if (cw <= 0.0f || ch <= 0.0f)
		{
			if (outBoundsCollapsed) *outBoundsCollapsed = true;
		}

		grown = Rect2D(cx0, cy0, cw, ch);
	}

	return grown;
}


#endif // UI_WIDGET_VISUAL_H
