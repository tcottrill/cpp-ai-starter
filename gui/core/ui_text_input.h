// SPDX-License-Identifier: MIT
#pragma once

#ifndef UI_TEXT_INPUT_H
#define UI_TEXT_INPUT_H

#include <string>
#include <vector>
#include <cstdint>
#include <algorithm>
#include <cctype>
#include "ui_edit_keys.h"
#include "ui_key_mods.h"
#include "ui_platform.h"

#include "ui_draw.h"
#include "ui_theme.h"
#include "ui_input.h"
#include "ui_widgets.h"
#include "screen_theme.h"
#include "ui_text_input_events.h"
#include "ui_scrollbar.h"
#include "winfont.h"
#include "winfont_textbox.h"   // TextStyle (used by helper signatures)
#include "rect2d.h"

// -----------------------------------------------------------------------------
// UITextInputState
// All state for one text-input widget. Caller owns this as a static/member.
//
// text          raw UTF-8 bytes
// caret         byte offset into text (0..text.size())
// maxLength     soft cap on text byte length (0 = unlimited)
// focused       whether this widget has keyboard focus
// blinkPhase    internal, for caret blink
// scrollbar     scrollbar state (scrollY + drag bookkeeping), owned by
//               ui_scrollbar.h. Read/write scrollbar.scrollY directly to
//               query/set the visual scroll offset.
// -----------------------------------------------------------------------------
struct UITextInputSnapshot
{
	std::string text;
	int caret = 0;
	int anchor = 0;
};

struct UITextInputState
{
	std::string text;
	int         caret = 0;
	// A negative anchor preserves callers that initialize text/caret directly.
	int         anchor = -1;
	int         maxLength = 0;
	bool        focused = false;

	// Blink: widget advances this each frame; UI draws the caret when
	// (blinkPhase < 0.5) is true. Reset on edits so the caret stays visible
	// right after typing.
	float       blinkPhase = 0.0f;

	// Scrollbar state: scroll offset + persistent drag bookkeeping.
	UIScrollbarState scrollbar;
	std::vector<UITextInputSnapshot> undo;
	std::vector<UITextInputSnapshot> redo;
	float editClock = 0.0f;
	float lastTypingTime = -2.0f;
	bool typingGroup = false;
	bool selecting = false;
	int selectionMouseX = 0;
	int selectionMouseY = 0;
	bool observed = false;
	std::string observedText;
	int observedCaret = 0;
	int observedAnchor = -1;
	bool handlingInput = false;
};

// -----------------------------------------------------------------------------
// UITextInputStyle
// -----------------------------------------------------------------------------
struct UITextInputStyle
{
	float padding = 8.0f;          // inner padding between rect and text
	float scrollbarWidth = 10.0f;
	float labelScale = 1.0f;

	float blinkRate = 1.6f;        // cycles per second
	float caretThickness = 2.0f;
	float cornerRadius = 0.0f;     // >0 rounds the field bg + border (0 = square)

	bool  showPrompt = true;       // draw "> " prefix on the first line
	std::string promptText = "> ";

	// When true (default), Enter inserts a newline into the buffer. When
	// false, Enter is ignored by the widget and the caller is expected to
	// detect submit via UITextInputWasSubmitted(). Use false for single-line
	// command prompts (Zork-style input).
	bool  multiline = true;

	// The text can be selected and copied but not changed.
	bool  readOnly = false;

	// A password: copying is refused. The caller shows dots instead of the text
	// (UIContext::InputText with UIField_Password does).
	bool  secret = false;

	// Typed and pasted characters it returns false for are left out. Null: all.
	bool  (*accept)(uint32_t codepoint) = nullptr;

	// Scrollbar style (hit-slop, wheel step). See ui_scrollbar.h.
	UIScrollbarStyle scrollbarStyle;
};

// -----------------------------------------------------------------------------
// Text inset from the field rect. With a nine-patch text-field skin, text must
// clear the skin's visible frame -- its contentInset, else its slice border
// (drawn at authored size) plus a small gap -- or it sits on the bevel. Horizontally that always applies; vertically only
// for multiline areas, because single-line fields are about one line tall and
// a larger top inset would clip their text. Unskinned: the style padding.
// -----------------------------------------------------------------------------
static inline float UITextInput_SkinFrameInset(const Rect2D& rect)
{
	// The border as the nine-slice draws it (corner scaling included), in the
	// one helper the drawing uses too.
	return UIChrome_TextFrameInset(g_screenTheme.textInputSkin, rect);
}

static inline float UITextInput_InsetX(const UITextInputStyle& style, const Rect2D& rect)
{
	return (std::max)(style.padding, UITextInput_SkinFrameInset(rect));
}

static inline float UITextInput_InsetY(const UITextInputStyle& style, const Rect2D& rect)
{
	return style.multiline ? UITextInput_InsetX(style, rect) : style.padding;
}

// -----------------------------------------------------------------------------
// UITextInput_WrappedLine
// Internal: a single visual line produced by the wrap pass.
// byteStart / byteEnd are offsets into the state's text (byteEnd exclusive).
// pixelWidth is the measured rendered width at the given scale.
// originalNewline: true if this line was terminated by a '\n' in the source
// (not by wrap). This matters for caret positioning at end-of-line.
// -----------------------------------------------------------------------------
struct UITextInput_WrappedLine
{
	int   byteStart = 0;
	int   byteEnd = 0;
	float pixelWidth = 0.0f;
	bool  originalNewline = false;
};

// -----------------------------------------------------------------------------
// UITextInput_WrapText
// Pixel-accurate word wrap. Produces one entry per visual line. Honors '\n'
// as hard breaks. If a single word exceeds wrapWidth it hard-breaks inside
// the word. Uses Font_MeasureTextWidthScaled.
//
// The widget calls this once per frame on its text. The text is rarely long
// enough for this to be a measurable cost.
// -----------------------------------------------------------------------------
static inline int UITextInput_Utf8NextStart(const std::string& s, int pos);

static inline void UITextInput_WrapText(
	FontHandle font,
	const std::string& text,
	float wrapWidth,
	float scale,
	std::vector<UITextInput_WrappedLine>& outLines)
{
	outLines.clear();

	if (wrapWidth <= 0.0f)
		return;

	const float wrapEps = 0.75f;
	const int n = (int)text.size();
	int p = 0;

	// Always emit at least one line so the caret has somewhere to sit,
	// even on empty text.
	if (n == 0)
	{
		UITextInput_WrappedLine ln;
		ln.byteStart = 0;
		ln.byteEnd = 0;
		ln.pixelWidth = 0.0f;
		ln.originalNewline = false;
		outLines.push_back(ln);
		return;
	}

	auto measure = [&](int start, int len) -> float
		{
			if (len <= 0) return 0.0f;
			// Copy into a local buffer so we can null-terminate for the
			// font API. Text inputs are short; this is fine.
			std::string slice(text.c_str() + start, (size_t)len);
			return Font_MeasureTextWidthScaled(font, slice.c_str(), scale);
		};

	while (p < n)
	{
		const int lineStart = p;
		int t = p;

		// Grow the line word by word until overflow or newline.
		bool restartedLine = false;

		while (t < n && text[t] != '\n')
		{
			const int spacesBegin = t;
			while (t < n && text[t] == ' ') ++t;
			const int wordStart = t;
			while (t < n && text[t] != ' ' && text[t] != '\n') ++t;
			const int wordEnd = t;

			if (wordStart == wordEnd)
				break;

			const int trialLen = wordEnd - lineStart;
			const float trialW = measure(lineStart, trialLen);

			if (trialW <= wrapWidth - wrapEps)
				continue;

			// Overflow.
			if (spacesBegin > lineStart)
			{
				int lineLen = spacesBegin - lineStart;
				while (lineLen > 0 && text[lineStart + lineLen - 1] == ' ')
					--lineLen;

				UITextInput_WrappedLine ln;
				ln.byteStart = lineStart;
				ln.byteEnd = lineStart + lineLen;
				ln.pixelWidth = measure(lineStart, lineLen);
				ln.originalNewline = false;
				outLines.push_back(ln);

				p = wordStart;
				restartedLine = true;
				break;
			}
			else
			{
				// Single word too long: hard-break at codepoint boundaries.
				int take = 0;
				int k = wordStart;
				while (k < wordEnd)
				{
					int next = UITextInput_Utf8NextStart(text, k);
					if (next > wordEnd) next = wordEnd;
					float w = measure(wordStart, next - wordStart);
					if (w <= wrapWidth - wrapEps) take = next - wordStart;
					else break;
					k = next;
				}
				if (take == 0)
				{
					int next = UITextInput_Utf8NextStart(text, wordStart);
					if (next > wordEnd) next = wordEnd;
					take = next - wordStart;
				}

				UITextInput_WrappedLine ln;
				ln.byteStart = wordStart;
				ln.byteEnd = wordStart + take;
				ln.pixelWidth = measure(wordStart, take);
				ln.originalNewline = false;
				outLines.push_back(ln);

				p = wordStart + take;
				while (p < n && text[p] == ' ') ++p;
				restartedLine = true;
				break;
			}
		}

		if (restartedLine)
			continue;

		// Reached \n or end-of-text. Do NOT trim trailing spaces here: the
		// trim at the overflow branch above is correct for wrapped lines, but
		// a line that ends naturally (at \n or end-of-text) must preserve its
		// trailing spaces. Otherwise:
		//   1. A typed trailing space is invisible until a non-space follows.
		//   2. byteEnd drops below state.text.size(), which breaks
		//      LineContainingByte and ColumnByteForX for any caret position
		//      sitting after a trailing space.
		int lineLen = t - lineStart;

		UITextInput_WrappedLine ln;
		ln.byteStart = lineStart;
		ln.byteEnd = lineStart + lineLen;
		ln.pixelWidth = measure(lineStart, lineLen);
		ln.originalNewline = (t < n && text[t] == '\n');
		outLines.push_back(ln);

		if (t < n && text[t] == '\n')
		{
			p = t + 1;
			// If the newline is the very last char in the buffer, also emit
			// an empty trailing line so the caret can sit on it.
			if (p >= n)
			{
				UITextInput_WrappedLine trail;
				trail.byteStart = p;
				trail.byteEnd = p;
				trail.pixelWidth = 0.0f;
				trail.originalNewline = false;
				outLines.push_back(trail);
			}
		}
		else
		{
			p = t; // will exit the outer while
		}
	}
}

// -----------------------------------------------------------------------------
// UTF-8 codepoint helpers.
// -----------------------------------------------------------------------------
static inline int UITextInput_Utf8PrevStart(const std::string& s, int pos)
{
	// Return the byte index of the start of the codepoint immediately before
	// 'pos'. If pos <= 0, returns 0.
	if (pos <= 0) return 0;
	int i = pos - 1;
	while (i > 0 && (((unsigned char)s[i] & 0xC0) == 0x80))
		--i;
	return i;
}

static inline int UITextInput_Utf8NextStart(const std::string& s, int pos)
{
	// Return the byte index immediately after the codepoint at 'pos'. If
	// pos >= s.size(), returns s.size().
	const int n = (int)s.size();
	if (pos >= n) return n;
	int i = pos + 1;
	while (i < n && (((unsigned char)s[i] & 0xC0) == 0x80))
		++i;
	return i;
}

static inline void UITextInput_AppendCodepointUtf8(std::string& out, uint32_t cp)
{
	if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
		return;
	if (cp < 0x80)
	{
		out.push_back((char)cp);
	}
	else if (cp < 0x800)
	{
		out.push_back((char)(0xC0 | (cp >> 6)));
		out.push_back((char)(0x80 | (cp & 0x3F)));
	}
	else if (cp < 0x10000)
	{
		out.push_back((char)(0xE0 | (cp >> 12)));
		out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
		out.push_back((char)(0x80 | (cp & 0x3F)));
	}
	else if (cp <= 0x10FFFF)
	{
		out.push_back((char)(0xF0 | (cp >> 18)));
		out.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
		out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
		out.push_back((char)(0x80 | (cp & 0x3F)));
	}
}

static inline int UITextInput_Boundary(const std::string& text, int offset)
{
	offset = (std::max)(0, (std::min)(offset, (int)text.size()));
	while (offset > 0 && offset < (int)text.size() &&
		((unsigned char)text[offset] & 0xC0) == 0x80)
		--offset;
	return offset;
}

static inline int UITextInput_Anchor(const UITextInputState& state)
{
	if (!state.handlingInput && state.observed &&
		(state.observedText != state.text ||
		(state.caret != state.observedCaret && state.anchor == state.observedAnchor &&
		 state.observedCaret == state.observedAnchor)))
		return UITextInput_Boundary(state.text, state.caret);
	return UITextInput_Boundary(state.text, state.anchor < 0 ? state.caret : state.anchor);
}

static inline void UITextInput_ClearHistory(UITextInputState& state)
{
	state.undo.clear();
	state.redo.clear();
	state.typingGroup = false;
	state.selecting = false;
	state.caret = UITextInput_Boundary(state.text, state.caret);
	state.anchor = state.caret;
	state.observedCaret = state.caret;
	state.observedAnchor = state.anchor;
	state.observedText = state.text;
	state.observed = true;
}

static inline void UITextInput_RecordEdit(UITextInputState& state, bool typing)
{
	const bool coalesce = typing && state.typingGroup &&
		state.editClock - state.lastTypingTime < 1.0f;
	if (!coalesce)
	{
		if (state.undo.size() == 100)
			state.undo.erase(state.undo.begin());
		state.undo.push_back({ state.text, state.caret, UITextInput_Anchor(state) });
	}
	state.redo.clear();
	state.typingGroup = typing;
	state.lastTypingTime = state.editClock;
}

// Clipboard data can come from another process. Keep only complete valid UTF-8.
static inline std::string UITextInput_CleanText(const std::string& source, bool multiline)
{
	std::string clean;
	for (size_t pos = 0; pos < source.size();)
	{
		const unsigned char lead = (unsigned char)source[pos];
		int count = lead < 0x80 ? 1 : lead >= 0xC2 && lead <= 0xDF ? 2 :
			lead >= 0xE0 && lead <= 0xEF ? 3 : lead >= 0xF0 && lead <= 0xF4 ? 4 : 0;
		bool valid = count > 0 && pos + count <= source.size();
		uint32_t cp = count == 1 ? lead : lead & ((1u << (7 - count)) - 1u);
		for (int j = 1; valid && j < count; ++j)
		{
			const unsigned char byte = (unsigned char)source[pos + j];
			valid = (byte & 0xC0) == 0x80;
			cp = (cp << 6) | (byte & 0x3F);
		}
		valid = valid && !(count == 2 && cp < 0x80) &&
			!(count == 3 && cp < 0x800) && !(count == 4 && cp < 0x10000) &&
			cp <= 0x10FFFF && !(cp >= 0xD800 && cp <= 0xDFFF);
		if (!valid)
		{
			++pos;
			continue;
		}
		if (cp == '\r')
		{
			if (multiline && (pos + 1 == source.size() || source[pos + 1] != '\n'))
				clean += '\n';
		}
		else if (cp >= 32 || (multiline && cp == '\n'))
			clean.append(source, pos, count);
		pos += count;
	}
	return clean;
}

static inline bool UITextInput_ReplaceSelection(UITextInputState& state,
	std::string inserted, bool typing)
{
	const int first = (std::min)(state.caret, UITextInput_Anchor(state));
	const int last = (std::max)(state.caret, UITextInput_Anchor(state));
	if (state.maxLength > 0)
	{
		const int room = (std::max)(0, state.maxLength - (int)state.text.size() + last - first);
		inserted.resize((size_t)UITextInput_Boundary(inserted, room));
	}
	if (first == last && inserted.empty())
		return false;
	UITextInput_RecordEdit(state, typing);
	state.text.replace((size_t)first, (size_t)(last - first), inserted);
	state.caret = first + (int)inserted.size();
	state.anchor = state.caret;
	state.observedText = state.text;
	state.blinkPhase = 0;
	return true;
}

static inline void UITextInput_History(UITextInputState& state, bool redo)
{
	auto& source = redo ? state.redo : state.undo;
	auto& target = redo ? state.undo : state.redo;
	state.typingGroup = false;
	if (source.empty())
		return;
	const auto snapshot = source.back();
	// A caller can tighten the limit while editing. History must respect it.
	if (state.maxLength > 0 && (int)snapshot.text.size() > state.maxLength)
		return;
	if (target.size() == 100)
		target.erase(target.begin());
	target.push_back({ state.text, state.caret, UITextInput_Anchor(state) });
	source.pop_back();
	state.text = snapshot.text;
	state.caret = UITextInput_Boundary(state.text, snapshot.caret);
	state.anchor = UITextInput_Boundary(state.text, snapshot.anchor);
	state.observedText = state.text;
}

static inline int UITextInput_WordClass(const std::string& text, int pos)
{
	const unsigned char byte = (unsigned char)text[pos];
	if (byte < 128 && std::isspace(byte))
		return 0;
	return byte >= 128 || std::isalnum(byte) || byte == '_' ? 1 : 2;
}

static inline int UITextInput_WordLeft(const std::string& text, int pos)
{
	while (pos > 0 && UITextInput_WordClass(text, UITextInput_Utf8PrevStart(text, pos)) == 0)
		pos = UITextInput_Utf8PrevStart(text, pos);
	if (pos == 0)
		return 0;
	const int category = UITextInput_WordClass(text, UITextInput_Utf8PrevStart(text, pos));
	while (pos > 0 && UITextInput_WordClass(text, UITextInput_Utf8PrevStart(text, pos)) == category)
		pos = UITextInput_Utf8PrevStart(text, pos);
	return pos;
}

static inline int UITextInput_WordRight(const std::string& text, int pos)
{
	if (pos >= (int)text.size())
		return (int)text.size();
	const int category = UITextInput_WordClass(text, pos);
	while (pos < (int)text.size() && UITextInput_WordClass(text, pos) == category)
		pos = UITextInput_Utf8NextStart(text, pos);
	while (pos < (int)text.size() && UITextInput_WordClass(text, pos) == 0)
		pos = UITextInput_Utf8NextStart(text, pos);
	return pos;
}

// -----------------------------------------------------------------------------
// UITextInput_LineContainingByte
// Returns the index of the visual line containing the given byte offset.
// The "containing" line is the one where lineStart <= byteOffset <= lineEnd
// (end-inclusive for caret-at-end-of-line semantics). If the byte sits
// exactly at a newline boundary, the caret is treated as being on the line
// to the LEFT of the break (so it prints after the last char of that line).
// -----------------------------------------------------------------------------
static inline int UITextInput_LineContainingByte(
	const std::vector<UITextInput_WrappedLine>& lines, int byteOffset)
{
	if (lines.empty()) return 0;

	for (int i = 0; i < (int)lines.size(); ++i)
	{
		const auto& ln = lines[i];
		if (byteOffset >= ln.byteStart && byteOffset <= ln.byteEnd)
		{
			// If byteOffset is exactly at byteEnd AND the next line starts
			// at the same byte (wrap-continuation, no newline between), we
			// prefer the next line so the caret sits at the start of the
			// visible wrap. If there's a newline break, stay on this line.
			if (byteOffset == ln.byteEnd && !ln.originalNewline
				&& i + 1 < (int)lines.size()
				&& lines[i + 1].byteStart == byteOffset)
			{
				return i + 1;
			}
			return i;
		}
	}
	return (int)lines.size() - 1;
}

// -----------------------------------------------------------------------------
// UITextInput_CaretXOnLine
// Given a wrap-line and a caret byte offset within the text buffer (assumed
// to fall within that line), compute the caret's x offset in pixels from
// the start of the line.
// -----------------------------------------------------------------------------
static inline float UITextInput_CaretXOnLine(
	FontHandle font,
	const std::string& text,
	const UITextInput_WrappedLine& line,
	int byteOffset,
	float scale)
{
	if (byteOffset <= line.byteStart) return 0.0f;
	int clamped = byteOffset;
	if (clamped > line.byteEnd) clamped = line.byteEnd;
	std::string slice(text.c_str() + line.byteStart, (size_t)(clamped - line.byteStart));
	return Font_MeasureTextWidthScaled(font, slice.c_str(), scale);
}

// -----------------------------------------------------------------------------
// UITextInput_ColumnByteForX
// Given a line and a target x offset (from line start in pixels), return
// the caret byte offset (within text) that best matches. Walks codepoints
// from the start of the line and picks the boundary closest to targetX.
// -----------------------------------------------------------------------------
static inline int UITextInput_ColumnByteForX(
	FontHandle font,
	const std::string& text,
	const UITextInput_WrappedLine& line,
	float targetX,
	float scale)
{
	if (targetX <= 0.0f) return line.byteStart;
	if (line.byteEnd <= line.byteStart) return line.byteStart;

	int best = line.byteStart;
	float bestDist = targetX; // distance to byteStart (which is at x=0)

	int pos = line.byteStart;
	while (pos < line.byteEnd)
	{
		int next = UITextInput_Utf8NextStart(text, pos);
		if (next > line.byteEnd) next = line.byteEnd;

		std::string slice(text.c_str() + line.byteStart, (size_t)(next - line.byteStart));
		float w = Font_MeasureTextWidthScaled(font, slice.c_str(), scale);
		float dist = (w >= targetX) ? (w - targetX) : (targetX - w);
		if (dist < bestDist)
		{
			bestDist = dist;
			best = next;
		}
		pos = next;
	}
	return best;
}

// -----------------------------------------------------------------------------
// UITextInput_UpdateFocusGlobal
// Helper: keeps the global "any text input focused" flag in sync with this
// widget's focus state. Intended to be called by UITextInputHandleInput
// regardless of focus change, so the global flag always reflects reality.
// -----------------------------------------------------------------------------
static inline void UITextInput_UpdateFocusGlobal(const UITextInputState& state,
	bool suppressNavigation)
{
	UITextInputEvents::SetFocusedOwner(&state, state.focused);
	if (suppressNavigation)
		UIInput_SetNavSuppressed(UITextInputEvents::AnyFocused());
}

// -----------------------------------------------------------------------------
// UITextInputHandleInput
// Run once per frame before UIEmitTextInput. Processes clicks (to focus/
// defocus and position caret), typed characters, and edit keys.
//
// The rect passed here must match the rect you later pass to UIEmitTextInput.
// -----------------------------------------------------------------------------
// -----------------------------------------------------------------------------
// UITextInput_BuildScrollbarLayout
// Packages the widget's per-frame geometry into a UIScrollbarLayout suitable
// for ui_scrollbar.h. Both the handler and the emitter call this so they see
// identical track/content metrics.
//
// Also returns lineHeight as an out-parameter since the caller typically needs
// it right after for caret / wrap work.
// -----------------------------------------------------------------------------
static inline UIScrollbarLayout UITextInput_BuildScrollbarLayout(
	FontHandle font,
	const std::string& text,
	const Rect2D& rect,
	const UITextInputStyle& style,
	float* outLineHeight = nullptr)
{
	UIScrollbarLayout layout;

	const float textY0 = rect.y + UITextInput_InsetY(style, rect);
	const float textW = rect.width - UITextInput_InsetX(style, rect) * 2.0f - style.scrollbarWidth - 4.0f;
	const float textH = rect.height - UITextInput_InsetY(style, rect) * 2.0f;

	if (textW <= 0.0f || textH <= 0.0f)
	{
		if (outLineHeight) *outLineHeight = 16.0f;
		return layout;
	}

	layout.trackRect = Rect2D(
		rect.x + rect.width - style.scrollbarWidth - 2.0f,
		textY0,
		style.scrollbarWidth,
		textH);

	layout.viewHeight = textH;

	std::vector<UITextInput_WrappedLine> lines;
	UITextInput_WrapText(font, text, textW, style.labelScale, lines);

	float lineHeight = Font_MeasureTextHeightScaled(font, "Ag", style.labelScale);
	if (lineHeight <= 0.0f) lineHeight = 16.0f;

	layout.contentHeight = (float)lines.size() * lineHeight;

	if (outLineHeight) *outLineHeight = lineHeight;
	return layout;
}

static inline void UITextInputHandleInput(
	UITextInputState& state,
	const UIInputState& ui,
	const Rect2D& rect,
	FontHandle font,
	float dt,
	bool suppressNavigation,
	const UITextInputStyle& style,
	const UITheme& theme,
	bool manageGlobalFocus = true)
{
	// ---------------------------------------------------------------------
	// Blink advance (always; doesn't depend on focus).
	// ---------------------------------------------------------------------
	state.editClock += (std::max)(0.0f, dt);
	if (state.observed && (state.caret != state.observedCaret || state.anchor != state.observedAnchor))
		state.typingGroup = false;
	if (state.observed && state.observedText != state.text)
		UITextInput_ClearHistory(state);
	state.observed = true;
	state.observedText = state.text;
	state.caret = UITextInput_Boundary(state.text, state.caret);
	state.anchor = UITextInput_Anchor(state);
	state.handlingInput = true;
	// Capture every exit path, including input takeover and focus loss.
	struct ObservePositions
	{
		UITextInputState& state;
		~ObservePositions()
		{
			state.observedCaret = state.caret;
			state.observedAnchor = state.anchor;
			state.handlingInput = false;
		}
	} observe{ state };
	if (dt > 0.0f && style.blinkRate > 0.0f)
	{
		state.blinkPhase += dt * style.blinkRate;
		while (state.blinkPhase >= 1.0f) state.blinkPhase -= 1.0f;
	}

	// ---------------------------------------------------------------------
	// Focus changes via mouse click.
	// Clicking inside the rect focuses. Clicking outside while focused
	// defocuses. This runs even when inputConsumed is true so that a modal
	// dismisses focus cleanly.
	// ---------------------------------------------------------------------
	UIRect uiRect{ (int)rect.x, (int)rect.y, (int)rect.width, (int)rect.height };
	const bool clickedInside = ui.WasLPressed() && ui.IsMouseOver(uiRect);
	const bool clickedOutside = ui.WasLPressed() && !ui.IsMouseOver(uiRect);

	if (clickedInside)
		state.focused = true;
	else if (clickedOutside && state.focused)
		state.focused = false;

	// Immediate contexts publish their focused ID once, rather than retaining
	// a global pointer to a state entry that can be reclaimed after two frames.
	if (manageGlobalFocus) UITextInput_UpdateFocusGlobal(state, suppressNavigation);

	// If a modal or other owner claimed input this frame, cancel any
	// in-flight scrollbar drag so it does not linger once input returns.
	if (ui.inputConsumed)
	{
		state.scrollbar.isDragging = false;
		state.selecting = false;
		return;
	}
	if (ui.IsMouseOver(uiRect))
		UIPlatform_Get()->SetMouseCursor(UIMouseCursor::TextBeam);
	if (!state.focused || !ui.IsLDown())
		state.selecting = false;

	// Metrics we'll need for the rest of the handler.
	const float textX = rect.x + UITextInput_InsetX(style, rect);
	const float textW = rect.width - UITextInput_InsetX(style, rect) * 2.0f - style.scrollbarWidth - 4.0f;
	if (textW <= 0.0f) return;

	std::vector<UITextInput_WrappedLine> lines;
	UITextInput_WrapText(font, state.text, textW, style.labelScale, lines);

	// ---------------------------------------------------------------------
	// Scrollbar input: drag, track page-click, and wheel. Delegated to
	// ui_scrollbar.h so behavior matches every other scrollable widget.
	// Runs before the click-to-position-caret path so a press that lands on
	// the thumb or track does not also move the caret.
	// ---------------------------------------------------------------------
	bool scrollbarTookPress = false;

	UIScrollbarLayout sbLayout = UITextInput_BuildScrollbarLayout(
		font, state.text, rect, style);

	// The text body is the region from which we want wheel-over to scroll,
	// separate from the track itself.
	const Rect2D bodyRect(
		rect.x + UITextInput_InsetX(style, rect),
		rect.y + UITextInput_InsetY(style, rect),
		rect.width - UITextInput_InsetX(style, rect) * 2.0f - style.scrollbarWidth - 4.0f,
		rect.height - UITextInput_InsetY(style, rect) * 2.0f);

	UIScrollbar_HandleInput(
		state.scrollbar, ui, sbLayout, style.scrollbarStyle, theme,
		&bodyRect, &scrollbarTookPress);

	// ---------------------------------------------------------------------
	// Mouse click inside: move caret to clicked character.
	// Skipped if the scrollbar ate the press this frame.
	// ---------------------------------------------------------------------
	const bool selectionMoved = ui.mouse.pos.x != state.selectionMouseX ||
		ui.mouse.pos.y != state.selectionMouseY;
	if ((clickedInside || (state.selecting && ui.IsLDown() && selectionMoved)) && !scrollbarTookPress)
	{
		state.selectionMouseX = ui.mouse.pos.x;
		state.selectionMouseY = ui.mouse.pos.y;
		float lineHeight = Font_MeasureTextHeightScaled(font, "Ag", style.labelScale);
		if (lineHeight <= 0.0f) lineHeight = 16.0f;

		const float contentTopY = rect.y + UITextInput_InsetY(style, rect) - state.scrollbar.scrollY;
		const float relY = (float)ui.mouse.pos.y - contentTopY;
		int clickedLine = (lineHeight > 0.0f) ? (int)(relY / lineHeight) : 0;
		if (clickedLine < 0) clickedLine = 0;
		if (clickedLine >= (int)lines.size()) clickedLine = (int)lines.size() - 1;

		float relX = (float)ui.mouse.pos.x - textX;
		if (clickedLine == 0 && style.showPrompt)
			relX -= Font_MeasureTextWidthScaled(font, style.promptText.c_str(), style.labelScale);
		state.caret = UITextInput_ColumnByteForX(
			font, state.text, lines[clickedLine], relX, style.labelScale);
		if (clickedInside)
		{
			state.selecting = true;
			if (!(ui.keyMods & UI_KEYMOD_SHIFT))
				state.anchor = state.caret;
			if (ui.mouse.leftDoubleClicked && !state.text.empty())
			{
				int pos = state.caret;
				if (pos == (int)state.text.size())
					pos = UITextInput_Utf8PrevStart(state.text, pos);
				const int category = UITextInput_WordClass(state.text, pos);
				state.anchor = pos;
				while (state.anchor > 0 && UITextInput_WordClass(state.text,
					UITextInput_Utf8PrevStart(state.text, state.anchor)) == category)
					state.anchor = UITextInput_Utf8PrevStart(state.text, state.anchor);
				state.caret = UITextInput_Utf8NextStart(state.text, pos);
				while (state.caret < (int)state.text.size() &&
					UITextInput_WordClass(state.text, state.caret) == category)
					state.caret = UITextInput_Utf8NextStart(state.text, state.caret);
			}
		}
		state.typingGroup = false;
		state.blinkPhase = 0.0f;
	}

	if (!state.focused)
		return;

	// ---------------------------------------------------------------------
	// Typed characters.
	// ---------------------------------------------------------------------
	auto insertCodepoint = [&](uint32_t cp)
	{
		if (cp < 32 || cp == 127 || style.readOnly || (style.accept && !style.accept(cp)))
			return;
		std::string encoded;
		UITextInput_AppendCodepointUtf8(encoded, cp);
		if (!encoded.empty())
			UITextInput_ReplaceSelection(state, encoded, true);
	};
	for (size_t i = 0; ui.textEvents.empty() && i < ui.typedCodepoints.size(); ++i)
	{
		insertCodepoint(ui.typedCodepoints[i]);
	}

	// ---------------------------------------------------------------------
	// Edit keys. Processed in the order they arrived.
	// ---------------------------------------------------------------------
	const size_t inputEventCount = ui.textEvents.empty()
		? ui.pressedEditKeys.size() : ui.textEvents.size();
	for (size_t i = 0; i < inputEventCount; ++i)
	{
		uint32_t vk = 0;
		uint32_t modifiers = ui.keyMods;
		if (!ui.textEvents.empty())
		{
			const auto& event = ui.textEvents[i];
			if (event.type == UITextInputEvents::EventType::Character)
			{
				insertCodepoint(event.value);
				continue;
			}
			vk = event.value;
			modifiers = event.modifiers;
		}
		else
		{
			vk = ui.pressedEditKeys[i];
		}
		state.blinkPhase = 0.0f;
		const bool shift = (modifiers & UI_KEYMOD_SHIFT) != 0;
		const bool ctrl = UIKeyMods_IsShortcut(modifiers);
		state.typingGroup = false;
		if (ctrl)
		{
			if (vk == 'A')
			{
				state.anchor = 0;
				state.caret = (int)state.text.size();
				continue;
			}
			if (vk == 'C' || vk == 'X')
			{
				if (style.secret)
					continue;
				const int first = (std::min)(state.caret, state.anchor);
				const int last = (std::max)(state.caret, state.anchor);
				if (last > first && UIPlatform_Get()->SetClipboardText(
					state.text.substr((size_t)first, (size_t)(last - first))) && vk == 'X' && !style.readOnly)
					UITextInput_ReplaceSelection(state, "", false);
				continue;
			}
			if (style.readOnly && (vk == 'V' || vk == 'Z' || vk == 'Y'))
				continue;
			if (vk == 'V')
			{
				std::string pasted;
				const bool any = UIPlatform_Get()->GetClipboardText(pasted);
				if (any && style.accept)
				{
					std::string kept;
					for (const unsigned char* p = (const unsigned char*)pasted.c_str(); *p;)
					{
						const uint32_t cp = (uint32_t)winfont::Font::NextCodepoint(p);
						if (style.accept(cp))
							UITextInput_AppendCodepointUtf8(kept, cp);
					}
					pasted = kept;
				}
				if (any)
					UITextInput_ReplaceSelection(state, UITextInput_CleanText(pasted, style.multiline), false);
				continue;
			}
			if (vk == 'Z' || vk == 'Y')
			{
				UITextInput_History(state, vk == 'Y' || shift);
				continue;
			}
		}

		if (style.readOnly && (vk == UIEditKey::Backspace || vk == UIEditKey::Delete || vk == UIEditKey::Enter))
			continue;
		switch (vk)
		{
		case UIEditKey::Backspace:
		{
			if (state.anchor != state.caret)
				UITextInput_ReplaceSelection(state, "", false);
			else if (state.caret > 0)
			{
				// With Ctrl the word before the caret.
				int prev = ctrl ? UITextInput_WordLeft(state.text, state.caret)
					: UITextInput_Utf8PrevStart(state.text, state.caret);
				state.anchor = prev;
				UITextInput_ReplaceSelection(state, "", false);
				state.undo.back().anchor = state.undo.back().caret;
			}
			break;
		}

		case UIEditKey::Delete:
		{
			if (state.anchor != state.caret)
				UITextInput_ReplaceSelection(state, "", false);
			else if (state.caret < (int)state.text.size())
			{
				int next = ctrl ? UITextInput_WordRight(state.text, state.caret)
					: UITextInput_Utf8NextStart(state.text, state.caret);
				state.anchor = next;
				UITextInput_ReplaceSelection(state, "", false);
				state.undo.back().anchor = state.undo.back().caret;
			}
			break;
		}

		case UIEditKey::Left:
			if (!shift && state.anchor != state.caret && !ctrl)
				state.caret = (std::min)(state.caret, state.anchor);
			else if (ctrl)
				state.caret = UITextInput_WordLeft(state.text, state.caret);
			else if (state.caret > 0)
				state.caret = UITextInput_Utf8PrevStart(state.text, state.caret);
			break;

		case UIEditKey::Right:
			if (!shift && state.anchor != state.caret && !ctrl)
				state.caret = (std::max)(state.caret, state.anchor);
			else if (ctrl)
				state.caret = UITextInput_WordRight(state.text, state.caret);
			else if (state.caret < (int)state.text.size())
				state.caret = UITextInput_Utf8NextStart(state.text, state.caret);
			break;

		case UIEditKey::Up:
		{
			// Move caret one visual line up, keeping approximate x.
			// Re-wrap to get current lines (state.text hasn't changed here,
			// but earlier edit keys in this batch might have mutated it).
			std::vector<UITextInput_WrappedLine> cur;
			UITextInput_WrapText(font, state.text, textW, style.labelScale, cur);
			int curLine = UITextInput_LineContainingByte(cur, state.caret);
			if (curLine > 0)
			{
				float xPx = UITextInput_CaretXOnLine(
					font, state.text, cur[curLine], state.caret, style.labelScale);
				state.caret = UITextInput_ColumnByteForX(
					font, state.text, cur[curLine - 1], xPx, style.labelScale);
			}
			break;
		}

		case UIEditKey::Down:
		{
			std::vector<UITextInput_WrappedLine> cur;
			UITextInput_WrapText(font, state.text, textW, style.labelScale, cur);
			int curLine = UITextInput_LineContainingByte(cur, state.caret);
			if (curLine + 1 < (int)cur.size())
			{
				float xPx = UITextInput_CaretXOnLine(
					font, state.text, cur[curLine], state.caret, style.labelScale);
				state.caret = UITextInput_ColumnByteForX(
					font, state.text, cur[curLine + 1], xPx, style.labelScale);
			}
			break;
		}

		case UIEditKey::Home:
		{
			std::vector<UITextInput_WrappedLine> cur;
			UITextInput_WrapText(font, state.text, textW, style.labelScale, cur);
			int curLine = UITextInput_LineContainingByte(cur, state.caret);
			state.caret = cur[curLine].byteStart;
			break;
		}

		case UIEditKey::End:
		{
			std::vector<UITextInput_WrappedLine> cur;
			UITextInput_WrapText(font, state.text, textW, style.labelScale, cur);
			int curLine = UITextInput_LineContainingByte(cur, state.caret);
			state.caret = cur[curLine].byteEnd;
			break;
		}

		case UIEditKey::Enter:
		{
			// Only the multiline variant inserts a newline. For single-line
			// inputs (command prompts), the caller detects submit via
			// UITextInputWasSubmitted() and RETURN is otherwise ignored here.
			if (style.multiline)
			{
				UITextInput_ReplaceSelection(state, "\n", false);
			}
			break;
		}

		case UIEditKey::Escape:
			state.focused = false;
			if (manageGlobalFocus) UITextInput_UpdateFocusGlobal(state, suppressNavigation);
			break;

		default:
			break;
		}
		const bool navigation = vk == UIEditKey::Left || vk == UIEditKey::Right ||
			vk == UIEditKey::Up || vk == UIEditKey::Down ||
			vk == UIEditKey::Home || vk == UIEditKey::End;
		if (navigation && !shift)
			state.anchor = state.caret;
		if (vk == UIEditKey::Escape || (vk == UIEditKey::Enter && !style.multiline))
			break;
	}

	// ---------------------------------------------------------------------
	// Ensure caret stays valid and visible.
	// ---------------------------------------------------------------------
	if (state.caret < 0) state.caret = 0;
	if (state.caret > (int)state.text.size()) state.caret = (int)state.text.size();
}

// -----------------------------------------------------------------------------
// UITextInputWasSubmitted
// Returns true if the input is focused and RETURN was pressed this frame.
// Intended for single-line command-prompt callers (style.multiline == false)
// so they can detect submit without scanning the edit-key queue themselves.
// Works with style.multiline == true as well, if a multiline input also
// wants to treat Enter as a commit (e.g. chat box).
// -----------------------------------------------------------------------------
static inline bool UITextInputWasSubmitted(
	const UITextInputState& state,
	const UIInputState& ui)
{
	if (!state.focused || ui.inputConsumed)
		return false;
	if (!ui.textEvents.empty())
	{
		for (const auto& event : ui.textEvents)
		{
			if (event.type != UITextInputEvents::EventType::EditKey)
				continue;
			if (event.value == UIEditKey::Escape)
				return false;
			if (event.value == UIEditKey::Enter)
				return true;
		}
		return false;
	}

	for (size_t i = 0; i < ui.pressedEditKeys.size(); ++i)
	{
		if (ui.pressedEditKeys[i] == UIEditKey::Enter)
			return true;
	}
	return false;
}

// -----------------------------------------------------------------------------
// UIEmitTextInput
// Draws background, border, wrapped text, caret, and scrollbar. Thumb color
// reflects hover/drag state using the scrollbar theme (normal/hovered/pressed).
// -----------------------------------------------------------------------------
static inline void UIEmitTextInput(
	UIDrawList& list,
	const UITextInputState& state,
	FontHandle font,
	const Rect2D& rect,
	const UITheme& theme,
	const UIInputState& ui,
	const UITextInputStyle& style = UITextInputStyle{})
{
	// Backing (reuse button theme colors so it looks like other editable
	// widgets; swap to a dedicated theme entry later if desired).
	// Visual state mirrors the focused/unfocused color pick below: focused
	// maps to Hovered (matches the hoveredFill/hoveredBorder branch), and
	// unfocused maps to Normal. This same vs feeds the skinned chrome path.
	const UIVisualState vs = state.focused
		? UIVisualState::Hovered
		: UIVisualState::Normal;

	const Vec4 bgFill = state.focused
		? theme.button.colors.hoveredFill
		: theme.button.colors.normalFill;
	const Vec4 bgBorder = state.focused
		? theme.button.colors.hoveredBorder
		: theme.button.colors.normalBorder;

	// Skinned frame goes through the shared chrome helper so this widget
	// stays consistent with every other skinnable widget. When the skin is
	// disabled (default) or its atlas lookup fails, drewSkinned is false and
	// we fall through to the original color-drawn fill + border path, which
	// keeps render output byte-identical to the pre-skin behavior.
	const bool drewSkinned = UIChrome_TryDrawSkinned(
		list, rect, g_screenTheme.textInputSkin, vs,
		UIDrawLayer::ContentBack, 0);

	if (!drewSkinned)
	{
		list.AddRect(rect, bgFill, UIDrawLayer::ContentBack, 0, style.cornerRadius);
		if (theme.button.borderThickness > 0.0f)
		{
			list.AddBorder(rect, bgBorder, theme.button.borderThickness,
				UIDrawLayer::ContentFront, 1, style.cornerRadius);
		}
	}

	float lineHeight = 0.0f;
	UIScrollbarLayout sbLayout = UITextInput_BuildScrollbarLayout(
		font, state.text, rect, style, &lineHeight);

	if (sbLayout.viewHeight <= 0.0f)
		return;

	const float textX = rect.x + UITextInput_InsetX(style, rect);
	const float textY0 = rect.y + UITextInput_InsetY(style, rect);
	const float textW = rect.width - UITextInput_InsetX(style, rect) * 2.0f - style.scrollbarWidth - 4.0f;
	const float textH = sbLayout.viewHeight;

	// Lines are needed here for actual text / caret drawing. The handler ran
	// WrapText earlier; we pay that cost again because WrappedLine[] is not
	// cheap to thread through BuildScrollbarLayout.
	std::vector<UITextInput_WrappedLine> lines;
	UITextInput_WrapText(font, state.text, textW, style.labelScale, lines);

	float scrollY = state.scrollbar.scrollY;
	const float maxScroll = UIScrollbar_MaxScroll(sbLayout);
	if (scrollY < 0.0f) scrollY = 0.0f;
	if (scrollY > maxScroll) scrollY = maxScroll;

	// Push a clip over the text body area so lines that partially extend
	// past the visible region are cut cleanly.
	Rect2D bodyClip(textX, textY0, textW + 4.0f, textH);
	list.PushClip(bodyClip, UIDrawLayer::Content, 0);

	// Prompt prefix on the first line (if requested).
	float firstLineIndent = 0.0f;
	if (style.showPrompt && !style.promptText.empty())
	{
		firstLineIndent = Font_MeasureTextWidthScaled(
			font, style.promptText.c_str(), style.labelScale);

		UITextStyle promptStyle;
		promptStyle.role = UITextRole::Body;
		promptStyle.color = theme.bodyText;
		promptStyle.align = UITextAlign::Left;
		promptStyle.vAlign = UITextVAlign::Top;
		promptStyle.flags = UI_TEXT_CLIP;
		promptStyle.scale = style.labelScale;

		Rect2D promptRect(textX, textY0 - scrollY, firstLineIndent, lineHeight);
		list.AddText(promptRect, style.promptText, promptStyle,
			UIDrawLayer::ContentFront, 0);
	}

	// Draw each visible wrapped line.
	UITextStyle ts;
	ts.role = UITextRole::Body;
	ts.color = theme.bodyText;
	ts.align = UITextAlign::Left;
	ts.vAlign = UITextVAlign::Top;
	ts.flags = UI_TEXT_CLIP;
	ts.scale = style.labelScale;

	for (int i = 0; i < (int)lines.size(); ++i)
	{
		const auto& ln = lines[i];
		const float lineY = textY0 + i * lineHeight - scrollY;
		if (lineY + lineHeight < textY0 - lineHeight) continue;
		if (lineY > textY0 + textH + lineHeight) break;

		float indent = (i == 0) ? firstLineIndent : 0.0f;
		const int selectionFirst = (std::min)(state.caret, UITextInput_Anchor(state));
		const int selectionLast = (std::max)(state.caret, UITextInput_Anchor(state));
		const int selectedStart = (std::max)(selectionFirst, ln.byteStart);
		const int selectedEnd = (std::min)(selectionLast, ln.byteEnd);
		const bool selectedBreak = ln.originalNewline && selectionFirst <= ln.byteEnd &&
			selectionLast > ln.byteEnd;
		if (selectedEnd > selectedStart || selectedBreak)
		{
			const float left = UITextInput_CaretXOnLine(font, state.text, ln, selectedStart, style.labelScale);
			float right = UITextInput_CaretXOnLine(font, state.text, ln, selectedEnd, style.labelScale);
			if (selectedBreak)
				right += (std::max)(style.caretThickness,
					Font_MeasureTextWidthScaled(font, " ", style.labelScale));
			list.AddRect(Rect2D(textX + indent + left, lineY, right - left, lineHeight),
				theme.textInput.selectionFill, UIDrawLayer::ContentFront, -1);
		}

		if (ln.byteEnd > ln.byteStart)
		{
			std::string slice(state.text.c_str() + ln.byteStart,
				(size_t)(ln.byteEnd - ln.byteStart));
			Rect2D lineRect(textX + indent, lineY,
				textW - indent, lineHeight);
			list.AddText(lineRect, slice, ts, UIDrawLayer::ContentFront, 0);
		}
	}

	// Caret.
	if (state.focused && state.blinkPhase < 0.5f && !lines.empty())
	{
		int caretLine = UITextInput_LineContainingByte(lines, state.caret);
		float caretXPx = UITextInput_CaretXOnLine(
			font, state.text, lines[caretLine], state.caret, style.labelScale);

		float indent = (caretLine == 0) ? firstLineIndent : 0.0f;
		const float cx = textX + indent + caretXPx;
		const float cy = textY0 + caretLine * lineHeight - scrollY;

		Rect2D caretRect(cx, cy, style.caretThickness, lineHeight);
		list.AddRect(caretRect, theme.bodyText, UIDrawLayer::ContentFront, 10);
	}

	list.PopClip(UIDrawLayer::Content, 1000);

	// Scrollbar (drawn outside the clip). Delegated to ui_scrollbar.h so
	// colors and hover/drag visuals match every other scrollable widget.
	UIScrollbar_Emit(list, state.scrollbar, sbLayout, style.scrollbarStyle,
		theme, ui, UIDrawLayer::ContentFront, 0);
}

// -----------------------------------------------------------------------------
// UITextInputAutoScrollToCaret
// Adjusts state.scrollbar.scrollY so the caret is visible. Call after
// HandleInput (so the caret position is up to date) and before Emit.
// -----------------------------------------------------------------------------
static inline void UITextInputAutoScrollToCaret(
	UITextInputState& state,
	FontHandle font,
	const Rect2D& rect,
	const UITextInputStyle& style = UITextInputStyle{})
{
	const float textW = rect.width - UITextInput_InsetX(style, rect) * 2.0f - style.scrollbarWidth - 4.0f;
	const float textH = rect.height - UITextInput_InsetY(style, rect) * 2.0f;
	if (textW <= 0.0f || textH <= 0.0f) return;

	std::vector<UITextInput_WrappedLine> lines;
	UITextInput_WrapText(font, state.text, textW, style.labelScale, lines);

	float lineHeight = Font_MeasureTextHeightScaled(font, "Ag", style.labelScale);
	if (lineHeight <= 0.0f) lineHeight = 16.0f;

	int caretLine = UITextInput_LineContainingByte(lines, state.caret);
	float caretTop = caretLine * lineHeight;
	float caretBottom = caretTop + lineHeight;

	if (caretTop < state.scrollbar.scrollY)
		state.scrollbar.scrollY = caretTop;
	else if (caretBottom > state.scrollbar.scrollY + textH)
		state.scrollbar.scrollY = caretBottom - textH;

	const float contentHeight = lines.size() * lineHeight;
	const float maxScroll = (contentHeight > textH) ? (contentHeight - textH) : 0.0f;
	if (state.scrollbar.scrollY < 0.0f) state.scrollbar.scrollY = 0.0f;
	if (state.scrollbar.scrollY > maxScroll) state.scrollbar.scrollY = maxScroll;
}

#endif // UI_TEXT_INPUT_H
