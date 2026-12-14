// SPDX-License-Identifier: MIT
#pragma once

#ifndef UI_NAVIGATION_EVENTS_H
#define UI_NAVIGATION_EVENTS_H

#include <vector>

// Semantic keys shared by UI widgets and platform event adapters.
enum class UINavigationKey
{
	Up,
	Down,
	PageUp,
	PageDown,
	Home,
	End,
	Accept,
	Cancel,
	Back,
	Left,
	Right,
	Next,
	Previous
};

namespace UINavigationEvents
{
	inline std::vector<UINavigationKey>& Queue()
	{
		static std::vector<UINavigationKey> keys;
		return keys;
	}

	inline std::vector<UINavigationKey>& EdgeQueue()
	{
		static std::vector<UINavigationKey> keys;
		return keys;
	}

	inline void Push(UINavigationKey navKey, bool nativeRepeat = false)
	{
		Queue().push_back(navKey);
		if (!nativeRepeat) EdgeQueue().push_back(navKey);
	}

	inline void Drain(std::vector<UINavigationKey>& out)
	{
		out.clear();
		out.swap(Queue());
		EdgeQueue().clear();
	}

	// Retained callers keep native typematic events. Immediate contexts use
	// edges and their own held-key clock, without affecting text edit repeats.
	inline void DrainFrame(std::vector<UINavigationKey>& all, std::vector<UINavigationKey>& edges)
	{
		all.clear(); all.swap(Queue());
		edges.clear(); edges.swap(EdgeQueue());
	}

	inline void Clear()
	{
		Queue().clear();
		EdgeQueue().clear();
	}

	// Navigation keys currently held, sampled once per frame by the platform
	// layer (the host's window code) for the held-key repeat clock. Not a queue: the
	// last sample stands until replaced.
	inline std::vector<UINavigationKey>& HeldKeys()
	{
		static std::vector<UINavigationKey> keys;
		return keys;
	}

	inline void SetHeld(const std::vector<UINavigationKey>& keys)
	{
		HeldKeys() = keys;
	}
}

#endif // UI_NAVIGATION_EVENTS_H
