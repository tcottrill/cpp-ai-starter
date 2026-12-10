#include "win32_system_settings.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

static STICKYKEYS g_stickyKeys = { sizeof(STICKYKEYS), 0 };
static TOGGLEKEYS g_toggleKeys = { sizeof(TOGGLEKEYS), 0 };
static FILTERKEYS g_filterKeys = { sizeof(FILTERKEYS), 0 };

// True while our changed values are the live system settings. Guards both
// directions: a second disable must not re-read (it would save our own changed
// values as "the user's"), and a restore with nothing saved must not write
// zeroed structs over the user's settings.
static bool g_accessibilityDisabled = false;
static bool g_keepAwakeHeld = false;

static void DisableAccessibilityPrompts()
{
	if (g_accessibilityDisabled)
		return;

	// Re-read on every disable: the user may have changed them while the game
	// was in the background.
	SystemParametersInfo(SPI_GETSTICKYKEYS, sizeof(g_stickyKeys), &g_stickyKeys, 0);
	SystemParametersInfo(SPI_GETTOGGLEKEYS, sizeof(g_toggleKeys), &g_toggleKeys, 0);
	SystemParametersInfo(SPI_GETFILTERKEYS, sizeof(g_filterKeys), &g_filterKeys, 0);

	if (g_stickyKeys.dwFlags & SKF_HOTKEYACTIVE) {
		STICKYKEYS sk = g_stickyKeys;
		sk.dwFlags &= ~SKF_HOTKEYACTIVE;
		sk.dwFlags &= ~SKF_CONFIRMHOTKEY;
		SystemParametersInfo(SPI_SETSTICKYKEYS, sizeof(sk), &sk, 0);
	}
	if (g_toggleKeys.dwFlags & TKF_HOTKEYACTIVE) {
		TOGGLEKEYS tk = g_toggleKeys;
		tk.dwFlags &= ~TKF_HOTKEYACTIVE;
		tk.dwFlags &= ~TKF_CONFIRMHOTKEY;
		SystemParametersInfo(SPI_SETTOGGLEKEYS, sizeof(tk), &tk, 0);
	}
	if (g_filterKeys.dwFlags & FKF_HOTKEYACTIVE) {
		FILTERKEYS fk = g_filterKeys;
		fk.dwFlags &= ~FKF_HOTKEYACTIVE;
		fk.dwFlags &= ~FKF_CONFIRMHOTKEY;
		SystemParametersInfo(SPI_SETFILTERKEYS, sizeof(fk), &fk, 0);
	}

	g_accessibilityDisabled = true;
}

static void RestoreAccessibilityPrompts()
{
	if (!g_accessibilityDisabled)
		return;

	SystemParametersInfo(SPI_SETSTICKYKEYS, sizeof(g_stickyKeys), &g_stickyKeys, 0);
	SystemParametersInfo(SPI_SETTOGGLEKEYS, sizeof(g_toggleKeys), &g_toggleKeys, 0);
	SystemParametersInfo(SPI_SETFILTERKEYS, sizeof(g_filterKeys), &g_filterKeys, 0);
	g_accessibilityDisabled = false;
}

void Win32_SetActiveAppSettings(bool active, bool suppressAccessibilityPrompts, bool keepAwake)
{
	if (active) {
		if (suppressAccessibilityPrompts)
			DisableAccessibilityPrompts();
		if (keepAwake && !g_keepAwakeHeld) {
			SetThreadExecutionState(ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED);
			g_keepAwakeHeld = true;
		}
	}
	else {
		// Restore regardless of the flags: whatever was taken is handed back.
		RestoreAccessibilityPrompts();
		if (g_keepAwakeHeld) {
			SetThreadExecutionState(ES_CONTINUOUS);
			g_keepAwakeHeld = false;
		}
	}
}
