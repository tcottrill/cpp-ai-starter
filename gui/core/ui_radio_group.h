// SPDX-License-Identifier: MIT
#pragma once

#ifndef UI_RADIO_GROUP_H
#define UI_RADIO_GROUP_H

#include <functional>
#include <string>
#include <vector>

#include "ui_element.h"
#include "ui_radio.h"   // UIRadioStyle, UIRadioOrientation, draw helpers

class UIDrawList;
struct UIInputState;
struct UITheme;

// Forward-declare FontHandle without pulling in winfont_gl4.h.
namespace winfont { struct Font; }
using FontHandle = winfont::Font*;


// -----------------------------------------------------------------------------
// UIRadioGroup
//
// Multi-option radio widget built on UIElement. Each option owns its own
// UIElement for independent hover/press/capture state, so hovering option 2
// while mid-click on option 1 behaves correctly.
//
// Hit region per option: "indicator + labelGap + label + hitPaddingRight"
// (measured using .font). If .font is null, each option gets the full
// per-option rect width -- same legacy behavior as checkboxes.
//
// Callback signature:
//   void(const UIRadioGroup& self)
// The callback reads self.GetSelectedIndex() (or self.options[...]) for
// which option fired. Fires only on user-driven changes, not programmatic
// writes to the bound int.
//
// Usage (typical):
//
//   static UIRadioGroup rgDifficulty;
//   // once:
//   rgDifficulty.element.rect = Rect2D(x, y, w, groupH);
//   rgDifficulty.element.name = "difficulty";
//   rgDifficulty.options = { "Easy", "Normal", "Hard", "Nightmare" };
//   rgDifficulty.value = &g_settings.difficulty;
//   rgDifficulty.font  = g_uiFonts.ui;
//   rgDifficulty.onChange = [](const UIRadioGroup& self) { ... };
//
//   // each frame:
//   UIRadioGroup_Update(rgDifficulty, g_uiDrawList, g_uiInput, g_uiTheme);
//
// Visual: one indicator (circle with optional filled dot) per option, label
// to the right of each. Vertical or horizontal layout.
// -----------------------------------------------------------------------------
struct UIRadioGroup
{
	// Shared "group-level" element. Holds the overall bounding rect. Group's
	// own hovered/pressed flags are NOT set by UIRadioGroup_Update (we track
	// per-option state in optionElements_ instead). The group-level element
	// exists for callers who want a bounding rect, id, and name to refer to.
	UIElement element;

	// The option labels. Order defines option index.
	std::vector<std::string> options;

	// Bound int pointer for the current selected index (0..options.size()-1).
	// May be -1 for "no selection." If null, an internal int is used instead.
	int* value = nullptr;

	// Font used to measure labels for snug hit-rect sizing. If null, each
	// option's full per-row rect is used as its hit area.
	FontHandle font = nullptr;

	// Layout + orientation.
	UIRadioStyle       style;
	UIRadioOrientation orientation = UIRadioOrientation::Vertical;

	// ---- Callback (optional) ----

	using Callback = std::function<void(const UIRadioGroup&)>;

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

	// ---- Internal (do not touch from widget code) ----

	// Per-option UIElements, rebuilt each frame to match options.size().
	std::vector<UIElement> optionElements_;

	// Used only when 'value' is null. Keeps selection consistent across
	// frames without the caller having to hold an int.
	int internalValue_ = -1;
};


// -----------------------------------------------------------------------------
// UIRadioGroup_Update
//
// Per-frame processing: lay out per-option rects within group.element.rect,
// run UIElement_Update on each, apply any click to update the bound index,
// fire onChange if the index changed, and emit visuals for all options.
// -----------------------------------------------------------------------------
void UIRadioGroup_Update(UIRadioGroup& group,
	UIDrawList& drawList,
	const UIInputState& ui,
	const UITheme& theme);


#endif // UI_RADIO_GROUP_H
