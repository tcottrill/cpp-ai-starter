#pragma once
// ===========================================================================
// linux_keys.h - key and text translation shared by the X11 and Wayland
// backends. Pure functions; no X11 or xkbcommon header.
// ===========================================================================
#include <cstdint>

// Keysym (X11 / xkbcommon numbering) to a WKEY_* value (window_keys.h). When
// the keysym is not in the table (a non-Latin layout, say) the evdev code
// (linux/input-event-codes.h numbering, KEY_A = 30) is tried for letters,
// digits and punctuation. Returns 0 when neither is known.
uint32_t LinuxKeyToWKey(uint32_t xkbKeysym, uint32_t evdevCode);

// UTF-8 to UTF-16 code units, at most maxUnits written. Returns the count.
// Control characters (< 0x20) and DEL (0x7F) are skipped; invalid UTF-8 is
// skipped byte by byte.
int Utf8ToUtf16Units(const char* utf8, uint32_t* out, int maxUnits);
