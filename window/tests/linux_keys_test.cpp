// Unit tests for LinuxKeyToWKey: keysym table first, evdev fallback.
#include "linux_keys.h"
#include "window_keys.h"
#include <cstdio>

static int g_failures = 0;

static void Check(bool ok, const char* name)
{
	std::printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
	if (!ok) ++g_failures;
}

int main()
{
	Check(LinuxKeyToWKey(0x61, 0) == WKEY_A, "Keys_LowerA");
	Check(LinuxKeyToWKey(0x41, 0) == WKEY_A, "Keys_UpperA");
	Check(LinuxKeyToWKey(0x7a, 0) == WKEY_Z, "Keys_LowerZ");
	Check(LinuxKeyToWKey(0x35, 0) == WKEY_5, "Keys_Digit5");
	Check(LinuxKeyToWKey(0xff1b, 0) == WKEY_ESCAPE, "Keys_Escape");
	Check(LinuxKeyToWKey(0xff0d, 0) == WKEY_RETURN, "Keys_Return");
	Check(LinuxKeyToWKey(0xffc6, 0) == WKEY_F9, "Keys_F9");
	Check(LinuxKeyToWKey(0xffbe, 0) == WKEY_F1, "Keys_F1");
	Check(LinuxKeyToWKey(0xffd5, 0) == WKEY_F24, "Keys_F24");
	Check(LinuxKeyToWKey(0xff51, 0) == WKEY_LEFT, "Keys_Left");
	Check(LinuxKeyToWKey(0xff55, 0) == WKEY_PRIOR, "Keys_PageUp");
	Check(LinuxKeyToWKey(0xff95, 0) == WKEY_NUMPAD7, "Keys_KpHomeNumLockOff");
	Check(LinuxKeyToWKey(0xffb7, 0) == WKEY_NUMPAD7, "Keys_Kp7");
	Check(LinuxKeyToWKey(0xff9e, 0) == WKEY_NUMPAD0, "Keys_KpInsertNumLockOff");
	Check(LinuxKeyToWKey(0xffab, 0) == WKEY_ADD, "Keys_KpAdd");
	Check(LinuxKeyToWKey(0xffe1, 0) == WKEY_LSHIFT, "Keys_ShiftL");
	Check(LinuxKeyToWKey(0xffe2, 0) == WKEY_RSHIFT, "Keys_ShiftR");
	Check(LinuxKeyToWKey(0xffe4, 0) == WKEY_RCONTROL, "Keys_ControlR");
	Check(LinuxKeyToWKey(0xffe9, 0) == WKEY_LMENU, "Keys_AltL");
	Check(LinuxKeyToWKey(0x2c, 0) == WKEY_OEM_COMMA, "Keys_Comma");
	Check(LinuxKeyToWKey(0x3b, 0) == WKEY_OEM_1, "Keys_Semicolon");
	Check(LinuxKeyToWKey(0x27, 0) == WKEY_OEM_7, "Keys_Apostrophe");
	// Layout without Latin keysyms: the evdev code decides.
	Check(LinuxKeyToWKey(0x6c1, 30) == WKEY_A, "Keys_CyrillicFallsBackToEvdevA");
	Check(LinuxKeyToWKey(0, 16) == WKEY_Q, "Keys_EvdevQ");
	Check(LinuxKeyToWKey(0, 2) == WKEY_1, "Keys_Evdev1");
	Check(LinuxKeyToWKey(0, 11) == WKEY_0, "Keys_Evdev0");
	Check(LinuxKeyToWKey(0, 39) == WKEY_OEM_1, "Keys_EvdevSemicolon");
	Check(LinuxKeyToWKey(0, 51) == WKEY_OEM_COMMA, "Keys_EvdevComma");
	Check(LinuxKeyToWKey(0, 44) == WKEY_Z, "Keys_EvdevZ");
	Check(LinuxKeyToWKey(0x12345678, 0) == 0, "Keys_UnknownBoth");
	Check(LinuxKeyToWKey(0, 0) == 0, "Keys_ZeroBoth");

	std::printf("%d failure(s)\n", g_failures);
	return g_failures;
}
