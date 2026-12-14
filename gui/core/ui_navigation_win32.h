// SPDX-License-Identifier: MIT
#pragma once

#ifndef UI_NAVIGATION_WIN32_H
#define UI_NAVIGATION_WIN32_H

#include "ui_edit_keys.h"
#include <cstdint>

#include "ui_navigation_events.h"

namespace UINavigationWin32
{
	inline bool TryMapVirtualKey(uint32_t virtualKey, UINavigationKey& out, bool shift = false)
	{
		switch (virtualKey)
		{
		case UIEditKey::Up: out = UINavigationKey::Up; return true;
		case UIEditKey::Down: out = UINavigationKey::Down; return true;
		case UIEditKey::Left: out = UINavigationKey::Left; return true;
		case UIEditKey::Right: out = UINavigationKey::Right; return true;
		case UIEditKey::Tab: out = shift ? UINavigationKey::Previous : UINavigationKey::Next; return true;
		case UIEditKey::PageUp: out = UINavigationKey::PageUp; return true;
		case UIEditKey::PageDown: out = UINavigationKey::PageDown; return true;
		case UIEditKey::Home: out = UINavigationKey::Home; return true;
		case UIEditKey::End: out = UINavigationKey::End; return true;
		case UIEditKey::Enter: out = UINavigationKey::Accept; return true;
		case UIEditKey::Escape: out = UINavigationKey::Cancel; return true;
		case UIEditKey::Backspace: out = UINavigationKey::Back; return true;
		default: return false;
		}
	}

	// Older callers may populate pressedEditKeys directly. Keep that bridge at
	// the Win32 boundary so picker logic uses only semantic navigation keys.
	inline void AppendLegacyEditKeys(const std::vector<uint32_t>& editKeys,
		std::vector<UINavigationKey>& out)
	{
		for (uint32_t virtualKey : editKeys)
		{
			UINavigationKey mappedKey;
			if (TryMapVirtualKey(virtualKey, mappedKey))
				out.push_back(mappedKey);
		}
	}
}

#endif // UI_NAVIGATION_WIN32_H
