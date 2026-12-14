// SPDX-License-Identifier: MIT
#pragma once

#ifndef UI_SCROLLBAR_H
#define UI_SCROLLBAR_H

#include "ui_draw.h"
#include "ui_input.h"
#include "ui_theme.h"
#include "ui_widgets.h"   // UIChrome_TryDrawSkinned
#include "screen_theme.h" // g_screenTheme (scrollbarTrackSkin / scrollbarThumbSkin)
#include "rect2d.h"

// -----------------------------------------------------------------------------
// ui_scrollbar.h
//
// Shared scrollbar logic used by every scrollable widget in the UI layer.
// Before this module existed, ScrollingMenuPanelView, ScrollTextBox, and the
// command text input each had their own copy of drag/wheel/page-click input
// handling and track/thumb drawing. They drifted: one had hit-slop, one had
// hover highlight, one had neither. This file is the single source of truth.
//
// Design:
//   - UIScrollbarState holds the per-instance state (scrollY + drag bookkeeping).
//     Callers embed one per scrollable widget.
//   - UIScrollbarLayout is built fresh each frame by the caller. It describes
//     the track geometry and the current content/view heights. Scrollbar code
//     is content-agnostic: it only needs to know how tall the content is.
//   - UIScrollbarStyle holds visual/ergonomic knobs (hit-slop, wheel step).
//   - UIScrollbar_HandleInput processes drag/track/wheel input, mutating
//     state.scrollY and state.isDragging.
//   - UIScrollbar_Emit draws the track and thumb, picking the thumb color
//     from theme.scrollbar based on hover/drag state.
//
// The widget decides content height. This module owns everything else about
// the scrollbar.
// -----------------------------------------------------------------------------


// -----------------------------------------------------------------------------
// UIScrollbarState
// Per-instance persistent state. Callers embed one and pass it to
// UIScrollbar_HandleInput each frame. scrollY is the only field callers
// typically read/write directly.
// -----------------------------------------------------------------------------
struct UIScrollbarState
{
	float scrollY = 0.0f;
	bool  isDragging = false;
	float dragStartMouseY = 0.0f;
	float dragStartScrollY = 0.0f;
};


// -----------------------------------------------------------------------------
// UIScrollbarLayout
// Per-frame description of scrollbar geometry and content size. Built by the
// host widget and passed into UIScrollbar_HandleInput / UIScrollbar_Emit.
//
//   trackRect      The visible track rect, in UI/client coordinates.
//   contentHeight  Total height of the scrollable content in pixels.
//   viewHeight     Height of the visible window the content scrolls through.
// -----------------------------------------------------------------------------
struct UIScrollbarLayout
{
	Rect2D trackRect;
	float  contentHeight = 0.0f;
	float  viewHeight = 0.0f;
};


// -----------------------------------------------------------------------------
// UIScrollbarStyle
// Visual and ergonomic options. Reasonable defaults: hit-slop of 4 pixels on
// every side, wheel step auto-scaled to the view size.
//
//   hitSlop     Pixels of invisible clickable area around track and thumb.
//               Only affects hit testing; the drawn rects are unchanged.
//   wheelStep   Pixels moved per wheel notch. 0 means auto (viewHeight / 4).
// -----------------------------------------------------------------------------
struct UIScrollbarStyle
{
	int   hitSlop = 4;
	float wheelStep = 0.0f;
};


// -----------------------------------------------------------------------------
// UIScrollbar_IsScrollable
// Returns true when contentHeight exceeds viewHeight (the scrollbar has work
// to do). Callers can skip drawing/input when this is false.
// -----------------------------------------------------------------------------
static inline bool UIScrollbar_IsScrollable(const UIScrollbarLayout& layout)
{
	return (layout.contentHeight > layout.viewHeight)
		&& (layout.viewHeight > 0.0f)
		&& (layout.trackRect.height > 0.0f);
}


// -----------------------------------------------------------------------------
// UIScrollbar_ApplyFixedTrackHeight
//
// If theme.scrollbar.fixedTrackHeight is set (>0) and shorter than the
// supplied trackRect.height, return a copy of layout with trackRect shrunk
// to that height and re-centered vertically within the original rect. This
// turns the scrollbar from a full-height gutter into a slider-shaped fixed-
// length control. Applied at the top of every public scrollbar entry point
// so input math, thumb positioning, and rendering all see the same shrunk
// trackRect.
//
// contentHeight / viewHeight are NOT modified -- the scroll-percent semantics
// of the thumb still come from the real content vs viewport ratio.
// -----------------------------------------------------------------------------
static inline UIScrollbarLayout UIScrollbar_ApplyFixedTrackHeight(
	const UIScrollbarLayout& layout,
	const UITheme& theme)
{
	const float fixedH = theme.scrollbar.fixedTrackHeight;
	if (fixedH <= 0.0f || fixedH >= layout.trackRect.height)
		return layout;

	UIScrollbarLayout out = layout;
	const float dy = (layout.trackRect.height - fixedH) * 0.5f;
	out.trackRect.y += dy;
	out.trackRect.height = fixedH;
	return out;
}


// -----------------------------------------------------------------------------
// UIScrollbar_MaxScroll
// Returns the largest valid scrollY. Always non-negative.
// -----------------------------------------------------------------------------
static inline float UIScrollbar_MaxScroll(const UIScrollbarLayout& layout)
{
	float m = layout.contentHeight - layout.viewHeight;
	return (m > 0.0f) ? m : 0.0f;
}


// -----------------------------------------------------------------------------
// UIScrollbar_ComputeThumbRect
// Computes the thumb rect within the track, given current scrollY.
// Returns a zero-size rect if the content does not overflow.
// -----------------------------------------------------------------------------
static inline Rect2D UIScrollbar_ComputeThumbRect(
	const UIScrollbarState& state,
	const UIScrollbarLayout& layout,
	const UITheme& theme)
{
	if (!UIScrollbar_IsScrollable(layout))
		return Rect2D();

	const float trackH = layout.trackRect.height;
	const float contentH = layout.contentHeight;
	const float viewH = layout.viewHeight;

	// If the thumb sprite skin is rotated 90 or 270 degrees, the authored
	// fixedThumbWidth / fixedThumbHeight describe the SOURCE orientation.
	// The actual destination rect needs the two values swapped so the
	// rotated art renders at its natural aspect (e.g. a 22w x 32h slider
	// knob rotated 90 CW for a vertical scrollbar becomes 32w x 22h).
	const UIDrawRotation rot = g_screenTheme.scrollbarThumbSkin.rotation;
	const bool rotated90 = (rot == UIDrawRotation::CW90 ||
	                        rot == UIDrawRotation::CW270);
	const float fixedW_eff = rotated90 ? theme.scrollbar.fixedThumbHeight
	                                   : theme.scrollbar.fixedThumbWidth;
	const float fixedH_eff = rotated90 ? theme.scrollbar.fixedThumbWidth
	                                   : theme.scrollbar.fixedThumbHeight;

	// Thumb height. Three modes (in order of precedence):
	//   1. fixedH_eff > 0   -- use that exact size, ignore content/viewport
	//      ratio entirely (kenney slider-knob look)
	//   2. proportional formula, floored at minThumbHeight and (if set)
	//      capped at maxThumbHeight
	// In every mode the result is finally clamped to trackH so the thumb
	// can never extend past the track ends.
	float thumbH;
	if (fixedH_eff > 0.0f)
	{
		thumbH = fixedH_eff;
	}
	else
	{
		thumbH = trackH * (viewH / contentH);
		if (thumbH < theme.scrollbar.minThumbHeight)
			thumbH = theme.scrollbar.minThumbHeight;
		if (theme.scrollbar.maxThumbHeight > 0.0f &&
			thumbH > theme.scrollbar.maxThumbHeight)
			thumbH = theme.scrollbar.maxThumbHeight;
	}
	if (thumbH > trackH)
		thumbH = trackH;

	const float maxScroll = UIScrollbar_MaxScroll(layout);

	// Per-theme top/bottom inset on the thumb's travel range. Clamps to
	// keep travel non-negative if a theme over-insets a short track.
	float inset = theme.scrollbar.thumbCenterInset;
	if (inset < 0.0f) inset = 0.0f;
	float travel = trackH - thumbH - 2.0f * inset;
	if (travel < 0.0f) { travel = 0.0f; inset = (trackH - thumbH) * 0.5f; }

	float t = 0.0f;
	if (maxScroll > 0.0f)
	{
		float s = state.scrollY;
		if (s < 0.0f) s = 0.0f;
		if (s > maxScroll) s = maxScroll;
		t = s / maxScroll;
	}

	const float thumbY = layout.trackRect.y + inset + travel * t;

	// Thumb width + horizontal placement. Two modes:
	//   1. fixedW_eff > 0 -- thumb is that exact width, centered horizontally
	//      in the gutter (sprite-skin look). Uses the rotation-aware swap
	//      computed above so the rotated knob fits the gutter cleanly.
	//   2. otherwise the thumb spans the gutter minus thumbInset on each
	//      side (legacy color-rect look).
	float thumbW;
	float thumbX;
	if (fixedW_eff > 0.0f)
	{
		thumbW = fixedW_eff;
		if (thumbW > layout.trackRect.width) thumbW = layout.trackRect.width;
		thumbX = layout.trackRect.x + (layout.trackRect.width - thumbW) * 0.5f;
	}
	else
	{
		thumbW = layout.trackRect.width - theme.scrollbar.thumbInset * 2.0f;
		thumbX = layout.trackRect.x + theme.scrollbar.thumbInset;
	}

	return Rect2D(thumbX, thumbY, thumbW, thumbH);
}


// -----------------------------------------------------------------------------
// UIScrollbar_InflatedUIRect (internal helper)
// Produces a UIRect inflated by slop pixels on every side, clamped non-negative.
// -----------------------------------------------------------------------------
static inline UIRect UIScrollbar_InflatedUIRect(const Rect2D& r, int slop)
{
	UIRect out{
		(int)r.x - slop,
		(int)r.y - slop,
		(int)r.width + slop * 2,
		(int)r.height + slop * 2
	};
	if (out.w < 0) out.w = 0;
	if (out.h < 0) out.h = 0;
	return out;
}


// -----------------------------------------------------------------------------
// UIScrollbar_ClampScrollY (internal helper)
// Clamps state.scrollY to [0, maxScroll].
// -----------------------------------------------------------------------------
static inline void UIScrollbar_ClampScrollY(
	UIScrollbarState& state,
	const UIScrollbarLayout& layout)
{
	const float maxScroll = UIScrollbar_MaxScroll(layout);
	if (state.scrollY < 0.0f) state.scrollY = 0.0f;
	if (state.scrollY > maxScroll) state.scrollY = maxScroll;
}


// -----------------------------------------------------------------------------
// UIScrollbar_HandleInput
// Processes drag, track page-click, and wheel. Priority:
//   1. If mid-drag, continue it. Wheel and track-click are suppressed.
//   2. Else, on LMB press over thumb: begin drag.
//   3. Else, on LMB press over track: page-jump toward the cursor.
//   4. Else, wheel over the optional body rect (or over the track) scrolls.
//
// Drag state is cleared if ui.inputConsumed becomes true (a modal stole input).
// This prevents a stuck thumb when a dialog opens mid-drag.
//
// Parameters:
//   optionalBodyRect  If non-null, wheel scrolling fires when mouse is over
//                     either this rect or the track. If null, wheel scrolling
//                     fires only when mouse is over the track.
//   outTookPress      If non-null, set to true when LMB press was consumed by
//                     the scrollbar (thumb drag start or track page-jump). The
//                     caller should skip whatever its press-handler would
//                     otherwise do. Typical use: prevent a text-input click
//                     from moving the caret when the user clicked the thumb.
// -----------------------------------------------------------------------------
static inline void UIScrollbar_HandleInput(
	UIScrollbarState& state,
	const UIInputState& ui,
	const UIScrollbarLayout& layout_in,
	const UIScrollbarStyle& style,
	const UITheme& theme,
	const Rect2D* optionalBodyRect,
	bool* outTookPress)
{
	if (outTookPress) *outTookPress = false;

	// Apply theme.scrollbar.fixedTrackHeight if set, so input math uses the
	// same shrunk trackRect that Emit will draw.
	const UIScrollbarLayout layout = UIScrollbar_ApplyFixedTrackHeight(layout_in, theme);

	// Modal or other owner claimed input: cancel any in-flight drag so it
	// does not linger once input returns.
	if (ui.inputConsumed)
	{
		state.isDragging = false;
		UIScrollbar_ClampScrollY(state, layout);
		return;
	}

	if (!UIScrollbar_IsScrollable(layout))
	{
		state.isDragging = false;
		UIScrollbar_ClampScrollY(state, layout);
		return;
	}

	const Rect2D thumbRect = UIScrollbar_ComputeThumbRect(state, layout, theme);
	const UIRect trackHit = UIScrollbar_InflatedUIRect(layout.trackRect, style.hitSlop);
	const UIRect thumbHit = UIScrollbar_InflatedUIRect(thumbRect, style.hitSlop);

	// ---------------------------------------------------------------------
	// 1. Continue an in-flight drag.
	// ---------------------------------------------------------------------
	if (state.isDragging)
	{
		if (!ui.IsLDown())
		{
			state.isDragging = false;
		}
		else
		{
			// Effective travel mirrors ComputeThumbRect: the same per-theme
			// thumbCenterInset shrinks the dragable range on both sides so
			// the cursor-to-scroll mapping covers the full content arc.
			float inset = theme.scrollbar.thumbCenterInset;
			if (inset < 0.0f) inset = 0.0f;
			const float travel = layout.trackRect.height - thumbRect.height
				- 2.0f * inset;
			const float maxScroll = UIScrollbar_MaxScroll(layout);
			if (travel > 0.0f && maxScroll > 0.0f)
			{
				const float mouseDy = (float)ui.mouse.pos.y - state.dragStartMouseY;
				state.scrollY = state.dragStartScrollY
					+ (mouseDy / travel) * maxScroll;
				UIScrollbar_ClampScrollY(state, layout);
			}
		}
		return;
	}

	// ---------------------------------------------------------------------
	// 2/3. Begin drag on thumb press, or page-jump on track press.
	// ---------------------------------------------------------------------
	if (ui.WasLPressed())
	{
		if (ui.IsMouseOver(thumbHit))
		{
			state.isDragging = true;
			state.dragStartMouseY = (float)ui.mouse.pos.y;
			state.dragStartScrollY = state.scrollY;
			if (outTookPress) *outTookPress = true;
			return;
		}
		else if (ui.IsMouseOver(trackHit))
		{
			const float pageSize = layout.viewHeight;
			const float mouseY = (float)ui.mouse.pos.y;
			const float thumbCenter = thumbRect.y + thumbRect.height * 0.5f;

			if (mouseY < thumbCenter)
				state.scrollY -= pageSize;
			else
				state.scrollY += pageSize;

			UIScrollbar_ClampScrollY(state, layout);
			if (outTookPress) *outTookPress = true;
			return;
		}
	}

	// ---------------------------------------------------------------------
	// 4. Wheel over body or track.
	// ---------------------------------------------------------------------
	if (ui.mouse.wheelDelta != 0)
	{
		bool overCapture = ui.IsMouseOver(trackHit);
		if (!overCapture && optionalBodyRect != nullptr)
		{
			UIRect bodyUI{
				(int)optionalBodyRect->x, (int)optionalBodyRect->y,
				(int)optionalBodyRect->width, (int)optionalBodyRect->height };
			overCapture = ui.IsMouseOver(bodyUI);
		}

		if (overCapture)
		{
			float step = style.wheelStep;
			if (step <= 0.0f)
				step = layout.viewHeight * 0.25f;
			if (step < 1.0f)
				step = 1.0f;

			if (ui.mouse.wheelDelta > 0)
				state.scrollY -= step;
			else
				state.scrollY += step;

			UIScrollbar_ClampScrollY(state, layout);
		}
	}
}


// -----------------------------------------------------------------------------
// UIScrollbar_Emit
// Draws the track and thumb. Thumb color reflects interaction state:
//   - dragging -> pressedFill/pressedBorder
//   - hover    -> hoveredFill/hoveredBorder
//   - else     -> normalFill/normalBorder
// Drag takes precedence over hover so the color does not flicker when the
// cursor strays off the thumb mid-drag.
//
// The track always draws in normal colors -- the track itself is not hovered,
// only the thumb is.
//
// If the content does not overflow, this function does nothing unless
// theme.scrollbar.showWhenNotNeeded is true (in which case the track is drawn
// without a thumb, as a visual placeholder).
// -----------------------------------------------------------------------------
static inline void UIScrollbar_Emit(
	UIDrawList& list,
	const UIScrollbarState& state,
	const UIScrollbarLayout& layout_in,
	const UIScrollbarStyle& style,
	const UITheme& theme,
	const UIInputState& ui,
	UIDrawLayer layer = UIDrawLayer::ContentFront,
	int zOrderBase = 0)
{
	(void)style; // only needed when debugDraw is added; currently unused here

	// Apply theme.scrollbar.fixedTrackHeight if set, so the drawn track and
	// the thumb math both use the same shrunk gutter that HandleInput sees.
	const UIScrollbarLayout layout = UIScrollbar_ApplyFixedTrackHeight(layout_in, theme);

	const bool scrollable = UIScrollbar_IsScrollable(layout);

	if (!scrollable && !theme.scrollbar.showWhenNotNeeded)
		return;

	if (layout.trackRect.width <= 0.0f || layout.trackRect.height <= 0.0f)
		return;

	// Track. Try the skinned path first; the track itself does not track
	// hover/press so it always renders in the Normal visual state. If the
	// skin is disabled or the atlas lookup fails, fall back to the
	// color-emit AddRect + AddBorder pair (byte-identical to pre-skin).
	const bool drewTrackSkin = UIChrome_TryDrawSkinned(
		list,
		layout.trackRect,
		g_screenTheme.scrollbarTrackSkin,
		UIVisualState::Normal,
		layer, zOrderBase + 0);

	if (!drewTrackSkin)
	{
		list.AddRect(
			layout.trackRect,
			theme.scrollbar.trackColors.normalFill,
			layer, zOrderBase + 0);

		if (theme.scrollbar.borderThickness > 0.0f)
		{
			list.AddBorder(
				layout.trackRect,
				theme.scrollbar.trackColors.normalBorder,
				theme.scrollbar.borderThickness,
				layer, zOrderBase + 1);
		}
	}

	if (!scrollable)
		return;

	const Rect2D thumbRect = UIScrollbar_ComputeThumbRect(state, layout, theme);
	if (thumbRect.width <= 0.0f || thumbRect.height <= 0.0f)
		return;

	// Pick thumb color. Drag beats hover. Also resolve the matching
	// UIVisualState so the skinned path can pick the same per-state region
	// the color path picks for fill/border.
	Vec4 thumbFill;
	Vec4 thumbBorder;
	UIVisualState thumbVs = UIVisualState::Normal;
	if (state.isDragging)
	{
		thumbFill = theme.scrollbar.thumbColors.pressedFill;
		thumbBorder = theme.scrollbar.thumbColors.pressedBorder;
		thumbVs = UIVisualState::Pressed;
	}
	else
	{
		// Hover is tested against the INFLATED thumb rect -- the same rect
		// the input handler uses to detect clicks/drags. If the two differed
		// (visible vs inflated), the thumb would not light up in the
		// outer-most 'slop' pixels of its grab zone, even though clicking
		// there works fine. That's a confusing experience; make the visual
		// match the clickable area.
		const UIRect thumbHitUI = UIScrollbar_InflatedUIRect(thumbRect, style.hitSlop);
		const bool hovered = ui.IsMouseOver(thumbHitUI);

		if (hovered)
		{
			thumbFill = theme.scrollbar.thumbColors.hoveredFill;
			thumbBorder = theme.scrollbar.thumbColors.hoveredBorder;
			thumbVs = UIVisualState::Hovered;
		}
		else
		{
			thumbFill = theme.scrollbar.thumbColors.normalFill;
			thumbBorder = theme.scrollbar.thumbColors.normalBorder;
			thumbVs = UIVisualState::Normal;
		}
	}

	// Try the skinned thumb first using the same visual state the color path
	// resolved above. Fall back to AddRect + AddBorder if the skin is
	// disabled or the atlas lookup fails (byte-identical to pre-skin).
	const bool drewThumbSkin = UIChrome_TryDrawSkinned(
		list,
		thumbRect,
		g_screenTheme.scrollbarThumbSkin,
		thumbVs,
		layer, zOrderBase + 2);

	if (!drewThumbSkin)
	{
		list.AddRect(thumbRect, thumbFill, layer, zOrderBase + 2);

		if (theme.scrollbar.borderThickness > 0.0f)
		{
			list.AddBorder(thumbRect, thumbBorder,
				theme.scrollbar.borderThickness,
				layer, zOrderBase + 3);
		}
	}
}

#endif // UI_SCROLLBAR_H
