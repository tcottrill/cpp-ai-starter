// SPDX-License-Identifier: MIT
#pragma once

#ifndef UI_ELEMENT_H
#define UI_ELEMENT_H

#include <string>

#include "rect2d.h"

struct UIInputState;


// -----------------------------------------------------------------------------
// UIElement
//
// Shared base for interactive widgets. Holds identity, geometry, enabled state,
// and the per-frame transient + edge-detected state that every interactive
// widget needs (hover, press, capture, click, focus).
//
// Widgets embed a UIElement as a member and call UIElement_Update(...) on it
// each frame. The widget then reads the edge flags (hoverEntered, clicked,
// etc.) to decide what callbacks to fire and what visual state to emit.
//
// UIElement does NOT draw, does NOT lay out, and does NOT maintain a parent
// relationship. Those concerns belong to widget types and (eventually) panels.
//
// Design reference: UIElement_design_doc.md
// -----------------------------------------------------------------------------
struct UIElement
{
	// ---- Identity (caller-set; optional) ----

	// Auto-assigned on first Update if left at 0. Callers wanting a specific
	// id set it explicitly before the first Update call.
	int id = 0;

	// Optional human-readable name. Not enforced unique. Useful for logs and
	// future lookup systems. May be empty.
	std::string name;


	// ---- Geometry ----

	// Widget bounds in logical (FBO) coordinates. The widget owns/updates this
	// between frames; UIElement just hit-tests against it.
	Rect2D rect;


	// ---- Input gating (caller-set) ----

	// When false: no hover, no press, no events. Any in-flight capture is
	// cleared immediately on the next Update. Widgets draw themselves dimmed.
	bool enabled = true;

	// When true: clicked fires EVERY FRAME while captured AND hovered, not
	// just once per press+release. Default false -- standard desktop click.
	bool holdToRepeat = false;


	// ---- Transient state (read-only after Update) ----

	// Mouse is inside rect this frame AND enabled AND not consumed elsewhere.
	bool hovered = false;

	// This element is captured (owns the current press) AND mouse button is
	// still down. Stays true while the cursor drags off the rect (that's
	// what capture means).
	bool pressed = false;

	// Set externally by focus-routing code (not by UIElement_Update). Kept
	// here so widgets read focus through one consistent flag. See design doc
	// section 3.4.
	bool focused = false;


	// ---- Edge events (true for exactly one frame) ----

	// First frame hovered (hovered == true this frame, false last frame).
	bool hoverEntered = false;

	// First frame NOT hovered after being hovered.
	bool hoverExited = false;

	// First frame of a new press (mouse-down happened on this rect this
	// frame). Capture starts the same frame.
	bool pressStarted = false;

	// First frame after release (mouse-up happened while captured this frame,
	// regardless of whether cursor was still inside the rect).
	bool pressReleased = false;

	// Press-inside AND release-inside in one sequence. The conventional
	// desktop "click" event. Fires once per cycle unless holdToRepeat is
	// true (in which case it fires every frame while captured AND hovered).
	bool clicked = false;

	// Edge events on the focused flag (first frame focused / first frame not
	// focused after being focused).
	bool focusGained = false;
	bool focusLost = false;


	// ---- Internal persistent state (do not touch from widget code) ----

	// This element currently "owns" the press. Set on pressStarted, cleared
	// on pressReleased or when enabled goes false.
	bool captured_ = false;

	// Last frame's hovered/focused, for edge detection next frame.
	bool wasHovered_ = false;
	bool wasFocused_ = false;

	// Smoothed transient state for visual interpolation. UIElement_Update
	// nudges these toward their target each frame (1.0f when active,
	// 0.0f when not) at theme-configurable speeds. Emit code reads them
	// to lerp colors, sizes, brightness, etc. without binary popping.
	//
	//   hoverT_  -- 1.0 when hovered OR focused, 0.0 otherwise
	//   pressT_  -- 1.0 when pressed, 0.0 otherwise
	//
	// Both start at 0.0; first hover/press will ramp them up. Speeds are
	// the per-second rate at which t moves toward target. When the dt
	// passed to UIElement_Update is 0.0 (the default for callers that
	// have not been migrated to animated mode yet), the t-values snap
	// to their target so the legacy non-animated visual still works.
	float hoverT_ = 0.0f;
	float pressT_ = 0.0f;
};


// -----------------------------------------------------------------------------
// UIElement_Update
//
// Advance one frame. Widget calls this after setting element.rect and
// element.enabled appropriately. Updates:
//
//   - id (auto-assigns a unique value if still 0)
//   - hovered, pressed, captured_
//   - hoverEntered, hoverExited, pressStarted, pressReleased, clicked
//   - focusGained, focusLost (based on externally-set focused)
//   - wasHovered_, wasFocused_ (for next-frame edge detection)
//   - hoverT_, pressT_     (smoothed for visual interpolation)
//
// Does NOT set focused itself. That's the focus-routing system's job.
//
// dt is per-frame delta time in seconds; pass 0.0f for non-animated mode
// (hoverT_/pressT_ snap to target). hoverFadeSpeed / selectionFadeSpeed
// are per-second rates; defaults match MakeDefaultUITheme's animation
// values so call sites that just want the standard feel don't need to
// pull the theme.
// -----------------------------------------------------------------------------
void UIElement_Update(UIElement& e, const UIInputState& ui,
	float dt = 0.0f,
	float hoverFadeSpeed = 10.0f,
	float selectionFadeSpeed = 12.0f);


// -----------------------------------------------------------------------------
// UIElement_IsPointInside
//
// True if (x, y) in logical coordinates is inside e.rect. Does not consider
// enabled or input-consumed -- pure geometric test.
// -----------------------------------------------------------------------------
bool UIElement_IsPointInside(const UIElement& e, float x, float y);


#endif // UI_ELEMENT_H
