// SPDX-License-Identifier: MIT
#include "ui_scroll_box.h"

#include "ui_box.h"
#include "ui_draw.h"
#include "ui_input.h"
#include "ui_theme.h"


namespace
{
	// -------------------------------------------------------------------------
	// EstimateContentHeight
	// Sums fixed-size main-axis contributions to produce the total content
	// height. Flex children are treated as 0-height (they'd be meaningless
	// inside a scrollbox -- they'd want to be infinitely tall). Spacing
	// between children is added between every pair.
	//
	// Returns at least the viewport height so we never report a smaller
	// content size than the viewport itself, which would confuse the
	// scrollbar's "content fits" check.
	// -------------------------------------------------------------------------
	float EstimateContentHeight(const UIScrollBox& box,
		float innerHeight,
		int   spacing)
	{
		const int count = (int)box.children.size();
		if (count <= 0)
			return innerHeight;

		float total = 0.0f;
		int spacedPairs = 0;

		for (int i = 0; i < count; ++i)
		{
			const UIBoxChildSpec& s = box.children[i].spec;

			int h = 0;
			if (s.fixedSize > 0)
				h = s.fixedSize;
			else if (s.minSize > 0)
				h = s.minSize;
			// else: flex, contributes 0. (Flex children inside a scrollbox
			// are meaningless; they'd want infinite height. We just don't
			// allocate for them.)

			total += (float)h;
			if (i + 1 < count)
				spacedPairs++;
		}

		total += (float)spacing * (float)spacedPairs;

		if (total < innerHeight)
			total = innerHeight;

		return total;
	}

	// -------------------------------------------------------------------------
	// RectsIntersect
	// True if two rects have any positive-area overlap.
	// -------------------------------------------------------------------------
	bool RectsIntersect(const Rect2D& a, const Rect2D& b)
	{
		if (a.width <= 0.0f || a.height <= 0.0f) return false;
		if (b.width <= 0.0f || b.height <= 0.0f) return false;
		return !(a.x + a.width  <= b.x
		      || b.x + b.width  <= a.x
		      || a.y + a.height <= b.y
		      || b.y + b.height <= a.y);
	}
}


// -----------------------------------------------------------------------------
// UIScrollBox_Update
// -----------------------------------------------------------------------------
void UIScrollBox_Update(UIScrollBox& box,
	UIDrawList& drawList,
	const UIInputState& ui,
	const UITheme& theme)
{
	// -------------------------------------------------------------------------
	// Step 1: viewport and content-area rects.
	// -------------------------------------------------------------------------
	UIElement_Update(box.element, ui);   // so box.element.hovered is current

	const Rect2D viewport = box.element.rect;
	if (viewport.width <= 0.0f || viewport.height <= 0.0f)
		return;

	// Scrollbar gutter width: per-box override wins, otherwise inherit from
	// the active theme. UIScrollBoxStyle::scrollbarWidth defaults to 0 to
	// opt into the inheritance.
	const float sbW   = (box.style.scrollbarWidth > 0.0f)
	                    ? box.style.scrollbarWidth
	                    : theme.scrollbar.width;
	const float sbGap = box.style.scrollbarGap;

	// Reserve the scrollbar column on the right. If showScrollbarAlways is
	// false and content fits, we'll reclaim this space below.
	Rect2D contentArea(
		viewport.x + (float)box.padLeft,
		viewport.y + (float)box.padTop,
		viewport.width - (float)(box.padLeft + box.padRight) - sbW - sbGap,
		viewport.height - (float)(box.padTop + box.padBottom));

	if (contentArea.width  < 0.0f) contentArea.width  = 0.0f;
	if (contentArea.height < 0.0f) contentArea.height = 0.0f;

	// -------------------------------------------------------------------------
	// Step 2: estimate total content height from child specs.
	// -------------------------------------------------------------------------
	const float contentH = EstimateContentHeight(box, contentArea.height, box.spacing);

	// Decide whether to keep the scrollbar column reserved. If content fits
	// and the caller didn't force showScrollbarAlways, give the width back
	// to the content and skip scrollbar input/drawing.
	const bool scrollable = contentH > contentArea.height;
	const bool showScrollbar = scrollable || box.style.showScrollbarAlways;

	if (!showScrollbar)
	{
		// Reclaim the column -- no scrollbar means content uses full width.
		contentArea.width = viewport.width
			- (float)(box.padLeft + box.padRight);
	}

	// -------------------------------------------------------------------------
	// Step 3: solve layout at (contentArea.x, contentArea.y - scrollY) with
	// (contentArea.width, contentH). Children emerge at their real screen
	// positions after scroll translation is baked in.
	// -------------------------------------------------------------------------
	UIBoxLayout layout(UIBoxOrientation::Vertical,
		(int)contentArea.x,
		(int)(contentArea.y - box.scrollState.scrollY),
		(int)contentArea.width,
		(int)contentH);

	layout.SetSpacing(box.spacing);
	// padding was already applied to contentArea above; don't double it.

	layout.children.reserve(box.children.size());
	for (const UIBoxChild& c : box.children)
		layout.children.push_back(c.spec);

	std::vector<Rect2D> solved;
	solved.reserve(box.children.size());
	layout.Solve(solved);

	// -------------------------------------------------------------------------
	// Step 4: push a clip rect around the viewport's content area so
	// children drawn partially outside the viewport get cleanly cut off.
	// All child updates happen inside this clip scope.
	// -------------------------------------------------------------------------
	drawList.PushClip(
		Rect2D(contentArea.x, viewport.y,
			contentArea.width, viewport.height),
		UIDrawLayer::Content, 0);

	// -------------------------------------------------------------------------
	// Step 5: walk children. Skip update for children whose rect is entirely
	// outside the viewport -- their widgets would false-positive hover/click
	// against the mouse in unrelated screen regions because a shifted rect
	// lands there. Visible (even partially) children update normally; their
	// own rect is in real screen space so widget code needs no awareness of
	// scrolling.
	// -------------------------------------------------------------------------
	{
		UIInputClipScope hitClip(ui, UIRect{ (int)contentArea.x, (int)viewport.y,
			(int)contentArea.width, (int)viewport.height });
		const int count = (int)box.children.size();
		for (int i = 0; i < count; ++i)
		{
			UIBoxChild& child = box.children[i];
			const Rect2D r = solved[i];

			// Fully hidden children are not updated. Partially visible children
			// use the hit clip above so their hidden portion cannot receive clicks.
			if (!RectsIntersect(r, viewport))
				continue;

			if (child.nestedBox)
			{
				child.nestedBox->element.rect = r;
				UIBox_Update(*child.nestedBox, drawList, ui, theme);
			}
			else if (child.update)
			{
				child.update(r);
			}
		}
	}
	drawList.PopClip(UIDrawLayer::Content, 0);

	// -------------------------------------------------------------------------
	// Step 6: scrollbar input + draw. Only when we reserved a column for it.
	// -------------------------------------------------------------------------
	if (showScrollbar)
	{
		UIScrollbarLayout sbLayout;
		sbLayout.trackRect = Rect2D(
			viewport.x + viewport.width - (float)box.padRight - sbW,
			viewport.y + (float)box.padTop,
			sbW,
			viewport.height - (float)(box.padTop + box.padBottom));
		sbLayout.contentHeight = contentH;
		sbLayout.viewHeight    = contentArea.height;

		// Wheel scrolling gets the viewport as the "body rect" so wheeling
		// anywhere over the content area (not just the scrollbar track)
		// scrolls it. That matches what every OS scrollbox does.
		const Rect2D wheelBody = viewport;

		UIScrollbar_HandleInput(box.scrollState, ui,
			sbLayout, box.scrollStyle, theme,
			&wheelBody, nullptr);

		UIScrollbar_Emit(drawList, box.scrollState,
			sbLayout, box.scrollStyle, theme, ui,
			UIDrawLayer::ContentFront, 10);
	}
}


// -----------------------------------------------------------------------------
// Scroll-follows-focus helpers (see ui_scroll_box.h)
// -----------------------------------------------------------------------------
namespace
{
	int ChildMainSize(const UIBoxChildSpec& s)
	{
		if (s.fixedSize > 0) return s.fixedSize;
		if (s.minSize > 0)   return s.minSize;
		return 0;
	}
}

float UIScrollBox_ChildTop(const UIScrollBox& box, int index, float* outHeight)
{
	const int count = (int)box.children.size();
	if (index < 0 || index >= count)
		return -1.0f;
	float y = 0.0f;
	for (int i = 0; i < index; ++i)
		y += (float)ChildMainSize(box.children[i].spec) + (float)box.spacing;
	if (outHeight)
		*outHeight = (float)ChildMainSize(box.children[index].spec);
	return y;
}

bool UIScrollBox_ScrollChildIntoView(UIScrollBox& box, int index)
{
	float h = 0.0f;
	const float top = UIScrollBox_ChildTop(box, index, &h);
	if (top < 0.0f)
		return false;
	const float viewH = box.element.rect.height - (float)(box.padTop + box.padBottom);
	if (viewH <= 0.0f)
		return false;

	// Total content height, without the "at least the viewport" inflation.
	float total = 0.0f;
	const int count = (int)box.children.size();
	for (int i = 0; i < count; ++i)
	{
		total += (float)ChildMainSize(box.children[i].spec);
		if (i + 1 < count) total += (float)box.spacing;
	}
	float maxScroll = total - viewH;
	if (maxScroll < 0.0f) maxScroll = 0.0f;

	float y = box.scrollState.scrollY;
	if (top < y)                  y = top;
	else if (top + h > y + viewH) y = top + h - viewH;
	if (y > maxScroll) y = maxScroll;
	if (y < 0.0f)      y = 0.0f;

	if (y == box.scrollState.scrollY)
		return false;
	box.scrollState.scrollY = y;
	return true;
}
