// SPDX-License-Identifier: MIT
#pragma once

#ifndef UI_FILE_PICKER_H
#define UI_FILE_PICKER_H

#include <functional>
#include <string>
#include <vector>

#include "rect2d.h"
#include "ui_scrollbar.h"
#include "sys_dir.h"

// Forward declarations to keep this header light.
class UIDrawList;
struct UIInputState;
struct UITheme;
struct UIFontSet;


// -----------------------------------------------------------------------------
// UIFilePickerMode
// Two roles the picker can play. PickFile: user selects a file to load.
// PickDirectory: user navigates to a directory and presses Open; the directory
// itself is the pick (no file selection step).
// -----------------------------------------------------------------------------
enum class UIFilePickerMode
{
	PickFile,
	PickDirectory
};


// -----------------------------------------------------------------------------
// UIFilePicker
// Modal file browser. Same usage pattern as UIMessageBox:
//
//   1. Hold one instance (static/member).
//   2. Call Open(...) or OpenWithCallback(...) when you want it to appear.
//   3. Each frame, immediately after ui.BeginFrame():
//        picker.ClaimInputIfOpen(ui);
//   4. Later each frame, after other widgets have run their input:
//        picker.UpdateAndEmit(drawList, ui, theme, fonts, screenW, screenH);
//   5. When the user picks or cancels, the callback fires once and the dialog
//      closes itself.
//
// Navigation flow:
//   - Start: shows the drive list ("Drives").
//   - Click a drive -> enter it.
//   - Click a directory -> selects it.
//   - Double-click a directory -> enters it.
//   - Click "..": selects it. Double-click ".." goes up one level (or back to
//     drive list if the current directory is a drive root).
//   - Click a file (PickFile mode): selects it.
//   - Double-click a file (PickFile mode): same as clicking Open.
//   - In PickDirectory mode, files are not shown at all.
//   - Up/Down, PageUp/PageDown, Home/End select rows; Enter activates the
//     selected row, Escape cancels, and Backspace navigates to the parent.
//
// Callback signature:
//   void(const std::string& pickedPath, bool cancelled)
//     pickedPath is UTF-8. Empty if cancelled.
// -----------------------------------------------------------------------------
class UIFilePicker
{
public:
	using Callback = std::function<void(const std::string& pickedPath, bool cancelled)>;

	// Layout / styling knobs. Override before Open() if you want non-defaults.
	int width = 720;
	int height = 520;

	int padding = 16;
	int titleHeight = 38;
	int pathBarHeight = 28;
	int footerHeight = 48;

	int rowHeight = 24;

	int buttonWidth = 110;
	int buttonHeight = 32;
	int buttonGap = 10;

	// Double-click threshold in seconds. Windows default is 0.5.
	float doubleClickSeconds = 0.5f;

	// -------------------------------------------------------------------------
	// Open / OpenWithCallback
	// Opens the dialog. 'filter' is a Windows-style pattern like "*.png;*.jpg".
	// Empty or "*" means all files. In PickDirectory mode the filter is
	// ignored (files aren't shown).
	//
	// 'startPath' is where the picker opens. Pass "" to start on the drive
	// list. The picker does not validate the path up front; if it's invalid,
	// the initial enumeration will fall back (go up, eventually to drives).
	// -------------------------------------------------------------------------
	void Open(const std::string& title,
		UIFilePickerMode mode,
		const std::string& filter,
		const std::string& startPath);

	void OpenWithCallback(const std::string& title,
		UIFilePickerMode mode,
		const std::string& filter,
		const std::string& startPath,
		Callback cb);

	void Close();

	bool IsOpen() const { return open_; }

	// -------------------------------------------------------------------------
	// ClaimInputIfOpen
	// Sets ui.inputConsumed = true when this modal is open so widgets under it
	// do not react. Call once per frame, immediately after ui.BeginFrame().
	// -------------------------------------------------------------------------
	void ClaimInputIfOpen(const UIInputState& ui) const;

	// -------------------------------------------------------------------------
	// UpdateAndEmit
	// Runs the picker's input processing and emits its draw commands. Call
	// once per frame, late (after other widgets have run their input so this
	// draws on top).
	//
	// Does nothing if the picker is not open.
	// -------------------------------------------------------------------------
	void UpdateAndEmit(UIDrawList& drawList,
		const UIInputState& ui,
		const UITheme& theme,
		const UIFontSet& fonts,
		int screenW,
		int screenH,
		float dt);

private:
	// Persistent state across frames.
	bool             open_ = false;
	bool             justOpened_ = false;
	UIFilePickerMode mode_ = UIFilePickerMode::PickFile;

	std::string title_;
	std::string filter_;
	std::string currentPath_;   // "" means drive-list view
	Callback    callback_;

	// Cached entries for currentPath_. Rebuilt only when navigation happens,
	// not every frame.
	std::vector<DirEntry> entries_;

	int    selectedIndex_ = -1;

	// Double-click detection.
	int   lastClickedIndex_ = -1;
	float clicksSinceLast_ = 0.0f;   // seconds since lastClickedIndex_ was clicked

	// Scrollbar state for the entry list.
	UIScrollbarState listScroll_;

	// Cached modal rect (where the dialog was last drawn). Used by
	// ClaimInputIfOpen's doc but not strictly required; kept for symmetry.
	Rect2D lastModalRect_{};

	// Reload entries_ from currentPath_ (or drives if currentPath_ is empty).
	// On failure, pops up one level and retries; bottoms out at drive list.
	void ReloadEntries();

	// Navigate into the given entry. For ".." and directories, updates
	// currentPath_ and reloads. For files, does nothing (callers handle file
	// selection separately).
	void NavigateInto(const DirEntry& entry);

	// Fire the callback (if any) and close.
	void FireAndClose(const std::string& pickedPath, bool cancelled);
};

#endif // UI_FILE_PICKER_H
