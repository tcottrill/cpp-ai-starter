// SPDX-License-Identifier: MIT
#include "ui_button.h"

#include <unordered_set>      // once-per-id set for the expandBounds collapse warning

#include "ui_draw.h"
#include "ui_input.h"
#include "ui_theme.h"
#include "ui_focus_group.h"
#include "ui_widgets.h"       // UIEmit_StatefulRect + UIChrome_TryDrawSkinned (shared chrome)
#include "ui_widget_visual.h" // UIElement_ResolveVisualState + UIWidget_ComputeActiveDrawRect
#include "screen_theme.h"     // g_screenTheme (fallback skin) + UIChromeSkin
#include "sys_log.h"          // LOG_WARN for the bounds-collapse misconfig hint


// -----------------------------------------------------------------------------
// UIButton_Update
// Drives the UIElement, fires callbacks, and emits the visual. The visual
// has TWO modes:
//
//   1. Skin mode -- when either the button's own skinOverride or the active
//      g_screenTheme.buttonSkin is enabled AND the atlas region resolves,
//      draw the button as a textured quad (UIDrawList::AddSpriteRect) with
//      a brightness multiplier picked by visual state. The label is still
//      drawn on top via AddText.
//
//   2. Theme-color mode -- the legacy path. AddRect (fill) + optional
//      AddBorder + AddText, all driven by UITheme.button.colors per state.
//      This is the fallback when no skin is active OR the atlas lookup
//      fails (e.g. the named atlas was never registered).
// -----------------------------------------------------------------------------
void UIButton_Update(UIButton& btn,
	UIDrawList& drawList,
	const UIInputState& ui,
	const UITheme& theme,
	float dt)
{
	// Step 1: run the shared UIElement pipeline. Threading the theme's
	// animation rates through means hoverT_/pressT_ advance at the speed
	// the theme specifies, not at UIElement's library defaults.
	UIElement_Update(btn.element, ui, dt,
		theme.animation.hoverFadeSpeed,
		theme.animation.selectionFadeSpeed);

	// Step 1b: keyboard activation. When focused and the active group's
	// ui_accept fires this frame, run the same onClick path the mouse
	// takes. Both paths are equivalent for buttons.
	if (btn.element.enabled && !ui.inputConsumed && btn.element.focused &&
		!btn.element.clicked && UIFocusGroup::WasAcceptPressed())
	{
		if (btn.onClick) btn.onClick(btn);
	}

	const UIElement& e = btn.element;

	// Step 2: fire callbacks for edge events.
	if (e.hoverEntered && btn.onHoverEnter) btn.onHoverEnter(btn);
	if (e.hoverExited  && btn.onHoverExit)  btn.onHoverExit(btn);
	if (e.pressStarted && btn.onMouseDown)  btn.onMouseDown(btn);
	if (e.pressReleased && btn.onMouseUp)   btn.onMouseUp(btn);
	if (e.clicked      && btn.onClick)      btn.onClick(btn);

	// Step 3: resolve canonical visual state. UIButton has no "Selected"
	// sub-state (the open/active distinction belongs to OptionButton),
	// so we pass selectedExtra=false implicitly via the no-arg overload.
	const UIVisualState vs = UIElement_ResolveVisualState(e);

	// Color/brightness selection uses colorVs. When the button is in
	// Expand mode the size change IS the feedback, so we pin
	// Hovered/Pressed back to Normal here -- but Disabled stays
	// Disabled so greyed-out buttons still read as disabled. The
	// real vs is still used below to decide whether to grow drawRect.
	UIVisualState colorVs = vs;
	if (btn.hoverStyle == UIWidgetHoverStyle::Expand &&
		UIWidget_ShouldExpandForState(colorVs))
	{
		colorVs = UIVisualState::Normal;
	}

	// textC is only sampled in the label-emit block below; defer the lookup
	// to keep skinned-but-labelless buttons (rare but valid) cheaper.

	// Step 3b: compute the draw rect. The element.rect is the hit-test
	// rect and never changes here -- if we grew it on hover, the cursor
	// would suddenly be inside a larger button and the state would not
	// be able to unstick cleanly on the edges. The shared helper does
	// the grow + optional clamp + degenerate-rect guard.
	//
	// In Expand mode the grow amount eases via e.hoverT_, the smoothed
	// 0..1 hover/focus indicator advanced by UIElement_Update. With a
	// non-zero dt the rect ramps up and down rather than popping; with
	// dt=0 (legacy caller) hoverT_ snaps and we still get the binary
	// pop the old behavior had.
	bool boundsCollapsed = false;
	const float activeAmount = (btn.hoverStyle == UIWidgetHoverStyle::Expand)
		? e.hoverT_
		: 0.0f;
	const Rect2D drawRect = UIWidget_ComputeActiveDrawRect(
		e.rect,
		btn.activeExpandPercent,
		activeAmount,
		btn.clampExpandToBounds,
		btn.expandBounds,
		&boundsCollapsed);

	// Misconfig hint: if the clamp produced a degenerate rect,
	// expandBounds is smaller than the button itself -- almost certainly
	// a caller mistake. Warn once per element id so a stuck misconfig
	// does not spam the log every frame.
	if (boundsCollapsed)
	{
		static std::unordered_set<int> s_warnedIds;
		if (s_warnedIds.insert(e.id).second)
		{
			LOG_WARN("UIButton id=%d name='%s': expandBounds (%.0fx%.0f) "
				"is smaller than the button -- expanded visual "
				"collapsed to zero. Check the caller's bounds rect.",
				e.id, e.name.c_str(),
				btn.expandBounds.width, btn.expandBounds.height);
		}
	}

	// Step 4: pick the active skin. Per-button override beats the global
	// theme. If neither is enabled we go straight to the color-drawn path.
	// The actual draw decision + atlas lookup + 9-slice dispatch lives in
	// UIChrome_TryDrawSkinned (ui_widgets.h) so every skinnable widget kind
	// (button, panel, slider track, etc.) goes through the same code path.
	const UIChromeSkin& skin =
		btn.skinOverride.enabled ? btn.skinOverride : g_screenTheme.buttonSkin;

	const bool drewSkin = UIChrome_TryDrawSkinned(
		drawList, drawRect, skin, colorVs,
		UIDrawLayer::Content, 0);

	if (!drewSkin)
	{
		// Chrome (fill + border) routes through the shared helper so this
		// path stays byte-for-byte aligned with UIEmitButton in ui_widgets.h.
		// Layers and z reflect struct-widget convention: fill on Content (in
		// front of panel backings), border on ContentFront z=1 (just behind
		// the label which uses z=2).
		UIEmit_StatefulRect(drawList, drawRect, colorVs,
			theme.button.colors,
			theme.button.borderThickness,
			UIDrawLayer::Content,      0,
			UIDrawLayer::ContentFront, 1);
	}

	// Step 5: label always renders on top, regardless of skin mode.
	// Use drawRect so the label re-centers inside the expanded visual.
	// textC is resolved lazily: skinned-no-label buttons skip the lookup.
	if (!btn.label.empty())
	{
		UITextStyle ts;
		ts.role = UITextRole::Body;
		ts.color = theme.button.colors.TextFor(colorVs);
		ts.align = UITextAlign::Center;
		ts.vAlign = UITextVAlign::Middle;
		ts.flags = UI_TEXT_CLIP;
		ts.scale = 1.0f;

		drawList.AddText(drawRect, btn.label, ts,
			UIDrawLayer::ContentFront, 2);
	}
}
