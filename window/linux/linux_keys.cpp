#include "linux_keys.h"
#include "window_keys.h"

// Keysym and evdev constants are written as numbers on purpose: this file
// includes neither <X11/keysym.h> nor xkbcommon.

namespace {

// Keysym -> WKEY_*. 0 = not in the table.
uint32_t FromKeysym(uint32_t ks)
{
	// ASCII block: letters either case, digits, punctuation by US position.
	if (ks >= 0x61 && ks <= 0x7A) return WKEY_A + (ks - 0x61);
	if (ks >= 0x41 && ks <= 0x5A) return WKEY_A + (ks - 0x41);
	if (ks >= 0x30 && ks <= 0x39) return WKEY_0 + (ks - 0x30);

	// F1..F24 = 0xFFBE..0xFFD5
	if (ks >= 0xFFBE && ks <= 0xFFD5) return WKEY_F1 + (ks - 0xFFBE);
	// KP_0..KP_9 = 0xFFB0..0xFFB9
	if (ks >= 0xFFB0 && ks <= 0xFFB9) return WKEY_NUMPAD0 + (ks - 0xFFB0);

	switch (ks) {
	// Shifted digits (a layout that reports level 1 on the number row).
	case 0x29: return WKEY_0;  // )
	case 0x21: return WKEY_1;  // !
	case 0x40: return WKEY_2;  // @
	case 0x23: return WKEY_3;  // #
	case 0x24: return WKEY_4;  // $
	case 0x25: return WKEY_5;  // %
	case 0x5E: return WKEY_6;  // ^
	case 0x26: return WKEY_7;  // &
	case 0x2A: return WKEY_8;  // *
	case 0x28: return WKEY_9;  // (

	case 0x20: return WKEY_SPACE;
	case 0x3B: case 0x3A: return WKEY_OEM_1;      // ; :
	case 0x3D: case 0x2B: return WKEY_OEM_PLUS;   // = +
	case 0x2C: case 0x3C: return WKEY_OEM_COMMA;  // , <
	case 0x2D: case 0x5F: return WKEY_OEM_MINUS;  // - _
	case 0x2E: case 0x3E: return WKEY_OEM_PERIOD; // . >
	case 0x2F: case 0x3F: return WKEY_OEM_2;      // / ?
	case 0x60: case 0x7E: return WKEY_OEM_3;      // ` ~
	case 0x5B: case 0x7B: return WKEY_OEM_4;      // [ {
	case 0x5C: case 0x7C: return WKEY_OEM_5;      // \ |
	case 0x5D: case 0x7D: return WKEY_OEM_6;      // ] }
	case 0x27: case 0x22: return WKEY_OEM_7;      // ' "

	// Editing and navigation.
	case 0xFF08: return WKEY_BACK;
	case 0xFF09: case 0xFE20: return WKEY_TAB;    // Tab, ISO_Left_Tab
	case 0xFF0D: return WKEY_RETURN;
	case 0xFF13: return WKEY_PAUSE;
	case 0xFF14: return WKEY_SCROLL;
	case 0xFF1B: return WKEY_ESCAPE;
	case 0xFFFF: return WKEY_DELETE;
	case 0xFF50: return WKEY_HOME;
	case 0xFF51: return WKEY_LEFT;
	case 0xFF52: return WKEY_UP;
	case 0xFF53: return WKEY_RIGHT;
	case 0xFF54: return WKEY_DOWN;
	case 0xFF55: return WKEY_PRIOR;
	case 0xFF56: return WKEY_NEXT;
	case 0xFF57: return WKEY_END;
	case 0xFF61: return WKEY_SNAPSHOT;            // Print
	case 0xFF63: return WKEY_INSERT;
	case 0xFF67: return WKEY_APPS;                // Menu
	case 0xFF7F: return WKEY_NUMLOCK;

	// Keypad, NumLock on.
	case 0xFF8D: return WKEY_RETURN;              // KP_Enter
	case 0xFFAA: return WKEY_MULTIPLY;
	case 0xFFAB: return WKEY_ADD;
	case 0xFFAC: return WKEY_SEPARATOR;
	case 0xFFAD: return WKEY_SUBTRACT;
	case 0xFFAE: return WKEY_DECIMAL;
	case 0xFFAF: return WKEY_DIVIDE;

	// Keypad, NumLock off: the keypad reports navigation keysyms.
	case 0xFF95: return WKEY_NUMPAD7;             // KP_Home
	case 0xFF96: return WKEY_NUMPAD4;             // KP_Left
	case 0xFF97: return WKEY_NUMPAD8;             // KP_Up
	case 0xFF98: return WKEY_NUMPAD6;             // KP_Right
	case 0xFF99: return WKEY_NUMPAD2;             // KP_Down
	case 0xFF9A: return WKEY_NUMPAD9;             // KP_Prior
	case 0xFF9B: return WKEY_NUMPAD3;             // KP_Next
	case 0xFF9C: return WKEY_NUMPAD1;             // KP_End
	case 0xFF9D: return WKEY_NUMPAD5;             // KP_Begin
	case 0xFF9E: return WKEY_NUMPAD0;             // KP_Insert
	case 0xFF9F: return WKEY_DECIMAL;             // KP_Delete

	// Modifiers.
	case 0xFFE1: return WKEY_LSHIFT;
	case 0xFFE2: return WKEY_RSHIFT;
	case 0xFFE3: return WKEY_LCONTROL;
	case 0xFFE4: return WKEY_RCONTROL;
	case 0xFFE5: return WKEY_CAPITAL;
	case 0xFFE7: case 0xFFE9: return WKEY_LMENU;  // Meta_L, Alt_L
	case 0xFFE8: case 0xFFEA: return WKEY_RMENU;  // Meta_R, Alt_R
	case 0xFE03: return WKEY_RMENU;               // ISO_Level3_Shift (AltGr)
	case 0xFFEB: return WKEY_LWIN;                // Super_L
	case 0xFFEC: return WKEY_RWIN;                // Super_R
	default: return 0;
	}
}

// Evdev code (linux/input-event-codes.h, KEY_A = 30) -> WKEY_*, for letters,
// digits and punctuation, by physical US position. 0 = not covered.
uint32_t FromEvdev(uint32_t code)
{
	switch (code) {
	case 2:  return WKEY_1;  case 3:  return WKEY_2;  case 4:  return WKEY_3;
	case 5:  return WKEY_4;  case 6:  return WKEY_5;  case 7:  return WKEY_6;
	case 8:  return WKEY_7;  case 9:  return WKEY_8;  case 10: return WKEY_9;
	case 11: return WKEY_0;
	case 12: return WKEY_OEM_MINUS;   // KEY_MINUS
	case 13: return WKEY_OEM_PLUS;    // KEY_EQUAL
	case 16: return WKEY_Q;  case 17: return WKEY_W;  case 18: return WKEY_E;
	case 19: return WKEY_R;  case 20: return WKEY_T;  case 21: return WKEY_Y;
	case 22: return WKEY_U;  case 23: return WKEY_I;  case 24: return WKEY_O;
	case 25: return WKEY_P;
	case 26: return WKEY_OEM_4;       // KEY_LEFTBRACE
	case 27: return WKEY_OEM_6;       // KEY_RIGHTBRACE
	case 30: return WKEY_A;  case 31: return WKEY_S;  case 32: return WKEY_D;
	case 33: return WKEY_F;  case 34: return WKEY_G;  case 35: return WKEY_H;
	case 36: return WKEY_J;  case 37: return WKEY_K;  case 38: return WKEY_L;
	case 39: return WKEY_OEM_1;       // KEY_SEMICOLON
	case 40: return WKEY_OEM_7;       // KEY_APOSTROPHE
	case 41: return WKEY_OEM_3;       // KEY_GRAVE
	case 43: return WKEY_OEM_5;       // KEY_BACKSLASH
	case 44: return WKEY_Z;  case 45: return WKEY_X;  case 46: return WKEY_C;
	case 47: return WKEY_V;  case 48: return WKEY_B;  case 49: return WKEY_N;
	case 50: return WKEY_M;
	case 51: return WKEY_OEM_COMMA;   // KEY_COMMA
	case 52: return WKEY_OEM_PERIOD;  // KEY_DOT
	case 53: return WKEY_OEM_2;       // KEY_SLASH
	default: return 0;
	}
}

} // namespace

uint32_t LinuxKeyToWKey(uint32_t xkbKeysym, uint32_t evdevCode)
{
	const uint32_t k = FromKeysym(xkbKeysym);
	return k ? k : FromEvdev(evdevCode);
}

int Utf8ToUtf16Units(const char* utf8, uint32_t* out, int maxUnits)
{
	if (!utf8 || !out || maxUnits <= 0)
		return 0;

	int count = 0;
	const unsigned char* p = reinterpret_cast<const unsigned char*>(utf8);
	while (*p) {
		uint32_t cp = 0;
		int extra = 0;
		const unsigned char c = *p;
		if (c < 0x80)                { cp = c;          extra = 0; }
		else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F;   extra = 1; }
		else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F;   extra = 2; }
		else if ((c & 0xF8) == 0xF0) { cp = c & 0x07;   extra = 3; }
		else { ++p; continue; }                          // stray continuation or invalid lead

		int i = 1;
		for (; i <= extra; ++i) {
			if ((p[i] & 0xC0) != 0x80)
				break;
			cp = (cp << 6) | (p[i] & 0x3F);
		}
		if (i <= extra) { ++p; continue; }               // truncated: skip the lead byte

		static const uint32_t minForLength[4] = { 0, 0x80, 0x800, 0x10000 };
		if (cp < minForLength[extra] || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
			++p;                                          // overlong, out of range or a surrogate
			continue;
		}
		p += extra + 1;

		if (cp < 0x20 || cp == 0x7F)
			continue;

		if (cp < 0x10000) {
			if (count >= maxUnits) break;
			out[count++] = cp;
		} else {
			if (count + 2 > maxUnits) break;              // never split a pair
			cp -= 0x10000;
			out[count++] = 0xD800 + (cp >> 10);
			out[count++] = 0xDC00 + (cp & 0x3FF);
		}
	}
	return count;
}
