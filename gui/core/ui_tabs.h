// SPDX-License-Identifier: MIT
#pragma once

#ifndef UI_TABS_H
#define UI_TABS_H

#include <functional>
#include <string>
#include <vector>

#include "rect2d.h"
#include "ui_element.h"

class UIDrawList;
struct UIInputState;
struct UITheme;

// Forward-declare FontHandle without pulling in winfont_gl4.h.
namespace winfont { struct Font; }
using FontHandle = winfont::Font*;


// -----------------------------------------------------------------------------
// ui_tabs.h
//
// UITabs: a tabbed container widget. The overall rect is split vertically
// into a tab strip (fixed height along the top) and a content area (the
// rest). Exactly one tab is selected at a time; that tab's content thunk
// is called each frame with the content rect.
//
// Design (mirrors existing widgets + boxes)
// -----------------------------------------
//  - Embeds a UIElement so it participates in hover/focus/enabled like every
//    other widget.
//  - Each tab owns an independent UIElement for per-tab hover/press/capture
//    state (same pattern as UIRadioGroup).
//  - Each tab has an optional "content updater" thunk that receives the
//    content rect. Use this to hook in a UIVBox / UIHBox / any widget --
//    the tabs widget does not care what the content is.
//  - Theme-drawn using theme.button.colors, with the selected tab rendered
//    using the Selected state so it reads as "the active one." The content
//    pane draws a panel-style backing so the tab visually docks onto it.
//
// Usage
// -----
//
//   static UITabs tabs;
//   static UIVBox pageGeneral, pageGraphics, pageAudio;
//
//   // once:
//   tabs.element.rect = Rect2D(40, 40, 600, 400);
//   tabs.font = g_uiFonts.ui;
//   tabs.AddTab("General",  [&](const Rect2D& r) {
//       pageGeneral.element.rect = r;
//       UIBox_Update(pageGeneral, drawList, ui, theme);
//   });
//   tabs.AddTab("Graphics", [&](const Rect2D& r) { ... });
//   tabs.AddTab("Audio",    [&](const Rect2D& r) { ... });
//
//   tabs.onChange = [](const UITabs& self) { ... };
//
//   // each frame:
//   UITabs_Update(tabs, drawList, ui, theme);
//
// -----------------------------------------------------------------------------


// -----------------------------------------------------------------------------
// UITabsStyle
// Layout knobs. Widths are auto-sized to fit each label when a font is
// supplied; paddings below control how much breathing room the label gets.
// -----------------------------------------------------------------------------
struct UITabsStyle
{
	// Height of the tab strip (top of the widget). The content pane fills
	// the remaining height.
	float tabHeight = 30.0f;

	// Padding left/right of the label when auto-sizing each tab. Only used
	// when a font is present and equalWidth is false.
	float tabPaddingH = 14.0f;

	// Minimum tab width. Labels measured narrower than this get padded to
	// this width so tiny tabs don't look like bare icons.
	float minTabWidth = 60.0f;

	// Gap between tabs along the strip. 0 = tabs touch edge-to-edge
	// (matches most desktop tab controls); >0 gives a small separator.
	float tabGap = 2.0f;

	// When true, every tab gets the same width: inner strip width divided
	// by tab count (minus gaps). Useful for full-width, uniform tab bars.
	bool equalWidth = false;

	// Text scale passed through to the font for measurement + rendering.
	float labelScale = 1.0f;

	// If > 0, the selected tab's bottom border is omitted so it visually
	// "docks" onto the content pane. Set to 0 to draw full borders on all
	// tabs (a flatter look).
	float selectedDockInto = 1.0f;

	// Padding applied inside the content pane before the content thunk is
	// called. Keeps child widgets from kissing the pane border.
	float contentPadLeft = 10.0f;
	float contentPadTop = 10.0f;
	float contentPadRight = 10.0f;
	float contentPadBottom = 10.0f;

	// When true, the content pane's backing rect is drawn. When false, the
	// content area is transparent (useful if you nest a UIBox with its own
	// chrome inside).
	bool drawContentBacking = true;
};


// -----------------------------------------------------------------------------
// UITabEntry
// One tab. Owns a label, an optional content thunk, and a UIElement for
// per-tab hover/click state.
// -----------------------------------------------------------------------------
struct UITabEntry
{
	std::string label;

	// Called each frame for the selected tab, with the content rect already
	// inset by the style's content padding. Leave empty to make the tab a
	// header-only placeholder (no content drawn).
	std::function<void(const Rect2D&)> update;

	// Per-tab element -- rect is recomputed each frame.
	UIElement element;
};


// -----------------------------------------------------------------------------
// UITabs
// Main struct. One instance per tab group.
// -----------------------------------------------------------------------------
struct UITabs
{
	// Shared "widget-level" element. Holds the overall bounding rect. Its
	// hovered flag is set by UIElement_Update but does not drive tab visuals;
	// the per-tab elements do that.
	UIElement element;

	// Tabs in display order.
	std::vector<UITabEntry> tabs;

	// Bound int pointer for the current selected index (0..tabs.size()-1).
	// If null, an internal int is used. -1 means "no tab selected yet,"
	// which is auto-promoted to 0 on the first update if there is at least
	// one tab.
	int* value = nullptr;

	// Font used to measure tab labels for auto-sizing. If null, tabs fall
	// back to a uniform width based on the strip width / count.
	FontHandle font = nullptr;

	UITabsStyle style;

	// ---- Callback (optional) ----

	using Callback = std::function<void(const UITabs&)>;

	// Fires when the selected tab changes due to a user click. Does NOT
	// fire on programmatic writes to *value or SetSelectedIndex().
	Callback onChange;

	// ---- Helpers ----

	int GetSelectedIndex() const
	{
		return value ? *value : internalValue_;
	}

	void SetSelectedIndex(int idx)
	{
		if (value) *value = idx;
		else       internalValue_ = idx;
	}

	// Builder helper. Returns the tab index so callers can stash it.
	int AddTab(const std::string& label,
		std::function<void(const Rect2D&)> updater = {})
	{
		UITabEntry t;
		t.label = label;
		t.update = std::move(updater);
		t.element.name = label;
		tabs.push_back(std::move(t));
		return (int)tabs.size() - 1;
	}

	void ClearTabs()
	{
		tabs.clear();
	}

	// ---- Internal (do not touch from widget code) ----

	int internalValue_ = -1;
};


// -----------------------------------------------------------------------------
// UITabs_Update
//
// Per-frame processing:
//   1. Run UIElement_Update on the widget-level element.
//   2. Lay out each tab's rect in a horizontal strip along the top.
//   3. Run UIElement_Update on each tab; apply clicks to move the selection.
//   4. Fire onChange if the selection changed due to user input.
//   5. Emit the tab strip visuals + content pane backing.
//   6. If the selected tab has a content update thunk, call it with the
//      padded content rect.
// -----------------------------------------------------------------------------
void UITabs_Update(UITabs& tabs,
	UIDrawList& drawList,
	const UIInputState& ui,
	const UITheme& theme);


#endif // UI_TABS_H
