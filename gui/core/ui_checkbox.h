// SPDX-License-Identifier: MIT
#pragma once

#ifndef UI_CHECKBOX_H
#define UI_CHECKBOX_H

#include <functional>
#include <string>

#include "ui_element.h"

class UIDrawList;
struct UIInputState;
struct UITheme;

// Forward-declare FontHandle without pulling in winfont_gl4.h.
namespace winfont { struct Font; }
using FontHandle = winfont::Font*;


// -----------------------------------------------------------------------------
// UICheckbox
//
// Checkbox widget built on UIElement. Bound to an external bool pointer the
// caller owns; the widget toggles that bool on click and fires onChange.
//
// Hit region is "icon + gap + label" width, not the caller-supplied layout
// rect. Set .font to enable label measurement; if .font is null, the full
// .element.rect width is used (legacy behavior). See hitPaddingRight below
// for a small trailing buffer past the label.
//
// Callback signature:
//   void(const UICheckbox& self)
//
// Usage (typical):
//
//   static UICheckbox cbFullscreen;
//   // once:
//   cbFullscreen.element.rect = Rect2D(100, 200, 300, 24);  // layout rect
//   cbFullscreen.element.name = "fullscreen";
//   cbFullscreen.label = "Fullscreen";
//   cbFullscreen.value = &g_settings.fullscreen;
//   cbFullscreen.font  = g_uiFonts.ui;         // for hit-rect measurement
//   cbFullscreen.onChange = [](const UICheckbox& self) { ... };
//
//   // each frame:
//   UICheckbox_Update(cbFullscreen, g_uiDrawList, g_uiInput, g_uiTheme);
//
// Visual: square icon on the left (sized to rect.height), label to the right
// with an 8px gap. Filled inner square when checked. Colors from
// theme.button.colors.
// -----------------------------------------------------------------------------
struct UICheckbox
{
	// Shared base state: rect, id, name, enabled, hover, press, focus, etc.
	UIElement element;

	// Visible label drawn to the right of the icon.
	std::string label;

	// Pointer to the caller-owned bool. May be null; in that case the
	// checkbox is visual-only and onChange still fires on clicks (with a
	// private internal state so the visual toggles between frames).
	bool* value = nullptr;

	// Font used to measure the label for hit-rect sizing. If null, the full
	// .element.rect width is used as the hit area (legacy behavior).
	FontHandle font = nullptr;

	// Text scale for both measurement and drawing. 1.0 = native size.
	float labelScale = 1.0f;

	// Extra clickable padding past the end of the measured label. Keeps
	// "just barely after the last letter" from missing clicks. Default 4 px.
	float hitPaddingRight = 4.0f;

	// ---- Callbacks (all optional) ----

	using Callback = std::function<void(const UICheckbox&)>;

	Callback onHoverEnter;
	Callback onHoverExit;

	// Fires after the bound value is toggled. Read the new state via
	// self.value (or self.GetChecked()). Does not fire on programmatic
	// changes to *value -- only on user clicks.
	Callback onChange;

	// ---- Helpers ----

	// Returns the current checked state. Handles the null-pointer case by
	// returning internalValue_. Safe to call from callbacks.
	bool GetChecked() const
	{
		return value ? *value : internalValue_;
	}

	// ---- Internal (do not touch from widget code) ----

	// Used only when 'value' is null, to keep a consistent visual across
	// frames. When 'value' is non-null, this field is unused.
	bool internalValue_ = false;
};


// -----------------------------------------------------------------------------
// UICheckbox_Update
//
// Per-frame processing: run UIElement_Update, toggle value on click, fire
// callbacks, emit the visual. Call once per frame per checkbox.
// -----------------------------------------------------------------------------
void UICheckbox_Update(UICheckbox& cb,
	UIDrawList& drawList,
	const UIInputState& ui,
	const UITheme& theme);


#endif // UI_CHECKBOX_H
