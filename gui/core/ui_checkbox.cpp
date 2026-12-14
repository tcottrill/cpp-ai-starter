// SPDX-License-Identifier: MIT
#include "ui_checkbox.h"

#include "screen_theme.h"       // g_screenTheme.checkboxFrameSkin / checkboxCheckSkin
#include "ui_draw.h"
#include "ui_focus_group.h"
#include "ui_input.h"
#include "ui_theme.h"
#include "ui_widget_layout.h"   // shared label-measurement helper
#include "ui_widget_visual.h"   // UIElement_ResolveVisualState
#include "ui_widgets.h"         // UIEmit_StatefulRect shared chrome helper


// -----------------------------------------------------------------------------
// UICheckbox_Update
// Drives the UIElement, toggles the bound value on click, fires callbacks,
// and emits the theme-drawn visual (icon + label).
//
// Hit region: if cb.font is set, the rect is narrowed to
//   icon_width + gap + measured_label_width + hitPaddingRight
// before UIElement_Update runs, so the user can only hover/click within the
// visible-plus-small-buffer area. If font is null, the rect is used as-is.
// -----------------------------------------------------------------------------
void UICheckbox_Update(UICheckbox& cb,
	UIDrawList& drawList,
	const UIInputState& ui,
	const UITheme& theme)
{
	const float iconSize = cb.element.rect.height;
	const float gap = 8.0f;

	// Step 0: narrow element.rect to the snug hit region if font is set.
	// This must happen BEFORE UIElement_Update so hover/press hit-testing
	// uses the narrowed rect. The caller's original width is effectively
	// discarded -- UIElement.rect represents "where this widget is" and
	// after measuring, we know exactly where it is.
	if (cb.font)
	{
		const float labelW = UIWidget_MeasureLabelWidth(
			cb.font, cb.label, cb.labelScale);

		const float hitW = iconSize + gap + labelW + cb.hitPaddingRight;

		// Only shrink; never grow past what the caller gave us. If the
		// caller's layout rect is somehow narrower than hitW, respect it.
		if (hitW < cb.element.rect.width)
			cb.element.rect.width = hitW;
	}

	// Step 1: run the shared UIElement pipeline against the (possibly
	// narrowed) rect.
	UIElement_Update(cb.element, ui);

	const UIElement& e = cb.element;

	// Step 2: handle click by toggling the bound value, then fire callbacks.
	if (e.hoverEntered && cb.onHoverEnter) cb.onHoverEnter(cb);
	if (e.hoverExited  && cb.onHoverExit)  cb.onHoverExit(cb);

	if (e.clicked)
	{
		if (cb.value)
			*cb.value = !*cb.value;
		else
			cb.internalValue_ = !cb.internalValue_;

		if (cb.onChange)
			cb.onChange(cb);
	}

	// Keyboard toggle. When focused, ui_accept toggles the value the
	// same way a mouse click does. Same callback path.
	if (e.enabled && !ui.inputConsumed && e.focused && !e.clicked &&
		UIFocusGroup::WasAcceptPressed())
	{
		if (cb.value)
			*cb.value = !*cb.value;
		else
			cb.internalValue_ = !cb.internalValue_;

		if (cb.onChange)
			cb.onChange(cb);
	}

	// Step 3: emit the visual. Square icon on the left (sized to rect.height),
	// label to the right with an 8px gap. Colors from theme.button.colors.
	const UIVisualState vs = UIElement_ResolveVisualState(e);

	const bool checked = cb.GetChecked();

	const Rect2D iconRect(e.rect.x, e.rect.y, iconSize, iconSize);
	const Rect2D labelRect(
		e.rect.x + iconSize + gap,
		e.rect.y,
		e.rect.width - iconSize - gap,
		e.rect.height);

	// Icon chrome: try the skinned path first (g_screenTheme.checkboxFrameSkin).
	// Falls through to the shared color helper when the skin is disabled or
	// the atlas lookup fails, keeping the disabled-skin path byte-identical
	// to the previous behavior.
	const bool drewFrameSkin = UIChrome_TryDrawSkinned(
		drawList, iconRect, g_screenTheme.checkboxFrameSkin, vs,
		UIDrawLayer::ContentBack, 0);

	if (!drewFrameSkin)
	{
		UIEmit_StatefulRect(drawList, iconRect, vs,
			theme.button.colors,
			theme.button.borderThickness,
			UIDrawLayer::ContentBack,  0,
			UIDrawLayer::ContentFront, 0);
	}

	// Inner filled square when checked. 25% inset of the icon size.
	if (checked)
	{
		const float inset = iconSize * 0.25f;
		const Rect2D tickRect(
			iconRect.x + inset,
			iconRect.y + inset,
			iconRect.width - inset * 2.0f,
			iconRect.height - inset * 2.0f);

		// Tick chrome: try the skinned path first (checkboxCheckSkin). The
		// check itself does not track hover, so always pass Normal. Skin is
		// typically a single sprite but the helper handles 9-patch too.
		const bool drewCheckSkin = UIChrome_TryDrawSkinned(
			drawList, tickRect, g_screenTheme.checkboxCheckSkin,
			UIVisualState::Normal,
			UIDrawLayer::ContentFront, 1);

		if (!drewCheckSkin)
		{
			drawList.AddRect(tickRect,
				theme.button.colors.TextFor(vs),
				UIDrawLayer::ContentFront, 1);
		}
	}

	// Label on the right, if any.
	if (!cb.label.empty() && labelRect.width > 0.0f)
	{
		UITextStyle ts;
		ts.role = UITextRole::Body;
		ts.color = theme.button.colors.TextFor(vs);
		ts.align = UITextAlign::Left;
		ts.vAlign = UITextVAlign::Middle;
		ts.flags = UI_TEXT_CLIP;
		ts.scale = cb.labelScale;

		drawList.AddText(labelRect, cb.label, ts,
			UIDrawLayer::ContentFront, 0);
	}
}
