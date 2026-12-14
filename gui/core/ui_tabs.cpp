// SPDX-License-Identifier: MIT
#include "ui_tabs.h"

#include "ui_draw.h"
#include "ui_focus_group.h"
#include "ui_input.h"
#include "ui_theme.h"
#include "ui_widgets.h"       // UIChrome_TryDrawSkinned (shared chrome helper)
#include "screen_theme.h"     // g_screenTheme: tabHeadSkin + tabPageSkin slots
#include "winfont.h"   // Font_MeasureTextWidthScaled


namespace
{
	// -------------------------------------------------------------------------
	// ComputeTabWidth
	// Snug width for a single tab: measured label + horizontal padding,
	// clamped to style.minTabWidth. Falls back to minTabWidth when no font
	// is present (callers who want pixel-perfect widths should supply one).
	// -------------------------------------------------------------------------
	float ComputeTabWidth(const std::string& label,
		const UITabsStyle& style,
		FontHandle font)
	{
		float textW = 0.0f;
		if (font && !label.empty())
		{
			textW = Font_MeasureTextWidthScaled(
				font, label.c_str(), style.labelScale);
			if (textW < 0.0f) textW = 0.0f;
		}

		float w = textW + style.tabPaddingH * 2.0f;
		if (w < style.minTabWidth)
			w = style.minTabWidth;
		return w;
	}

	// -------------------------------------------------------------------------
	// EmitTabVisual
	// Draws one tab background + border + label. The selected tab uses the
	// Selected visual state; otherwise hover > pressed > normal (same
	// priority UIButton uses). If style.selectedDockInto > 0 and this tab
	// is selected, the bottom border is omitted and the rect is extended
	// downward by that many pixels so it visually fuses with the content
	// pane beneath.
	// -------------------------------------------------------------------------
	void EmitTabVisual(UIDrawList& drawList,
		const Rect2D& tabRect,
		const std::string& label,
		bool selected,
		const UIElement& elem,
		const UITabsStyle& style,
		const UITheme& theme)
	{
		UIVisualState vs = UIVisualState::Normal;
		if (!elem.enabled)                       vs = UIVisualState::Disabled;
		else if (selected)                       vs = UIVisualState::Selected;
		else if (elem.pressed)                   vs = UIVisualState::Pressed;
		else if (elem.hovered || elem.focused)   vs = UIVisualState::Hovered;

		// Extend the selected tab downward to bleed into the content pane.
		// Non-selected tabs sit flush to the strip baseline.
		Rect2D visual = tabRect;
		if (selected && style.selectedDockInto > 0.0f)
		{
			visual.height += style.selectedDockInto;
		}

		// Skin path: if g_screenTheme.tabHeadSkin is enabled and the atlas
		// region resolves, draw the head as a textured (optionally 9-sliced)
		// quad in place of fill + border. For the active tab we pass
		// UIVisualState::Selected so the skin can route to selectedRegionName
		// or apply selectedBrightness; vs already carries that state from the
		// resolve block above. Layer + z match the color-mode fill so depth
		// ordering against the pane and other tabs is unchanged.
		const bool drewSkinned = UIChrome_TryDrawSkinned(
			drawList, visual, g_screenTheme.tabHeadSkin, vs,
			UIDrawLayer::ContentBack, selected ? 1 : 0);

		if (!drewSkinned)
		{
			// Fill.
			const Vec4 fill = theme.button.colors.FillFor(vs);
			if (fill.a > 0.0f)
			{
				drawList.AddRect(visual, fill,
					UIDrawLayer::ContentBack, selected ? 1 : 0);
			}

			// Border.
			if (theme.button.borderThickness > 0.0f)
			{
				const Vec4 border = theme.button.colors.BorderFor(vs);

				if (selected && style.selectedDockInto > 0.0f)
				{
					// Three-sided border: top, left, right. We leave the bottom
					// open so the tab "opens" onto the content pane. AddLine
					// gives us cleaner control than AddBorder for this case.
					const float t = theme.button.borderThickness;
					const float x0 = visual.x;
					const float y0 = visual.y;
					const float x1 = visual.x + visual.width;
					const float y1 = visual.y + visual.height;

					// Top edge.
					drawList.AddLine(Vec2(x0, y0), Vec2(x1, y0),
						border, t, UIDrawLayer::ContentFront, 2);
					// Left edge.
					drawList.AddLine(Vec2(x0, y0), Vec2(x0, y1),
						border, t, UIDrawLayer::ContentFront, 2);
					// Right edge.
					drawList.AddLine(Vec2(x1, y0), Vec2(x1, y1),
						border, t, UIDrawLayer::ContentFront, 2);
				}
				else
				{
					drawList.AddBorder(visual, border,
						theme.button.borderThickness,
						UIDrawLayer::ContentFront, 1);
				}
			}
		}

		// Label.
		if (!label.empty())
		{
			const Vec4 textC = theme.button.colors.TextFor(vs);

			UITextStyle ts;
			// Use the "selected" text role for the active tab and for
			// mouse-hovered ones, so any brightness/boldness defined in
			// the theme kicks in.
			const bool useSelectedText = selected || elem.hovered;
			ts.role = useSelectedText
				? UITextRole::Selected
				: UITextRole::Body;
			ts.color = textC;
			ts.align = UITextAlign::Center;
			ts.vAlign = UITextVAlign::Middle;
			ts.flags = UI_TEXT_CLIP;
			ts.scale = style.labelScale;

			// Draw label in the ORIGINAL tab rect (not the extended one),
			// so the text stays vertically centered on the strip even for
			// selected tabs that extend down.
			drawList.AddText(tabRect, label, ts,
				UIDrawLayer::ContentFront, 3);
		}
	}

	// -------------------------------------------------------------------------
	// EmitContentPane
	// Backing rect + border for the area below the tab strip. Drawn BEFORE
	// the tabs so that a selected-tab's "dock" extension covers the pane's
	// top border at the right spot.
	// -------------------------------------------------------------------------
	void EmitContentPane(UIDrawList& drawList,
		const Rect2D& paneRect,
		const UITabsStyle& style,
		const UITheme& theme)
	{
		if (!style.drawContentBacking)
			return;

		// Skin path: g_screenTheme.tabPageSkin drives the pane backdrop. The
		// pane has no per-state variation -- it is just the panel behind the
		// active tab's content -- so we pass UIVisualState::Normal. Layer is
		// PanelBack to match the color-mode fill so the selected tab's docked
		// extension still sits over the pane edge.
		const bool drewSkinned = UIChrome_TryDrawSkinned(
			drawList, paneRect, g_screenTheme.tabPageSkin,
			UIVisualState::Normal, UIDrawLayer::PanelBack, 0);

		if (!drewSkinned)
		{
			const Vec4 fill = theme.panel.colors.normalFill;
			if (fill.a > 0.0f)
				drawList.AddRect(paneRect, fill, UIDrawLayer::PanelBack, 0);

			if (theme.panel.borderThickness > 0.0f)
			{
				drawList.AddBorder(
					paneRect,
					theme.panel.colors.normalBorder,
					theme.panel.borderThickness,
					UIDrawLayer::PanelChrome, 0);
			}
		}
	}
}


// -----------------------------------------------------------------------------
// UITabs_Update
// -----------------------------------------------------------------------------
void UITabs_Update(UITabs& tabs,
	UIDrawList& drawList,
	const UIInputState& ui,
	const UITheme& theme)
{
	// Run the widget-level element. Its hover/clicked flags aren't used for
	// tab selection (per-tab elements handle that), but keeping it current
	// means callers can still read tabs.element.hovered for "cursor is
	// anywhere in this tab group."
	UIElement_Update(tabs.element, ui);

	const int count = (int)tabs.tabs.size();
	if (count <= 0)
		return;

	// Clamp selection to a valid range. -1 (no selection) auto-promotes
	// to 0 if we have any tabs at all -- a tab group with no visible
	// active tab looks broken.
	int selected = tabs.GetSelectedIndex();
	if (selected < 0) selected = 0;
	if (selected >= count) selected = count - 1;
	tabs.SetSelectedIndex(selected);
	const int oldSelected = selected;

	const UITabsStyle& style = tabs.style;
	const Rect2D& widgetRect = tabs.element.rect;

	// ---- Carve up widget rect into strip + pane. ----
	const float stripH = style.tabHeight;
	Rect2D stripRect(widgetRect.x, widgetRect.y, widgetRect.width, stripH);
	Rect2D paneRect(
		widgetRect.x,
		widgetRect.y + stripH,
		widgetRect.width,
		widgetRect.height - stripH);
	if (paneRect.height < 0.0f) paneRect.height = 0.0f;

	// ---- Compute per-tab widths. ----
	//
	// Two modes:
	//  - equalWidth: divide the strip width evenly across all tabs.
	//  - otherwise: each tab auto-sizes to label width + padding, clamped
	//    to minTabWidth.
	//
	// If the summed auto-sized widths exceed the strip width, tabs still
	// render at their requested size and the last ones fall off the right
	// edge. Callers who need overflow handling (scrolling, compaction)
	// should shrink tabPaddingH or set equalWidth.
	std::vector<float> widths(count, 0.0f);

	if (style.equalWidth)
	{
		const float totalGap = (count > 1) ? style.tabGap * (count - 1) : 0.0f;
		float avail = stripRect.width - totalGap;
		if (avail < 0.0f) avail = 0.0f;
		const float each = avail / (float)count;
		for (int i = 0; i < count; ++i)
			widths[i] = each;
	}
	else
	{
		for (int i = 0; i < count; ++i)
		{
			widths[i] = ComputeTabWidth(tabs.tabs[i].label, style, tabs.font);
		}
	}

	// ---- Per-tab input. ----
	int newSelected = selected;

	float cursor = stripRect.x;
	for (int i = 0; i < count; ++i)
	{
		Rect2D tabRect(
			cursor,
			stripRect.y,
			widths[i],
			stripRect.height);

		UITabEntry& t = tabs.tabs[i];
		t.element.rect = tabRect;
		// Update name in case the label was changed since last frame. Cheap;
		// just makes debug output match.
		t.element.name = t.label;

		UIElement_Update(t.element, ui);

		// focusGained: walking the focus chain to this tab header makes
		// it the selected tab. Updates the local newSelected so the
		// existing commit-on-change block at the end of the function
		// performs the SetSelectedIndex + onChange call -- same path
		// the mouse-click handler uses. This is the sole driver of
		// keyboard-driven tab selection; no separate ui_accept handler
		// is needed because the user is already on the selected tab by
		// the time they could press Enter.
		if (t.element.focusGained && newSelected != i)
		{
			newSelected = i;
		}

		if (t.element.clicked && newSelected != i)
			newSelected = i;

		cursor += widths[i];
		if (i + 1 < count)
			cursor += style.tabGap;
	}

	// Commit selection + fire onChange if the user moved it.
	if (newSelected != oldSelected)
	{
		tabs.SetSelectedIndex(newSelected);
		selected = newSelected;
		if (tabs.onChange)
			tabs.onChange(tabs);
	}

	// ---- Draw: pane first, tabs second. ----
	//
	// The selected tab bleeds its bottom edge into the pane's top border
	// (EmitTabVisual handles the rect extension); drawing the pane first
	// means the selected tab's fill sits on top of the pane's top border
	// where they overlap, which is exactly what we want -- the border
	// disappears under the active tab and the tab "opens" into the pane.
	EmitContentPane(drawList, paneRect, style, theme);

	// Draw non-selected tabs first, selected tab last (so its
	// three-sided border lines and extended fill sit above everyone else
	// if tabs happen to overlap).
	for (int i = 0; i < count; ++i)
	{
		if (i == selected) continue;
		const UITabEntry& t = tabs.tabs[i];
		EmitTabVisual(drawList, t.element.rect, t.label,
			false, t.element, style, theme);
	}

	if (selected >= 0 && selected < count)
	{
		const UITabEntry& t = tabs.tabs[selected];
		EmitTabVisual(drawList, t.element.rect, t.label,
			true, t.element, style, theme);
	}

	// ---- Run the selected tab's content. ----
	if (selected >= 0 && selected < count)
	{
		UITabEntry& t = tabs.tabs[selected];
		if (t.update)
		{
			Rect2D contentRect(
				paneRect.x + style.contentPadLeft,
				paneRect.y + style.contentPadTop,
				paneRect.width
					- (style.contentPadLeft + style.contentPadRight),
				paneRect.height
					- (style.contentPadTop + style.contentPadBottom));

			if (contentRect.width  < 0.0f) contentRect.width  = 0.0f;
			if (contentRect.height < 0.0f) contentRect.height = 0.0f;

			t.update(contentRect);
		}
	}
}
