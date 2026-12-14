// SPDX-License-Identifier: MIT
#pragma once

#ifndef UI_PANEL_LAYOUT_H
#define UI_PANEL_LAYOUT_H

#include "rect2d.h"

// -----------------------------------------------------------------------------
// UIPanelLayout
// Pure geometry helper for panel-style containers. No GL side effects, no text
// pass, no clipping. Owns only x/y/w/h/padding/title/footer sizes and exposes
// the same accessor names that GameTextPanel historically used so call sites
// that read geometry do not need to change.
//
// Intended to be constructed cheaply (plain data), passed by const reference to
// widget emit functions that build UIDrawList commands.
// -----------------------------------------------------------------------------
struct UIPanelLayout
{
	int x = 0;
	int y = 0;
	int w = 0;
	int h = 0;

	int padLeft = 12;
	int padRight = 12;
	int padTop = 12;
	int padBottom = 12;

	int titleHeight = 0;
	int footerHeight = 0;
	int itemSpacing = 6;

	UIPanelLayout() = default;

	UIPanelLayout(int inX, int inY, int inW, int inH)
		: x(inX), y(inY), w(inW), h(inH)
	{
	}

	void SetRect(int inX, int inY, int inW, int inH)
	{
		x = inX;
		y = inY;
		w = inW;
		h = inH;
	}

	void SetPadding(int all)
	{
		padLeft = all;
		padRight = all;
		padTop = all;
		padBottom = all;
	}

	void SetPadding(int horizontal, int vertical)
	{
		padLeft = horizontal;
		padRight = horizontal;
		padTop = vertical;
		padBottom = vertical;
	}

	void SetPadding(int left, int top, int right, int bottom)
	{
		padLeft = left;
		padTop = top;
		padRight = right;
		padBottom = bottom;
	}

	void SetTitleHeight(int value)  { titleHeight = value; }
	void SetFooterHeight(int value) { footerHeight = value; }
	void SetItemSpacing(int value)  { itemSpacing = value; }

	// -------------------------------------------------------------------------
	// Inner area: inside padding, spans the full inner height.
	// -------------------------------------------------------------------------
	int InnerX() const { return x + padLeft; }
	int InnerY() const { return y + padTop; }

	int InnerW() const
	{
		int v = w - padLeft - padRight;
		return (v > 0) ? v : 0;
	}

	int InnerH() const
	{
		int v = h - padTop - padBottom;
		return (v > 0) ? v : 0;
	}

	// -------------------------------------------------------------------------
	// Title area: top slice of inner area, titleHeight tall.
	// -------------------------------------------------------------------------
	int TitleX() const { return InnerX(); }
	int TitleY() const { return InnerY(); }
	int TitleW() const { return InnerW(); }
	int TitleH() const { return titleHeight; }

	// -------------------------------------------------------------------------
	// Body area: between title and footer.
	// -------------------------------------------------------------------------
	int BodyX() const { return InnerX(); }

	int BodyY() const
	{
		return InnerY() + titleHeight + ((titleHeight > 0) ? itemSpacing : 0);
	}

	int BodyW() const { return InnerW(); }

	int BodyH() const
	{
		int usedTop = titleHeight + ((titleHeight > 0) ? itemSpacing : 0);
		int usedBottom = footerHeight + ((footerHeight > 0) ? itemSpacing : 0);
		int v = InnerH() - usedTop - usedBottom;
		return (v > 0) ? v : 0;
	}

	// -------------------------------------------------------------------------
	// Footer area: bottom slice of panel, footerHeight tall.
	// -------------------------------------------------------------------------
	int FooterX() const { return InnerX(); }

	int FooterY() const
	{
		return y + h - padBottom - footerHeight;
	}

	int FooterW() const { return InnerW(); }
	int FooterH() const { return footerHeight; }

	// -------------------------------------------------------------------------
	// Float-rect accessors for Rect2D-based APIs.
	// -------------------------------------------------------------------------
	Rect2D OuterRect() const
	{
		return Rect2D((float)x, (float)y, (float)w, (float)h);
	}

	Rect2D InnerRect() const
	{
		return Rect2D((float)InnerX(), (float)InnerY(), (float)InnerW(), (float)InnerH());
	}

	Rect2D TitleRect() const
	{
		return Rect2D((float)TitleX(), (float)TitleY(), (float)TitleW(), (float)TitleH());
	}

	Rect2D BodyRect() const
	{
		return Rect2D((float)BodyX(), (float)BodyY(), (float)BodyW(), (float)BodyH());
	}

	Rect2D FooterRect() const
	{
		return Rect2D((float)FooterX(), (float)FooterY(), (float)FooterW(), (float)FooterH());
	}
};

#endif // UI_PANEL_LAYOUT_H
