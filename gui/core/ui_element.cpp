// SPDX-License-Identifier: MIT
#include "ui_element.h"
#include "ui_input.h"


// -----------------------------------------------------------------------------
// Auto-assigned id counter. Every new UIElement that leaves id == 0 through
// its first Update gets the next unused value. Starts at 1 because 0 is the
// "unassigned" sentinel.
// -----------------------------------------------------------------------------
namespace
{
	int g_nextAutoId = 1;

	// Frame-rate-independent easing: advance `current` toward `target` at
	// `speed` units per second across `dt` seconds. When dt is 0 (caller
	// has not threaded a real delta through) we snap to target so the
	// legacy non-animated visual still works exactly as before.
	inline float AdvanceTowardAtSpeed(float current, float target,
		float dt, float speed)
	{
		if (dt <= 0.0f || speed <= 0.0f)
			return target;

		const float step = speed * dt;
		const float delta = target - current;
		if (delta >  step) return current + step;
		if (delta < -step) return current - step;
		return target;
	}
}


// -----------------------------------------------------------------------------
// UIElement_IsPointInside
// Pure geometric test, matches UIPointInRect's left-inclusive / right-exclusive
// convention.
// -----------------------------------------------------------------------------
bool UIElement_IsPointInside(const UIElement& e, float x, float y)
{
	return x >= e.rect.x
	    && x <  e.rect.x + e.rect.width
	    && y >= e.rect.y
	    && y <  e.rect.y + e.rect.height;
}


// -----------------------------------------------------------------------------
// UIElement_Update
// -----------------------------------------------------------------------------
void UIElement_Update(UIElement& e, const UIInputState& ui,
	float dt,
	float hoverFadeSpeed,
	float selectionFadeSpeed)
{
	// Auto-assign id on first Update if unset.
	if (e.id == 0)
	{
		e.id = g_nextAutoId++;
	}

	// Clear all per-frame edge flags. They get recomputed below.
	e.hoverEntered = false;
	e.hoverExited = false;
	e.pressStarted = false;
	e.pressReleased = false;
	e.clicked = false;
	e.focusGained = false;
	e.focusLost = false;

	// ---- Disabled: short-circuit everything ----
	if (!e.enabled)
	{
		if (e.captured_)
		{
			// Release any in-flight capture; this ensures a widget that gets
			// disabled mid-press doesn't stay "stuck" as captured forever.
			e.captured_ = false;
		}
		const bool wasHovered = e.wasHovered_;
		e.hovered = false;
		e.pressed = false;
		// Emit a trailing hoverExited for cleanliness if we were previously
		// hovered last frame. No one expects hoverEntered / clicked on a
		// disabled widget.
		if (wasHovered)
			e.hoverExited = true;
		e.wasHovered_ = false;

		// Focus edge detection still runs (a disabled widget can still lose
		// focus, and callers setting focused externally might toggle it).
		if (e.focused && !e.wasFocused_)
			e.focusGained = true;
		else if (!e.focused && e.wasFocused_)
			e.focusLost = true;
		e.wasFocused_ = e.focused;

		// A disabled widget should fade out any in-flight hover/press
		// highlight rather than freezing it. selectionFadeSpeed reserved
		// for future use.
		(void)selectionFadeSpeed;
		e.hoverT_ = AdvanceTowardAtSpeed(e.hoverT_, 0.0f, dt, hoverFadeSpeed);
		e.pressT_ = AdvanceTowardAtSpeed(e.pressT_, 0.0f, dt, hoverFadeSpeed);
		return;
	}

	// ---- Hover test ----
	// Modal ownership cancels capture, including a press begun before the
	// modal opened. Releasing behind a dialog must never activate its owner.
	if (ui.inputConsumed)
		e.captured_ = false;
	const float mx = (float)ui.mouse.pos.x;
	const float my = (float)ui.mouse.pos.y;
	const bool pointInside = UIElement_IsPointInside(e, mx, my) &&
		ui.IsPointVisible(ui.mouse.pos.x, ui.mouse.pos.y);

	const bool inputUsable = !ui.inputConsumed;
	const bool hoverNow = pointInside && inputUsable;

	// Edge events for hover.
	if (hoverNow && !e.wasHovered_) e.hoverEntered = true;
	if (!hoverNow && e.wasHovered_) e.hoverExited = true;

	e.hovered = hoverNow;

	// ---- Press / capture / click ----
	const bool lbDown     = ui.IsLDown();
	const bool lbPressed  = ui.WasLPressed();
	const bool lbReleased = ui.WasLReleased();

	// Start capture: press edge while hovered over this interactive element.
	if (!e.captured_ && hoverNow && lbPressed && inputUsable)
	{
		e.captured_ = true;
		e.pressStarted = true;
	}

	// holdToRepeat: while captured AND hovered, fire clicked every frame that
	// the button is held down. This includes the first frame (pressStarted)
	// so repeat mode gets an immediate first fire.
	if (e.holdToRepeat && e.captured_ && hoverNow && lbDown)
	{
		e.clicked = true;
	}

	// Release: if we were captured and the button came up this frame,
	// detect release-inside (= real click) vs release-outside (= cancel).
	if (e.captured_ && lbReleased)
	{
		if (pointInside && !e.holdToRepeat)
		{
			// Standard single-shot click: press-inside + release-inside.
			// (In holdToRepeat mode, clicks already fired each frame; we
			// don't also fire a final click on release.)
			e.clicked = true;
		}
		e.pressReleased = true;
		e.captured_ = false;
	}

	// Also clear capture if the mouse button is no longer down but we never
	// saw the release edge this frame (e.g. a frame was dropped or input was
	// intercepted mid-release). Fail-safe.
	if (e.captured_ && !lbDown)
	{
		e.captured_ = false;
		// Do not fire clicked or pressReleased here; we don't know for sure
		// what happened. Better to under-fire than over-fire.
	}

	e.pressed = e.captured_ && lbDown;

	// ---- Focus edges ----
	if (e.focused && !e.wasFocused_) e.focusGained = true;
	else if (!e.focused && e.wasFocused_) e.focusLost = true;

	// ---- Smoothed t-values for visual interpolation ----
	// hoverT_ tracks hovered OR focused -- a focused button reads as the
	// same "highlighted" state. pressT_ tracks the press transient.
	// selectionFadeSpeed is reserved for future Selected interpolation
	// (option-button popup, tab strip, etc.); silenced for now.
	(void)selectionFadeSpeed;
	const float hoverTarget = (hoverNow || e.focused) ? 1.0f : 0.0f;
	const float pressTarget = e.pressed                  ? 1.0f : 0.0f;
	e.hoverT_ = AdvanceTowardAtSpeed(e.hoverT_, hoverTarget, dt, hoverFadeSpeed);
	e.pressT_ = AdvanceTowardAtSpeed(e.pressT_, pressTarget, dt, hoverFadeSpeed);

	// ---- Carry forward "last frame" state ----
	e.wasHovered_ = hoverNow;
	e.wasFocused_ = e.focused;
}
