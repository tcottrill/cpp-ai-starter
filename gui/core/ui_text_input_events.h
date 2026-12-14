// SPDX-License-Identifier: MIT
#pragma once

#ifndef UI_TEXT_INPUT_EVENTS_H
#define UI_TEXT_INPUT_EVENTS_H

#include <cstdint>
#include <vector>

// -----------------------------------------------------------------------------
// UITextInputEvents
//
// Thin global buffers that bridge the Win32 WndProc and the UI text-input
// widgets. Typed characters arrive via WM_CHAR (as UTF-16 code units, which
// Windows delivers as-is including surrogate pairs) and are accumulated
// into a codepoint queue. Editing keys (backspace, delete, arrows, enter,
// home, end) arrive via WM_KEYDOWN and are accumulated into a VK queue.
//
// The focused text-input widget drains these each frame. If no widget is
// focused the WndProc caller is expected to check UITextInputEvents_AnyFocused
// and simply not push into the buffers, letting game input proceed normally.
//
// Only the widget toggles focus state. WndProc never writes focus.
// -----------------------------------------------------------------------------
namespace UITextInputEvents
{
	enum class EventType : uint8_t { Character, EditKey };
	struct Event
	{
		EventType type = EventType::Character;
		uint32_t value = 0;
		uint32_t modifiers = 0;
	};

	// Invoke these from WndProc under WM_CHAR / WM_KEYDOWN.
	void PushChar(uint32_t utf16CodeUnit);
	void PushEditKey(uint32_t vk, uint32_t modifiers = 0);

	// Per-frame consumption by the widget.
	void DrainCodepoints(std::vector<uint32_t>& outCodepoints);
	void DrainEditKeys(std::vector<uint32_t>& outKeys);
	// Atomically drains ordered platform events and compatibility projections.
	void DrainFrameInput(std::vector<Event>& outEvents,
		std::vector<uint32_t>& outCodepoints, std::vector<uint32_t>& outKeys);

	// Focus toggle. Any widget that acquires focus should call SetAnyFocused(true);
	// when it loses focus (or goes away) it should call SetAnyFocused(false).
	// Safe to call every frame.
	void SetAnyFocused(bool focused);
	bool AnyFocused();

	// Only the current owner may release focus. Identity is never dereferenced.
	// This lets multiple fields update in either order without clearing peers.
	void SetFocusedOwner(const void* owner, bool focused);

	// Immediate contexts publish one focused text ID. No widget-state address
	// survives the end-of-frame state collection.
	void SetFocusedContextId(const void* context, uint64_t focusedId);

	// Clears both buffers without draining. Call at shutdown or on focus loss
	// if you want to discard pending input.
	void Clear();
}

#endif // UI_TEXT_INPUT_EVENTS_H
