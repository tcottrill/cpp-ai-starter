// SPDX-License-Identifier: MIT
#pragma once

#ifndef UI_SLIDER_H
#define UI_SLIDER_H

#include <functional>
#include <string>

#include "ui_element.h"

class UIDrawList;
struct UIInputState;
struct UITheme;


// -----------------------------------------------------------------------------
// UISliderStyle
// Layout / visual knobs for a slider. Track is drawn thinner than the full
// rect height so the thumb can extend above/below it (typical slider look).
//
// Row layout:
//   [ label ] [ track ....................... ] [ value ]
// Where label and value columns are fractions of the total rect width. The
// track takes whatever's left.
// -----------------------------------------------------------------------------
struct UISliderStyle
{
	float trackHeight = 6.0f;
	float thumbWidth  = 14.0f;
	float thumbHeight = 22.0f;

	// Fractions of the total rect width reserved for the label (left) and
	// value readout (right). Set either to 0 to hide. The track consumes
	// (1 - labelFraction - valueFraction) of the width.
	float labelFraction = 0.25f;
	float valueFraction = 0.15f;
};


// -----------------------------------------------------------------------------
// UISlider
//
// Horizontal slider widget built on UIElement. Standard row layout with
// optional label on the left, track + thumb in the middle, and an auto-
// formatted value readout on the right.
//
// Press-anywhere-in-track behavior: clicking the track jumps the thumb to
// that position and starts a drag, so the user can click-and-slide in one
// motion. Releasing anywhere ends the drag.
//
// Callback signature:
//   void(const UISlider& self)
// onChange fires every frame the value actually changes during a drag.
// Perfect for "volume updates live as the user drags." Fires on user input
// only, not on programmatic writes to *value.
//
// Usage (typical):
//
//   static UISlider slVolume;
//   // once:
//   slVolume.element.rect = Rect2D(100, 200, 400, 28);
//   slVolume.element.name = "volume";
//   slVolume.label = "Volume";
//   slVolume.value = &g_settings.volume;
//   slVolume.minValue = 0.0f;
//   slVolume.maxValue = 100.0f;
//   slVolume.onChange = [](const UISlider& self) { ... };
//
//   // each frame:
//   UISlider_Update(slVolume, g_uiDrawList, g_uiInput, g_uiTheme);
// -----------------------------------------------------------------------------
struct UISlider
{
	// Shared base state: rect, id, name, enabled, hover, press, capture, etc.
	UIElement element;

	// Label drawn on the left side of the row.
	std::string label;

	// Pointer to the caller-owned float being edited. May be null; in that
	// case the slider is visual-only and modifies internalValue_ instead.
	float* value = nullptr;

	float minValue = 0.0f;
	float maxValue = 1.0f;

	// Layout + visuals.
	UISliderStyle style;

	// ---- Callback (optional) ----

	using Callback = std::function<void(const UISlider&)>;

	// Fires whenever the value changes due to a drag. Does NOT fire on
	// programmatic writes to *value.
	Callback onChange;

	// ---- Helpers ----

	float GetValue() const
	{
		return value ? *value : internalValue_;
	}

	void SetValue(float v)
	{
		if (v < minValue) v = minValue;
		if (v > maxValue) v = maxValue;
		if (value) *value = v;
		else       internalValue_ = v;
	}

	// ---- Internal (do not touch from widget code) ----

	float internalValue_ = 0.0f;
};


// -----------------------------------------------------------------------------
// UISlider_Update
// Per-frame processing: runs UIElement, handles drag math, updates the bound
// value, fires onChange, and emits the visual (label + track + thumb + readout).
// -----------------------------------------------------------------------------
void UISlider_Update(UISlider& s,
	UIDrawList& drawList,
	const UIInputState& ui,
	const UITheme& theme);


#endif // UI_SLIDER_H
