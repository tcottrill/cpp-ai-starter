// SPDX-License-Identifier: MIT
#pragma once

#ifndef UI_MODAL_H
#define UI_MODAL_H

#include <functional>
#include <string>
#include <vector>

#include "ui_draw.h"
#include "ui_theme.h"
#include "ui_panel_layout.h"
#include "ui_widgets.h"
#include "ui_input.h"
#include "rect2d.h"

// -----------------------------------------------------------------------------
// UIMessageBoxResult
// -----------------------------------------------------------------------------
struct UIMessageBoxResult
{
	bool clicked = false;
	int  clickedIndex = -1;
	bool dismissed = false;
};

// -----------------------------------------------------------------------------
// UIMessageBox
// Modal dialog with centered layout, a title, wrapped body text, and 1-3
// buttons.
//
// INPUT OWNERSHIP MODEL
// ---------------------
// To guarantee that underlying widgets never react to clicks while the modal
// is open, the modal takes ownership of input at the START of the frame, not
// during its draw pass. Call ClaimInputIfOpen() once per frame, immediately
// after ui.BeginFrame().
//
//   per frame:
//     ui.BeginFrame(...);
//     dialog.ClaimInputIfOpen(ui);      // <-- required, before any hit tests
//     ...
//     // all other widget hit-tests / emits here; they see inputConsumed true
//     ...
//     dialog.UpdateAndEmit(...);        // modal draws on top, handles own input
//
// FOCUS AND DEFAULT BUTTON
// ------------------------
// Two separate concepts:
//
//   focus: which button is visually highlighted (Selected state). Starts as
//     -1 (no focus) when the dialog opens. Mouse hover, mouse click, or
//     keyboard nav (ui_left/right/up/down) sets focus. Focus is sticky once
//     established; the Selected visual persists until something changes it.
//
//   default button: which button fires when the user presses ui_accept
//     without having focused anything first. Defaults to 0 (the first
//     button, typically the affirmative "Yes"/"OK"). Override per-dialog
//     with defaultButtonIndex before Open(). Set to -1 to require explicit
//     focus before Enter does anything.
//
// If focus is set (>= 0), ui_accept activates the focused button.
// If focus is -1 and defaultButtonIndex >= 0, ui_accept activates the default.
// If both are -1, ui_accept does nothing.
//
// USAGE
// -----
//   (A) Poll the returned result each frame:
//       dialog.Open("Quit?", "...", {"Yes","No"});
//       UIMessageBoxResult r = dialog.UpdateAndEmit(...);
//       if (r.clickedIndex == 0)      Quit();
//       else if (r.clickedIndex == 1) { /* cancel */ }
//       else if (r.dismissed)         { /* esc */ }
//
//   (B) Set a callback at open time (fires once, auto-closes):
//       dialog.OpenWithCallback("Quit?", "...", {"Yes","No"},
//           [](int idx, bool dismissed) { ... });
//
// FIRST-FRAME MOUSE SUPPRESSION
// -----------------------------
// The click that OPENS the modal is still latched in UIInputState on the
// frame the modal first runs. The modal ignores mouse clicks on its first
// frame so that stale click cannot instantly activate a button. Keyboard
// accept/back still work on frame 1 as long as focus or default is set.
//
// Keyboard nav (via UIInputState::actionNav, if useActions is set):
//   ui_left / ui_up    -> previous button (wraps; establishes focus if -1)
//   ui_right / ui_down -> next button (wraps; establishes focus if -1)
//   ui_accept          -> activate focused button, or default if no focus
//   ui_back            -> dismiss
// -----------------------------------------------------------------------------
class UIMessageBox
{
public:
	using Callback = std::function<void(int buttonIndex, bool dismissed)>;

	int width = 480;
	int height = 220;

	int padding = 20;
	int titleHeight = 38;
	int footerHeight = 48;

	int buttonWidth = 120;
	int buttonHeight = 32;
	int buttonGap = 12;

	bool dismissOnBackdropClick = false;

	// Which button Enter fires when no button has been explicitly focused.
	// -1 = no default (Enter does nothing until user focuses a button).
	// Set BEFORE calling Open() if you want to override per-dialog.
	int defaultButtonIndex = 0;

	void Open(const std::string& title,
		const std::string& body,
		const std::vector<std::string>& buttonLabels)
	{
		title_ = title;
		body_ = body;
		buttons_ = buttonLabels;
		open_ = true;
		focused_ = -1;  // no initial focus; user must hover/click/tab to pick
		callback_ = nullptr;
		justOpened_ = true;
	}

	void OpenWithCallback(const std::string& title,
		const std::string& body,
		const std::vector<std::string>& buttonLabels,
		Callback cb)
	{
		title_ = title;
		body_ = body;
		buttons_ = buttonLabels;
		open_ = true;
		focused_ = -1;
		callback_ = std::move(cb);
		justOpened_ = true;
	}

	void Close()
	{
		open_ = false;
		focused_ = -1;
		callback_ = nullptr;
		justOpened_ = false;
	}

	bool IsOpen() const { return open_; }

	int GetFocusedIndex() const { return focused_; }

	// Explicitly set focus. -1 clears focus.
	void SetFocusedIndex(int i)
	{
		if (buttons_.empty() || i < 0)
		{
			focused_ = -1;
			return;
		}
		if (i >= (int)buttons_.size())
			i = (int)buttons_.size() - 1;
		focused_ = i;
	}

	// -------------------------------------------------------------------------
	// ClaimInputIfOpen
	// Call once per frame, immediately after ui.BeginFrame(). If the modal
	// is open, sets ui.inputConsumed = true so all subsequent widget
	// hit-tests in the frame return empty state.
	// -------------------------------------------------------------------------
	void ClaimInputIfOpen(const UIInputState& ui) const
	{
		if (open_)
			ui.inputConsumed = true;
	}

	// -------------------------------------------------------------------------
	// UpdateAndEmit
	// -------------------------------------------------------------------------
	UIMessageBoxResult UpdateAndEmit(
		UIDrawList& list,
		const UIInputState& ui,
		bool useActions,
		const UITheme& theme,
		int screenW,
		int screenH)
	{
		UIMessageBoxResult result{};

		if (!open_)
			return result;

		// Own Overlay stacking scope: backdrop, panel and buttons paint above
		// the screen as one unit; layers order them inside the scope.
		UIDrawStackScope modalScope(list, UIDrawLayer::Overlay);

		const bool firstFrame = justOpened_;
		justOpened_ = false;

		// Defensive: ensure inputConsumed is set even if ClaimInputIfOpen
		// wasn't called. Does no harm if it already is.
		ui.inputConsumed = true;

		// ---------------------------------------------------------------------
		// Backdrop.
		// ---------------------------------------------------------------------
		list.AddRect(
			Rect2D(0.0f, 0.0f, (float)screenW, (float)screenH),
			theme.overlay.modalDimColor,
			UIDrawLayer::Background,  // bottom of the modal's own scope
			0
		);

		// ---------------------------------------------------------------------
		// Panel layout: centered on screen.
		// ---------------------------------------------------------------------
		const int px = (screenW - width) / 2;
		const int py = (screenH - height) / 2;

		UIPanelLayout layout(px, py, width, height);
		layout.SetPadding(padding);
		layout.SetTitleHeight(titleHeight);
		layout.SetFooterHeight(footerHeight);

		UIEmitPanelBacking(list, layout, theme);

		if (!title_.empty())
			UIEmitPanelTitle(list, layout, title_, theme);

		if (!body_.empty())
		{
			UITextStyle bodyStyle;
			bodyStyle.role = UITextRole::Body;
			bodyStyle.color = theme.bodyText;
			bodyStyle.align = UITextAlign::Center;
			bodyStyle.vAlign = UITextVAlign::Middle;
			bodyStyle.flags = UI_TEXT_WRAP | UI_TEXT_CLIP;
			list.AddText(layout.BodyRect(), body_, bodyStyle,
				UIDrawLayer::ContentFront, 0);
		}

		// ---------------------------------------------------------------------
		// Keyboard navigation. Left/Right/Up/Down move focus, wrapping at
		// the ends. If focus is -1, left/up go to the last button and
		// right/down go to the first.
		// ---------------------------------------------------------------------
		if (useActions && !buttons_.empty())
		{
			const int n = (int)buttons_.size();

			if (ui.ActionPressed(UIActionKey::Left) || ui.ActionPressed(UIActionKey::Up))
			{
				if (focused_ < 0)
					focused_ = n - 1;
				else
					focused_ = (focused_ - 1 + n) % n;
			}
			else if (ui.ActionPressed(UIActionKey::Right) || ui.ActionPressed(UIActionKey::Down))
			{
				if (focused_ < 0)
					focused_ = 0;
				else
					focused_ = (focused_ + 1) % n;
			}

			if (ui.ActionPressed(UIActionKey::Accept))
			{
				// Activate focused button if any, otherwise default button.
				int activate = (focused_ >= 0) ? focused_ : defaultButtonIndex;
				if (activate >= 0 && activate < n)
				{
					result.clicked = true;
					result.clickedIndex = activate;
					FireCallbackAndClose(result);
					return result;
				}
				// No focus and no valid default; ignore.
			}

			if (ui.ActionPressed(UIActionKey::Back))
			{
				result.dismissed = true;
				FireCallbackAndClose(result);
				return result;
			}
		}

		// ---------------------------------------------------------------------
		// Button row. Hit-test directly, bypassing inputConsumed.
		// Mouse hover establishes focus on the hovered button.
		// ---------------------------------------------------------------------
		const int buttonCount = (int)buttons_.size();
		if (buttonCount > 0)
		{
			const int totalW = buttonCount * buttonWidth + (buttonCount - 1) * buttonGap;
			const int rowY = layout.FooterY() + (layout.FooterH() - buttonHeight) / 2;
			int x = layout.FooterX() + (layout.FooterW() - totalW) / 2;

			// First pass: find which button (if any) the mouse is over this
			// frame, so we can set focus accordingly. We do this before the
			// draw loop so the draw loop sees the updated focus value.
			int mouseHoverIndex = -1;
			{
				int hx = x;
				for (int i = 0; i < buttonCount; ++i)
				{
					Rect2D br((float)hx, (float)rowY,
						(float)buttonWidth, (float)buttonHeight);
					UIRect uir{ (int)br.x, (int)br.y, (int)br.width, (int)br.height };
					if (ui.IsMouseOver(uir))
					{
						mouseHoverIndex = i;
						break;
					}
					hx += buttonWidth + buttonGap;
				}
			}

			// Mouse hover sets focus. Only on actual mouse movement so
			// keyboard-established focus isn't clobbered when the mouse is
			// sitting still on another button.
			if (mouseHoverIndex >= 0 && ui.mouse.moved)
				focused_ = mouseHoverIndex;

			for (int i = 0; i < buttonCount; ++i)
			{
				Rect2D br((float)x, (float)rowY,
					(float)buttonWidth, (float)buttonHeight);

				UIWidgetState state;
				UIRect uir{ (int)br.x, (int)br.y, (int)br.width, (int)br.height };

				state.hovered = ui.IsMouseOver(uir);

				if (!firstFrame)
				{
					state.pressed = state.hovered && ui.IsLDown();
					state.clicked = state.hovered && ui.WasLClicked();
				}

				state.selected = (i == focused_);

				UIEmitButton(list, br, buttons_[i], state, theme);

				if (state.clicked)
				{
					result.clicked = true;
					result.clickedIndex = i;
					focused_ = i;
				}

				x += buttonWidth + buttonGap;
			}
		}

		// ---------------------------------------------------------------------
		// Backdrop click dismissal, if enabled. Also suppressed on first frame.
		// ---------------------------------------------------------------------
		if (dismissOnBackdropClick && !result.clicked && !firstFrame)
		{
			UIRect panelRect{ px, py, width, height };
			if (ui.WasLPressed() && !ui.IsMouseOver(panelRect))
			{
				result.dismissed = true;
			}
		}

		if (result.clicked || result.dismissed)
		{
			FireCallbackAndClose(result);
		}

		return result;
	}

private:
	void FireCallbackAndClose(const UIMessageBoxResult& r)
	{
		Callback cb = callback_;
		Close();
		if (cb)
		{
			const int idx = r.dismissed ? -1 : r.clickedIndex;
			cb(idx, r.dismissed);
		}
	}

private:
	bool open_ = false;
	bool justOpened_ = false;
	int focused_ = -1;
	std::string title_;
	std::string body_;
	std::vector<std::string> buttons_;
	Callback callback_ = nullptr;
};

#endif // UI_MODAL_H
