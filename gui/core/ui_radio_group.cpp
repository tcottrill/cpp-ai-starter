// SPDX-License-Identifier: MIT
#include "ui_radio_group.h"

#include "ui_draw.h"
#include "ui_focus_group.h"
#include "ui_input.h"
#include "ui_theme.h"
#include "ui_widgets.h"        // UIWidgetState + UIChrome_TryDrawSkinned (shared chrome)
#include "ui_widget_visual.h"  // UIElement_ResolveVisualState
#include "screen_theme.h"      // g_screenTheme (radioFrameSkin / radioDotSkin)


namespace
{
	// Build a UIWidgetState from our UIElement for the legacy draw helpers
	// (UIEmitRadioOption) which still consume the stateless widget flavor.
	UIWidgetState ElementToWidgetState(const UIElement& e, bool selected)
	{
		UIWidgetState w;
		w.hovered = e.hovered;
		w.pressed = e.pressed;
		w.selected = selected;
		w.clicked = e.clicked;   // not used by emit but fill in for consistency
		return w;
	}

	// Bounding square for the indicator inside an option's visual rect. The
	// legacy color path (UIEmitRadioIndicator in ui_radio.h) inscribes a
	// circle of diameter style.indicatorDiameter into this same square, left-
	// aligned and vertically centered. The skinned chrome covers the square.
	Rect2D IndicatorRect(const Rect2D& visualRect, const UIRadioStyle& style)
	{
		const float d  = style.indicatorDiameter;
		const float cy = visualRect.y + visualRect.height * 0.5f;
		return Rect2D(visualRect.x, cy - d * 0.5f, d, d);
	}

	// Bounding square for the inner selection dot. Matches the legacy
	// path's dot radius (half the indicator radius), centered on the
	// indicator center.
	Rect2D DotRect(const Rect2D& indicatorRect)
	{
		const float dotSize = indicatorRect.width * 0.5f;
		const float inset   = (indicatorRect.width - dotSize) * 0.5f;
		return Rect2D(
			indicatorRect.x + inset,
			indicatorRect.y + inset,
			dotSize, dotSize);
	}

	// Replicates the label-emit block of UIEmitRadioOption (ui_radio.h) so
	// the skinned chrome path can still draw the option label after we have
	// suppressed the legacy emit. ASCII-only comments per house style.
	void EmitRadioLabelOnly(UIDrawList& list,
		const Rect2D& visualRect,
		const std::string& label,
		bool selected,
		const UIWidgetState& state,
		const UITheme& theme,
		const UIRadioStyle& style)
	{
		if (label.empty())
			return;

		const float labelX = visualRect.x + style.indicatorDiameter + style.labelGap;
		const float labelW = visualRect.width - style.indicatorDiameter - style.labelGap;
		if (labelW <= 0.0f)
			return;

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

		Rect2D labelRect(labelX, visualRect.y, labelW, visualRect.height);
		list.AddText(labelRect, label, ts, UIDrawLayer::ContentFront, 0);
	}
}


// -----------------------------------------------------------------------------
// UIRadioGroup_Update
// -----------------------------------------------------------------------------
void UIRadioGroup_Update(UIRadioGroup& group,
	UIDrawList& drawList,
	const UIInputState& ui,
	const UITheme& theme)
{
	const int count = (int)group.options.size();
	if (count <= 0)
		return;

	// Keep optionElements_ sized to match options. Resizing preserves prior
	// state (hover/press/capture for elements that kept their index).
	if ((int)group.optionElements_.size() != count)
		group.optionElements_.resize(count);

	// Clamp selection to a valid range (or -1 for none).
	int selected = group.GetSelectedIndex();
	if (selected < -1) selected = -1;
	if (selected >= count) selected = count - 1;
	group.SetSelectedIndex(selected);
	const int oldSelected = selected;

	const UIRadioStyle& style = group.style;
	const Rect2D& groupRect = group.element.rect;

	// Run the group's own element to keep its transient state consistent
	// (auto-id, etc.). Its rect is the bounding rect; we don't use its
	// hovered/pressed for anything because per-option elements are what
	// matter. Disable it so it never captures or fires callbacks.
	//
	// Actually: the group-level element being "always disabled" feels wrong
	// -- callers may want to check group.element.hovered to know if the
	// cursor is anywhere in the group. Keep enabled; just don't react to
	// its flags.
	UIElement_Update(group.element, ui);

	// ---- Per-option input + draw ----

	int newSelected = selected;

	// Keyboard navigation. The group as a whole is the focusable;
	// arrows in the orientation axis cycle the selected option. The
	// group claims one axis (matching its orientation) so when added
	// to a UIFocusGroup with the right claim flag, focus nav on the
	// OTHER axis still works to leave the group.
	if (group.element.enabled && !ui.inputConsumed && group.element.focused)
	{
		const bool isVertical = (group.orientation == UIRadioOrientation::Vertical);
		const bool prev = isVertical
			? UIFocusGroup::WasUpPressed()
			: UIFocusGroup::WasLeftPressed();
		const bool next = isVertical
			? UIFocusGroup::WasDownPressed()
			: UIFocusGroup::WasRightPressed();

		if (prev && newSelected > 0)            newSelected = newSelected - 1;
		else if (prev && newSelected <= 0)      newSelected = count - 1;   // wrap
		else if (next && newSelected < count-1) newSelected = newSelected + 1;
		else if (next)                          newSelected = 0;           // wrap
	}

	if (group.orientation == UIRadioOrientation::Vertical)
	{
		for (int i = 0; i < count; ++i)
		{
			// Full visual row (for indicator + label layout).
			Rect2D visualRect(
				groupRect.x,
				groupRect.y + (float)i * (style.optionHeight + style.optionGap),
				groupRect.width,
				style.optionHeight);

			// Snug hit rect: indicator + gap + label + padding.
			float hitW = UIRadio_ComputeOptionWidth(
				group.options[i], style, group.font);
			if (hitW <= 0.0f || hitW > groupRect.width)
				hitW = groupRect.width;

			UIElement& elem = group.optionElements_[i];
			elem.rect = Rect2D(visualRect.x, visualRect.y, hitW, visualRect.height);
			elem.name = group.options[i];

			UIElement_Update(elem, ui);

			if (elem.clicked && newSelected != i)
				newSelected = i;

			// Skinned-or-legacy emit. Try the radioFrameSkin over the
			// indicator square first, then the radioDotSkin over the inner
			// dot square when this option is the chosen one. If either skin
			// drew, we suppress the legacy UIEmitRadioOption (which would
			// otherwise draw the color circle/dot underneath) and emit the
			// label separately so it still renders. Skin slots default to
			// disabled, so this whole path collapses to the original
			// UIEmitRadioOption call byte-for-byte when no theme opts in.
			{
				const bool selectedNow = (newSelected == i);

				UIWidgetState ws = ElementToWidgetState(elem, selectedNow);
				if (group.element.focused && selectedNow)
					ws.hovered = true;

				// Resolve canonical visual state. Selected wins over Hovered
				// in the ladder, so the chosen option resolves to Selected
				// and UIChrome_TryDrawSkinned can pick selectedRegionName /
				// selectedBrightness for the frame.
				const UIVisualState vs =
					UIElement_ResolveVisualState(elem, selectedNow);

				const Rect2D indicatorRect = IndicatorRect(visualRect, style);

				const bool drewFrame = UIChrome_TryDrawSkinned(
					drawList, indicatorRect, g_screenTheme.radioFrameSkin, vs,
					UIDrawLayer::ContentBack, 0);

				bool drewDot = false;
				if (selectedNow)
				{
					const Rect2D dotRect = DotRect(indicatorRect);
					drewDot = UIChrome_TryDrawSkinned(
						drawList, dotRect, g_screenTheme.radioDotSkin,
						UIVisualState::Selected,
						UIDrawLayer::ContentFront, 2);
				}

				const bool drewSkinned = drewFrame || drewDot;

				if (!drewSkinned)
				{
					UIEmitRadioOption(drawList, visualRect, group.options[i],
						selectedNow, ws, theme, style);
				}
				else
				{
					// Skin took over the indicator chrome; the label still
					// needs to render so the option stays readable.
					EmitRadioLabelOnly(drawList, visualRect, group.options[i],
						selectedNow, ws, theme, style);
				}
			}
		}
	}
	else  // Horizontal
	{
		float x = groupRect.x;
		for (int i = 0; i < count; ++i)
		{
			float snugW = UIRadio_ComputeOptionWidth(
				group.options[i], style, group.font);
			float w = snugW;
			if (w < style.horizontalOptionWidth)
				w = style.horizontalOptionWidth;

			Rect2D visualRect(x, groupRect.y, w, style.optionHeight);

			// Hit stays snug even when visual is padded to a minimum.
			float hitW = snugW;
			if (hitW <= 0.0f || hitW > w)
				hitW = w;

			UIElement& elem = group.optionElements_[i];
			elem.rect = Rect2D(x, groupRect.y, hitW, style.optionHeight);
			elem.name = group.options[i];

			UIElement_Update(elem, ui);

			if (elem.clicked && newSelected != i)
				newSelected = i;

			// Skinned-or-legacy emit. Mirrors the vertical branch above:
			// try radioFrameSkin then (when selected) radioDotSkin over
			// the indicator + dot rects; fall through to UIEmitRadioOption
			// when both skin slots are disabled or fail to resolve.
			{
				const bool selectedNow = (newSelected == i);

				UIWidgetState ws = ElementToWidgetState(elem, selectedNow);
				if (group.element.focused && selectedNow)
					ws.hovered = true;

				const UIVisualState vs =
					UIElement_ResolveVisualState(elem, selectedNow);

				const Rect2D indicatorRect = IndicatorRect(visualRect, style);

				const bool drewFrame = UIChrome_TryDrawSkinned(
					drawList, indicatorRect, g_screenTheme.radioFrameSkin, vs,
					UIDrawLayer::ContentBack, 0);

				bool drewDot = false;
				if (selectedNow)
				{
					const Rect2D dotRect = DotRect(indicatorRect);
					drewDot = UIChrome_TryDrawSkinned(
						drawList, dotRect, g_screenTheme.radioDotSkin,
						UIVisualState::Selected,
						UIDrawLayer::ContentFront, 2);
				}

				const bool drewSkinned = drewFrame || drewDot;

				if (!drewSkinned)
				{
					UIEmitRadioOption(drawList, visualRect, group.options[i],
						selectedNow, ws, theme, style);
				}
				else
				{
					EmitRadioLabelOnly(drawList, visualRect, group.options[i],
						selectedNow, ws, theme, style);
				}
			}

			x += w + style.optionGap;
		}
	}

	// Commit selection + fire change callback if anything moved.
	if (newSelected != oldSelected)
	{
		group.SetSelectedIndex(newSelected);
		if (group.onChange)
			group.onChange(group);
	}
}
