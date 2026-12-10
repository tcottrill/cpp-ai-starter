#pragma once
// ===========================================================================
// win32_system_settings.h - system-wide settings a game changes only while
// it is the active app, and always hands back.
// ===========================================================================

// active = true: turn off the StickyKeys / ToggleKeys / FilterKeys shortcut
// prompts (if suppressAccessibilityPrompts) after saving the user's values,
// and keep the display awake (if keepAwake).
// active = false: restore the saved values and release the keep-awake request.
//
// Call with false when another app is activated, at exit, and from a crash
// handler. Safe to call repeatedly in either direction. Must be called on the
// thread that owns the window (the keep-awake request is per thread).
void Win32_SetActiveAppSettings(bool active, bool suppressAccessibilityPrompts, bool keepAwake);
