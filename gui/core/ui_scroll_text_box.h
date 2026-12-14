// SPDX-License-Identifier: MIT
#pragma once

#ifndef UI_SCROLL_TEXT_BOX_H
#define UI_SCROLL_TEXT_BOX_H

#include <string>

#include "rect2d.h"
#include "ui_input.h"
#include "ui_theme.h"
#include "ui_scrollbar.h"
#include "winfont.h"
#include "winfont_textbox.h"   // TextStyle, GameStyledTextPass, GameTextClipScope

// -----------------------------------------------------------------------------
// ui_scroll_text_box.h
//
// Scrollable wrapped-text widget. Previously lived inside winfont_gl4.h under
// the name ScrollTextBox; moved here during the scrollbar consolidation since
// it is a UI widget that depends on the font engine, not part of it.
//
// Coordinates are in top-left UI/client space.
//
// Supported interactions (all provided by ui_scrollbar.h):
//   - Mouse wheel over the content area or track: scroll by wheelStep.
//   - Left-press on the scrollbar thumb: begin dragging.
//   - Left-press on the scrollbar track: page-jump by one view height.
//   - Drag continues across frames even if the cursor leaves the scrollbar
//     rect. Wheel and track-click are suppressed while dragging.
//
// Two rendering paths are provided:
//   - Draw(GameStyledTextPass&, ...) -- immediate-mode, used by DialogBox.
//   - UIEmitScrollTextBox in ui_widgets_scroll.h -- deferred-mode, emits into
//     a UIDrawList that a UIRendererOGL/VK later consumes.
// -----------------------------------------------------------------------------
struct UIScrollTextBox
{
	Rect2D rect;
	int padding = 8;
	std::string text;
	float scrollSpeed = 24.0f;   // kept for back-compat; overrides auto wheel step
	bool showScrollbar = true;
	int scrollbarWidth = 10;

	// Scrollbar state (persistent across frames): scroll offset and drag
	// bookkeeping. Owned by ui_scrollbar.h; we just embed it.
	UIScrollbarState scrollbar;

	// scrollY accessors kept for source-compatibility with earlier callers
	// that poked the field directly. Prefer these in new code.
	float GetScrollY() const { return scrollbar.scrollY; }
	void  SetScrollY(float y) { scrollbar.scrollY = y; }
	bool  IsDragging() const { return scrollbar.isDragging; }

	void SetRect(float x, float y, float w, float h)
	{
		rect = Rect2D(x, y, w, h);
	}

	void SetText(const std::string& s)
	{
		text = s;
	}

	Rect2D ContentRect() const
	{
		float w = rect.width - (float)(padding * 2);
		float h = rect.height - (float)(padding * 2);
		if (showScrollbar)
			w -= (float)(scrollbarWidth + 4);
		if (w < 0.0f) w = 0.0f;
		if (h < 0.0f) h = 0.0f;
		return Rect2D(
			rect.x + (float)padding,
			rect.y + (float)padding,
			w,
			h
		);
	}

	float GetContentHeight(FontHandle font, const TextStyle& style) const
	{
		if (!font)
			return 0.0f;
		Rect2D cr = ContentRect();
		float scale = style.useScaleOverride ? style.scale : font->drawScale;
		float wrapWidth = (style.wrapWidth > 0.0f) ? style.wrapWidth : cr.width;
		return Font_MeasureWrappedHeightScaled(font, text.c_str(), wrapWidth, scale);
	}

	float GetMaxScroll(FontHandle font, const TextStyle& style) const
	{
		Rect2D cr = ContentRect();
		float contentHeight = GetContentHeight(font, style);
		float maxScroll = contentHeight - cr.height;
		return (maxScroll > 0.0f) ? maxScroll : 0.0f;
	}

	// -------------------------------------------------------------------------
	// BuildScrollbarLayout
	// Helper that packages this box's per-frame geometry + content metrics into
	// a UIScrollbarLayout suitable for ui_scrollbar.h. Used internally and also
	// by UIEmitScrollTextBox so the emitter sees the same layout the input
	// handler did.
	// -------------------------------------------------------------------------
	UIScrollbarLayout BuildScrollbarLayout(FontHandle font, const TextStyle& style) const
	{
		UIScrollbarLayout layout;
		Rect2D cr = ContentRect();

		layout.trackRect = Rect2D(
			rect.x + rect.width - (float)scrollbarWidth - 2.0f,
			rect.y + (float)padding,
			(float)scrollbarWidth,
			rect.height - (float)(padding * 2));

		layout.viewHeight = cr.height;
		layout.contentHeight = (font != nullptr) ? GetContentHeight(font, style) : 0.0f;
		return layout;
	}

	// -------------------------------------------------------------------------
	// HandleInput
	// Updates scroll state based on wheel, thumb drag, and track clicks. Safe
	// to call even if font is null or there is nothing to scroll.
	//
	// The theme is needed for thumb-rect hit testing (minThumbHeight,
	// thumbInset). Pass the same theme used for emit.
	// -------------------------------------------------------------------------
	void HandleInput(const UIInputState& ui,
		FontHandle font,
		const TextStyle& style,
		const UITheme& theme,
		bool useActions = false)
	{
		const Rect2D contentRect = ContentRect();
		const UIScrollbarLayout layout = BuildScrollbarLayout(font, style);

		UIScrollbarStyle sbStyle;
		// Translate legacy scrollSpeed into the shared style. scrollSpeed was
		// the per-notch wheel step; the shared style exposes the same knob.
		sbStyle.wheelStep = scrollSpeed;

		if (showScrollbar)
		{
			UIScrollbar_HandleInput(
				scrollbar, ui, layout, sbStyle, theme,
				&contentRect, nullptr);
		}

		// ---------------------------------------------------------------------
		// Keyboard scroll when the mouse is over the content area.
		// Edge-triggered: one step per key press.
		// ---------------------------------------------------------------------
		UIRect contentBoxRect{
			(int)rect.x, (int)rect.y, (int)rect.width, (int)rect.height };

		if (useActions && ui.IsMouseOver(contentBoxRect))
		{
			const float keyScrollStep = scrollSpeed * 2.0f;

			if (ui.ActionPressed(UIActionKey::Up))
				scrollbar.scrollY -= keyScrollStep;
			if (ui.ActionPressed(UIActionKey::Down))
				scrollbar.scrollY += keyScrollStep;

			UIScrollbar_ClampScrollY(scrollbar, layout);
		}
	}

	// -------------------------------------------------------------------------
	// Draw (immediate-mode, for legacy callers like DialogBox)
	// Draws wrapped text through a GameStyledTextPass. Does NOT draw the
	// scrollbar -- callers using this path are responsible for drawing the
	// scrollbar themselves (or switching to UIEmitScrollTextBox).
	// -------------------------------------------------------------------------
	void Draw(GameStyledTextPass& textPass, FontHandle font, const TextStyle& style)
	{
		if (!font)
			return;
		Rect2D cr = ContentRect();
		GameTextClipScope clip(
			textPass,
			(int)cr.x,
			(int)cr.y,
			(int)cr.width,
			(int)cr.height
		);
		TextStyle drawStyle = style;
		if (drawStyle.wrapWidth <= 0.0f)
			drawStyle.wrapWidth = cr.width;
		Font_DrawStyledInBox(
			font,
			(int)cr.x,
			(int)(cr.y - scrollbar.scrollY),
			(int)cr.width,
			(int)(GetContentHeight(font, drawStyle) + 8.0f),
			drawStyle,
			text.c_str()
		);
	}

	// -------------------------------------------------------------------------
	// Scrollbar rect accessors, kept for back-compat with callers that asked
	// for the raw rects (e.g. custom debug draws). Prefer BuildScrollbarLayout
	// in new code.
	// -------------------------------------------------------------------------
	Rect2D GetScrollbarTrackRect() const
	{
		return Rect2D(
			rect.x + rect.width - (float)scrollbarWidth - 2.0f,
			rect.y + (float)padding,
			(float)scrollbarWidth,
			rect.height - (float)(padding * 2)
		);
	}

	Rect2D GetScrollbarThumbRect(FontHandle font, const TextStyle& style, const UITheme& theme) const
	{
		UIScrollbarLayout layout = BuildScrollbarLayout(font, style);
		return UIScrollbar_ComputeThumbRect(scrollbar, layout, theme);
	}
};

#endif // UI_SCROLL_TEXT_BOX_H
