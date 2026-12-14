// SPDX-License-Identifier: MIT
#pragma once

#ifndef UI_BOX_LAYOUT_H
#define UI_BOX_LAYOUT_H

#include <vector>

#include "rect2d.h"

// -----------------------------------------------------------------------------
// ui_box_layout.h
//
// Pure geometry solver for horizontal / vertical box-style containers, in the
// spirit of Qt's QHBoxLayout / QVBoxLayout or GTK's GtkBox. This header owns
// NO widgets, NO draw calls, NO input -- it just turns a rect + a list of
// sizing specs into a list of child rects.
//
// The widget-facing wrappers (UIVBox / UIHBox) live in ui_box.h and use this
// solver to place their children.
//
// Sizing model
// ------------
// Every child gets a UIBoxChildSpec describing how it should consume space
// along the box's main axis:
//
//   Fixed(size)     - child is exactly 'size' pixels on the main axis.
//   Flex(weight)    - child shares leftover space proportional to 'weight'.
//   Auto()          - treated as Flex(1) unless minSize is set, in which case
//                     at least minSize is reserved. Useful when you want a
//                     child to "fill whatever's left" without fighting others.
//
// Along the cross axis children are always stretched to the full inner cross
// size. (A future version can add alignment -- Start/Center/End -- but that's
// not a v1 requirement.)
//
// Min / max clamps
// ----------------
// Every child can specify minSize and maxSize on the main axis. These are
// honored after weighted distribution: a flex child will not shrink below
// minSize or grow past maxSize, and the slack is redistributed to the
// remaining flex children. Degenerate cases (not enough room for every
// minSize) fall back to "shrink everyone proportionally, no negative rects".
//
// Spacing / padding
// -----------------
// spacing is inserted between children along the main axis. padding is
// applied inside the outer rect before any layout happens (same meaning as
// UIPanelLayout's padding). Both are optional; both default to zero so this
// file can be used standalone for embedded sub-layouts that don't want their
// own inset.
// -----------------------------------------------------------------------------


enum class UIBoxOrientation
{
	Horizontal = 0,
	Vertical
};


// -----------------------------------------------------------------------------
// UIBoxChildSpec
// Per-child sizing description passed into the solver. Main-axis only; the
// cross axis is always "fill".
// -----------------------------------------------------------------------------
struct UIBoxChildSpec
{
	// If > 0, child is fixed-size on the main axis and weight is ignored.
	// If == 0, child is flexible and shares leftover space by weight.
	int fixedSize = 0;

	// Flex weight when fixedSize == 0. Higher weight gets a larger slice.
	// A weight of 0 with fixedSize == 0 is treated as weight 1.
	float weight = 1.0f;

	// Clamps on the main axis. 0 = unset for max; negative = unset for min.
	int minSize = 0;
	int maxSize = 0;

	// Convenience constructors so call sites read nicely.
	static UIBoxChildSpec Fixed(int size)
	{
		UIBoxChildSpec s;
		s.fixedSize = (size > 0) ? size : 0;
		return s;
	}

	static UIBoxChildSpec Flex(float w = 1.0f)
	{
		UIBoxChildSpec s;
		s.fixedSize = 0;
		s.weight = (w > 0.0f) ? w : 1.0f;
		return s;
	}

	static UIBoxChildSpec Auto()
	{
		return Flex(1.0f);
	}
};


// -----------------------------------------------------------------------------
// UIBoxLayout
// Owns outer rect, orientation, padding, spacing, and a list of child specs.
// Call Solve() to fill an output vector with one Rect2D per spec, in order.
// -----------------------------------------------------------------------------
struct UIBoxLayout
{
	int x = 0;
	int y = 0;
	int w = 0;
	int h = 0;

	int padLeft = 0;
	int padRight = 0;
	int padTop = 0;
	int padBottom = 0;

	int spacing = 0;

	UIBoxOrientation orientation = UIBoxOrientation::Vertical;

	std::vector<UIBoxChildSpec> children;


	UIBoxLayout() = default;

	UIBoxLayout(UIBoxOrientation o, int inX, int inY, int inW, int inH)
		: x(inX), y(inY), w(inW), h(inH), orientation(o)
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

	void SetSpacing(int value) { spacing = (value > 0) ? value : 0; }
	void SetOrientation(UIBoxOrientation o) { orientation = o; }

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

	Rect2D OuterRect() const
	{
		return Rect2D((float)x, (float)y, (float)w, (float)h);
	}

	Rect2D InnerRect() const
	{
		return Rect2D((float)InnerX(), (float)InnerY(),
			(float)InnerW(), (float)InnerH());
	}

	// -------------------------------------------------------------------------
	// Solve
	//
	// Given the current rect, padding, spacing, orientation and children, fill
	// 'out' with child rects in the same order. Safe on empty children (clears
	// out and returns). Main-axis clamping honors minSize/maxSize, cross axis
	// always stretches to InnerW / InnerH.
	// -------------------------------------------------------------------------
	void Solve(std::vector<Rect2D>& out) const
	{
		out.clear();

		const int count = (int)children.size();
		if (count <= 0)
			return;

		out.resize(count);

		const bool horizontal = (orientation == UIBoxOrientation::Horizontal);
		const int innerMain  = horizontal ? InnerW() : InnerH();
		const int innerCross = horizontal ? InnerH() : InnerW();

		// Total spacing consumed between children.
		const int totalSpacing = (count > 1) ? (spacing * (count - 1)) : 0;

		int availableMain = innerMain - totalSpacing;
		if (availableMain < 0)
			availableMain = 0;

		// ---------------------------------------------------------------------
		// Pass 1: allocate fixed-size children directly, and sum flex weights.
		// ---------------------------------------------------------------------
		std::vector<int> sizes(count, 0);
		std::vector<bool> locked(count, false); // fixed OR clamped OR resolved

		float totalWeight = 0.0f;
		int fixedUsed = 0;

		for (int i = 0; i < count; ++i)
		{
			const UIBoxChildSpec& s = children[i];
			if (s.fixedSize > 0)
			{
				int v = s.fixedSize;
				if (s.minSize > 0 && v < s.minSize) v = s.minSize;
				if (s.maxSize > 0 && v > s.maxSize) v = s.maxSize;
				sizes[i] = v;
				locked[i] = true;
				fixedUsed += v;
			}
			else
			{
				float w_ = (s.weight > 0.0f) ? s.weight : 1.0f;
				totalWeight += w_;
			}
		}

		int flexBudget = availableMain - fixedUsed;
		if (flexBudget < 0) flexBudget = 0;

		// ---------------------------------------------------------------------
		// Pass 2: distribute flex budget by weight, clamp to min/max. Any
		// clamp either removes surplus from the budget (shrink below min is
		// impossible -> we must raise child up; any extra goes out of flex)
		// or returns surplus to the pool (clamp to max). Iterate until no
		// more clamps trigger, or until every flex child is locked.
		// ---------------------------------------------------------------------
		bool changed = true;
		int iter = 0;
		const int maxIter = count + 2; // bounded: at most one lock per child

		while (changed && iter++ < maxIter)
		{
			changed = false;

			// Recompute remaining weight across *unlocked* flex children.
			float remainingWeight = 0.0f;
			for (int i = 0; i < count; ++i)
			{
				if (locked[i]) continue;
				const UIBoxChildSpec& s = children[i];
				if (s.fixedSize > 0) continue; // already locked above
				float w_ = (s.weight > 0.0f) ? s.weight : 1.0f;
				remainingWeight += w_;
			}

			if (remainingWeight <= 0.0f)
				break;

			// Tentative slice per unit weight.
			const float sliceUnit = (float)flexBudget / remainingWeight;

			for (int i = 0; i < count; ++i)
			{
				if (locked[i]) continue;
				const UIBoxChildSpec& s = children[i];
				if (s.fixedSize > 0) continue;

				float w_ = (s.weight > 0.0f) ? s.weight : 1.0f;
				int size = (int)(sliceUnit * w_);
				if (size < 0) size = 0;

				bool clampedHere = false;

				if (s.minSize > 0 && size < s.minSize)
				{
					size = s.minSize;
					clampedHere = true;
				}
				else if (s.maxSize > 0 && size > s.maxSize)
				{
					size = s.maxSize;
					clampedHere = true;
				}

				if (clampedHere)
				{
					sizes[i] = size;
					locked[i] = true;
					flexBudget -= size;
					if (flexBudget < 0) flexBudget = 0;
					changed = true;
				}
			}
		}

		// Final pass: anyone still unlocked gets their proportional slice
		// from whatever budget is left, no further clamping.
		float finalWeight = 0.0f;
		for (int i = 0; i < count; ++i)
		{
			if (locked[i]) continue;
			const UIBoxChildSpec& s = children[i];
			if (s.fixedSize > 0) continue;
			float w_ = (s.weight > 0.0f) ? s.weight : 1.0f;
			finalWeight += w_;
		}

		if (finalWeight > 0.0f && flexBudget > 0)
		{
			const float sliceUnit = (float)flexBudget / finalWeight;
			int distributed = 0;
			int lastUnlocked = -1;

			for (int i = 0; i < count; ++i)
			{
				if (locked[i]) continue;
				const UIBoxChildSpec& s = children[i];
				if (s.fixedSize > 0) continue;

				float w_ = (s.weight > 0.0f) ? s.weight : 1.0f;
				int size = (int)(sliceUnit * w_);
				if (size < 0) size = 0;
				sizes[i] = size;
				distributed += size;
				lastUnlocked = i;
			}

			// Absorb integer rounding leftovers into the last flex child so
			// the row / column fills exactly, no 1-pixel gap at the end.
			if (lastUnlocked >= 0 && distributed < flexBudget)
			{
				sizes[lastUnlocked] += (flexBudget - distributed);
			}
		}
		else
		{
			// No flex children left (all either fixed or clamped-locked).
			// Nothing more to distribute -- sizes[] already holds the final
			// values for everyone.
		}

		// ---------------------------------------------------------------------
		// Pass 3: lay out rects along the main axis.
		// ---------------------------------------------------------------------
		const int startMain = horizontal ? InnerX() : InnerY();
		const int crossX    = InnerX();
		const int crossY    = InnerY();

		int cursor = startMain;
		for (int i = 0; i < count; ++i)
		{
			const int main = sizes[i];

			if (horizontal)
			{
				out[i] = Rect2D(
					(float)cursor,
					(float)crossY,
					(float)main,
					(float)innerCross);
			}
			else
			{
				out[i] = Rect2D(
					(float)crossX,
					(float)cursor,
					(float)innerCross,
					(float)main);
			}

			cursor += main;
			if (i + 1 < count)
				cursor += spacing;
		}
	}
};

#endif // UI_BOX_LAYOUT_H
