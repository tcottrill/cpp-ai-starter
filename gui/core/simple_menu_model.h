// SPDX-License-Identifier: MIT
#pragma once

#ifndef SIMPLE_MENU_MODEL_H
#define SIMPLE_MENU_MODEL_H

#include <string>
#include <vector>
#include <functional>
#include "rect2d.h"
#include "ui_input.h"

// -----------------------------------------------------------------------------
// SimpleMenuItemType
// -----------------------------------------------------------------------------
enum class SimpleMenuItemType
{
    None = 0,
    Action,
    Toggle,
    Value,
    Submenu,
    Separator
};

// -----------------------------------------------------------------------------
// SimpleMenuItem
// -----------------------------------------------------------------------------
struct SimpleMenuItem
{
    SimpleMenuItemType type = SimpleMenuItemType::Action;

    std::string id;
    std::string label;
    std::string valueText;

    bool enabled = true;
    bool visible = true;

    bool selected = false;
    bool hovered = false;
    bool pressed = false;
    bool activated = false;

    Rect2D rect;
};

// -----------------------------------------------------------------------------
// SimpleMenuResult
// -----------------------------------------------------------------------------
struct SimpleMenuResult
{
    bool movedSelection = false;
    bool activated = false;
    bool changedValue = false;

    int activatedIndex = -1;
    std::string activatedId;
};

// -----------------------------------------------------------------------------
// SimpleMenuModel
// A menu backed by a flat list of items, with mouse hover + click handling
// and optional keyboard navigation via UIInputState::actionNav.
//
// Keyboard gating: the caller (usually the panel view) sets a rect via
// SetKeyboardGateRect() that determines where keyboard input is "captured"
// by the menu. Arrow keys only move the selection when the mouse cursor is
// inside this rect. The view sets this automatically to the full panel rect
// so keys work anywhere inside the visible panel outline.
// -----------------------------------------------------------------------------
class SimpleMenuModel
{
public:
    void Clear()
    {
        items_.clear();
        selectedIndex_ = -1;
        hoverIndex_ = -1;
    }

    int AddAction(const std::string& id, const std::string& label, bool enabled = true)
    {
        return AddItem(SimpleMenuItemType::Action, id, label, "", enabled);
    }

    int AddToggle(const std::string& id, const std::string& label, bool value, bool enabled = true)
    {
        return AddItem(SimpleMenuItemType::Toggle, id, label, value ? "On" : "Off", enabled);
    }

    int AddValue(const std::string& id, const std::string& label, const std::string& valueText, bool enabled = true)
    {
        return AddItem(SimpleMenuItemType::Value, id, label, valueText, enabled);
    }

    int AddSubmenu(const std::string& id, const std::string& label, bool enabled = true)
    {
        return AddItem(SimpleMenuItemType::Submenu, id, label, ">", enabled);
    }

    int AddSeparator(const std::string& id = "")
    {
        SimpleMenuItem item;
        item.type = SimpleMenuItemType::Separator;
        item.id = id;
        item.label = "";
        item.enabled = false;
        item.visible = true;
        items_.push_back(item);
        EnsureValidSelection();
        return (int)items_.size() - 1;
    }


    std::vector<SimpleMenuItem>& Items() { return items_; }
    const std::vector<SimpleMenuItem>& Items() const { return items_; }

    int GetSelectedIndex() const { return selectedIndex_; }
    int GetHoverIndex() const { return hoverIndex_; }

    SimpleMenuItem* GetSelectedItem()
    {
        if (selectedIndex_ < 0 || selectedIndex_ >= (int)items_.size())
            return nullptr;
        return &items_[selectedIndex_];
    }

    const SimpleMenuItem* GetSelectedItem() const
    {
        if (selectedIndex_ < 0 || selectedIndex_ >= (int)items_.size())
            return nullptr;
        return &items_[selectedIndex_];
    }

    void SetSelectedIndex(int idx)
    {
        if (idx < 0 || idx >= (int)items_.size())
            return;
        if (!IsSelectable(items_[idx]))
            return;
        selectedIndex_ = idx;
        SyncSelectionFlags();
    }

    void SetItemRect(int idx, const Rect2D& r)
    {
        if (idx < 0 || idx >= (int)items_.size())
            return;
        items_[idx].rect = r;
    }

    void SetItemValueText(int idx, const std::string& valueText)
    {
        if (idx < 0 || idx >= (int)items_.size())
            return;
        items_[idx].valueText = valueText;
    }

    void SetItemEnabled(int idx, bool enabled)
    {
        if (idx < 0 || idx >= (int)items_.size())
            return;
        items_[idx].enabled = enabled;
        EnsureValidSelection();
    }

    void SetItemVisible(int idx, bool visible)
    {
        if (idx < 0 || idx >= (int)items_.size())
            return;
        items_[idx].visible = visible;
        EnsureValidSelection();
    }

    void ClearTransientState()
    {
        for (size_t i = 0; i < items_.size(); ++i)
        {
            items_[i].hovered = false;
            items_[i].pressed = false;
            items_[i].activated = false;
        }
        hoverIndex_ = -1;
        SyncSelectionFlags();
    }

    // Rect used to gate keyboard nav. Pass the visible panel rect (not the
    // inner content body rect) so keys work anywhere inside the panel outline.
    // The panel view sets this automatically during BuildDrawList.
    void SetKeyboardGateRect(const Rect2D& r) { keyboardGateRect_ = r; }
    const Rect2D& GetKeyboardGateRect() const { return keyboardGateRect_; }

    SimpleMenuResult Update(const UIInputState& ui, bool useActions = false)
    {
        SimpleMenuResult result{};
        ClearTransientState();

        hoverIndex_ = FindHoveredIndex(ui);
        if (hoverIndex_ >= 0)
        {
            items_[hoverIndex_].hovered = true;

            // Hover is a transient visual only. Moving the mouse over a
            // different item must NOT change the selection; the selection is
            // sticky and only changes on click (or keyboard nav below).

            if (ui.IsLDown())
                items_[hoverIndex_].pressed = true;

            if (ui.WasLClicked())
            {
                if (IsSelectable(items_[hoverIndex_]))
                {
                    selectedIndex_ = hoverIndex_;
                    items_[hoverIndex_].activated = true;
                    result.activated = true;
                    result.activatedIndex = hoverIndex_;
                    result.activatedId = items_[hoverIndex_].id;
                }
            }
        }

        // Keyboard input via actionNav. Gated on: useActions set, not
        // consumed by a modal, and the mouse over the keyboard gate rect
        // (set by the panel view to the full panel rect).
        if (useActions && !ui.inputConsumed)
        {
            UIRect gateUI{
                (int)keyboardGateRect_.x,
                (int)keyboardGateRect_.y,
                (int)keyboardGateRect_.width,
                (int)keyboardGateRect_.height
            };

            const bool mouseOverMenu =
                (gateUI.w > 0 && gateUI.h > 0 && ui.IsMouseOver(gateUI));

            if (mouseOverMenu)
            {
                const bool up = ui.ActionPressed(UIActionKey::Up);
                const bool down = ui.ActionPressed(UIActionKey::Down);
                const bool accept = ui.ActionPressed(UIActionKey::Accept);

                if (up)
                {
                    if (MoveSelection(-1))
                        result.movedSelection = true;
                }
                else if (down)
                {
                    if (MoveSelection(+1))
                        result.movedSelection = true;
                }

                if (accept)
                {
                    if (selectedIndex_ >= 0 && selectedIndex_ < (int)items_.size() &&
                        IsSelectable(items_[selectedIndex_]))
                    {
                        items_[selectedIndex_].activated = true;
                        result.activated = true;
                        result.activatedIndex = selectedIndex_;
                        result.activatedId = items_[selectedIndex_].id;
                    }
                }
            }
        }

        SyncSelectionFlags();
        return result;
    }

private:
    std::vector<SimpleMenuItem> items_;
    int selectedIndex_ = -1;
    int hoverIndex_ = -1;
    Rect2D keyboardGateRect_;

private:
    static bool IsSelectable(const SimpleMenuItem& item)
    {
        return item.visible && item.enabled && item.type != SimpleMenuItemType::Separator;
    }

    int AddItem(SimpleMenuItemType type,
        const std::string& id,
        const std::string& label,
        const std::string& valueText,
        bool enabled)
    {
        SimpleMenuItem item;
        item.type = type;
        item.id = id;
        item.label = label;
        item.valueText = valueText;
        item.enabled = enabled;
        item.visible = true;

        items_.push_back(item);
        EnsureValidSelection();
        return (int)items_.size() - 1;
    }

    void EnsureValidSelection()
    {
        if (items_.empty())
        {
            selectedIndex_ = -1;
            return;
        }

        if (selectedIndex_ >= 0 && selectedIndex_ < (int)items_.size() && IsSelectable(items_[selectedIndex_]))
        {
            SyncSelectionFlags();
            return;
        }

        for (int i = 0; i < (int)items_.size(); ++i)
        {
            if (IsSelectable(items_[i]))
            {
                selectedIndex_ = i;
                SyncSelectionFlags();
                return;
            }
        }

        selectedIndex_ = -1;
        SyncSelectionFlags();
    }

    void SyncSelectionFlags()
    {
        for (int i = 0; i < (int)items_.size(); ++i)
            items_[i].selected = (i == selectedIndex_);
    }

    bool MoveSelection(int delta)
    {
        if (items_.empty() || delta == 0)
            return false;

        int start = selectedIndex_;
        if (start < 0)
            start = 0;

        int idx = start;

        for (;;)
        {
            idx += delta;

            if (idx < 0)
                idx = (int)items_.size() - 1;
            if (idx >= (int)items_.size())
                idx = 0;

            if (IsSelectable(items_[idx]))
            {
                selectedIndex_ = idx;
                SyncSelectionFlags();
                return true;
            }

            if (idx == start)
                break;
        }

        return false;
    }

    int FindHoveredIndex(const UIInputState& ui) const
    {
        // Items off-screen can have rects that extend far past the panel's
        // visible area. Gate on the menu's input rect so a mouse far outside
        // the panel cannot "hover" a scrolled-away item.
        UIRect gateUI{
            (int)keyboardGateRect_.x,
            (int)keyboardGateRect_.y,
            (int)keyboardGateRect_.width,
            (int)keyboardGateRect_.height
        };
        if (gateUI.w <= 0 || gateUI.h <= 0 || !ui.IsMouseOver(gateUI))
            return -1;

        for (int i = 0; i < (int)items_.size(); ++i)
        {
            const SimpleMenuItem& item = items_[i];
            if (!IsSelectable(item))
                continue;

            UIRect r;
            r.x = (int)item.rect.x;
            r.y = (int)item.rect.y;
            r.w = (int)item.rect.width;
            r.h = (int)item.rect.height;

            if (ui.IsMouseOver(r))
                return i;
        }

        return -1;
    }
};

#endif // SIMPLE_MENU_MODEL_H
