// SPDX-License-Identifier: MIT
#pragma once

#ifndef UI_OPTION_BUTTON_H
#define UI_OPTION_BUTTON_H

#include <functional>
#include <string>
#include <vector>

#include "ui_element.h"

class UIDrawList;
struct UIInputState;
struct UITheme;

// Forward-declare FontHandle without pulling in winfont_gl4.h.
namespace winfont { struct Font; }
using FontHandle = winfont::Font*;


// -----------------------------------------------------------------------------
// ui_option_button.h
//
// UIOptionButton: dropdown / combobox widget. Shows a button with the currently
// selected option's label and a down-chevron. On click, a popup list opens
// beneath (or above if there isn't room below) with one row per option.
// Clicking a row commits the selection and closes the popup; clicking outside
// or pressing escape dismisses without changing selection.
//
// Analogous to Godot's OptionButton, Qt's QComboBox, or HTML <select>. Use
// this instead of UIRadioGroup whenever:
//
//   - There are more than ~4 options (radio groups get wide).
//   - You want a compact row-sized representation that opens only on demand.
//   - The options are data-driven and may grow over time.
//
// Design
// ------
//  - Embeds a UIElement for the button's own hover/click state (same pattern
//    as UIButton).
//  - Per-option UIElements, rebuilt on demand, live in optionElements_.
//  - No shared "popup layer" infrastructure. Each dropdown manages its own
//    open/closed state. While open it claims input (sets ui.inputConsumed)
//    so widgets behind the popup don't react to clicks through it.
//  - Popup renders on UIDrawLayer::Overlay with a high z-order so it sits
//    above tabs, panels, and sibling widgets. Tooltips still beat it.
//  - The popup auto-flips above the button if there isn't enough room below.
//
// Usage (typical)
// ---------------
//
//   static UIOptionButton obResolution;
//
//   // once:
//   obResolution.element.rect = Rect2D(x, y, 260, 30);
//   obResolution.element.name = "resolution";
//   obResolution.options = { "1280x720", "1920x1080", "2560x1440", "3840x2160" };
//   obResolution.value = &g_settings.resolutionIndex;
//   obResolution.font = g_uiFonts.ui;
//   obResolution.onChange = [](const UIOptionButton& self) { ... };
//
//   // each frame:
//   UIOptionButton_Update(obResolution, drawList, ui, theme, screenW, screenH);
//
// Keyboard hooks exist on the widget but actual key bindings are not wired
// yet -- when the project gets a focus-routing system, the relevant flags
// are already here (cycle highlight up/down while open, commit on enter,
// cancel on esc). For now it's mouse-driven.
// -----------------------------------------------------------------------------


// -----------------------------------------------------------------------------
// UIOptionButtonStyle
// Visual / layout knobs. All measurements in logical (framebuffer) pixels.
// -----------------------------------------------------------------------------
struct UIOptionButtonStyle
{
	// Height of a single row in the popup list. The button itself uses its
	// own element.rect height, not this. Keeping them independent means a
	// compact button can open a roomier list if the caller wants.
	float popupRowHeight = 30.0f;

	// Padding inside the button rect: text indent on the left, chevron
	// column on the right.
	float buttonPadLeft  = 10.0f;
	float buttonPadRight = 10.0f;

	// Width of the chevron column at the right edge of the button. The
	// label area takes the remainder of the button rect.
	float chevronWidth = 18.0f;

	// Padding inside each popup row: text indent on the left (beyond the
	// checkmark if present), trailing padding on the right.
	float popupPadLeft  = 10.0f;
	float popupPadRight = 10.0f;

	// Width reserved for the checkmark column at the left of each popup
	// row. If a row is the currently selected option, a checkmark is
	// drawn centered in this column; otherwise the column is empty but
	// still takes space so labels align across rows.
	float checkmarkWidth = 18.0f;

	// Gap between the bottom of the button and the top of the popup when
	// opening downward (and between top of button / bottom of popup when
	// flipping upward). Zero = popup kisses the button edge.
	float popupGap = 2.0f;

	// Text scale passed through to the font.
	float labelScale = 1.0f;
};


// -----------------------------------------------------------------------------
// UIOptionButton
// -----------------------------------------------------------------------------
struct UIOptionButton
{
	// Shared base state: rect, id, name, enabled, hover, press, focus, etc.
	// Represents the BUTTON rect only. The popup has its own geometry
	// computed each frame and does not live in element.rect.
	UIElement element;

	// Option labels in display order. Add or remove freely between frames;
	// a bounds-clamped selection survives reordering.
	std::vector<std::string> options;

	// Bound int pointer for the current selected index (0..options.size()-1).
	// If null, an internal int is used. -1 means "nothing selected yet",
	// which auto-promotes to 0 on the first update if there is at least
	// one option.
	int* value = nullptr;

	// Font used to measure labels (for future width-auto-fit) and to pass
	// through to the widget's text draw. Required for proper text rendering
	// when the host passes it explicitly; if left null, the global/default
	// font the renderer uses will be substituted.
	FontHandle font = nullptr;

	UIOptionButtonStyle style;

	// ---- Callback (optional) ----

	using Callback = std::function<void(const UIOptionButton&)>;

	// Fires when the selected index changes due to a user click. Does NOT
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

	const std::string& GetSelectedLabel() const
	{
		static const std::string kEmpty;
		const int i = GetSelectedIndex();
		if (i < 0 || i >= (int)options.size())
			return kEmpty;
		return options[i];
	}

	bool IsOpen() const { return open_; }

	// Open / close explicitly. UIOptionButton_Update also toggles open_
	// when the button is clicked; callers rarely need these.
	void Open()  { open_ = true;  justOpened_ = true; }
	void Close() { open_ = false; }

	// ---- Internal (do not touch from widget code) ----

	// Per-option elements used while the popup is open. Rebuilt to match
	// options.size() on first open and when options change.
	std::vector<UIElement> optionElements_;

	// Used only when 'value' is null, to keep selection across frames.
	int internalValue_ = -1;

	// Open state. justOpened_ is true for exactly the frame the popup
	// opens, so click-outside-to-close doesn't fire on the same click
	// that opened the popup.
	bool open_ = false;
	bool justOpened_ = false;

	// Keyboard highlight index while open. -1 = no keyboard highlight
	// (mouse-driven). The actual navigation wiring is a future step; the
	// field is here so the visual code path exists.
	int highlighted_ = -1;
};


// -----------------------------------------------------------------------------
// UIOptionButton_Update
//
// Per-frame processing:
//   1. Run UIElement_Update on the button. Click on the button toggles the
//      popup open/closed.
//   2. If open:
//        - Compute popup rect (below the button, flipping above if needed).
//        - Emit popup backing + border.
//        - For each option: update its UIElement at its row rect, emit row
//          visual (hover/selected styles + optional checkmark).
//        - Clicking an option commits selection and closes the popup.
//        - Clicking outside the popup (and outside the button) closes
//          without committing.
//        - Set ui.inputConsumed = true AFTER option hit-testing so widgets
//          drawn later in the frame don't react to clicks landing on the
//          popup.
//   3. Fire onChange if the selected index changed due to a user click.
//   4. Emit the button visual last (label, chevron, border).
//
// screenW / screenH let the widget decide whether the popup fits below the
// button or needs to flip upward. Pass GAME_WIDTH / GAME_HEIGHT (or whatever
// your logical screen space is).
// -----------------------------------------------------------------------------
void UIOptionButton_Update(UIOptionButton& ob,
	UIDrawList& drawList,
	const UIInputState& ui,
	const UITheme& theme,
	int screenW,
	int screenH);


#endif // UI_OPTION_BUTTON_H
