// SPDX-License-Identifier: MIT
#pragma once

#ifndef UI_FOCUS_GROUP_H
#define UI_FOCUS_GROUP_H

#include <cstdint>
#include <vector>

#include "ui_element.h"
#include "ui_navigation_repeat.h"
#include "ui_input.h"

// -----------------------------------------------------------------------------
// UIFocusGroup
//
// Per-screen / per-dialog keyboard focus router. One scene owns one (or a few,
// for tabbed screens). Populated explicitly at init time -- call Add() once
// per focusable widget in tab order. Each frame, Update() reads ui_next /
// ui_prev / ui_up / ui_down off UIInputState::actionNav and advances the
// focus index, writing UIElement.focused on every registered element.
//
// Only ONE group is "active" at a time. Activate() claims it. Modal dialogs
// save the previously-active group, activate their own, and restore on close.
//
// Each widget that wants keyboard interaction queries the active group's
// static helpers (WasAcceptPressed, WasLeftPressed, etc.) from inside its
// own _Update when e.focused is true. Widgets do not hold an input
// pointer themselves.
//
// ASCII-only comments.
// -----------------------------------------------------------------------------
class UIFocusGroup
{
public:
    enum class Orientation : uint8_t
    {
        // up/down cycle within the group; left/right are offered to the
        // focused widget first, fall through to cycle nav only if the
        // widget declined.
        Vertical,

        // left/right cycle within the group; up/down are NOT consumed by
        // the group (scene can intercept, e.g. "down descends from tab
        // strip to page").
        Horizontal,

        // all four cycle (used for small two-button rows like ConfirmDialog).
        Both
    };

    enum ClaimFlags : uint8_t
    {
        Claim_None        = 0,
        Claim_LeftRight   = 1 << 0,   // slider, option-button, horizontal radio
        Claim_UpDown      = 1 << 1,   // vertical radio group
    };

    UIFocusGroup();
    ~UIFocusGroup();

    // The input state whose actionNav the group reads. Null = unwired: the
    // group does nothing and every static helper returns false.
    void SetActionInput(const UIInputState* input);
    void SetOrientation(Orientation o);

    // Add a focusable to the chain. Order = call order. Duplicate pointers
    // are rejected (logged + ignored). Returns the index in the chain.
    int Add(UIElement* el, uint8_t claims = Claim_None);

    void Clear();

    // Tick. Reads actionNav, advances index_, writes el->focused on every
    // registered element. Returns true if index_ changed this frame.
    bool Update();
    // Opt-in held navigation. Existing Update() callers retain edge-only
    // behavior; repeat users pass elapsed seconds to Update(dt).
    void SetNavigationRepeatEnabled(bool enabled);
    bool Update(float dt);

    // Activate: only the active group writes focused and reads the actions.
    // Non-active groups go dormant -- on the first Update after deactivation
    // they clear focused on all their elements, then no-op.
    void Activate();
    static UIFocusGroup* ActiveGroup();
    bool IsActive() const;

    // Index helpers. -1 means "no focus yet" (lazy: first nav action lands
    // on 0; ui_accept on -1 is a no-op).
    int  GetIndex() const;
    void SetIndex(int idx);
    int  Size() const;

    // Clear the focused flag on every registered element without touching
    // index_ or s_activeGroup. Useful for a modal owner that wants to
    // make sure the scene's previously-focused widget stops drawing its
    // focused/Hovered visual once the modal takes over -- otherwise the
    // scene's focus group stays in its "active" branch on next Update
    // (and won't run the dormant-clear) for as long as the modal owner
    // suppresses scene Updates. Idempotent.
    void ClearFocusedFlags();

    // Suppress every input read for one whole frame (this group's own
    // Update edge handling AND the static WasFooPressed helpers when this
    // group is the active one). Use case: a modal owner calls this on its
    // group right after Activate() so the keypress that opened the modal
    // is not re-read by the modal's own widgets the same frame. Auto-
    // clears at the START of the Update following the suppressed frame,
    // so the call is fire-and-forget: one call, one frame of suppression,
    // back to normal afterwards. Idempotent within a frame.
    void SuppressInputForOneFrame();

    // Dynamic-chain helper. A chain that is rebuilt (head = rows that come and
    // go, tail = fixed trailing entries such as footer buttons) wants the focus
    // to stay where it was: an index inside the old head keeps its position
    // (clamped to the new head), an index inside the old tail keeps its offset
    // from the tail start. Returns -1 for oldIndex < 0 or an empty new chain.
    // Pure arithmetic; touches no element.
    static int RemapIndex(int oldIndex, int oldHead, int newHead, int newTotal);

    // Static "ask the active group" helpers for widgets. Return false if
    // no group is active or the input state is null.
    // Edge-detected (the actionNav pressed fields).
    static bool WasAcceptPressed();
    static bool WasLeftPressed();
    static bool WasRightPressed();
    static bool WasUpPressed();
    static bool WasDownPressed();
    static bool WasNextPressed();   // ui_next  (Tab)
    static bool WasPrevPressed();   // ui_prev  (Shift+Tab / Gamepad LB)
    static bool WasBackPressed();   // ui_back (Esc / Gamepad B)

private:
    struct Entry
    {
        UIElement* el = nullptr;
        uint8_t    claims = Claim_None;
    };

    bool WasActionPressed_(UIActionKey key) const;
    void WriteFocusedFlags_();

    std::vector<Entry> entries_;
    Orientation        orientation_ = Orientation::Vertical;
    int                index_       = -1;

    const UIInputState* input_ = nullptr;

    bool         wasDeactivated_ = false;   // one-shot: clear focused flags

    // One-frame input suppression. suppressOneFrame_ is set by
    // SuppressInputForOneFrame() and gates every WasActionPressed_ read
    // (and therefore every static WasFooPressed helper) while true.
    // suppressConsumed_ flips true at the END of the Update() that
    // observed suppressOneFrame_, signalling "the suppressed frame has
    // happened, clear at the START of the next Update". Together they
    // give suppression that spans one full Update + Render cycle on the
    // active group with no per-frame poking by the caller.
    bool         suppressOneFrame_ = false;
    bool         suppressConsumed_ = false;

    bool repeatEnabled_ = false;
    UINavigationRepeat repeat_;
    std::vector<UINavigationKey> repeatHeld_, repeatPressed_;

    static UIFocusGroup* s_activeGroup;
};

#endif // UI_FOCUS_GROUP_H
