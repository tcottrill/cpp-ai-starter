// SPDX-License-Identifier: MIT
#pragma once

#ifndef UI_PANEL_CURSOR_H
#define UI_PANEL_CURSOR_H

#include "ui_panel_layout.h"
#include "rect2d.h"

// -----------------------------------------------------------------------------
// UIPanelCursor
// Vertical layout cursor inside a panel's body area. Pure geometry. Operates
// on UIPanelLayout, has no GL or font dependency.
// -----------------------------------------------------------------------------
struct UIPanelCursor
{
	int cursorX = 0;
	int cursorY = 0;
	int contentW = 0;

	int lineGap = 6;
	int itemGap = 8;

	UIPanelCursor() = default;

	explicit UIPanelCursor(const UIPanelLayout& p)
	{
		Reset(p);
	}

	void Reset(const UIPanelLayout& p)
	{
		cursorX = p.BodyX();
		cursorY = p.BodyY();
		contentW = p.BodyW();
	}

	int X() const { return cursorX; }
	int Y() const { return cursorY; }
	int W() const { return contentW; }

	void SetX(int x)        { cursorX = x; }
	void SetY(int y)        { cursorY = y; }
	void SetWidth(int w)    { contentW = w; }
	void SetLineGap(int v)  { lineGap = v; }
	void SetItemGap(int v)  { itemGap = v; }

	void Advance(int amount) { cursorY += amount; }
	void Gap()               { cursorY += itemGap; }
	void LineBreak(int lineHeight) { cursorY += lineHeight + lineGap; }

	Rect2D MakeRect(int h) const
	{
		return Rect2D((float)cursorX, (float)cursorY, (float)contentW, (float)h);
	}

	Rect2D MakeRect(int w, int h) const
	{
		return Rect2D((float)cursorX, (float)cursorY, (float)w, (float)h);
	}

	Rect2D Reserve(int h)
	{
		Rect2D r((float)cursorX, (float)cursorY, (float)contentW, (float)h);
		cursorY += h + itemGap;
		return r;
	}

	Rect2D Reserve(int w, int h)
	{
		Rect2D r((float)cursorX, (float)cursorY, (float)w, (float)h);
		cursorY += h + itemGap;
		return r;
	}

	Rect2D ReserveCentered(int w, int h)
	{
		int px = cursorX + (contentW - w) / 2;
		Rect2D r((float)px, (float)cursorY, (float)w, (float)h);
		cursorY += h + itemGap;
		return r;
	}

	Rect2D ReserveRight(int w, int h)
	{
		int px = cursorX + contentW - w;
		Rect2D r((float)px, (float)cursorY, (float)w, (float)h);
		cursorY += h + itemGap;
		return r;
	}

	Rect2D Spacer(int h)
	{
		return Reserve(h);
	}
};

// -----------------------------------------------------------------------------
// UIPanelRowCursor
// Two-column row layout helper. Pure geometry. Operates on UIPanelLayout.
// -----------------------------------------------------------------------------
struct UIPanelRowCursor
{
	int x = 0;
	int y = 0;
	int w = 0;
	int rowH = 32;
	int rowGap = 8;
	int columnGap = 12;

	float leftFraction = 0.5f;

	UIPanelRowCursor() = default;

	explicit UIPanelRowCursor(const UIPanelLayout& p)
	{
		Reset(p);
	}

	void Reset(const UIPanelLayout& p)
	{
		x = p.BodyX();
		y = p.BodyY();
		w = p.BodyW();
		rowH = 32;
		rowGap = 8;
		columnGap = 12;
		leftFraction = 0.5f;
	}

	void SetPosition(int px, int py) { x = px; y = py; }
	void SetWidth(int pw)            { w = pw; }
	void SetRowHeight(int h)         { rowH = h; }
	void SetRowGap(int g)            { rowGap = g; }
	void SetColumnGap(int g)         { columnGap = g; }

	void SetLeftFraction(float f)
	{
		if (f < 0.1f) f = 0.1f;
		if (f > 0.9f) f = 0.9f;
		leftFraction = f;
	}

	void Advance()           { y += rowH + rowGap; }
	void Advance(int amount) { y += amount; }

	int LeftWidth() const
	{
		int lw = (int)((float)w * leftFraction) - (columnGap / 2);
		return (lw > 0) ? lw : 0;
	}

	int RightWidth() const
	{
		int rw = w - LeftWidth() - columnGap;
		return (rw > 0) ? rw : 0;
	}

	Rect2D FullRect() const
	{
		return Rect2D((float)x, (float)y, (float)w, (float)rowH);
	}

	Rect2D LeftRect() const
	{
		return Rect2D((float)x, (float)y, (float)LeftWidth(), (float)rowH);
	}

	Rect2D RightRect() const
	{
		return Rect2D(
			(float)(x + LeftWidth() + columnGap),
			(float)y,
			(float)RightWidth(),
			(float)rowH
		);
	}

	Rect2D ReserveFull()
	{
		Rect2D r = FullRect();
		Advance();
		return r;
	}
};

#endif // UI_PANEL_CURSOR_H
