// SPDX-License-Identifier: MIT
#include "ui_file_picker.h"

#include <algorithm>
#include <cstdio>

#include "ui_draw.h"
#include "ui_input.h"
#include "ui_theme.h"
#include "ui_scrollbar.h"
#include "winfont.h"
#include "sys_log.h"


// -----------------------------------------------------------------------------
// Internal helpers local to this file. Kept in anonymous namespace.
// -----------------------------------------------------------------------------
namespace
{
	// Compose a prefix for a DirEntry. Directories show "[DIR] "; ".." shows
	// "[UP]  "; files have no prefix.
	const char* RowPrefix(const DirEntry& e)
	{
		if (e.name == "..") return "[UP]  ";
		if (e.isDirectory)  return "[DIR] ";
		return "";
	}

	// Rough visible row count is reserved for later use when we wire up
	// PageUp/PageDown keyboard nav. Omitted until then.

	// Emits a single text line within a rect at the given layer. Avoids having
	// to build a UITextStyle manually at every call site.
	void EmitText(UIDrawList& list,
		const Rect2D& rect,
		const std::string& text,
		const Vec4& color,
		UIDrawLayer layer,
		int zOrder,
		UITextAlign halign = UITextAlign::Left,
		UITextVAlign valign = UITextVAlign::Middle,
		float scale = 1.0f)
	{
		UITextStyle s;
		s.role = UITextRole::Body;
		s.color = color;
		s.align = halign;
		s.vAlign = valign;
		s.flags = UI_TEXT_CLIP;
		s.scale = scale;
		list.AddText(rect, text, s, layer, zOrder);
	}
}


// -----------------------------------------------------------------------------
// Open
// -----------------------------------------------------------------------------
void UIFilePicker::Open(const std::string& title,
	UIFilePickerMode mode,
	const std::string& filter,
	const std::string& startPath)
{
	OpenWithCallback(title, mode, filter, startPath, nullptr);
}


// -----------------------------------------------------------------------------
// OpenWithCallback
// -----------------------------------------------------------------------------
void UIFilePicker::OpenWithCallback(const std::string& title,
	UIFilePickerMode mode,
	const std::string& filter,
	const std::string& startPath,
	Callback cb)
{
	title_ = title;
	mode_ = mode;
	filter_ = filter;
	currentPath_ = startPath;
	callback_ = std::move(cb);

	selectedIndex_ = -1;
	lastClickedIndex_ = -1;
	clicksSinceLast_ = 0.0f;
	listScroll_ = UIScrollbarState{};

	open_ = true;
	justOpened_ = true;

	ReloadEntries();
}


// -----------------------------------------------------------------------------
// Close
// -----------------------------------------------------------------------------
void UIFilePicker::Close()
{
	open_ = false;
	justOpened_ = false;
	callback_ = nullptr;
	entries_.clear();
	selectedIndex_ = -1;
}


// -----------------------------------------------------------------------------
// ClaimInputIfOpen
// -----------------------------------------------------------------------------
void UIFilePicker::ClaimInputIfOpen(const UIInputState& ui) const
{
	if (open_)
		ui.inputConsumed = true;
}


// -----------------------------------------------------------------------------
// FireAndClose
// -----------------------------------------------------------------------------
void UIFilePicker::FireAndClose(const std::string& pickedPath, bool cancelled)
{
	// Move the callback out before firing so Close() does not null it mid-call
	// if the callback re-opens the picker.
	Callback cb = std::move(callback_);
	callback_ = nullptr;

	Close();

	if (cb)
		cb(pickedPath, cancelled);
}


// -----------------------------------------------------------------------------
// ReloadEntries
// If currentPath_ is empty, show drive list. Otherwise enumerate the directory.
// On failure, pop up one level and retry. Bottoms out at drive list (which
// always succeeds on Windows).
// -----------------------------------------------------------------------------
void UIFilePicker::ReloadEntries()
{
	entries_.clear();
	selectedIndex_ = -1;
	listScroll_.scrollY = 0.0f;
	listScroll_.isDragging = false;

	// Loop in case enumeration keeps failing and we need to pop up multiple
	// levels. Bounded to prevent infinite loops on pathological cases.
	for (int guard = 0; guard < 16; ++guard)
	{
		if (currentPath_.empty())
		{
			if (EnumerateDrives(entries_))
				return;
			// Drive enumeration failed: nothing we can do. Leave empty.
			LOG_ERROR("UIFilePicker::ReloadEntries: drive enumeration failed.");
			return;
		}

		// In PickDirectory mode, pass an impossible filter that rejects all
		// files. Directories are always shown regardless of filter.
		const std::string effectiveFilter =
			(mode_ == UIFilePickerMode::PickDirectory)
				? std::string("*.__no_files__")
				: filter_;

		if (EnumerateDirectory(currentPath_, effectiveFilter, entries_))
			return;

		// Enumeration failed. Pop up one level and try again.
		LOG_ERROR("UIFilePicker::ReloadEntries: failed for path '%s', popping up.",
			currentPath_.c_str());
		currentPath_ = GetParentDirectory(currentPath_);
	}

	// Gave up after the guard.
	LOG_ERROR("UIFilePicker::ReloadEntries: exceeded retry guard; giving up.");
	entries_.clear();
}


// -----------------------------------------------------------------------------
// NavigateInto
// Enters a directory (or ".."). For files, does nothing (the caller's
// UpdateAndEmit handles file activation directly).
// -----------------------------------------------------------------------------
void UIFilePicker::NavigateInto(const DirEntry& entry)
{
	if (!entry.isDirectory)
		return;

	if (entry.name == "..")
	{
		currentPath_ = GetParentDirectory(currentPath_);
	}
	else if (currentPath_.empty())
	{
		// We are in drive-list view. entry.name is already a full drive path
		// like "C:\".
		currentPath_ = entry.name;
	}
	else
	{
		currentPath_ = JoinPath(currentPath_, entry.name);
	}

	ReloadEntries();
}


// -----------------------------------------------------------------------------
// UpdateAndEmit
// -----------------------------------------------------------------------------
void UIFilePicker::UpdateAndEmit(UIDrawList& drawList,
	const UIInputState& ui,
	const UITheme& theme,
	const UIFontSet& fonts,
	int screenW,
	int screenH,
	float dt)
{
	if (!open_)
		return;

	// Own Overlay stacking scope: the picker paints above the screen that
	// hosts it as one unit; its explicit zOrders order it internally.
	UIDrawStackScope pickerScope(drawList, UIDrawLayer::Overlay);

	// --- First-frame guard: swallow the stale LMB state that was pressed
	// the frame we opened (otherwise the click that opened the dialog can
	// fire a row or button on frame 1).
	const bool firstFrame = justOpened_;
	justOpened_ = false;

	// Advance double-click timer regardless.
	if (lastClickedIndex_ >= 0)
	{
		clicksSinceLast_ += dt;
		if (clicksSinceLast_ > doubleClickSeconds)
			lastClickedIndex_ = -1;
	}

	// --- Dialog rect, centered on screen ---
	const int dw = (width > screenW) ? screenW : width;
	const int dh = (height > screenH) ? screenH : height;
	const int dx = (screenW - dw) / 2;
	const int dy = (screenH - dh) / 2;
	const Rect2D modalRect((float)dx, (float)dy, (float)dw, (float)dh);
	lastModalRect_ = modalRect;

	// --- Backdrop dimmer over everything behind the modal ---
	const Rect2D backdrop(0.0f, 0.0f, (float)screenW, (float)screenH);
	drawList.AddRect(backdrop,
		Vec4(0.0f, 0.0f, 0.0f, 0.55f),
		UIDrawLayer::Overlay, 0);

	// --- Modal panel backing ---
	drawList.AddRect(modalRect,
		theme.panel.colors.normalFill,
		UIDrawLayer::Overlay, 1);
	if (theme.panel.borderThickness > 0.0f)
	{
		drawList.AddBorder(modalRect,
			theme.panel.colors.normalBorder,
			theme.panel.borderThickness,
			UIDrawLayer::Overlay, 2);
	}

	// --- Title bar ---
	const Rect2D titleRect(modalRect.x,
		modalRect.y,
		modalRect.width,
		(float)titleHeight);
	drawList.AddRect(titleRect, theme.titleBarFill,
		UIDrawLayer::Overlay, 3);

	// Title text, left-padded.
	const Rect2D titleTextRect(
		titleRect.x + (float)padding,
		titleRect.y,
		titleRect.width - (float)(padding * 2),
		titleRect.height);
	EmitText(drawList, titleTextRect, title_, theme.titleText,
		UIDrawLayer::Overlay, 4, UITextAlign::Left, UITextVAlign::Middle);

	// --- Path bar ---
	const Rect2D pathRect(modalRect.x + (float)padding,
		titleRect.y + titleRect.height + 4.0f,
		modalRect.width - (float)(padding * 2),
		(float)pathBarHeight);
	drawList.AddRect(pathRect,
		Vec4(0.0f, 0.0f, 0.0f, 0.30f),
		UIDrawLayer::Overlay, 5);
	drawList.AddBorder(pathRect,
		theme.separatorColor,
		1.0f,
		UIDrawLayer::Overlay, 6);

	const std::string pathLabel = currentPath_.empty() ? "Drives" : currentPath_;
	const Rect2D pathTextRect(
		pathRect.x + 6.0f,
		pathRect.y,
		pathRect.width - 12.0f,
		pathRect.height);
	EmitText(drawList, pathTextRect, pathLabel, theme.sectionHeaderText,
		UIDrawLayer::Overlay, 7, UITextAlign::Left, UITextVAlign::Middle);

	// --- Footer / button row rect ---
	const Rect2D footerRect(modalRect.x,
		modalRect.y + modalRect.height - (float)footerHeight,
		modalRect.width,
		(float)footerHeight);

	// --- List rect = everything between the path bar and footer ---
	const Rect2D listRect(
		modalRect.x + (float)padding,
		pathRect.y + pathRect.height + 4.0f,
		modalRect.width - (float)(padding * 2),
		(modalRect.y + modalRect.height - (float)footerHeight)
			- (pathRect.y + pathRect.height + 4.0f) - 4.0f);

	// List backing.
	drawList.AddRect(listRect,
		Vec4(0.0f, 0.0f, 0.0f, 0.25f),
		UIDrawLayer::Overlay, 8);
	drawList.AddBorder(listRect,
		theme.separatorColor,
		1.0f,
		UIDrawLayer::Overlay, 9);

	// --- Scrollbar layout for the list ---
	const int scrollbarWidth = 10;
	const int scrollbarInset = 2;

	UIScrollbarLayout sbLayout;
	sbLayout.trackRect = Rect2D(
		listRect.x + listRect.width - (float)scrollbarWidth - (float)scrollbarInset,
		listRect.y + (float)scrollbarInset,
		(float)scrollbarWidth,
		listRect.height - (float)(scrollbarInset * 2));
	sbLayout.viewHeight = listRect.height;
	sbLayout.contentHeight = (float)((int)entries_.size() * rowHeight);

	UIScrollbarStyle sbStyle;   // defaults: hitSlop 4, wheelStep 0 (auto)

	// Scrollbar input. Wheel fires over either track or the list body.
	const Rect2D listBodyForWheel(
		listRect.x,
		listRect.y,
		listRect.width - (float)scrollbarWidth - (float)scrollbarInset * 2.0f,
		listRect.height);

	// The picker is modal: we handle input ourselves and ignore ui.inputConsumed
	// (which WE set via ClaimInputIfOpen). Temporarily clear it for nested
	// widget calls that respect it.
	const bool savedConsumed = ui.inputConsumed;
	ui.inputConsumed = false;

	if (!firstFrame)
	{
		UIScrollbar_HandleInput(listScroll_, ui, sbLayout, sbStyle, theme,
			&listBodyForWheel, nullptr);
	}

	// --- Entry list: hit-test and draw ---
	const Rect2D listInner(
		listRect.x,
		listRect.y,
		listRect.width - (float)scrollbarWidth - (float)scrollbarInset * 2.0f,
		listRect.height);

	std::vector<UINavigationKey> navigationKeys;
	ui.GetNavigationKeys(navigationKeys);
	bool cancelRequested = false;
	bool acceptPressed = false;
	bool keyboardSelectionChanged = false;

	// The opening key can still be present in the frame that created the
	// picker. Ignore every navigation action on that frame, including cancel.
	if (!firstFrame)
	{
		for (UINavigationKey navKey : navigationKeys)
		{
			if (navKey == UINavigationKey::Cancel)
			{
				cancelRequested = true;
				break;
			}
		}

		if (!cancelRequested)
		{
			const int lastIndex = (int)entries_.size() - 1;
			const int visibleRows = (std::max)(1,
				(int)(sbLayout.viewHeight / (float)(rowHeight > 0 ? rowHeight : 1)));
			for (UINavigationKey navKey : navigationKeys)
			{
				int nextIndex = selectedIndex_;
				switch (navKey)
				{
				case UINavigationKey::Up:
					nextIndex = (selectedIndex_ < 0) ? lastIndex : (std::max)(0, selectedIndex_ - 1);
					keyboardSelectionChanged = true;
					break;
				case UINavigationKey::Down:
					nextIndex = (selectedIndex_ < 0) ? 0 : selectedIndex_ + 1;
					keyboardSelectionChanged = true;
					break;
				case UINavigationKey::PageUp:
					nextIndex = (selectedIndex_ < 0) ? 0 : selectedIndex_ - visibleRows;
					keyboardSelectionChanged = true;
					break;
				case UINavigationKey::PageDown:
					nextIndex = (selectedIndex_ < 0) ? 0 : selectedIndex_ + visibleRows;
					keyboardSelectionChanged = true;
					break;
				case UINavigationKey::Home:
					nextIndex = entries_.empty() ? -1 : 0;
					keyboardSelectionChanged = true;
					break;
				case UINavigationKey::End:
					nextIndex = lastIndex;
					keyboardSelectionChanged = true;
					break;
				case UINavigationKey::Accept:
					acceptPressed = true;
					break;
				case UINavigationKey::Back:
					if (!currentPath_.empty())
					{
						DirEntry parentEntry;
						parentEntry.name = "..";
						parentEntry.isDirectory = true;
						NavigateInto(parentEntry);
						sbLayout.contentHeight = (float)((int)entries_.size() * rowHeight);
						UIScrollbar_ClampScrollY(listScroll_, sbLayout);
						keyboardSelectionChanged = true;
					}
					break;
				case UINavigationKey::Cancel:
					break;
				}
				if (navKey == UINavigationKey::Back || navKey == UINavigationKey::Accept)
					break;

				if (nextIndex != selectedIndex_)
				{
					if (nextIndex < 0 && selectedIndex_ >= 0) nextIndex = 0;
					if (nextIndex < -1) nextIndex = -1;
					if (nextIndex > lastIndex) nextIndex = lastIndex;
					selectedIndex_ = nextIndex;
					keyboardSelectionChanged = true;
				}
			}
		}
	}

	if (keyboardSelectionChanged && selectedIndex_ >= 0 && !entries_.empty())
	{
		const float rowTop = (float)(selectedIndex_ * rowHeight);
		const float rowBot = rowTop + (float)rowHeight;
		if (rowTop < listScroll_.scrollY)
			listScroll_.scrollY = rowTop;
		else if (rowBot > listScroll_.scrollY + sbLayout.viewHeight)
			listScroll_.scrollY = rowBot - sbLayout.viewHeight;
		UIScrollbar_ClampScrollY(listScroll_, sbLayout);
	}

	drawList.PushClip(listInner, UIDrawLayer::Overlay, 10);

	// We'll discover double-click via the lastClickedIndex_/clicksSinceLast_
	// pair. The LMB-press edge drives single-click handling.
	int activatedIndex = -1;  // set if a row was double-clicked / enter-like

	{
		UIInputClipScope listInputClip(ui, UIRect{
			(int)listInner.x, (int)listInner.y,
			(int)listInner.width, (int)listInner.height });
	for (int i = 0; i < (int)entries_.size(); ++i)
	{
		const float rowY = listInner.y - listScroll_.scrollY + (float)(i * rowHeight);
		const Rect2D rowRect(listInner.x, rowY, listInner.width, (float)rowHeight);

		// Skip rows completely outside the visible list area.
		if (rowY + (float)rowHeight < listInner.y) continue;
		if (rowY > listInner.y + listInner.height) break;

		const DirEntry& entry = entries_[i];
		const bool isSelected = (i == selectedIndex_);

		// Hit test.
		UIRect rowHitRect{
			(int)rowRect.x, (int)rowRect.y,
			(int)rowRect.width, (int)rowRect.height };
		const bool hovered = ui.IsMouseOver(rowHitRect);
		const bool pressed = !firstFrame && hovered && ui.WasLPressed();

		if (pressed)
		{
			selectedIndex_ = i;

			// Double-click detection.
			if (lastClickedIndex_ == i && clicksSinceLast_ <= doubleClickSeconds)
			{
				activatedIndex = i;
				lastClickedIndex_ = -1;  // consume the double-click
				clicksSinceLast_ = 0.0f;
			}
			else
			{
				lastClickedIndex_ = i;
				clicksSinceLast_ = 0.0f;
			}
		}

		// Row background + border per state.
		UIVisualState rowState = UIVisualState::Normal;
		if (isSelected)      rowState = UIVisualState::Selected;
		else if (hovered)    rowState = UIVisualState::Hovered;

		const Vec4 rowFill = theme.row.colors.FillFor(rowState);
		const Vec4 rowBorder = theme.row.colors.BorderFor(rowState);
		const Vec4 rowText = theme.row.colors.TextFor(rowState);

		if (rowFill.a > 0.0f)
			drawList.AddRect(rowRect, rowFill, UIDrawLayer::Overlay, 11);
		if (rowBorder.a > 0.0f && theme.row.borderThickness > 0.0f)
			drawList.AddBorder(rowRect, rowBorder,
				theme.row.borderThickness,
				UIDrawLayer::Overlay, 12);

		// Row text (prefix + name).
		const std::string rowLabel = std::string(RowPrefix(entry)) + entry.name;
		const Rect2D rowTextRect(
			rowRect.x + 6.0f,
			rowRect.y,
			rowRect.width - 12.0f,
			rowRect.height);
		EmitText(drawList, rowTextRect, rowLabel, rowText,
			UIDrawLayer::Overlay, 13,
			UITextAlign::Left, UITextVAlign::Middle);
	}
	}

	drawList.PopClip(UIDrawLayer::Overlay, 14);

	// --- Handle row activation ---
	// A row can also be activated by Enter: if an entry is selected and Enter
	// was pressed this frame.
	if (!firstFrame && !cancelRequested && acceptPressed && activatedIndex < 0
		&& selectedIndex_ >= 0 && selectedIndex_ < (int)entries_.size())
	{
		activatedIndex = selectedIndex_;
	}

	if (!cancelRequested && activatedIndex >= 0 && activatedIndex < (int)entries_.size())
	{
		const DirEntry& entry = entries_[activatedIndex];
		if (entry.isDirectory)
		{
			NavigateInto(entry);
			sbLayout.contentHeight = (float)((int)entries_.size() * rowHeight);
			UIScrollbar_ClampScrollY(listScroll_, sbLayout);
		}
		else if (mode_ == UIFilePickerMode::PickFile)
		{
			const std::string picked = JoinPath(currentPath_, entry.name);
			ui.inputConsumed = savedConsumed;
			FireAndClose(picked, false);
			return;
		}
	}

	// --- Scrollbar drawing (on top of list) ---
	UIScrollbar_Emit(drawList, listScroll_, sbLayout, sbStyle, theme, ui,
		UIDrawLayer::Overlay, 20);

	// --- Footer buttons: Open, Cancel ---
	const int totalButtonW = (buttonWidth * 2) + buttonGap;
	const int buttonsX = (int)(footerRect.x + footerRect.width - (float)padding
		- (float)totalButtonW);
	const int buttonsY = (int)(footerRect.y + (footerRect.height - (float)buttonHeight) * 0.5f);

	const Rect2D openRect(
		(float)buttonsX,
		(float)buttonsY,
		(float)buttonWidth,
		(float)buttonHeight);
	const Rect2D cancelRect(
		(float)(buttonsX + buttonWidth + buttonGap),
		(float)buttonsY,
		(float)buttonWidth,
		(float)buttonHeight);

	// Determine whether Open is enabled.
	bool openEnabled = false;
	std::string pickedPath;
	if (mode_ == UIFilePickerMode::PickFile)
	{
		if (selectedIndex_ >= 0
			&& selectedIndex_ < (int)entries_.size()
			&& !entries_[selectedIndex_].isDirectory)
		{
			openEnabled = true;
			pickedPath = JoinPath(currentPath_, entries_[selectedIndex_].name);
		}
	}
	else // PickDirectory
	{
		if (!currentPath_.empty())
		{
			openEnabled = true;
			pickedPath = currentPath_;
		}
	}

	// Hit-test Open button.
	UIRect openHit{
		(int)openRect.x, (int)openRect.y,
		(int)openRect.width, (int)openRect.height };
	const bool openHovered = openEnabled && ui.IsMouseOver(openHit);
	const bool openClicked = !firstFrame && openEnabled && openHovered && ui.WasLClicked();

	// Hit-test Cancel button.
	UIRect cancelHit{
		(int)cancelRect.x, (int)cancelRect.y,
		(int)cancelRect.width, (int)cancelRect.height };
	const bool cancelHovered = ui.IsMouseOver(cancelHit);
	const bool cancelClicked = !firstFrame && cancelHovered && ui.WasLClicked();

	// Draw Open button.
	UIVisualState openState = UIVisualState::Normal;
	if (!openEnabled)    openState = UIVisualState::Disabled;
	else if (openHovered) openState = UIVisualState::Hovered;

	drawList.AddRect(openRect,
		theme.button.colors.FillFor(openState),
		UIDrawLayer::Overlay, 30);
	if (theme.button.borderThickness > 0.0f)
	{
		drawList.AddBorder(openRect,
			theme.button.colors.BorderFor(openState),
			theme.button.borderThickness,
			UIDrawLayer::Overlay, 31);
	}
	EmitText(drawList, openRect, "Open",
		theme.button.colors.TextFor(openState),
		UIDrawLayer::Overlay, 32,
		UITextAlign::Center, UITextVAlign::Middle);

	// Draw Cancel button.
	UIVisualState cancelState = UIVisualState::Normal;
	if (cancelHovered) cancelState = UIVisualState::Hovered;

	drawList.AddRect(cancelRect,
		theme.button.colors.FillFor(cancelState),
		UIDrawLayer::Overlay, 30);
	if (theme.button.borderThickness > 0.0f)
	{
		drawList.AddBorder(cancelRect,
			theme.button.colors.BorderFor(cancelState),
			theme.button.borderThickness,
			UIDrawLayer::Overlay, 31);
	}
	EmitText(drawList, cancelRect, "Cancel",
		theme.button.colors.TextFor(cancelState),
		UIDrawLayer::Overlay, 32,
		UITextAlign::Center, UITextVAlign::Middle);

	// --- Resolve outcomes ---
	// (Restore ui.inputConsumed before firing callbacks, in case the callback
	// opens another modal.)
	ui.inputConsumed = savedConsumed;

	if (cancelClicked || cancelRequested)
	{
		FireAndClose("", true);
		return;
	}
	if (openClicked)
	{
		FireAndClose(pickedPath, false);
		return;
	}

	// Reserved for when the picker renders labels in a caller-chosen font.
	// Currently uses the default text style. Marking as used to silence
	// unused-parameter warnings.
	(void)fonts;
}
