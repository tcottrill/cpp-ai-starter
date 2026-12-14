// SPDX-License-Identifier: MIT
#pragma once

#ifndef UI_BOX_H
#define UI_BOX_H

#include <functional>
#include <string>
#include <vector>

#include "rect2d.h"
#include "ui_box_layout.h"
#include "ui_element.h"

class UIDrawList;
struct UIInputState;
struct UITheme;


// -----------------------------------------------------------------------------
// ui_box.h
//
// UIVBox / UIHBox: container widgets that auto-lay-out their child widgets
// using UIBoxLayout. Analogous to Qt's QVBoxLayout/QHBoxLayout or GTK's
// GtkBox, but embedded in this project's UIElement-based widget model.
//
// Design
// ------
//  - A box owns a UIElement (so it has hit state, can be disabled, etc.).
//  - A box owns a list of UIBoxChild entries. Each entry points to something
//    updatable: either a custom update thunk (function<void(const Rect2D&)>),
//    or another nested UIBox (for box-in-box composition).
//  - Per-frame, the box solves its layout (UIBoxLayout::Solve), then visits
//    each child in order, assigns the solved rect, and calls its update.
//  - Chrome: a box can optionally draw a panel backing, title bar, and/or
//    footer -- the same way GameTextPanel / UIPanelLayout did. This lets
//    you use a box as a drop-in replacement for the existing panels.
//
// Why `std::function<void(const Rect2D&)>` for the thunk?
// -------------------------------------------------------
// The project's widgets (UIButton, UICheckbox, ...) don't share a common
// base beyond UIElement, and their update signatures differ because some
// need a UITheme, some need a font, etc. A single base-class virtual Update
// would require either rewriting every widget or wrapping them all. The
// thunk approach is the smallest change that works: the caller writes
//
//     box.AddChild(UIBoxChildSpec::Fixed(30), [&](const Rect2D& r) {
//         myBtn.element.rect = r;
//         UIButton_Update(myBtn, drawList, ui, theme);
//     });
//
// and the box doesn't need to know what kind of widget it contains.
//
// For nested boxes there is a dedicated AddChild(UIBox&) overload so that
// children can participate in hover/focus propagation without making every
// widget carry a virtual interface.
// -----------------------------------------------------------------------------


struct UIBox; // forward


// -----------------------------------------------------------------------------
// UIBoxChild
// One entry in a box's children list. Either:
//   - a thunk the box calls with the solved rect (most widgets), OR
//   - a pointer to another UIBox (for nested layouts).
// Exactly one of these is used; the other is left empty/null.
// -----------------------------------------------------------------------------
struct UIBoxChild
{
	UIBoxChildSpec spec;

	// For generic-widget children. Receives the solved rect; widget is
	// responsible for running its own _Update and emitting its visuals.
	std::function<void(const Rect2D&)> update;

	// For nested boxes. If non-null, the parent box will set
	// nestedBox->element.rect = solved rect, then call UIBox_Update on it.
	UIBox* nestedBox = nullptr;

	// Optional human-readable tag for debugging / logs.
	std::string name;
};


// -----------------------------------------------------------------------------
// UIBoxChrome
// Optional panel-style decoration for a box: background, border, title bar,
// footer. Zero-initialized = no chrome (invisible container). Set any of the
// fields to opt in.
//
// When chrome is present, the inner layout area used by UIBoxLayout shrinks
// automatically to exclude title + footer + chrome padding. Callers should
// NOT also set padding on the layout itself to compensate; the box handles
// that math.
// -----------------------------------------------------------------------------
struct UIBoxChrome
{
	// When true, the box draws its panel backing (theme.panel.colors.normalFill,
	// plus border). When false, the box is invisible and only holds layout.
	bool drawBacking = false;

	// Title bar (top slice, above children). Zero height = no title drawn.
	std::string title;
	int titleHeight = 0;

	// Footer (bottom slice, below children). Zero height = no footer drawn.
	std::string footer;
	int footerHeight = 0;

	// Chrome padding: inset applied between the outer rect and the area the
	// layout solver operates in. This is *separate* from any padding the
	// layout itself declares -- think of it as margin inside the panel
	// border, not inside the content.
	int padLeft = 12;
	int padRight = 12;
	int padTop = 12;
	int padBottom = 12;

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

	// Per-box brightness multiplier applied to the chrome's fill + border
	// RGB at draw time. 1.0 = use the theme color as-is. < 1.0 darkens; > 1.0
	// lightens. Alpha is untouched so the user can keep the panel fully
	// opaque while two stacked boxes shade differently.
	//
	// Use this when nested panels need to read as distinct surfaces of the
	// same hue (e.g. outer wrapper at 1.0, inner tab container at 0.85).
	// Without it the only way to get the effect was to stack two semi-
	// transparent panels and let alpha compositing accidentally darken the
	// overlap, which made the visual depend on background color and on
	// child-order rather than on an explicit value.
	float chromeBrightness = 1.0f;
};


// -----------------------------------------------------------------------------
// UIBox
//
// Main container. Holds layout config, children, and optional chrome. One
// struct is used for both vertical and horizontal variants; orientation is
// a field. UIVBox / UIHBox below are thin helpers that pre-set orientation.
// -----------------------------------------------------------------------------
struct UIBox
{
	// Shared base state: rect, id, name, enabled, hover, press, focus, etc.
	// The parent (or the caller for the root box) sets element.rect; the box
	// propagates solved rects to its children from there.
	UIElement element;

	UIBoxOrientation orientation = UIBoxOrientation::Vertical;

	// Spacing between children along the main axis.
	int spacing = 6;

	// Padding of the layout solver itself. This is inside the chrome padding.
	// Leaving it at zero and using chrome.pad* is the usual pattern for a
	// "panel with a vbox inside" setup; set it directly when you want a
	// chrome-less box that still indents its contents.
	int padLeft = 0;
	int padRight = 0;
	int padTop = 0;
	int padBottom = 0;

	// Optional panel-style decoration. See UIBoxChrome.
	UIBoxChrome chrome;

	// Children, added via AddChild(...). Order == draw order == layout order.
	std::vector<UIBoxChild> children;

	// ---- Callbacks (all optional) ----

	using Callback = std::function<void(const UIBox&)>;

	Callback onHoverEnter;
	Callback onHoverExit;


	// -------------------------------------------------------------------------
	// Mutators: builder-style helpers for common setup.
	// -------------------------------------------------------------------------
	void SetOrientation(UIBoxOrientation o) { orientation = o; }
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

	// -------------------------------------------------------------------------
	// AddChild overloads.
	//
	// 1) Generic widget via thunk: caller provides a function that receives
	//    the solved rect and runs the widget's own _Update.
	// 2) Nested box: the parent assigns the solved rect and recurses.
	// 3) Spacer: a child with no update at all; reserves space.
	// -------------------------------------------------------------------------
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
		// no update, no nested box: pure empty slot
		children.push_back(std::move(c));
	}

	void AddFlexSpacer(float weight = 1.0f)
	{
		UIBoxChild c;
		c.spec = UIBoxChildSpec::Flex(weight);
		children.push_back(std::move(c));
	}

	void ClearChildren()
	{
		children.clear();
	}
};


// -----------------------------------------------------------------------------
// UIBox_Update
//
// Per-frame processing:
//   1. Run UIElement_Update on the box itself (hover, edge events).
//   2. Fire any box-level callbacks.
//   3. If chrome is enabled, emit the panel backing + title + footer.
//   4. Build a UIBoxLayout inside the (chrome-adjusted) inner area, solve it.
//   5. For each child: assign the solved rect and either call its thunk or
//      recurse into the nested box.
//
// The box's own rect must be set by the caller (or by its parent box) before
// this call. Root boxes need the caller to set element.rect each frame or
// once (if the layout is static).
// -----------------------------------------------------------------------------
void UIBox_Update(UIBox& box,
	UIDrawList& drawList,
	const UIInputState& ui,
	const UITheme& theme);


// -----------------------------------------------------------------------------
// UIVBox / UIHBox
// Thin wrappers that default orientation. Kept as separate structs (rather
// than typedefs) so the constructor can set the default; callers can use
// either UIVBox / UIHBox for intent or UIBox directly when the orientation
// changes at runtime.
// -----------------------------------------------------------------------------
struct UIVBox : public UIBox
{
	UIVBox()
	{
		orientation = UIBoxOrientation::Vertical;
	}
};

struct UIHBox : public UIBox
{
	UIHBox()
	{
		orientation = UIBoxOrientation::Horizontal;
	}
};


#endif // UI_BOX_H
