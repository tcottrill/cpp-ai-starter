// SPDX-License-Identifier: MIT
// ui_focus_group.cpp
//
// Implementation of UIFocusGroup. The state machine is intentionally small:
//   - entries_ is the focus chain in registration order
//   - index_ is the current focused entry (or -1 for "not yet")
//   - On Update, read the action edges for nav actions and advance index_
//   - Then write UIElement.focused on each entry
//
// Only the active group does any of this. When a group is deactivated, the
// next Update clears focused on all its elements once and then no-ops.
//
// ASCII-only comments.

#include "ui_focus_group.h"

#include "sys_log.h"

UIFocusGroup* UIFocusGroup::s_activeGroup = nullptr;

UIFocusGroup::UIFocusGroup() = default;

UIFocusGroup::~UIFocusGroup()
{
    // If this group was the active one, clear the static pointer so we
    // don't leave a dangling reference for the next ActiveGroup() lookup.
    if (s_activeGroup == this)
        s_activeGroup = nullptr;
}

void UIFocusGroup::SetActionInput(const UIInputState* input)
{
    repeat_.Reset();
    repeatPressed_.clear();
    input_ = input;
}

void UIFocusGroup::SetOrientation(Orientation o)
{
    orientation_ = o;
}

int UIFocusGroup::Add(UIElement* el, uint8_t claims)
{
    if (!el)
    {
        LOG_INFO("UIFocusGroup::Add: ignoring null element");
        return -1;
    }
    for (size_t i = 0; i < entries_.size(); ++i)
    {
        if (entries_[i].el == el)
        {
            LOG_INFO("UIFocusGroup::Add: duplicate element \"%s\" ignored",
                     el->name.c_str());
            return (int)i;
        }
    }
    Entry e;
    e.el = el;
    e.claims = claims;
    entries_.push_back(e);
    return (int)entries_.size() - 1;
}

void UIFocusGroup::Clear()
{
    // Clear focused on any currently-focused element so we don't leave
    // stale visual highlight after a Clear.
    for (auto& e : entries_)
    {
        if (e.el) e.el->focused = false;
    }
    entries_.clear();
    index_ = -1;
}

void UIFocusGroup::ClearFocusedFlags()
{
    for (auto& e : entries_)
    {
        if (e.el) e.el->focused = false;
    }
}

void UIFocusGroup::Activate()
{
    if (s_activeGroup != this) { repeat_.Reset(); repeatPressed_.clear(); }
    s_activeGroup = this;
    wasDeactivated_ = false;
}

UIFocusGroup* UIFocusGroup::ActiveGroup()
{
    return s_activeGroup;
}

bool UIFocusGroup::IsActive() const
{
    return s_activeGroup == this;
}

int UIFocusGroup::GetIndex() const { return index_; }
void UIFocusGroup::SetIndex(int idx)
{
    if (idx < -1) idx = -1;
    if (idx >= (int)entries_.size()) idx = (int)entries_.size() - 1;
    index_ = idx;
}
int UIFocusGroup::Size() const { return (int)entries_.size(); }

int UIFocusGroup::RemapIndex(int oldIndex, int oldHead, int newHead, int newTotal)
{
    if (oldIndex < 0 || newTotal <= 0) return -1;
    int idx;
    if (oldIndex < oldHead)
    {
        // Head row: same position, clamped into the new head; if the new head
        // is empty fall on the first tail entry.
        idx = newHead > 0 ? (oldIndex < newHead ? oldIndex : newHead - 1) : newHead;
    }
    else
    {
        idx = newHead + (oldIndex - oldHead);
    }
    if (idx >= newTotal) idx = newTotal - 1;
    if (idx < 0) idx = 0;
    return idx;
}

bool UIFocusGroup::WasActionPressed_(UIActionKey key) const
{
    // One-frame suppression: every read returns false during the
    // suppressed frame so the modal owner's opening keypress cannot be
    // re-observed by its own widgets. The flag clears in Update() at the
    // start of the frame after the suppressed one.
    if (suppressOneFrame_) return false;
    if (!input_) return false;
    if (repeatEnabled_)
    {
        const UIActionKey actions[] = { UIActionKey::Left, UIActionKey::Right, UIActionKey::Up,
            UIActionKey::Down, UIActionKey::Next, UIActionKey::Prev };
        const UINavigationKey keys[] = { UINavigationKey::Left, UINavigationKey::Right,
            UINavigationKey::Up, UINavigationKey::Down, UINavigationKey::Next, UINavigationKey::Previous };
        for (size_t i = 0; i < 6; ++i)
            if (actions[i] == key &&
                std::find(repeatPressed_.begin(), repeatPressed_.end(), keys[i]) != repeatPressed_.end())
                return true;
    }
    return input_->ActionPressed(key);
}

void UIFocusGroup::SuppressInputForOneFrame()
{
    suppressOneFrame_ = true;
    suppressConsumed_ = false;
}

void UIFocusGroup::WriteFocusedFlags_()
{
    for (int i = 0; i < (int)entries_.size(); ++i)
    {
        if (entries_[i].el)
            entries_[i].el->focused = (i == index_);
    }
}

void UIFocusGroup::SetNavigationRepeatEnabled(bool enabled)
{
    repeatEnabled_ = enabled;
    repeat_.Reset();
    repeatPressed_.clear();
}

bool UIFocusGroup::Update() { return Update(0.f); }

bool UIFocusGroup::Update(float dt)
{
    // Consume one-frame input suppression that survived the previous
    // Update + Render cycle. The flag was set at end of last Update; by
    // the time control re-enters Update, the Render that ran in between
    // has had its chance to read input (and saw suppression). Clearing
    // here returns the group to normal input behavior for THIS frame.
    if (suppressConsumed_)
    {
        suppressOneFrame_ = false;
        suppressConsumed_ = false;
    }

    // Non-active group: if we were just deactivated, clear focused once and
    // then short-circuit. If already cleared, just no-op.
    if (s_activeGroup != this)
    {
        if (!wasDeactivated_)
        {
            for (auto& e : entries_)
                if (e.el) e.el->focused = false;
            wasDeactivated_ = true;
        }
        return false;
    }

    repeatPressed_.clear();
    if (repeatEnabled_ && input_)
    {
        repeatHeld_.clear();
        const UIActionKey actions[] = { UIActionKey::Left, UIActionKey::Right, UIActionKey::Up,
            UIActionKey::Down, UIActionKey::Next, UIActionKey::Prev };
        const UINavigationKey keys[] = { UINavigationKey::Left, UINavigationKey::Right,
            UINavigationKey::Up, UINavigationKey::Down, UINavigationKey::Next, UINavigationKey::Previous };
        for (size_t i = 0; i < 6; ++i)
            if (input_->ActionDown(actions[i])) repeatHeld_.push_back(keys[i]);
        repeat_.Append(dt, repeatHeld_, repeatPressed_);
    }

    const int oldIndex = index_;
    const int n = (int)entries_.size();
    if (n == 0)
    {
        // Nothing to do but make sure focused flags are sensible.
        WriteFocusedFlags_();
        return false;
    }

    auto advance = [&](int from, int direction) {
        int candidate = from < 0 ? (direction > 0 ? -1 : 0) : from;
        for (int visited = 0; visited < n; ++visited)
        {
            candidate = (candidate + direction + n) % n;
            if (entries_[candidate].el && entries_[candidate].el->enabled)
                return candidate;
        }
        return -1;
    };
    // Tab / Shift+Tab always cycle (regardless of orientation). Wraps.
    if (WasActionPressed_(UIActionKey::Next))
    {
        index_ = advance(index_, 1);
    }
    else if (WasActionPressed_(UIActionKey::Prev))
    {
        index_ = advance(index_, -1);
    }

    // Arrow cycle. Whether up/down vs left/right cycles depends on
    // orientation. The "fall-through from widget" behavior is implemented
    // by the WIDGET (it consumes the key by simply not having the group
    // also consume it -- since the action state returns the
    // same edge to both readers in one frame, "consumption" is by
    // convention: if a widget claims the key, the focus group should NOT
    // also cycle on it. We use the claim flag on the FOCUSED entry to
    // gate this).
    const bool focusedClaimsLR = (index_ >= 0 && index_ < n)
        ? (entries_[index_].claims & Claim_LeftRight) != 0
        : false;
    const bool focusedClaimsUD = (index_ >= 0 && index_ < n)
        ? (entries_[index_].claims & Claim_UpDown) != 0
        : false;

    const bool cycleOnLR = (orientation_ == Orientation::Horizontal ||
                            orientation_ == Orientation::Both) &&
                           !focusedClaimsLR;
    const bool cycleOnUD = (orientation_ == Orientation::Vertical ||
                            orientation_ == Orientation::Both) &&
                           !focusedClaimsUD;

    if (cycleOnLR)
    {
        if (WasActionPressed_(UIActionKey::Right))
            index_ = advance(index_, 1);
        else if (WasActionPressed_(UIActionKey::Left))
            index_ = advance(index_, -1);
    }
    if (cycleOnUD)
    {
        if (WasActionPressed_(UIActionKey::Down))
            index_ = advance(index_, 1);
        else if (WasActionPressed_(UIActionKey::Up))
            index_ = advance(index_, -1);
    }

    // Apply navigation from the previous index first. Repairing a disabled
    // current entry before this point would make one navigation edge skip an
    // additional enabled entry.
    if (index_ >= 0 && !entries_[index_].el->enabled)
        index_ = advance(index_, 1);

    WriteFocusedFlags_();

    // If suppression was active for THIS Update, mark it consumed so the
    // next Update can clear it. We delay the clear so the Render phase
    // following this Update also reads input as suppressed (widgets call
    // the static WasFooPressed helpers during their own _Update, which
    // are typically driven from Render).
    if (suppressOneFrame_) suppressConsumed_ = true;

    return index_ != oldIndex;
}

// ---- Static helpers ----

bool UIFocusGroup::WasAcceptPressed()
{
    return s_activeGroup ? s_activeGroup->WasActionPressed_(UIActionKey::Accept) : false;
}
bool UIFocusGroup::WasLeftPressed()
{
    return s_activeGroup ? s_activeGroup->WasActionPressed_(UIActionKey::Left) : false;
}
bool UIFocusGroup::WasRightPressed()
{
    return s_activeGroup ? s_activeGroup->WasActionPressed_(UIActionKey::Right) : false;
}
bool UIFocusGroup::WasUpPressed()
{
    return s_activeGroup ? s_activeGroup->WasActionPressed_(UIActionKey::Up) : false;
}
bool UIFocusGroup::WasDownPressed()
{
    return s_activeGroup ? s_activeGroup->WasActionPressed_(UIActionKey::Down) : false;
}
bool UIFocusGroup::WasNextPressed()
{
    return s_activeGroup ? s_activeGroup->WasActionPressed_(UIActionKey::Next) : false;
}
bool UIFocusGroup::WasPrevPressed()
{
    return s_activeGroup ? s_activeGroup->WasActionPressed_(UIActionKey::Prev) : false;
}
bool UIFocusGroup::WasBackPressed()
{
    return s_activeGroup ? s_activeGroup->WasActionPressed_(UIActionKey::Back) : false;
}
