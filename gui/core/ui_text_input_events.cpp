// SPDX-License-Identifier: MIT
#include "ui_text_input_events.h"

#include <algorithm>

namespace
{
	std::vector<uint32_t> s_codepoints;
	std::vector<uint32_t> s_editKeys;
	std::vector<UITextInputEvents::Event> s_events;
	uint32_t              s_pendingHighSurrogate = 0;
	bool                  s_anyFocused = false;
	const void*           s_focusOwner = nullptr;
}

namespace UITextInputEvents
{
	// -------------------------------------------------------------------------
	// PushChar
	// WM_CHAR delivers UTF-16 code units. A single codepoint outside the BMP
	// comes as a surrogate pair (high + low). We accumulate the high surrogate
	// and combine with the following low surrogate into a single 32-bit
	// codepoint. Code units in the BMP are passed through unchanged.
	// -------------------------------------------------------------------------
	void PushChar(uint32_t utf16CodeUnit)
	{
		// Drop control chars except newline/tab. Windows sends Enter as \r
		// through WM_CHAR in addition to VK_RETURN through WM_KEYDOWN; we
		// prefer to treat Enter as an edit key, so drop \r here.
		if (utf16CodeUnit == '\r')
			return;

		if (utf16CodeUnit < 0x20 && utf16CodeUnit != '\t' && utf16CodeUnit != '\n')
			return;

		// High surrogate (D800..DBFF): buffer it and wait for the low surrogate.
		if (utf16CodeUnit >= 0xD800 && utf16CodeUnit <= 0xDBFF)
		{
			s_pendingHighSurrogate = utf16CodeUnit;
			return;
		}

		// Low surrogate (DC00..DFFF): combine with the pending high if any.
		if (utf16CodeUnit >= 0xDC00 && utf16CodeUnit <= 0xDFFF)
		{
			if (s_pendingHighSurrogate != 0)
			{
				const uint32_t hi = s_pendingHighSurrogate;
				const uint32_t lo = utf16CodeUnit;
				const uint32_t cp = 0x10000u + ((hi - 0xD800u) << 10) + (lo - 0xDC00u);
				s_pendingHighSurrogate = 0;
				s_codepoints.push_back(cp);
				s_events.push_back({ EventType::Character, cp });
			}
			// Unmatched low surrogate: ignore.
			return;
		}

		// Regular BMP code unit.
		s_pendingHighSurrogate = 0;
		s_codepoints.push_back(utf16CodeUnit);
		s_events.push_back({ EventType::Character, utf16CodeUnit });
	}

	// -------------------------------------------------------------------------
	// PushEditKey
	// -------------------------------------------------------------------------
	void PushEditKey(uint32_t vk, uint32_t modifiers)
	{
		s_editKeys.push_back(vk);
		s_events.push_back({ EventType::EditKey, vk, modifiers });
	}

	// -------------------------------------------------------------------------
	// DrainCodepoints
	// -------------------------------------------------------------------------
	void DrainCodepoints(std::vector<uint32_t>& outCodepoints)
	{
		outCodepoints.swap(s_codepoints);
		s_codepoints.clear();
		s_events.erase(std::remove_if(s_events.begin(), s_events.end(),
			[](const Event& event) { return event.type == EventType::Character; }),
			s_events.end());
	}

	// -------------------------------------------------------------------------
	// DrainEditKeys
	// -------------------------------------------------------------------------
	void DrainEditKeys(std::vector<uint32_t>& outKeys)
	{
		outKeys.swap(s_editKeys);
		s_editKeys.clear();
		s_events.erase(std::remove_if(s_events.begin(), s_events.end(),
			[](const Event& event) { return event.type == EventType::EditKey; }),
			s_events.end());
	}

	void DrainFrameInput(std::vector<Event>& outEvents,
		std::vector<uint32_t>& outCodepoints, std::vector<uint32_t>& outKeys)
	{
		outEvents.swap(s_events);
		outCodepoints.swap(s_codepoints);
		outKeys.swap(s_editKeys);
		s_events.clear();
		s_codepoints.clear();
		s_editKeys.clear();
	}

	// -------------------------------------------------------------------------
	// SetAnyFocused / AnyFocused
	// -------------------------------------------------------------------------
	void SetAnyFocused(bool focused)
	{
		s_focusOwner = nullptr;
		s_anyFocused = focused;
		if (!focused)
		{
			// Drop any pending input on focus loss so a subsequent focus
			// doesn't start with stale characters.
			s_codepoints.clear();
			s_editKeys.clear();
			s_events.clear();
			s_pendingHighSurrogate = 0;
		}
	}

	bool AnyFocused()
	{
		return s_anyFocused;
	}

	void SetFocusedOwner(const void* owner, bool focused)
	{
		if (focused)
		{
			s_focusOwner = owner;
			s_anyFocused = true;
		}
		else if (s_focusOwner == owner)
		{
			SetAnyFocused(false);
		}
	}

	void SetFocusedContextId(const void* context, uint64_t focusedId)
	{
		SetFocusedOwner(context, focusedId != 0);
	}

	// -------------------------------------------------------------------------
	// Clear
	// -------------------------------------------------------------------------
	void Clear()
	{
		s_codepoints.clear();
		s_editKeys.clear();
		s_events.clear();
		s_pendingHighSurrogate = 0;
	}
}
