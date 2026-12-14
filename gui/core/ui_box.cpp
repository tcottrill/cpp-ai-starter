// SPDX-License-Identifier: MIT
#include "ui_box.h"

#include "ui_draw.h"
#include "ui_input.h"
#include "ui_theme.h"


namespace
{
	// -------------------------------------------------------------------------
	// EmitChrome
	// Draws the optional panel backing, title bar, and footer for a box.
	// Mirrors the look used by UIEmitPanelBacking / UIEmitPanelTitle /
	// UIEmitPanelFooter from ui_widgets.h, but inlined here to avoid pulling
	// in the entire widget header for one draw.
	// -------------------------------------------------------------------------
	void EmitChrome(UIDrawList& list, const UIBox& box, const UITheme& theme)
	{
		const UIBoxChrome& chrome = box.chrome;
		if (!chrome.drawBacking
			&& chrome.title.empty()
			&& chrome.footer.empty())
		{
			return;
		}

		const Rect2D outer = box.element.rect;

		if (chrome.drawBacking)
		{
			// Use Normal state unconditionally. A UIBox's chrome is container
			// decoration, not a hoverable widget -- its rect typically covers
			// hundreds of pixels and reports "hovered" the moment the cursor
			// enters. If we swapped to hoveredFill here the backing would
			// vanish (or change color) whenever the user moves the mouse
			// anywhere in the panel, which looks like a rendering glitch.
			//
			// Callers that want visual hover feedback on an actual clickable
			// panel can layer their own AddRect on top using box.element.hovered.
			const UIVisualState vs = UIVisualState::Normal;

			// Per-box brightness multiplier. RGB scaled, alpha preserved so
			// opaque panels stay opaque. Clamped non-negative so a typo can't
			// produce negative color.
			float b = chrome.chromeBrightness;
			if (b < 0.0f) b = 0.0f;

			Vec4 fill = theme.panel.colors.FillFor(vs);
			fill.x *= b;
			fill.y *= b;
			fill.z *= b;
			if (fill.w > 0.0f)
				list.AddRect(outer, fill, UIDrawLayer::PanelBack, 0);

			if (theme.panel.borderThickness > 0.0f)
			{
				Vec4 border = theme.panel.colors.BorderFor(vs);
				border.x *= b;
				border.y *= b;
				border.z *= b;
				list.AddBorder(
					outer,
					border,
					theme.panel.borderThickness,
					UIDrawLayer::PanelChrome,
					0);
			}
		}

		// Title bar sits at the top of the padded area.
		if (!chrome.title.empty() && chrome.titleHeight > 0)
		{
			Rect2D titleRect(
				outer.x + (float)chrome.padLeft,
				outer.y + (float)chrome.padTop,
				outer.width - (float)(chrome.padLeft + chrome.padRight),
				(float)chrome.titleHeight);

			if (titleRect.width < 0.0f) titleRect.width = 0.0f;

			UITextStyle s;
			s.role = UITextRole::Title;
			s.color = theme.titleText;
			s.align = UITextAlign::Center;
			s.vAlign = UITextVAlign::Middle;
			s.flags = UI_TEXT_CLIP;

			list.AddText(titleRect, chrome.title, s,
				UIDrawLayer::ContentFront, 0);
		}

		// Footer sits at the bottom of the padded area.
		if (!chrome.footer.empty() && chrome.footerHeight > 0)
		{
			Rect2D footerRect(
				outer.x + (float)chrome.padLeft,
				outer.y + outer.height
					- (float)chrome.padBottom
					- (float)chrome.footerHeight,
				outer.width - (float)(chrome.padLeft + chrome.padRight),
				(float)chrome.footerHeight);

			if (footerRect.width < 0.0f) footerRect.width = 0.0f;

			UITextStyle s;
			s.role = UITextRole::Footer;
			s.color = theme.footerText;
			s.align = UITextAlign::Center;
			s.vAlign = UITextVAlign::Middle;
			s.flags = UI_TEXT_CLIP;

			list.AddText(footerRect, chrome.footer, s,
				UIDrawLayer::ContentFront, 0);
		}
	}

	// -------------------------------------------------------------------------
	// MakeInnerLayoutRect
	// Returns the rect that the UIBoxLayout solver should operate in, after
	// chrome padding + title bar + footer have been carved out. The box's
	// own padLeft/padTop/... are applied by the solver itself, not here.
	// -------------------------------------------------------------------------
	Rect2D MakeInnerLayoutRect(const UIBox& box)
	{
		const UIBoxChrome& chrome = box.chrome;
		const Rect2D outer = box.element.rect;

		const bool hasChrome = chrome.drawBacking
			|| !chrome.title.empty()
			|| !chrome.footer.empty();

		if (!hasChrome)
			return outer;

		const int titleUse = (chrome.titleHeight > 0 && !chrome.title.empty())
			? chrome.titleHeight : 0;
		const int footerUse = (chrome.footerHeight > 0 && !chrome.footer.empty())
			? chrome.footerHeight : 0;

		// Small gap between title/footer and content, matching UIPanelLayout's
		// "itemSpacing-after-title" convention. We hardcode 6px here; if
		// callers need a different value, expose it on UIBoxChrome later.
		const int titleGap = (titleUse > 0) ? 6 : 0;
		const int footerGap = (footerUse > 0) ? 6 : 0;

		float x = outer.x + (float)chrome.padLeft;
		float y = outer.y + (float)chrome.padTop + (float)(titleUse + titleGap);
		float w = outer.width - (float)(chrome.padLeft + chrome.padRight);
		float h = outer.height
			- (float)(chrome.padTop + chrome.padBottom)
			- (float)(titleUse + titleGap)
			- (float)(footerUse + footerGap);

		if (w < 0.0f) w = 0.0f;
		if (h < 0.0f) h = 0.0f;

		return Rect2D(x, y, w, h);
	}
}


// -----------------------------------------------------------------------------
// UIBox_Update
// -----------------------------------------------------------------------------
void UIBox_Update(UIBox& box,
	UIDrawList& drawList,
	const UIInputState& ui,
	const UITheme& theme)
{
	// Step 1: run the box's own UIElement so hover / edge flags are current.
	// Disabled boxes still propagate layout (children decide their own
	// enabled state); only input is gated.
	UIElement_Update(box.element, ui);

	// Step 2: fire box-level callbacks.
	if (box.element.hoverEntered && box.onHoverEnter) box.onHoverEnter(box);
	if (box.element.hoverExited  && box.onHoverExit)  box.onHoverExit(box);

	// Step 3: draw chrome (if any). Done before children so child visuals
	// land on top of backing / title / footer.
	EmitChrome(drawList, box, theme);

	// Step 4: solve layout inside the chrome-adjusted inner rect.
	const Rect2D inner = MakeInnerLayoutRect(box);

	UIBoxLayout layout(box.orientation,
		(int)inner.x, (int)inner.y,
		(int)inner.width, (int)inner.height);

	layout.SetPadding(
		box.padLeft, box.padTop,
		box.padRight, box.padBottom);
	layout.SetSpacing(box.spacing);

	// Mirror spec list from children.
	layout.children.reserve(box.children.size());
	for (const UIBoxChild& c : box.children)
		layout.children.push_back(c.spec);

	// Step 4: solve layout into a function-local vector. A thread_local static
	// vector would be faster but is unsafe here: UIBox_Update recurses into
	// nested boxes, and each recursive call would stomp the outer call's
	// solved rects. Local allocation is cheap in practice (the vector is
	// small and hot in the allocator) and guarantees correctness.
	std::vector<Rect2D> solved;
	solved.reserve(box.children.size());
	layout.Solve(solved);

	// Step 5: walk children in order, assigning rects and updating.
	const int count = (int)box.children.size();
	for (int i = 0; i < count; ++i)
	{
		UIBoxChild& child = box.children[i];
		// Copy (not reference) because nested UIBox_Update reads the same
		// stack frame's `solved` via the copy we made above, but child
		// update thunks could theoretically do anything.
		const Rect2D r = solved[i];

		if (child.nestedBox)
		{
			child.nestedBox->element.rect = r;
			UIBox_Update(*child.nestedBox, drawList, ui, theme);
		}
		else if (child.update)
		{
			child.update(r);
		}
		// else: pure spacer, nothing to do
	}
}
