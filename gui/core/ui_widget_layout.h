// SPDX-License-Identifier: MIT
#pragma once

#ifndef UI_WIDGET_LAYOUT_H
#define UI_WIDGET_LAYOUT_H

#include <string>

// -----------------------------------------------------------------------------
// ui_widget_layout
//
// Shared layout/measurement helpers used by multiple widgets. Each helper is
// inline and lives here so checkbox, option-button, future menu items, etc.
// can reuse the same fit-to-content math without re-implementing it locally.
//
// We include winfont.h directly because Font_MeasureTextWidthScaled is
// declared `static inline` in that header -- a forward-declaration plus
// out-of-line definition would not satisfy the linker. Every widget that
// needs measurement already pulled winfont.h in transitively, so this
// adds no new cost for existing callers.
//
// ASCII-only comments per project house style.
// -----------------------------------------------------------------------------

#include "winfont.h"     // FontHandle alias + Font_MeasureTextWidthScaled (static inline)


// -----------------------------------------------------------------------------
// UIWidget_MeasureLabelWidth
//
// Returns the rendered pixel width of `text` at `scale` using `font`. Returns
// 0.0f if any of these are missing/empty/negative -- callers can treat the
// result as "no measurable content" without separate null checks.
//
// This is the one-liner that checkbox and option-button used to inline. It
// is here so any future widget that needs to size itself to its label gets
// the same edge-case handling for free.
// -----------------------------------------------------------------------------
inline float UIWidget_MeasureLabelWidth(FontHandle font,
	const std::string& text,
	float scale)
{
	if (!font || text.empty()) return 0.0f;

	float w = Font_MeasureTextWidthScaled(font, text.c_str(), scale);
	return (w < 0.0f) ? 0.0f : w;
}


// -----------------------------------------------------------------------------
// UIWidget_MeasureWidestLabel
//
// Same idea, applied to a list of candidates. Returns the widest measurement
// across `labels` (skipping empties), or 0.0f when nothing is measurable.
//
// Use this when a widget needs a stable layout width that does not jitter as
// the selection changes (option-button popup, tab strips, segmented controls,
// etc.).
// -----------------------------------------------------------------------------
template <typename LabelRange>
inline float UIWidget_MeasureWidestLabel(FontHandle font,
	const LabelRange& labels,
	float scale)
{
	if (!font) return 0.0f;

	float widest = 0.0f;
	for (const std::string& s : labels)
	{
		const float w = UIWidget_MeasureLabelWidth(font, s, scale);
		if (w > widest) widest = w;
	}
	return widest;
}


#endif // UI_WIDGET_LAYOUT_H
