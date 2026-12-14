// SPDX-License-Identifier: MIT
#pragma once

#ifndef UI_SCROLL_BOX_H
#define UI_SCROLL_BOX_H

#include <functional>
#include <string>
#include <vector>

#include "rect2d.h"
#include "ui_box.h"            // full UIBoxChild / UIBoxChildSpec / UIBox defs;
                               // required for std::vector<UIBoxChild> below
                               // and for the UIBox& nested-child overload.
#include "ui_element.h"
#include "ui_scrollbar.h"

class UIDrawList;
struct UIInputState;
struct UITheme;


// -----------------------------------------------------------------------------
// ui_scroll_box.h
//
// UIScrollBox: vertical scrollable container. Behaves like UIVBox (stacks
// children top-to-bottom using UIBoxLayout), but when the combined height of
// children exceeds the container's visible height, children can be scrolled
// into view. A UIScrollbar sits on the right edge of the viewport with
// wheel / drag / page-click support (all inherited from ui_scrollbar.h).
//
// Design notes
// ------------
//  - Not a subclass of UIVBox. Scrolling changes enough (viewport vs content,
//    scrollbar column, clip rect, input gating) that sharing code would be
//    awkward. Instead, UIScrollBox uses the same UIBoxLayout solver and the
//    same UIBoxChild descriptor type as UIVBox, so call-site code reads
//    identically: AddChild(spec, thunk), AddChild(spec, nestedBox), etc.
//  - Vertical-only in v1. Horizontal and bidirectional scrolling are future
//    work; they don't fit the settings-screen use case we're building for.
//  - Content height is measured AFTER layout, from the solved child rects.
//    No caller-supplied estimate. That means children with dynamic sizes
//    (e.g., a nested box whose children change count) "just work" -- the
//    scroll range updates next frame automatically.
//  - Mouse wheel only scrolls when the cursor is over the viewport, so
//    wheel in one scroll box doesn't accidentally drive another.
//  - Child rects are solved at full content height, then translated down by
//    -scrollY before being handed to the child update. That keeps the widget
//    model simple: each widget's rect is always in real screen space, so
//    hit-testing and drawing work without any "scroll transform" awareness
//    inside the widget.
//  - Children whose translated rect falls entirely outside the viewport are
//    still update-called (so their animation state stays current), but their
//    element.enabled is temporarily forced off for the call to keep them
//    from stealing hover/click from on-screen widgets when the mouse happens
//    to be over their off-screen screen-space rect. See UIScrollBox_Update.
// -----------------------------------------------------------------------------


struct UIScrollBoxStyle
{
	// Width of the scrollbar column on the right edge of the viewport. The
	// scrollbar track lives inside this; content area = viewportRect minus
	// this width (minus a small gap).
	//
	// 0 = inherit from theme.scrollbar.width (the recommended default so a
	// theme like kenney that bumps scrollbar.width to 32 propagates here
	// automatically). Set to a positive value only when this particular
	// scroll box needs a width different from the active theme's.
	float scrollbarWidth = 0.0f;

	// Gap between content's right edge and the scrollbar track.
	float scrollbarGap = 4.0f;

	// When true, the scrollbar track is still drawn when content fits inside
	// the viewport (scrollable == false). When false, the track is hidden
	// entirely in that case and the content gets the full viewport width.
	// Defaulting to false so "doesn't need scrolling" looks clean.
	bool showScrollbarAlways = false;
};


// -----------------------------------------------------------------------------
// UIScrollBox
// -----------------------------------------------------------------------------
struct UIScrollBox
{
	// Shared base state: the box's *viewport* rect. Children are laid out
	// inside this rect's width and a content height >= its height.
	UIElement element;

	// Layout-axis spacing between children (same meaning as UIVBox.spacing).
	int spacing = 6;

	// Inner padding inside the viewport, before layout starts. Equivalent to
	// UIBox::pad*. Same semantics.
	int padLeft = 0;
	int padRight = 0;
	int padTop = 0;
	int padBottom = 0;

	// Children, in order. Reuse the UIBox descriptor so thunk / nested-box
	// hand-off code is identical to UIVBox.
	std::vector<UIBoxChild> children;

	// Style + scrollbar state.
	UIScrollBoxStyle    style;
	UIScrollbarState    scrollState;
	UIScrollbarStyle    scrollStyle;


	// ---- Builder helpers (mirror UIBox API) ----
	void SetSpacing(int v) { spacing = (v > 0) ? v : 0; }

	void SetPadding(int all)
	{
		padLeft = padRight = padTop = padBottom = all;
	}

	void SetPadding(int horizontal, int vertical)
	{
		padLeft = padRight = horizontal;
		padTop = padBottom = vertical;
	}

	void SetPadding(int left, int top, int right, int bottom)
	{
		padLeft = left;
		padTop = top;
		padRight = right;
		padBottom = bottom;
	}

	void AddChild(const UIBoxChildSpec& spec,
		std::function<void(const Rect2D&)> updater,
		const std::string& name = "")
	{
		UIBoxChild c;
		c.spec = spec;
		c.update = std::move(updater);
		c.name = name;
		children.push_back(std::move(c));
	}

	void AddChild(const UIBoxChildSpec& spec, UIBox& nested,
		const std::string& name = "")
	{
		UIBoxChild c;
		c.spec = spec;
		c.nestedBox = &nested;
		c.name = name;
		children.push_back(std::move(c));
	}

	void AddSpacer(int fixedSize)
	{
		UIBoxChild c;
		c.spec = UIBoxChildSpec::Fixed(fixedSize);
		children.push_back(std::move(c));
	}

	void ClearChildren()
	{
		children.clear();
	}

	// ---- Scroll state helpers ----
	float GetScrollY() const { return scrollState.scrollY; }
	void  SetScrollY(float y) { scrollState.scrollY = (y < 0.0f) ? 0.0f : y; }
	void  ScrollToTop()       { scrollState.scrollY = 0.0f; }
};


// -----------------------------------------------------------------------------
// UIScrollBox_Update
//
// Per-frame processing:
//   1. Compute viewport and content-area rects (content area = viewport minus
//      scrollbar column).
//   2. Sum each child's fixed-size contribution to produce a "content height
//      estimate." For flex children there's nothing to size, so they collapse
//      to their minSize (often 0) -- flex children don't make sense inside a
//      scrollbox (they'd fill infinity). Treat flex as "minSize or 0."
//   3. Solve the UIBoxLayout at full content-area width + computed content
//      height. That gives each child a rect positioned inside the content
//      area.
//   4. Translate every solved rect down by -scrollY, hand the translated rect
//      to the child's update (or nested box). Children whose translated rect
//      falls outside the viewport still get update-called, but with enabled
//      temporarily forced off for that call, so they don't steal hover/click
//      from on-screen widgets at the same screen Y.
//   5. Push a draw-list clip around the content area so any children that
//      render slightly outside the viewport get visually clipped cleanly.
//   6. Drive the scrollbar (drag/wheel/page-click) via UIScrollbar_HandleInput,
//      then emit the track and thumb via UIScrollbar_Emit.
// -----------------------------------------------------------------------------
void UIScrollBox_Update(UIScrollBox& box,
	UIDrawList& drawList,
	const UIInputState& ui,
	const UITheme& theme);


// -----------------------------------------------------------------------------
// Scroll-follows-focus helpers (opt-in; UIScrollBox_Update does not call them).
//
// Child geometry comes from the child specs (fixed or min size plus spacing),
// the same arithmetic the layout uses, NOT from any element rect: children
// scrolled out of view are culled and their element rects are stale.
//
// UIScrollBox_ChildTop      top of child `index` in content coordinates (0 =
//                           top of the content area); *outHeight gets its
//                           height. Returns -1 for a bad index.
// UIScrollBox_ScrollChildIntoView
//                           moves scrollY the least amount that makes the whole
//                           child visible inside the viewport (as sized by the
//                           last UIScrollBox_Update). Does nothing, and returns
//                           false, when the child is already fully visible or
//                           the viewport has no size yet. Call it only when the
//                           focused child CHANGED, so the mouse wheel keeps
//                           working in between.
// -----------------------------------------------------------------------------
float UIScrollBox_ChildTop(const UIScrollBox& box, int index, float* outHeight = nullptr);
bool  UIScrollBox_ScrollChildIntoView(UIScrollBox& box, int index);


#endif // UI_SCROLL_BOX_H
