// SPDX-License-Identifier: MIT
#include "ui_option_button.h"

#include "ui_draw.h"
#include "ui_focus_group.h"
#include "ui_input.h"
#include "ui_theme.h"
#include "ui_widget_layout.h"   // shared label-measurement helpers
#include "ui_widget_visual.h"   // UIElement_ResolveVisualState (with Selected extra)
#include "ui_widgets.h"         // UIEmit_StatefulRect + UIChrome_TryDrawSkinned (shared chrome)
#include "screen_theme.h"       // g_screenTheme (optionButtonSkin)


namespace
{
	// -------------------------------------------------------------------------
	// ComputeButtonWidth
	// Button's natural width: widest label + side paddings + chevron column,
	// with a small extra margin so text doesn't kiss the chevron. If the
	// widget has no font (can't measure), we fall back to the caller's rect
	// width. Otherwise we use the natural width regardless of what the
	// caller's rect was, anchored to the caller's left edge.
	// -------------------------------------------------------------------------
	float ComputeButtonWidth(const UIOptionButton& ob, float widestLabel)
	{
		if (widestLabel <= 0.0f)
			return ob.element.rect.width;   // no font -> caller's width

		float margin = widestLabel * 0.10f;
		if (margin < 8.0f) margin = 8.0f;

		return ob.style.buttonPadLeft
			+ widestLabel
			+ margin
			+ ob.style.chevronWidth
			+ ob.style.buttonPadRight;
	}

	// -------------------------------------------------------------------------
	// ComputePopupWidth
	// Popup anatomy: checkmark column on the left + label + paddings. No
	// chevron (that's the button's job). Independent from ComputeButtonWidth
	// because the paddings on each side differ.
	// -------------------------------------------------------------------------
	float ComputePopupWidth(const UIOptionButton& ob, float widestLabel)
	{
		if (widestLabel <= 0.0f)
			return ob.element.rect.width;

		float margin = widestLabel * 0.10f;
		if (margin < 8.0f) margin = 8.0f;

		return ob.style.popupPadLeft
			+ ob.style.checkmarkWidth
			+ 4.0f                              // gap between check and label
			+ widestLabel
			+ margin
			+ ob.style.popupPadRight;
	}

	// -------------------------------------------------------------------------
	// ComputePopupRect
	// Positioned directly below (or above, on flip) the button's visual rect.
	// Width passed in by caller because it's computed once per frame from
	// the widest-label measurement.
	// -------------------------------------------------------------------------
	Rect2D ComputePopupRect(const UIOptionButton& ob,
		const Rect2D& visualBtnRect,
		float popupW,
		int screenH)
	{
		const float rowH = ob.style.popupRowHeight;
		const float gap  = ob.style.popupGap;

		const int count = (int)ob.options.size();
		const float h = (count > 0) ? (rowH * count) : 0.0f;

		// Left-align popup with the button's visual rect.
		const float x = visualBtnRect.x;

		const float belowY = visualBtnRect.y + visualBtnRect.height + gap;
		const float belowBottom = belowY + h;

		if (belowBottom <= (float)screenH)
			return Rect2D(x, belowY, popupW, h);

		const float aboveY = visualBtnRect.y - gap - h;
		if (aboveY >= 0.0f)
			return Rect2D(x, aboveY, popupW, h);

		// Neither fits; pick whichever side has more room.
		const float roomBelow = (float)screenH - belowY;
		const float roomAbove = visualBtnRect.y;
		if (roomBelow >= roomAbove)
			return Rect2D(x, belowY, popupW, h);
		else
			return Rect2D(x, aboveY, popupW, h);
	}

	// -------------------------------------------------------------------------
	// EmitChevron
	// Draws a tiny down-pointing triangle inside the button's chevron column.
	// We don't have a triangle primitive, so approximate with three thin
	// horizontal lines of decreasing width. Good enough at 16-20px size and
	// avoids needing a new draw command.
	// -------------------------------------------------------------------------
	void EmitChevron(UIDrawList& list,
		const Rect2D& chevRect,
		const Vec4& color)
	{
		// Center the chevron vertically inside chevRect. Draw from wide to
		// narrow to make a triangle-ish shape.
		const float cx = chevRect.x + chevRect.width * 0.5f;
		const float cy = chevRect.y + chevRect.height * 0.5f;

		const float halfW = chevRect.width * 0.30f; // horizontal extent
		const float halfH = 3.0f;                    // total vertical span

		// Three lines converging downward to a point at (cx, cy + halfH).
		// Line 0: widest, at top.
		// Line 1: middle width.
		// Line 2: narrowest / tip.
		for (int i = 0; i < 3; ++i)
		{
			const float t = (float)i / 2.0f;         // 0..1
			const float y = cy - halfH + t * halfH * 2.0f;
			const float w = halfW * (1.0f - t);
			list.AddLine(
				Vec2(cx - w, y),
				Vec2(cx + w, y),
				color,
				1.0f,
				UIDrawLayer::ContentFront, 4);
		}
	}

	// -------------------------------------------------------------------------
	// EmitCheckmark
	// Draws a simple check (two line segments) centered in `rect`. We don't
	// have an SDF or triangle primitive; two lines are plenty recognizable
	// at 16-20px and don't require a new draw command.
	// -------------------------------------------------------------------------
	void EmitCheckmark(UIDrawList& list,
		const Rect2D& rect,
		const Vec4& color,
		UIDrawLayer layer,
		int zOrder)
	{
		const float cx = rect.x + rect.width * 0.5f;
		const float cy = rect.y + rect.height * 0.5f;

		// Size the check to roughly 60% of the smaller axis.
		const float s = ((rect.width < rect.height) ? rect.width : rect.height) * 0.30f;

		// Left segment: from (cx - s, cy) down to (cx - s*0.3, cy + s*0.6).
		// Right segment: from (cx - s*0.3, cy + s*0.6) up to (cx + s, cy - s*0.6).
		const Vec2 pA(cx - s,           cy + s * 0.00f);
		const Vec2 pB(cx - s * 0.20f,   cy + s * 0.55f);
		const Vec2 pC(cx + s,           cy - s * 0.60f);

		list.AddLine(pA, pB, color, 2.0f, layer, zOrder);
		list.AddLine(pB, pC, color, 2.0f, layer, zOrder);
	}

	// -------------------------------------------------------------------------
	// EmitButtonVisual
	// Draws the button backing, label, and chevron. Visual state follows the
	// usual priority: disabled > pressed > selected (open popup treated as
	// Selected to match visual norms) > hovered > normal.
	// -------------------------------------------------------------------------
	void EmitButtonVisual(UIDrawList& list,
		const UIOptionButton& ob,
		const UITheme& theme,
		UIDrawLayer layer,
		int zOrder)
	{
		const UIElement& e = ob.element;
		const Rect2D& rect = e.rect;

		// Selected when the popup is open -- the option button is logically
		// in the "active" state until the user picks something or closes it.
		const UIVisualState vs = UIElement_ResolveVisualState(e, /*selectedExtra*/ ob.open_);

		// Backing chrome: try the screen theme's optionButtonSkin first. When
		// the popup is open, vs is already Selected (see above) so the skin
		// can author a distinct "open / depressed" region via
		// selectedRegionName. If the skin is disabled or its atlas lookup
		// fails, fall back to the color-driven shared helper. Fill and border
		// share the caller-provided layer; border sits at zOrder+1 to draw
		// above fill.
		const bool drewSkinned = UIChrome_TryDrawSkinned(
			list, rect, g_screenTheme.optionButtonSkin, vs,
			layer, zOrder);

		if (!drewSkinned)
		{
			UIEmit_StatefulRect(list, rect, vs,
				theme.button.colors,
				theme.button.borderThickness,
				layer, zOrder,
				layer, zOrder + 1);
		}

		// Label area: from the left padding to the start of the chevron column.
		const float labelX = rect.x + ob.style.buttonPadLeft;
		const float chevX  = rect.x + rect.width - ob.style.buttonPadRight
			- ob.style.chevronWidth;
		const float labelW = chevX - labelX;

		if (labelW > 0.0f)
		{
			Rect2D labelRect(labelX, rect.y, labelW, rect.height);

			UITextStyle ts;
			ts.role = (vs == UIVisualState::Hovered
				|| vs == UIVisualState::Selected)
				? UITextRole::Selected
				: UITextRole::Body;
			ts.color = theme.button.colors.TextFor(vs);
			ts.align = UITextAlign::Left;
			ts.vAlign = UITextVAlign::Middle;
			ts.flags = UI_TEXT_CLIP;
			ts.scale = ob.style.labelScale;

			list.AddText(labelRect, ob.GetSelectedLabel(), ts,
				layer, zOrder + 2);
		}

		// Chevron column.
		Rect2D chevRect(chevX, rect.y, ob.style.chevronWidth, rect.height);
		EmitChevron(list, chevRect, theme.button.colors.TextFor(vs));
	}

	// -------------------------------------------------------------------------
	// EmitPopupRow
	// Draws one option row inside the popup: backing, optional checkmark,
	// and label. The selected row always uses the Selected visual state so
	// the checkmark reads as "this is the active choice" even before hover.
	// Highlighted (hovered / keyboard-focused) rows overlay hover fill.
	// -------------------------------------------------------------------------
	void EmitPopupRow(UIDrawList& list,
		const Rect2D& rowRect,
		const std::string& label,
		bool selected,
		bool hovered,
		const UIOptionButton& ob,
		const UITheme& theme,
		UIDrawLayer layer,
		int zOrder)
	{
		UIVisualState vs = UIVisualState::Normal;
		if (hovered)       vs = UIVisualState::Hovered;
		else if (selected) vs = UIVisualState::Selected;

		// Row backing. We draw ONLY when hovered or selected so non-active
		// rows inherit the popup's overall background.
		if (vs != UIVisualState::Normal)
		{
			const Vec4 fill = theme.row.colors.FillFor(vs);
			if (fill.a > 0.0f)
				list.AddRect(rowRect, fill, layer, zOrder);
		}

		// Checkmark column (left).
		Rect2D checkRect(
			rowRect.x + ob.style.popupPadLeft,
			rowRect.y,
			ob.style.checkmarkWidth,
			rowRect.height);

		if (selected)
		{
			EmitCheckmark(list, checkRect,
				theme.row.colors.TextFor(vs),
				layer, zOrder + 1);
		}

		// Label column: right of the checkmark.
		const float labelX = checkRect.x + checkRect.width
			+ 4.0f;   // small gap between check column and label
		const float labelW = rowRect.x + rowRect.width
			- labelX - ob.style.popupPadRight;

		if (labelW > 0.0f)
		{
			Rect2D labelRect(labelX, rowRect.y, labelW, rowRect.height);

			UITextStyle ts;
			ts.role = selected
				? UITextRole::Selected
				: (hovered ? UITextRole::Selected : UITextRole::Body);
			ts.color = theme.row.colors.TextFor(vs);
			ts.align = UITextAlign::Left;
			ts.vAlign = UITextVAlign::Middle;
			ts.flags = UI_TEXT_CLIP;
			ts.scale = ob.style.labelScale;

			list.AddText(labelRect, label, ts, layer, zOrder + 2);
		}
	}

	// -------------------------------------------------------------------------
	// PointInRect
	// Local helper; UIPointInRect works on integer rects but we have floats.
	// -------------------------------------------------------------------------
	inline bool PointInRect(float px, float py, const Rect2D& r)
	{
		return px >= r.x && px <  r.x + r.width
		    && py >= r.y && py <  r.y + r.height;
	}
}


// -----------------------------------------------------------------------------
// UIOptionButton_Update
// -----------------------------------------------------------------------------
void UIOptionButton_Update(UIOptionButton& ob,
	UIDrawList& drawList,
	const UIInputState& ui,
	const UITheme& theme,
	int screenW,
	int screenH)
{
	(void)screenW;   // reserved for future RTL/boundary handling

	const int count = (int)ob.options.size();

	// Auto-promote an unset selection (-1) to 0 so the button has something
	// to display. Never forces a selection when options is empty.
	int selected = ob.GetSelectedIndex();
	if (selected < 0 && count > 0)
		selected = 0;
	if (selected >= count) selected = count - 1;
	ob.SetSelectedIndex(selected);
	const int oldSelected = selected;

	const bool wasOpen = ob.open_;
	const bool justOpened = ob.justOpened_;
	ob.justOpened_ = false;

	// -------------------------------------------------------------------------
	// Measure content widths for button + popup. Done once per frame because
	// (a) font metrics never change mid-frame and (b) we need both numbers
	// before hit-testing (the button's rect gets shrunk to its content width
	// so clicks only land on the visible button).
	//
	// Both widths use the widest option label so button/popup don't jitter
	// when the selection changes.
	// -------------------------------------------------------------------------
	const float widestLabel = UIWidget_MeasureWidestLabel(
		ob.font, ob.options, ob.style.labelScale);
	const float btnW = ComputeButtonWidth(ob, widestLabel);
	const float popupW = ComputePopupWidth(ob, widestLabel);

	// Snap the button's element.rect to the computed width. Anchored to the
	// caller's left edge -- the row label column sits to our left, so left-
	// alignment keeps the visual next to its label.
	ob.element.rect.width = btnW;

	// -------------------------------------------------------------------------
	// Step 1: update the button's own element. Click on the button toggles
	// the popup.
	// -------------------------------------------------------------------------
	UIElement_Update(ob.element, ui);

	// Keyboard cycle. When focused (and the popup is NOT open),
	// ui_left -> previous option, ui_right -> next option. No popup
	// involvement: keyboard adjusts the underlying selection directly.
	// When the popup IS open we suppress the cycle so the popup's own
	// row state is the only thing changing -- otherwise ob.value drifts
	// while ob.highlighted_ stays put, confusing the user. (Popup-mode
	// keyboard nav itself is a future enhancement.)
	// UIOptionButton is added to a focus group with Claim_LeftRight so
	// the group does not also cycle on those keys.
	if (ob.element.enabled && !ui.inputConsumed && ob.element.focused &&
		!ob.options.empty() && !ob.open_)
	{
		const int n = (int)ob.options.size();
		if (UIFocusGroup::WasRightPressed())
		{
			int idx = ob.GetSelectedIndex();
			if (idx < 0) idx = 0;
			ob.SetSelectedIndex((idx + 1) % n);
			if (ob.onChange) ob.onChange(ob);
		}
		else if (UIFocusGroup::WasLeftPressed())
		{
			int idx = ob.GetSelectedIndex();
			if (idx < 0) idx = 0;
			ob.SetSelectedIndex((idx - 1 + n) % n);
			if (ob.onChange) ob.onChange(ob);
		}
	}

	if (ob.element.clicked)
	{
		if (ob.open_)
		{
			ob.open_ = false;
		}
		else
		{
			ob.open_ = true;
			ob.justOpened_ = true;
			ob.highlighted_ = selected;
		}
	}

	// -------------------------------------------------------------------------
	// Step 2: if open, update popup rows + handle outside-click dismissal.
	// -------------------------------------------------------------------------
	int newSelected = selected;
	Rect2D popupRect(0, 0, 0, 0);

	if (ob.open_ && count > 0)
	{
		popupRect = ComputePopupRect(ob, ob.element.rect, popupW, screenH);

		if ((int)ob.optionElements_.size() != count)
			ob.optionElements_.resize(count);

		for (int i = 0; i < count; ++i)
		{
			Rect2D rowRect(
				popupRect.x,
				popupRect.y + (float)i * ob.style.popupRowHeight,
				popupRect.width,
				ob.style.popupRowHeight);

			UIElement& elem = ob.optionElements_[i];
			elem.rect = rowRect;
			elem.name = ob.options[i];

			UIElement_Update(elem, ui);

			if (elem.clicked && newSelected != i)
				newSelected = i;

			if (elem.clicked)
				ob.open_ = false;

			if (elem.hovered)
				ob.highlighted_ = i;
		}

		// Click-outside-to-close: left-press this frame, not on button, not
		// on popup. Skipped on the opening frame so the click that opened
		// us doesn't also close us.
		if (!justOpened && ob.open_ && ui.WasLPressed())
		{
			const float mx = (float)ui.mouse.pos.x;
			const float my = (float)ui.mouse.pos.y;

			const bool onButton = PointInRect(mx, my, ob.element.rect);
			const bool onPopup  = PointInRect(mx, my, popupRect);

			if (!onButton && !onPopup)
				ob.open_ = false;
		}

		ui.inputConsumed = true;
	}

	// -------------------------------------------------------------------------
	// Step 3: commit selection changes + fire onChange.
	// -------------------------------------------------------------------------
	if (newSelected != oldSelected)
	{
		ob.SetSelectedIndex(newSelected);
		selected = newSelected;

		if (ob.onChange)
			ob.onChange(ob);
	}

	// -------------------------------------------------------------------------
	// Step 4: emit visuals.
	// -------------------------------------------------------------------------
	EmitButtonVisual(drawList, ob, theme, UIDrawLayer::Content, 0);

	if (wasOpen || ob.open_)
	{
		// Own Overlay stacking scope: the open popup paints above every widget
		// emitted after this option button (e.g. later rows of a settings page).
		UIDrawStackScope popupScope(drawList, UIDrawLayer::Overlay);

		Rect2D popupToDraw = popupRect;
		if (popupToDraw.width <= 0.0f)
			popupToDraw = ComputePopupRect(ob, ob.element.rect, popupW, screenH);

		// Popup background: try the screen theme's optionButtonSkin first.
		// The popup as a whole has no hover/press state -- we pass Normal so
		// the skin uses its base region/brightness. The button row above may
		// have rendered Selected art at the same time; that is intentional
		// (open button looks "pressed", popup body looks neutral).
		const bool drewSkinnedPopup = UIChrome_TryDrawSkinned(
			drawList, popupToDraw, g_screenTheme.optionButtonSkin,
			UIVisualState::Normal,
			UIDrawLayer::Overlay, 1000);

		if (!drewSkinnedPopup)
		{
			// Popup backing must be fully opaque. The theme's panel.normalFill is
			// intentionally translucent (~0.94 alpha) for the tab pane's soft
			// look, but a dropdown popup sits on top of other widgets and needs
			// to hide them completely -- translucent popups read as "rendering
			// glitch" when the brightness slider is visible through them.
			Vec4 popupFill = theme.panel.colors.normalFill;
			popupFill.a = 1.0f;

			drawList.AddRect(popupToDraw, popupFill,
				UIDrawLayer::Overlay, 1000);

			if (theme.panel.borderThickness > 0.0f)
			{
				drawList.AddBorder(popupToDraw,
					theme.panel.colors.normalBorder,
					theme.panel.borderThickness,
					UIDrawLayer::Overlay, 1001);
			}
		}

		for (int i = 0; i < count; ++i)
		{
			Rect2D rowRect(
				popupToDraw.x,
				popupToDraw.y + (float)i * ob.style.popupRowHeight,
				popupToDraw.width,
				ob.style.popupRowHeight);

			const bool rowHovered = (i < (int)ob.optionElements_.size()
				&& ob.optionElements_[i].hovered)
				|| (ob.highlighted_ == i);

			EmitPopupRow(drawList, rowRect, ob.options[i],
				(i == selected), rowHovered,
				ob, theme,
				UIDrawLayer::Overlay, 1002);
		}
	}
}
