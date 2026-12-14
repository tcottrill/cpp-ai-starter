// SPDX-License-Identifier: MIT
#include "ui_slider.h"

#include <cstdio>

#include "ui_draw.h"
#include "ui_focus_group.h"
#include "ui_input.h"
#include "ui_theme.h"
#include "ui_widgets.h"   // UIChrome_TryDrawSkinned + transitively screen_theme.h (g_screenTheme)


namespace
{
	// Picks a thumb fill with Capturing-falls-back-to-Pressed semantics.
	// Themes that define thumbColors.capturingFill (alpha > 0) get the new
	// drag visual; themes that don't (like MakeDefaultUITheme today) keep
	// pressedFill so dragging doesn't regress to invisible.
	inline Vec4 ThumbFillForState(const UIColorSet& c, UIVisualState vs)
	{
		if (vs == UIVisualState::Capturing && c.capturingFill.a > 0.0f)
			return c.capturingFill;
		if (vs == UIVisualState::Capturing) return c.pressedFill;
		return c.FillFor(vs);
	}
	inline Vec4 ThumbBorderForState(const UIColorSet& c, UIVisualState vs)
	{
		if (vs == UIVisualState::Capturing && c.capturingBorder.a > 0.0f)
			return c.capturingBorder;
		if (vs == UIVisualState::Capturing) return c.pressedBorder;
		return c.BorderFor(vs);
	}

	// Draws the track rect, then the thumb at the given normalized position.
	// Visual state picks the thumb's fill/border from the scrollbar theme
	// (sliders share that palette since conceptually they're the same thing).
	// vs is the slider's resolved state: Capturing while the user is actively
	// dragging the thumb, Hovered when the cursor is over the track, else
	// Normal.
	void EmitSliderVisual(
		UIDrawList& list,
		const Rect2D& trackRect,
		float normalized,
		UIVisualState vs,
		const UITheme& theme,
		const UISliderStyle& style)
	{
		if (normalized < 0.0f) normalized = 0.0f;
		if (normalized > 1.0f) normalized = 1.0f;

		// Track: vertically centered within trackRect, thinner than the row.
		// Inset by half-thumb on each side so the thumb's center can travel
		// edge-to-edge without the thumb extending past trackRect.
		const float halfThumb  = style.thumbWidth * 0.5f;
		const float trackLeft  = trackRect.x + halfThumb;
		const float trackRight = trackRect.x + trackRect.width - halfThumb;
		const float trackW     = trackRight - trackLeft;
		const float trackY     = trackRect.y + (trackRect.height - style.trackHeight) * 0.5f;

		const Rect2D trackInner(trackLeft, trackY, trackW, style.trackHeight);

		// Additional per-theme inset for the THUMB CENTER travel range only.
		// When a skin's track has prominent end caps (kenney's circular caps),
		// the thumb at min / max should sit centered on the cap, not at the
		// cap's outer edge. Track visual stays where it is; only the thumb's
		// effective travel range shrinks. Default 0 = legacy behavior.
		const float thumbCenterInset = g_screenTheme.sliderThumbCenterInset;
		const float thumbCxMin       = trackLeft  + thumbCenterInset;
		const float thumbCxMax       = trackRight - thumbCenterInset;
		const float thumbCxSpan      = (thumbCxMax > thumbCxMin) ? (thumbCxMax - thumbCxMin) : 0.0f;

		// Track chrome: try the skinned path first (g_screenTheme.sliderTrackSkin).
		// The track itself does not track hover/press -- only the thumb does --
		// so the skin is queried with UIVisualState::Normal. When the skin is
		// disabled (default) or the atlas lookup fails, fall through to the
		// existing color-driven AddRect + AddBorder so themes without a skin
		// render byte-identically to before.
		const bool drewTrackSkin = UIChrome_TryDrawSkinned(
			list,
			trackInner,
			g_screenTheme.sliderTrackSkin,
			UIVisualState::Normal,
			UIDrawLayer::ContentBack,
			0);

		if (!drewTrackSkin)
		{
			list.AddRect(trackInner,
				theme.scrollbar.trackColors.normalFill,
				UIDrawLayer::ContentBack, 0);

			if (theme.scrollbar.borderThickness > 0.0f)
			{
				list.AddBorder(trackInner,
					theme.scrollbar.trackColors.normalBorder,
					theme.scrollbar.borderThickness,
					UIDrawLayer::ContentFront, 0);
			}
		}

		// Thumb: fill + border picked from theme based on state. Capturing
		// (active drag) beats Hovered. Capturing colors fall back to Pressed
		// when the theme doesn't define them so the default theme keeps
		// looking right.
		const Vec4 thumbFill   = ThumbFillForState  (theme.scrollbar.thumbColors, vs);
		const Vec4 thumbBorder = ThumbBorderForState(theme.scrollbar.thumbColors, vs);

		const float thumbCx = thumbCxMin + thumbCxSpan * normalized;
		const float thumbX  = thumbCx - halfThumb;
		const float thumbY  = trackRect.y + (trackRect.height - style.thumbHeight) * 0.5f;

		const Rect2D thumb(thumbX, thumbY, style.thumbWidth, style.thumbHeight);

		// Thumb chrome: try the skinned path first (g_screenTheme.sliderThumbSkin).
		// The thumb DOES track hover/press/capturing, so pass the slider's
		// resolved vs through so per-state regions (and brightness) react to
		// drag. Fall back to the color path when the skin is disabled or the
		// atlas lookup fails, preserving the original layers and z-orders.
		const bool drewThumbSkin = UIChrome_TryDrawSkinned(
			list,
			thumb,
			g_screenTheme.sliderThumbSkin,
			vs,
			UIDrawLayer::ContentFront,
			1);

		if (!drewThumbSkin)
		{
			list.AddRect(thumb, thumbFill, UIDrawLayer::ContentFront, 1);

			if (theme.scrollbar.borderThickness > 0.0f)
			{
				list.AddBorder(thumb, thumbBorder,
					theme.scrollbar.borderThickness,
					UIDrawLayer::ContentFront, 2);
			}
		}
	}
}


// -----------------------------------------------------------------------------
// UISlider_Update
// -----------------------------------------------------------------------------
void UISlider_Update(UISlider& s,
	UIDrawList& drawList,
	const UIInputState& ui,
	const UITheme& theme)
{
	// Guard against inverted / degenerate range.
	if (s.maxValue <= s.minValue)
	{
		// Still draw something so callers see the widget; treat as 0 progress
		// and do no input.
		UIElement_Update(s.element, ui);   // keep auto-id etc. consistent
		return;
	}

	// Per-theme geometry overrides. Zero means "leave the widget's value
	// alone." Themes that ship authored slider art (e.g. kenney) bump
	// trackHeight + thumb dims to match the source pixel aspect so the
	// 9-sliced track does not get squashed into oblong slivers.
	if (g_screenTheme.sliderTrackHeight > 0.0f) s.style.trackHeight = g_screenTheme.sliderTrackHeight;
	if (g_screenTheme.sliderThumbWidth  > 0.0f) s.style.thumbWidth  = g_screenTheme.sliderThumbWidth;
	if (g_screenTheme.sliderThumbHeight > 0.0f) s.style.thumbHeight = g_screenTheme.sliderThumbHeight;

	// Row layout -- label on left, value on right, track in the middle.
	const Rect2D rowRect = s.element.rect;
	const float labelW = rowRect.width * s.style.labelFraction;
	const float valueW = rowRect.width * s.style.valueFraction;
	const float trackW = rowRect.width - labelW - valueW;

	const Rect2D labelRect(rowRect.x, rowRect.y, labelW, rowRect.height);
	const Rect2D trackRect(rowRect.x + labelW, rowRect.y, trackW, rowRect.height);
	const Rect2D valueRect(rowRect.x + labelW + trackW, rowRect.y,
		valueW, rowRect.height);

	// The track rect is what UIElement hit-tests against (the label and
	// value readout are NOT interactive -- clicking the label shouldn't
	// start a drag). Override element.rect to the track region before
	// running Update.
	s.element.rect = trackRect;

	// Now run the shared pipeline.
	UIElement_Update(s.element, ui);
	// Hit testing uses only the track, but caller geometry remains the row.
	// Otherwise standalone sliders shrink by the column fractions each frame.
	s.element.rect = rowRect;

	// Compute track math (shared with the mouse-to-value conversion and the
	// visual emit).
	//
	// thumbCenterInset is an optional per-theme inward inset applied to the
	// THUMB CENTER travel range. Default 0 = thumb center starts at
	// trackLeft (= trackRect.x + halfThumb), legacy behavior. Skinned themes
	// with end-cap art (e.g. kenney's circular caps) set this to the cap
	// radius so the thumb at min / max sits CENTERED on the cap rather than
	// at the cap's outer edge.
	const float range            = s.maxValue - s.minValue;
	const float halfThumb        = s.style.thumbWidth * 0.5f;
	const float thumbCenterInset = g_screenTheme.sliderThumbCenterInset;
	const float trackLeft        = trackRect.x + halfThumb + thumbCenterInset;
	const float trackSpan        = trackRect.width - s.style.thumbWidth - 2.0f * thumbCenterInset;

	auto mouseXToValue = [&](int mx) -> float
	{
		if (trackSpan <= 0.0f) return s.minValue;
		float t = ((float)mx - trackLeft) / trackSpan;
		if (t < 0.0f) t = 0.0f;
		if (t > 1.0f) t = 1.0f;
		return s.minValue + t * range;
	};

	// Drag: UIElement.pressed is true throughout the drag (press-inside then
	// drag anywhere, button still held). Update the value from current mouse
	// x every frame that we're pressed. This covers the press-on-track case
	// too: pressStarted fires the same frame, pressed is also true, so we
	// read the mouse x and the thumb snaps there on frame 1.
	const float oldValue = s.GetValue();
	float       newValue = oldValue;

	if (s.element.pressed)
	{
		newValue = mouseXToValue(ui.mouse.pos.x);
	}

	// Keyboard step. When focused, ui_left / ui_right adjust by 1/20 of
	// the range per press (edge-detected by the mapper -- no held-arrow
	// repeat in v1). The slider claims Left/Right via Claim_LeftRight
	// when added to a focus group so the group does not also cycle on
	// those keys.
	if (s.element.enabled && !ui.inputConsumed && s.element.focused)
	{
		const float step = range / 20.0f;
		if (UIFocusGroup::WasLeftPressed())  newValue -= step;
		if (UIFocusGroup::WasRightPressed()) newValue += step;
		if (newValue < s.minValue) newValue = s.minValue;
		if (newValue > s.maxValue) newValue = s.maxValue;
	}

	// Commit + fire onChange if value actually moved.
	if (newValue != oldValue)
	{
		s.SetValue(newValue);
		if (s.onChange)
			s.onChange(s);
	}
	else
	{
		// Still clamp/normalize stored value even without a drag so callers
		// that set *value out-of-range see sensible visuals.
		s.SetValue(oldValue);
	}

	// ---- Emit visuals ----

	// Label (left).
	if (s.style.labelFraction > 0.0f && !s.label.empty())
	{
		UITextStyle ls;
		ls.role = UITextRole::Body;
		ls.color = theme.bodyText;
		ls.align = UITextAlign::Left;
		ls.vAlign = UITextVAlign::Middle;
		ls.flags = UI_TEXT_CLIP;
		drawList.AddText(labelRect, s.label, ls,
			UIDrawLayer::ContentFront, 0);
	}

	// Track + thumb (middle).
	float normalized = 0.0f;
	if (range > 0.0f)
		normalized = (s.GetValue() - s.minValue) / range;

	// Pressed means the user has captured the slider and is actively
	// dragging the thumb (UIElement.pressed is "captured AND mouse-down").
	// That's Capturing semantically -- the slider has grabbed input until
	// release. Use Hovered for plain over-the-track (keyboard focus too).
	UIVisualState sliderVs = UIVisualState::Normal;
	if (s.element.pressed)                       sliderVs = UIVisualState::Capturing;
	else if (s.element.hovered || s.element.focused) sliderVs = UIVisualState::Hovered;

	EmitSliderVisual(drawList, trackRect, normalized,
		sliderVs, theme, s.style);

	// Value readout (right). Integer format if the range looks integer,
	// otherwise one decimal.
	if (s.style.valueFraction > 0.0f)
	{
		char buf[32];
		const float v = s.GetValue();
		if (s.minValue == (int)s.minValue && s.maxValue == (int)s.maxValue)
			std::snprintf(buf, sizeof(buf), "%d", (int)(v + 0.5f));
		else
			std::snprintf(buf, sizeof(buf), "%.1f", v);

		UITextStyle vs;
		vs.role = UITextRole::Value;
		vs.color = theme.bodyText;
		vs.align = UITextAlign::Right;
		vs.vAlign = UITextVAlign::Middle;
		vs.flags = UI_TEXT_CLIP;
		drawList.AddText(valueRect, buf, vs,
			UIDrawLayer::ContentFront, 0);
	}
}
