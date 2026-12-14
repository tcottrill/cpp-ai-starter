// SPDX-License-Identifier: MIT
#pragma once
#ifndef CONFIRM_DIALOG_H
#define CONFIRM_DIALOG_H

#include <functional>
#include <string>

#include "ui_button.h"
#include "ui_focus_group.h"

struct UIInputState;

// -----------------------------------------------------------------------------
// ConfirmDialog
//
// Reusable modal two-button confirmation prompt. Scenes own an instance,
// open it with a prompt + per-button callbacks, and route input through it.
//
// Defaults: prompt = "Quit", yesLabel = "Yes", noLabel = "No". Override any
// of these per call to repurpose the dialog (e.g. "Save changes?" with
// labels "Save"/"Discard").
//
// Callbacks:
//   onYes  -- fired when the Yes button is clicked. Required.
//   onNo   -- fired when the No button is clicked OR when the dialog is
//             cancelled via ui_back. Optional (nullptr is fine; the dialog
//             still closes).
//
// Input model:
//   Mouse: hover + click on either button works as before.
//   Keyboard / gamepad (when an input state is wired in via SetActionInput):
//     ui_left  / ui_up    -> move focus to the Yes button
//     ui_right / ui_down  -> move focus to the No button
//     ui_next  (Tab)      -> advance focus (Shift+Tab reverses)
//     ui_prev  (Sh+Tab)   -> reverse focus
//     ui_accept (Enter / A) -> activate the focused button
//                              (defaults to Yes if focus is still unset)
//     ui_back   (Esc  / B) -> cancel (== clicking No)
//
//   Scene-side: when the dialog is closed, the scene still owns ui_back / Esc
//   and decides when to call Open(...). The dialog's own ui_back handling
//   only runs while it is open.
//
// Visuals are emitted entirely into the shared g_uiDrawList on the same
// UI layers UIButton uses, so this dialog integrates cleanly with the rest
// of the engine's UI rendering without needing a separate renderer or layer.
//
// ASCII-only comments.
// -----------------------------------------------------------------------------
class ConfirmDialog
{
public:
    using Callback = std::function<void()>;

    // Build the two UIButton widgets once. Safe to call repeatedly.
    void Init();

    // Wire the dialog to the input state whose actionNav drives keyboard and
    // gamepad navigation. Pass nullptr to disable action-driven input (mouse
    // still works). The state is non-owning and must outlive the dialog's use
    // of it. Call once before the first dialog Open().
    void SetActionInput(const UIInputState* input);

    // Show the dialog. Parameter order is chosen so the most common call
    // pattern -- yes-callback + prompt text -- needs only the first two args.
    void Open(Callback   onYes,
              const char* prompt   = "Quit",
              Callback   onNo      = nullptr,
              const char* yesLabel = "Yes",
              const char* noLabel  = "No");

    // Close without firing either callback.
    void Close();

    bool IsOpen() const { return isOpen_; }

    // Tick. Reads keyboard/gamepad nav off the action input (if wired) and handles
    // ui_back cancel. Buttons are ticked inside Render() so their visuals
    // layer correctly above the dialog box. dt is the scene's per-frame
    // delta (seconds); the dialog caches it so Render() can pass it to
    // UIButton_Update without the scene also threading dt through OnRender.
    void Update(float dt = 0.0f);

    // Emit dialog chrome + buttons into the host draw list (UIRetainedHost). Safe to call when
    // closed (no-op). Uses the dt captured by the most recent Update()
    // for the button hover-animation ramps.
    void Render();

private:
    bool        isOpen_      = false;
    bool        built_       = false;

    // Most-recent dt fed into Update(); reused by Render() so the
    // scene's OnRender doesn't also have to thread dt through. Stays
    // at 0.0f until first Update, at which point the dialog's buttons
    // start animating.
    float       lastDt_      = 0.0f;

    // True for exactly one tick after Open(). On the opening frame, the
    // dialog's focus group is NOT yet active -- the scene's group still
    // owns input. The first Update() after Open clears this flag, calls
    // focus_.Activate(), and ticks the group. This sequence guarantees
    // the keypress that triggered Open (ui_back / Esc from the scene, or
    // ui_accept / Enter from a scene button) cannot be re-read by the
    // dialog's own widgets on the same frame.
    bool        justOpened_  = false;

    std::string prompt_;
    Callback    onYes_;
    Callback    onNo_;

    UIButton    yesBtn_;
    UIButton    noBtn_;

    // Per-open dialog geometry. Width grows to fit the prompt text when
    // needed, so the buttons (anchored at the inner edges via kEdgePad)
    // spread apart as the dialog widens. Height is fixed; only the
    // horizontal layout reacts to the prompt. Recomputed each Open() via
    // UpdateLayout_(textWidth) so a re-open with a different prompt resizes
    // correctly.
    float       dlgW_     = 0.0f;
    float       dlgX_     = 0.0f;
    float       dlgY_     = 0.0f;
    // Canvas and prompt width the current layout was computed for; Render()
    // recomputes when the host's canvas changes while the dialog is open.
    Vec2        canvas_   = Vec2(0.0f, 0.0f);
    float       promptW_  = 0.0f;
    float       yesBtnX_  = 0.0f;
    float       noBtnX_   = 0.0f;

    // Focus routing. The dialog owns its own UIFocusGroup so it can stack
    // modally on top of whatever group the scene had active. Open() saves
    // the prior active group into priorActive_ and Close() restores it.
    //
    // STACK-OF-ONE: priorActive_ is a single pointer, not a stack. Nested
    // modals (a ConfirmDialog opened on top of another) would clobber the
    // saved group. This is acceptable for the engine's current UI model
    // where only one modal can be open at a time. A future nested-modal
    // requirement would need to upgrade this to a small stack.
    //
    // priorActive_ is a non-owning pointer to a UIFocusGroup owned by the
    // scene. The dialog's lifetime is shorter than the scene's, so the
    // pointer cannot dangle in normal use. A mid-dialog scene teardown
    // would invalidate it, but that flow does not exist today.
    UIFocusGroup  focus_;
    UIFocusGroup* priorActive_ = nullptr;

    // Internal: invoke the No path (used by both the No button click and
    // by the ui_back cancel path so the two routes are identical).
    void FireNoAndClose_();

    // Internal: recompute dlgW_/dlgX_/yesBtnX_/noBtnX_ and push the
    // results onto the two button rects and the buttons' expandBounds.
    // textWidth is the rendered pixel width of the current prompt (0.0f
    // is fine -- dialog falls back to its default minimum width and the
    // result is byte-for-byte identical to the pre-auto-expand layout).
    void UpdateLayout_(float textWidth);
};

#endif // CONFIRM_DIALOG_H
