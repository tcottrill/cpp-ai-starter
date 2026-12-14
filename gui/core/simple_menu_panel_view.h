// SPDX-License-Identifier: MIT
#pragma once

#ifndef SIMPLE_MENU_PANEL_VIEW_H
#define SIMPLE_MENU_PANEL_VIEW_H

#include <vector>

#include "simple_menu_model.h"
#include "ui_theme.h"
#include "ui_draw.h"
#include "ui_panel_layout.h"
#include "ui_panel_cursor.h"

// -----------------------------------------------------------------------------
// SimpleMenuPanelStyle
// Visual/layout options for drawing a SimpleMenuModel inside a panel.
// -----------------------------------------------------------------------------
struct SimpleMenuPanelStyle
{
	int itemHeight = 34;
	int itemGap = 8;
	int bodyTopOffset = 0;
	int buttonWidth = 220;
	bool centerItems = true;
	bool useValueColumn = false;
	float valueColumnFraction = 0.60f;
};

// -----------------------------------------------------------------------------
// SimpleMenuPanelViewResult
// Draw result and useful rects for the current frame.
// -----------------------------------------------------------------------------
struct SimpleMenuPanelViewResult
{
	Rect2D bodyRect;
	int firstVisibleIndex = -1;
	int lastVisibleIndex = -1;
};

// -----------------------------------------------------------------------------
// SimpleMenuPanelView
// Layout/helper that builds backend-neutral draw commands for a SimpleMenuModel
// inside a UIPanelLayout and assigns Rect2D hit regions to the menu items as
// it goes.
// -----------------------------------------------------------------------------
class SimpleMenuPanelView
{
public:
	void SetStyle(const SimpleMenuPanelStyle& style)
	{
		style_ = style;
	}

	SimpleMenuPanelStyle& Style()
	{
		return style_;
	}

	const SimpleMenuPanelStyle& Style() const
	{
		return style_;
	}

	SimpleMenuPanelViewResult BuildDrawList(
		const UIPanelLayout& panel,
		SimpleMenuModel& menu,
		const UITheme& theme,
		UIDrawList& outDrawList,
		float bodyYOffset = 0.0f)
	{
		SimpleMenuPanelViewResult result{};
		result.bodyRect = Rect2D(
			(float)panel.BodyX(),
			(float)panel.BodyY(),
			(float)panel.BodyW(),
			(float)panel.BodyH()
		);

		// Gate keyboard nav on the full panel outline, not the inner body rect,
		// so arrow keys work anywhere inside the visible panel (including over
		// the title, footer, and padding).
		const Rect2D panelRect(
			(float)panel.x,
			(float)panel.y,
			(float)panel.w,
			(float)panel.h
		);
		menu.SetKeyboardGateRect(panelRect);

		UIPanelCursor cursor(panel);
		cursor.SetY((int)((float)panel.BodyY() + bodyYOffset));
		cursor.SetItemGap(style_.itemGap);
		cursor.Advance(style_.bodyTopOffset);

		const std::vector<SimpleMenuItem>& items = menu.Items();

		for (int i = 0; i < (int)items.size(); ++i)
		{
			SimpleMenuItem& item = menu.Items()[i];

			if (!item.visible)
			{
				item.rect = Rect2D(0, 0, 0, 0);
				continue;
			}

			if (item.type == SimpleMenuItemType::Separator)
			{
				Rect2D r = cursor.Spacer(style_.itemHeight / 2);
				item.rect = r;
				EmitSeparator(r, theme, outDrawList);
			}
			else
			{
				if (style_.useValueColumn)
					EmitRowItem(panel, cursor, theme, item, outDrawList);
				else
					EmitStackedItem(cursor, theme, item, outDrawList);
			}

			const bool belowBottom = item.rect.y >= (panel.BodyY() + panel.BodyH());
			const bool aboveTop = (item.rect.y + item.rect.height) <= panel.BodyY();

			if (!belowBottom && !aboveTop)
			{
				if (result.firstVisibleIndex < 0)
					result.firstVisibleIndex = i;
				result.lastVisibleIndex = i;
			}
		}

		return result;
	}

private:
	SimpleMenuPanelStyle style_{};

private:
	UIVisualState ResolveVisualState(const SimpleMenuItem& item) const
	{
		if (!item.enabled)   return UIVisualState::Disabled;
		if (item.pressed)    return UIVisualState::Pressed;
		if (item.selected)   return UIVisualState::Selected;
		if (item.hovered)    return UIVisualState::Hovered;
		return UIVisualState::Normal;
	}

	UITextStyle ResolveLabelTextStyle(const UITheme& theme, const SimpleMenuItem& item) const
	{
		const UIVisualState state = ResolveVisualState(item);

		UITextStyle s;
		s.role = item.selected ? UITextRole::Selected : UITextRole::BodyStrong;
		s.color = theme.row.colors.TextFor(state);
		s.align = UITextAlign::Center;
		s.vAlign = UITextVAlign::Middle;
		s.flags = UI_TEXT_CLIP;
		return s;
	}

	UITextStyle ResolveLeftTextStyle(const UITheme& theme, const SimpleMenuItem& item) const
	{
		const UIVisualState state = ResolveVisualState(item);

		UITextStyle s;
		s.role = item.selected ? UITextRole::Selected : UITextRole::Body;
		s.color = theme.row.colors.TextFor(state);
		s.align = UITextAlign::Left;
		s.vAlign = UITextVAlign::Middle;
		s.flags = UI_TEXT_CLIP;
		return s;
	}

	UITextStyle ResolveRightTextStyle(const UITheme& theme, const SimpleMenuItem& item) const
	{
		const UIVisualState state = ResolveVisualState(item);

		UITextStyle s;
		s.role = item.selected ? UITextRole::ValueSelected : UITextRole::Value;
		s.color = theme.row.colors.TextFor(state);
		s.align = UITextAlign::Right;
		s.vAlign = UITextVAlign::Middle;
		s.flags = UI_TEXT_CLIP;
		return s;
	}

	void EmitItemBackground(
		const Rect2D& rect,
		const UITheme& theme,
		const SimpleMenuItem& item,
		UIDrawList& outDrawList) const
	{
		const UIVisualState state = ResolveVisualState(item);

		const Rect2D fillRect = UIHelpers_InsetRect(rect, theme.row.highlightInset);
		const Vec4 fill = theme.row.colors.FillFor(state);
		const Vec4 border = theme.row.colors.BorderFor(state);

		if (fill.a > 0.0f)
			outDrawList.AddRect(fillRect, fill, UIDrawLayer::ContentBack, 0);

		if (theme.row.borderThickness > 0.0f && border.a > 0.0f)
		{
			outDrawList.AddBorder(
				fillRect, border, theme.row.borderThickness,
				UIDrawLayer::ContentFront, 1);
		}
	}

	void EmitSeparator(const Rect2D& r, const UITheme& theme, UIDrawList& outDrawList) const
	{
		const float y = r.y + r.height * 0.5f;
		outDrawList.AddLine(
			Vec2(r.x, y),
			Vec2(r.x + r.width, y),
			theme.separatorColor,
			1.0f,
			UIDrawLayer::ContentFront, 0);
	}

	void EmitStackedItem(
		UIPanelCursor& cursor,
		const UITheme& theme,
		SimpleMenuItem& item,
		UIDrawList& outDrawList)
	{
		Rect2D r;
		if (style_.centerItems)
			r = cursor.ReserveCentered(style_.buttonWidth, style_.itemHeight);
		else
			r = cursor.Reserve(style_.itemHeight);

		item.rect = r;

		EmitItemBackground(r, theme, item, outDrawList);

		const UITextStyle style = ResolveLabelTextStyle(theme, item);
		outDrawList.AddText(r, item.label, style, UIDrawLayer::ContentFront, 10);
	}

	void EmitRowItem(
		const UIPanelLayout& panel,
		UIPanelCursor& cursor,
		const UITheme& theme,
		SimpleMenuItem& item,
		UIDrawList& outDrawList)
	{
		UIPanelRowCursor row(panel);
		row.SetPosition(cursor.X(), cursor.Y());
		row.SetWidth(cursor.W());
		row.SetRowHeight(style_.itemHeight);
		row.SetRowGap(style_.itemGap);
		row.SetColumnGap(12);
		row.SetLeftFraction(style_.valueColumnFraction);

		Rect2D full = row.FullRect();
		item.rect = full;

		EmitItemBackground(full, theme, item, outDrawList);

		Rect2D leftRect = row.LeftRect();
		Rect2D rightRect = row.RightRect();

		const UITextStyle leftStyle = ResolveLeftTextStyle(theme, item);
		const UITextStyle rightStyle = ResolveRightTextStyle(theme, item);

		outDrawList.AddText(leftRect, item.label, leftStyle, UIDrawLayer::ContentFront, 10);

		if (!item.valueText.empty())
			outDrawList.AddText(rightRect, item.valueText, rightStyle, UIDrawLayer::ContentFront, 10);

		cursor.SetY((int)(full.y + full.height + style_.itemGap));
	}
};

#endif // SIMPLE_MENU_PANEL_VIEW_H
