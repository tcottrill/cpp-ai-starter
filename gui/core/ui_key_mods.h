// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>
constexpr uint32_t UI_KEYMOD_SHIFT = 1u << 0;
constexpr uint32_t UI_KEYMOD_CTRL = 1u << 1;
constexpr uint32_t UI_KEYMOD_ALT = 1u << 2;

inline bool UIKeyMods_IsShortcut(uint32_t modifiers)
{
    // AltGr is represented as Ctrl+Alt on Windows and produces text.
    return (modifiers & UI_KEYMOD_CTRL) != 0 && (modifiers & UI_KEYMOD_ALT) == 0;
}
