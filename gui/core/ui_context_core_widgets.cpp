// SPDX-License-Identifier: MIT
#include "ui_context_internal.h"
#include "ui_widgets.h"
#include "ui_tabs.h"
#include "ui_tooltip.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>

namespace
{
    bool HasNav(const UIContextImpl& c, UINavigationKey key)
    {
        return std::find(c.nav.begin(), c.nav.end(), key) != c.nav.end();
    }

    float RowHeight(const UIContextImpl& c)
    {
        const auto& padding = c.theme->button.padding;
        return (std::max)(c.theme->button.height,
            c.Measure("Ag").y + padding.top + padding.bottom);
    }

    UIVisualState Visual(const UIContextImpl& c, bool selected = false)
    {
        return UIElement_ResolveVisualState(true, c.active == c.lastId,
            selected || c.focus == c.lastId, c.hot == c.lastId);
    }

    struct OpenState
    {
        bool initialized = false;
        bool open = false;
    };

    bool Header(UIContextImpl& c, const char* label, bool defaultOpen)
    {
        const UIId id = c.owner.GetId(label);
        auto& state = c.owner.GetState<OpenState>(id);
        if (!state.initialized)
        {
            state.open = defaultOpen;
            state.initialized = true;
        }
        const float height = RowHeight(c);
        const auto text = UIContext::VisibleLabel(label);
        const Rect2D rect = c.Allocate(c.Measure(text).x + height + 16.f, height);
        if (c.Interact(id, rect, false, true))
            state.open = !state.open;
        if (c.Allowed() && c.focus == id)
        {
            if (HasNav(c, UINavigationKey::Right))
                state.open = true;
            if (HasNav(c, UINavigationKey::Left))
                state.open = false;
        }
        c.Chrome(rect, state.open);
        const float x = rect.x + height * .45f;
        const float y = rect.y + height * .5f;
        const float radius = height * .13f;
        const Vec4 color = c.theme->button.colors.TextFor(Visual(c, state.open));
        if (state.open)
        {
            c.draw.AddLine(Vec2(x - radius, y - radius * .5f), Vec2(x, y + radius), color, 2.f);
            c.draw.AddLine(Vec2(x, y + radius), Vec2(x + radius, y - radius * .5f), color, 2.f);
        }
        else
        {
            c.draw.AddLine(Vec2(x - radius * .5f, y - radius), Vec2(x + radius, y), color, 2.f);
            c.draw.AddLine(Vec2(x + radius, y), Vec2(x - radius * .5f, y + radius), color, 2.f);
        }
        c.Text(Rect2D(rect.x + height, rect.y, (std::max)(0.f, rect.width - height), rect.height), text);
        return state.open;
    }

    struct ComboState
    {
        int candidate = 0;
        bool wasOpen = false;
        Rect2D anchor;
    };

    struct TabRecord
    {
        UIId id = 0;
        Rect2D rect;
    };

    struct TabState
    {
        UIId selected = 0;
        std::vector<TabRecord> previous;
        std::vector<TabRecord> current;
    };

    void SelectRange(std::vector<int>& selection, int anchor, int index, bool additive)
    {
        if (!additive)
            selection.clear();
        const int first = (std::min)(anchor, index);
        const int last = (std::max)(anchor, index);
        for (int i = first; i <= last; ++i)
            selection.push_back(i);
        std::sort(selection.begin(), selection.end());
        selection.erase(std::unique(selection.begin(), selection.end()), selection.end());
    }
}

bool UIContext::CollapsingHeader(const char* label, bool defaultOpen)
{
    UIContextImpl::InspectionScope inspection(*impl_, label);
    return Header(*impl_, label, defaultOpen);
}

bool UIContext::TreeNode(const char* label)
{
    UIContextImpl::InspectionScope inspection(*impl_, label);
    if (!Header(*impl_, label, false))
        return false;
    PushId(label);
    Indent();
    return true;
}

void UIContext::TreePop()
{
    Unindent();
    PopId();
}

bool UIContext::BeginCombo(const char* label, const char* preview)
{
    UIContextImpl::InspectionScope inspection(*impl_, label);
    auto& c = *impl_;
    const UIId id = GetId(label);
    const auto text = VisibleLabel(label);
    const auto& padding = c.theme->button.padding;
    const float height = RowHeight(c);
    const float labelWidth = text.empty() ? 0.f : c.Measure(text).x + c.theme->layout.itemGap;
    const float previewWidth = c.Measure(preview ? preview : "").x;
    const Rect2D rect = c.Allocate(labelWidth + (std::max)(160.f,
        previewWidth + height + padding.left + padding.right), height);
    const bool clicked = c.Interact(id, rect, false, true);
    GetState<ComboState>(id).anchor = rect;
    c.Chrome(rect);
    std::string caption = text;
    if (!caption.empty())
        caption += ": ";
    caption += preview ? preview : "";
    c.Text(Rect2D(rect.x + padding.left, rect.y,
        (std::max)(0.f, rect.width - height - padding.left), rect.height), caption);
    c.Text(Rect2D(rect.x + rect.width - height, rect.y, height, height), "v");
    if (clicked && !IsPopupOpen(id))
        OpenPopup(id);
    if (!BeginPopup(id))
        return false;
    // EndPopup's natural measurement enforces the anchor width without
    // changing popup placement, hiding, or dismissal ownership.
    c.ReportNaturalRight(c.layouts.back().bounds.x + (std::max)(0.f, rect.width - 24.f));
    return true;
}

void UIContext::EndCombo()
{
    auto& c = *impl_;
    const UIId id = c.layouts.back().id;
    const Rect2D anchor = GetState<ComboState>(id).anchor;
    EndPopup();
    // Popup contents own their own last item. The surrounding form continues
    // from the combo anchor, including LastItemRect users and SameLine.
    c.lastId = id;
    c.last = anchor;
}

bool UIContext::Combo(const char* label, int& index, const std::vector<std::string>& items)
{
    UIContextImpl::InspectionScope inspection(*impl_, label);
    auto& c = *impl_;
    const UIId id = GetId(label);
    auto& state = GetState<ComboState>(id);
    const int count = static_cast<int>(items.size());
    const bool previouslyOpen = IsPopupOpen(id);
    if (!previouslyOpen)
    {
        state.candidate = count > 0 ? std::clamp(index, 0, count - 1) : -1;
        state.wasOpen = false;
    }
    const char* preview = index >= 0 && index < count ? items[index].c_str() : "";
    if (!BeginCombo(label, preview))
        return false;
    const bool interactive = c.Allowed();
    const bool firstInteractive = interactive && !state.wasOpen;
    if (interactive)
    {
        if (HasNav(c, UINavigationKey::Down))
            state.candidate = (std::min)(count - 1, state.candidate + 1);
        if (HasNav(c, UINavigationKey::Up))
            state.candidate = (std::max)(0, state.candidate - 1);
        if (count == 0)
            state.candidate = -1;
    }
    const float height = RowHeight(c);
    const float stride = height + c.theme->row.gap;
    float width = (std::max)(160.f, c.layouts.back().naturalRight - c.layouts.back().bounds.x);
    for (const auto& item : items)
        width = (std::max)(width, c.Measure(VisibleLabel(item.c_str())).x + 40.f);
    width = (std::min)(width, 1800.f);
    const float viewHeight = (std::max)(height, (std::min)(8, count) * stride - c.theme->row.gap);
    // Use the production scrolling child and clipper. Populate its known
    // extent before BeginChild so the first visible frame can reveal index.
    PushId("combo-list");
    const UIId childId = GetId("child");
    PopId();
    auto& child = GetState<UIContextImpl::Child>(childId);
    child.height = (std::max)(0.f, count * stride - c.theme->row.gap);
    if (interactive && state.candidate >= 0 && (firstInteractive ||
        HasNav(c, UINavigationKey::Down) || HasNav(c, UINavigationKey::Up)))
    {
        const float top = state.candidate * stride;
        const float bottom = top + height;
        if (firstInteractive || top < child.bar.scrollY)
            child.bar.scrollY = top;
        if (bottom > child.bar.scrollY + viewHeight)
            child.bar.scrollY = bottom - viewHeight;
        child.bar.scrollY = std::clamp(child.bar.scrollY, 0.f,
            (std::max)(0.f, child.height - viewHeight));
    }
    bool changed = false;
    BeginChild("combo-list", Vec2(width, viewHeight));
    const auto clipped = ClipList(count, stride);
    for (int i = clipped.begin; i < clipped.end; ++i)
    {
        PushId(i);
        const UIId row = GetId(items[i].c_str());
        if (interactive && i == state.candidate)
            c.focus = row;
        SetNextItemWidth(-1.f);
        const bool picked = Selectable(items[i].c_str(), index == i);
        c.items.back().vertical = true;
        if (c.Hover(c.last) && c.input->mouse.leftPressed)
            state.candidate = i;
        if (picked)
        {
            changed = index != i;
            index = i;
            CloseCurrentPopup();
        }
        PopId();
    }
    EndList(count, stride);
    EndChild();
    state.wasOpen = interactive;
    EndCombo();
    return changed;
}

bool UIContext::BeginListBox(const char* label, Vec2 size)
{
    UIContextImpl::InspectionScope inspection(*impl_, label);
    if (!BeginChild(label, size))
        return false;
    impl_->listBoxes.push_back(impl_->layouts.back().id);
    return true;
}

void UIContext::EndListBox()
{
    assert(!impl_->listBoxes.empty());
    impl_->listBoxes.pop_back();
    EndChild();
}

bool UIContext::MultiSelect(const char* label, int index, std::vector<int>& selection)
{
    UIContextImpl::InspectionScope inspection(*impl_, label);
    auto& c = *impl_;
    assert(!c.listBoxes.empty());
    if (c.listBoxes.empty())
        return false;
    auto& child = GetState<UIContextImpl::Child>(c.listBoxes.back());
    auto& state = child.multi;
    state.enabled = true;
    state.submittedCount = (std::max)(state.submittedCount, index + 1);
    if (!state.clipped)
        state.stride = RowHeight(c) + c.theme->row.gap;
    const UIId id = GetId(label);
    state.rows.push_back({ id, index });
    if (state.pending == index)
        c.focus = id;
    const auto old = selection;
    const bool selected = std::find(selection.begin(), selection.end(), index) != selection.end();
    SetNextItemWidth(-1.f);
    const bool clicked = Selectable(label, selected);
    c.items.back().vertical = true;
    const bool shift = (c.input->keyMods & UI_KEYMOD_SHIFT) != 0;
    const bool ctrl = UIKeyMods_IsShortcut(c.input->keyMods);
    const bool shiftedArrow = c.Allowed() && state.pending == index && c.focus == c.lastId && shift &&
        (HasNav(c, UINavigationKey::Down) || HasNav(c, UINavigationKey::Up));
    if (clicked || shiftedArrow)
    {
        if (shift)
        {
            if (state.anchor < 0)
                state.anchor = index;
            SelectRange(selection, state.anchor, index, ctrl);
        }
        else
        {
            state.anchor = index;
            if (!ctrl)
                selection = { index };
            else if (selected)
                selection.erase(std::remove(selection.begin(), selection.end(), index), selection.end());
            else
                selection.push_back(index);
        }
        std::sort(selection.begin(), selection.end());
        selection.erase(std::unique(selection.begin(), selection.end()), selection.end());
    }
    return old != selection;
}

void UIContextImpl::RevealMultiSelect(Child& state, float viewHeight)
{
    auto& multi = state.multi;
    if (!multi.enabled || multi.pending < 0 || multi.count <= 0 || multi.stride <= 0.f)
        return;
    multi.pending = std::clamp(multi.pending, 0, multi.count - 1);
    const float top = multi.pending * multi.stride;
    const float bottom = top + multi.stride - theme->row.gap;
    if (top < state.bar.scrollY)
        state.bar.scrollY = top;
    if (bottom > state.bar.scrollY + viewHeight)
        state.bar.scrollY = bottom - viewHeight;
    const float contentHeight = (std::max)(0.f, multi.count * multi.stride - theme->row.gap);
    state.bar.scrollY = std::clamp(state.bar.scrollY, 0.f, (std::max)(0.f, contentHeight - viewHeight));
}

void UIContextImpl::PrepareMultiSelect(Child& state, float viewHeight)
{
    auto& multi = state.multi;
    multi.pending = -1;
    // Navigate logical indices before clipping, rather than wrapping within
    // last frame's visible IDs. Submission later binds the target's fresh ID.
    if (multi.enabled && Allowed())
    {
        const auto row = std::find_if(multi.rows.begin(), multi.rows.end(),
            [&](const auto& item) { return item.first == focus; });
        if (row != multi.rows.end() && multi.count > 0)
        {
            int candidate = row->second;
            for (const auto key : nav)
            {
                if (key != UINavigationKey::Up && key != UINavigationKey::Down)
                    continue;
                if (multi.anchor < 0)
                    multi.anchor = row->second;
                candidate += key == UINavigationKey::Down ? 1 : -1;
                candidate = std::clamp(candidate, 0, multi.count - 1);
                multi.pending = candidate;
            }
            RevealMultiSelect(state, viewHeight);
        }
    }
    multi.rows.clear();
    multi.submittedCount = 0;
    multi.clipped = false;
}

bool UIContext::RadioButton(const char* label, int& value, int buttonValue)
{
    UIContextImpl::InspectionScope inspection(*impl_, label);
    auto& c = *impl_;
    const auto text = VisibleLabel(label);
    const float height = RowHeight(c);
    const Rect2D rect = c.Allocate(height + 8.f + c.Measure(text).x, height);
    const bool clicked = c.Interact(GetId(label), rect);
    const bool changed = clicked && value != buttonValue;
    if (clicked)
        value = buttonValue;
    const bool selected = value == buttonValue;
    const UIVisualState visual = Visual(c, selected);
    const Rect2D icon(rect.x, rect.y, height, height);
    if (!UIChrome_TryDrawSkinned(c.draw, icon, g_screenTheme.radioFrameSkin, visual, UIDrawLayer::ContentBack))
    {
        const Vec2 center(rect.x + height * .5f, rect.y + height * .5f);
        c.draw.AddCircle(center, height * .32f, c.theme->button.colors.FillFor(visual));
        c.draw.AddCircleBorder(center, height * .32f, c.theme->button.colors.BorderFor(visual), 1.f);
    }
    if (selected && !UIChrome_TryDrawSkinned(c.draw, icon, g_screenTheme.radioDotSkin,
        visual, UIDrawLayer::ContentFront, 1))
        c.draw.AddCircle(Vec2(rect.x + height * .5f, rect.y + height * .5f),
            height * .15f, c.theme->button.colors.TextFor(visual), UIDrawLayer::ContentFront, 1);
    c.Text(Rect2D(rect.x + height + 8.f, rect.y,
        (std::max)(0.f, rect.width - height - 8.f), height), text, selected);
    return changed;
}

bool UIContext::BeginTabBar(const char* id)
{
    UIContextImpl::InspectionScope inspection(*impl_, id);
    auto& c = *impl_;
    PushId(id);
    const UIId barId = GetId("tab-bar");
    auto& state = GetState<TabState>(barId);
    // Resolve changes using last frame's complete strip before any tab body
    // runs. This prevents both old and newly selected content running together.
    auto focused = std::find_if(state.previous.begin(), state.previous.end(),
        [&](const TabRecord& tab) { return tab.id == c.focus; });
    if (c.Allowed() && focused != state.previous.end())
    {
        int index = static_cast<int>(focused - state.previous.begin());
        if (HasNav(c, UINavigationKey::Left))
            index = (index + static_cast<int>(state.previous.size()) - 1) % static_cast<int>(state.previous.size());
        if (HasNav(c, UINavigationKey::Right))
            index = (index + 1) % static_cast<int>(state.previous.size());
        if (HasNav(c, UINavigationKey::Left) || HasNav(c, UINavigationKey::Right) || HasNav(c, UINavigationKey::Accept))
        {
            state.selected = state.previous[index].id;
            c.focus = state.selected;
        }
    }
    if (c.Allowed() && c.input->mouse.leftReleased)
        for (const auto& tab : state.previous)
            if (c.active == tab.id && c.Hover(tab.rect))
                state.selected = tab.id;
    if (!state.previous.empty() && std::none_of(state.previous.begin(), state.previous.end(),
        [&](const TabRecord& tab) { return tab.id == state.selected; }))
        state.selected = state.previous.front().id;
    state.current.clear();
    const UITabsStyle style;
    UIContextImpl::TabFrame frame;
    frame.id = barId;
    frame.strip = c.Allocate(-1.f, (std::max)(style.tabHeight, c.Measure("Ag").y));
    frame.nextX = frame.strip.x;
    frame.contentY = frame.strip.y + frame.strip.height + c.theme->row.gap;
    frame.contentBottom = frame.contentY;
    c.tabBars.push_back(frame);
    return true;
}

void UIContext::SelectTab(const char* id,const char* item)
{
    PushId(id);auto& state=GetState<TabState>(GetId("tab-bar"));state.selected=GetId(item);PopId();
}

bool UIContext::BeginTabItem(const char* label)
{
    UIContextImpl::InspectionScope inspection(*impl_, label);
    auto& c = *impl_;
    assert(!c.tabBars.empty() && !c.tabBars.back().itemOpen);
    auto& frame = c.tabBars.back();
    auto& state = GetState<TabState>(frame.id);
    const UIId id = GetId(label);
    if (!state.selected)
        state.selected = id;
    const UITabsStyle style;
    const auto text = VisibleLabel(label);
    const float width = (std::max)(style.minTabWidth, c.Measure(text).x + style.tabPaddingH * 2.f);
    const Rect2D rect(frame.nextX, frame.strip.y, width, frame.strip.height);
    frame.nextX += width + style.tabGap;
    c.ReportNaturalRight(rect.x + rect.width);
    state.current.push_back({ id, rect });
    c.Interact(id, rect, false, true);
    const bool selected = state.selected == id;
    const UIVisualState visual = Visual(c, selected);
    Rect2D visualRect = rect;
    if (selected)
        visualRect.height += style.selectedDockInto;
    if (!UIChrome_TryDrawSkinned(c.draw, visualRect, g_screenTheme.tabHeadSkin, visual, UIDrawLayer::ContentBack))
        UIEmit_StatefulRect(c.draw, visualRect, visual, c.theme->button.colors,
            c.theme->button.borderThickness, UIDrawLayer::ContentBack, 0, UIDrawLayer::ContentFront, 1);
    auto textStyle = UIHelpers_MakeTextStyle(selected ? UITextRole::Selected : UITextRole::Body,
        c.theme->button.colors.TextFor(visual), UITextAlign::Center, UITextVAlign::Middle, c.theme->textScale, UI_TEXT_CLIP);
    c.draw.AddText(rect, text, textStyle, UIDrawLayer::ContentFront, 3);
    frame.itemId = id;
    frame.itemRect = rect;
    if (selected)
    {
        frame.itemOpen = true;
        auto& layout = c.layouts.back();
        layout.x = frame.strip.x;
        layout.y = layout.rowBottom = frame.contentY;
        PushId(label);
    }
    return selected;
}

void UIContext::EndTabItem()
{
    auto& c = *impl_;
    assert(!c.tabBars.empty() && c.tabBars.back().itemOpen);
    auto& frame = c.tabBars.back();
    frame.contentBottom = (std::max)(frame.contentBottom, c.layouts.back().rowBottom);
    frame.itemOpen = false;
    c.lastId = frame.itemId;
    c.last = frame.itemRect;
    PopId();
}

void UIContext::EndTabBar()
{
    auto& c = *impl_;
    assert(!c.tabBars.empty() && !c.tabBars.back().itemOpen);
    const auto frame = c.tabBars.back();
    auto& state = GetState<TabState>(frame.id);
    state.previous = state.current;
    auto& layout = c.layouts.back();
    const Rect2D page(frame.strip.x, frame.strip.y + frame.strip.height,
        frame.strip.width, (std::max)(0.f, frame.contentBottom - frame.strip.y - frame.strip.height));
    if (!UIChrome_TryDrawSkinned(c.draw, page, g_screenTheme.tabPageSkin,
        UIVisualState::Normal, UIDrawLayer::PanelBack))
    {
        c.draw.AddRect(page, c.theme->panel.colors.normalFill, UIDrawLayer::PanelBack);
        c.draw.AddBorder(page, c.theme->panel.colors.normalBorder,
            c.theme->panel.borderThickness, UIDrawLayer::PanelChrome);
    }
    layout.x = frame.strip.x;
    layout.rowBottom = frame.contentBottom;
    layout.y = layout.rowBottom + c.theme->row.gap;
    layout.last = Rect2D(frame.strip.x, frame.strip.y, frame.strip.width,
        frame.contentBottom - frame.strip.y);
    c.last = layout.last;
    c.lastId = frame.id;
    c.tabBars.pop_back();
    PopId();
}

void UIContext::ProgressBar(float fraction, Vec2 size, const char* overlay)
{
    UIContextImpl::InspectionScope inspection(*impl_, overlay ? overlay : "ProgressBar");
    auto& c = *impl_;
    if (!std::isfinite(fraction))
        fraction = 0.f;
    fraction = std::clamp(fraction, 0.f, 1.f);
    const Rect2D rect = c.Allocate(size.x, size.y > 0.f ? size.y : RowHeight(c));
    c.lastId = 0;
    c.draw.AddRect(rect, c.theme->scrollbar.trackColors.normalFill, UIDrawLayer::ContentBack);
    c.draw.AddRect(Rect2D(rect.x, rect.y, rect.width * fraction, rect.height),
        c.theme->button.colors.selectedFill, UIDrawLayer::Content);
    c.draw.AddBorder(rect, c.theme->button.colors.normalBorder,
        c.theme->button.borderThickness, UIDrawLayer::ContentFront);
    char percentage[24];
    std::snprintf(percentage, sizeof(percentage), "%.0f%%", fraction * 100.f);
    auto style = UIHelpers_MakeTextStyle(UITextRole::Body, c.theme->bodyText,
        UITextAlign::Center, UITextVAlign::Middle, c.theme->textScale, UI_TEXT_CLIP);
    c.draw.AddText(rect, overlay ? overlay : percentage, style, UIDrawLayer::ContentFront, 1);
}

void UIContext::SetItemTooltip(const char* text)
{
    auto& c = *impl_;
    if (text && c.Hover(c.last))
        c.tooltip.ForRect(c.last, text);
}

void UIContext::Image(UITextureId texture, Vec2 size, Vec4 uv, Vec4 tint)
{
    UIContextImpl::InspectionScope inspection(*impl_, "Image");
    auto& c = *impl_;
    const Rect2D rect = c.Allocate(size.x, size.y);
    c.lastId = 0;
    if (texture)
        c.draw.AddSpriteRect(rect, texture, uv, tint);
}

UIContext::PointerArea UIContext::PointerSurface(const char* id, Vec2 size)
{
    UIContextImpl::InspectionScope inspection(*impl_, id);
    auto& c = *impl_;
    PointerArea area;
    area.rect = c.Allocate(size.x, size.y);
    const UIId key = GetId(id);
    const bool wasActive = c.active == key;
    c.Interact(key, area.rect);
    const bool mouseInput = c.input != nullptr;
    if (mouseInput)
        area.mouse = Vec2((float)c.input->mouse.pos.x, (float)c.input->mouse.pos.y);
    area.hovered = c.hot == key;
    area.pressed = mouseInput && c.active == key && !wasActive;
    area.held = mouseInput && c.active == key && c.input->mouse.leftDown;
    area.released = mouseInput && wasActive && c.input->mouse.leftReleased;
    return area;
}

bool UIContext::ImageButton(const char* id, UITextureId texture, Vec2 size, Vec4 uv, Vec4 tint)
{
    UIContextImpl::InspectionScope inspection(*impl_, id);
    auto& c = *impl_;
    const auto& padding = c.theme->button.padding;
    const Rect2D rect = c.Allocate(size.x + padding.left + padding.right,
        size.y + padding.top + padding.bottom);
    const bool clicked = c.Interact(GetId(id), rect);
    c.Chrome(rect);
    if (texture)
        c.draw.AddSpriteRect(UIHelpers_ApplyPadding(rect,
            UIEdgeSizes(padding.left, padding.top, padding.right, padding.bottom)), texture, uv, tint,
            1.f, UIDrawLayer::ContentFront, 1);
    return clicked;
}
