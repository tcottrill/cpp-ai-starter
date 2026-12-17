// SPDX-License-Identifier: MIT
#include "ui_context_internal.h"
#include "ui_widgets.h"
#include "ui_tabs.h"
#include "ui_tooltip.h"
#include "ui_platform.h"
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
        return UIElement_ResolveVisualState(!c.Disabled(), c.active == c.lastId,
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
    return c.Edited(changed);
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
    return c.Edited(changed);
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
    if (text && c.Hover(c.last, true))   // also on a disabled widget, to say why it is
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

// ---------------------------------------------------------------- plain text
namespace
{
    FontHandle TextFont(const UIContextImpl& c) { return c.fonts ? c.fonts->ui : nullptr; }

    size_t NextCharacter(const std::string& s, size_t at)
    {
        ++at;
        while (at < s.size() && (static_cast<unsigned char>(s[at]) & 0xC0) == 0x80) ++at;   // UTF-8
        return at;
    }

    // Appends the lines of one paragraph: broken at spaces, a word longer than a line is cut.
    void WrapParagraph(const UIContextImpl& c, const std::string& s, float width, std::vector<std::string>& lines)
    {
        size_t start = 0;
        for (;;)
        {
            if (c.Measure(s.substr(start)).x <= width)
            {
                lines.push_back(s.substr(start));
                return;
            }
            size_t fit = start;
            for (size_t space = s.find(' ', start); space != std::string::npos; space = s.find(' ', space + 1))
            {
                if (c.Measure(s.substr(start, space - start)).x > width) break;
                fit = space;
            }
            if (fit == start)   // not even one word fits
            {
                fit = NextCharacter(s, start);
                while (fit < s.size())
                {
                    const size_t next = NextCharacter(s, fit);
                    if (c.Measure(s.substr(start, next - start)).x > width) break;
                    fit = next;
                }
            }
            lines.push_back(s.substr(start, fit - start));
            start = fit;
            while (start < s.size() && s[start] == ' ') ++start;
            if (start >= s.size()) return;
        }
    }
}

void UIContextImpl::TextBlock(const char* source, const Vec4& color, bool wrap, float wrapWidth)
{
    constexpr float kAutoWrap = 480.f;   // what a container that fits its contents is asked for
    const std::string all = source ? source : "";
    const float start = nextItemRectSet ? nextItemRect.x : layouts.back().x;
    const float room = (std::max)(1.f, nextItemRectSet ? nextItemRect.width : RightEdge() - start);
    const float limit = !wrap ? 0.f : wrapWidth > 0.f ? (std::min)(wrapWidth, room) : room;

    std::vector<std::string> lines;
    float natural = 0.f;
    for (size_t at = 0; at <= all.size();)
    {
        size_t end = all.find('\n', at);
        if (end == std::string::npos) end = all.size();
        std::string line = all.substr(at, end - at);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        natural = (std::max)(natural, Measure(line).x);
        if (wrap) WrapParagraph(*this, line, limit, lines);
        else lines.push_back(std::move(line));
        at = end + 1;
    }

    const float advance = Font_GetLineAdvanceScaled(TextFont(*this), theme->textScale);
    const bool single = lines.size() == 1;
    const float height = single ? (std::max)(Measure(lines[0]).y, theme->row.height) : advance * lines.size();
    Rect2D rect;
    if (wrap)
    {
        // Ask for a sensible width, not for the one that happens to be there, so a popup that
        // sizes itself to its contents settles instead of staying as narrow as it started.
        const float asked = start + (std::min)(natural, wrapWidth > 0.f ? wrapWidth : kAutoWrap);
        rect = Allocate(-1.f, height);
        ReportNaturalRight(asked);
    }
    else
        rect = Allocate(natural, height);
    lastId = 0;

    const auto style = UIHelpers_MakeTextStyle(UITextRole::Body, Disabled() ? theme->disabledText : color,
        UITextAlign::Left, UITextVAlign::Middle, theme->textScale, UI_TEXT_CLIP);
    for (size_t i = 0; i < lines.size(); ++i)
        if (!lines[i].empty())
            draw.AddText(single ? rect : Rect2D(rect.x, rect.y + advance * i, rect.width, advance), lines[i], style);
}

void UIContext::Text(const char* text)
{
    UIContextImpl::InspectionScope inspection(*impl_, "Text");
    impl_->TextBlock(text, impl_->theme->bodyText, false, 0.f);
}
void UIContext::TextDisabled(const char* text)
{
    UIContextImpl::InspectionScope inspection(*impl_, "TextDisabled");
    impl_->TextBlock(text, impl_->theme->disabledText, false, 0.f);
}
void UIContext::TextColored(const Vec4& color, const char* text)
{
    UIContextImpl::InspectionScope inspection(*impl_, "TextColored");
    impl_->TextBlock(text, color, false, 0.f);
}
void UIContext::TextWrapped(const char* text, float wrapWidth)
{
    UIContextImpl::InspectionScope inspection(*impl_, "TextWrapped");
    impl_->TextBlock(text, impl_->theme->bodyText, true, wrapWidth);
}

std::string UIContext::ShortenText(const char* source, float width, Shorten part) const
{
    const auto& c = *impl_;
    const std::string text = source ? source : "";
    if (c.Measure(text).x <= width) return text;
    const std::string dots = "...";
    std::vector<size_t> starts;   // where each character begins, and the end
    for (size_t at = 0; at < text.size(); at = NextCharacter(text, at)) starts.push_back(at);
    starts.push_back(text.size());
    const auto kept = [&](size_t count)
    {
        return part == Shorten::End ? text.substr(0, starts[count]) + dots
            : dots + text.substr(starts[starts.size() - 1 - count]);
    };
    size_t low = 0, high = starts.size() - 1;   // the most characters that fit
    while (low < high)
    {
        const size_t middle = (low + high + 1) / 2;
        if (c.Measure(kept(middle)).x <= width) low = middle;
        else high = middle - 1;
    }
    std::string result = kept(low);
    if (part == Shorten::End && low > 0 && text[starts[low] - 1] == ' ')
        result = text.substr(0, text.find_last_not_of(' ', starts[low] - 1) + 1) + dots;
    return result;
}

bool UIContext::TextShortened(const char* source, float width, Shorten part)
{
    UIContextImpl::InspectionScope inspection(*impl_, "TextShortened");
    auto& c = *impl_;
    const std::string text = source ? source : "";
    const float natural = c.Measure(text).x;
    const float room = width > 0.f ? width : (std::max)(0.f,
        c.nextItemRectSet ? c.nextItemRect.width : c.RightEdge() - c.layouts.back().x);
    const std::string shown = ShortenText(text.c_str(), room, part);
    const float height = (std::max)(c.Measure("Ag").y, c.theme->row.height);
    const Rect2D rect = c.Allocate((std::min)(natural, room), height);
    if (width <= 0.f) c.ReportNaturalRight(rect.x + natural);   // a table column may grow to it
    c.lastId = 0;
    const auto style = UIHelpers_MakeTextStyle(UITextRole::Body, c.Disabled() ? c.theme->disabledText : c.theme->bodyText,
        UITextAlign::Left, UITextVAlign::Middle, c.theme->textScale, UI_TEXT_CLIP);
    c.draw.AddText(rect, shown, style);
    return shown != text;
}

void UIContext::SeparatorText(const char* label)
{
    UIContextImpl::InspectionScope inspection(*impl_, label);
    auto& c = *impl_;
    const auto text = VisibleLabel(label);
    const auto size = c.Measure(text);
    const Rect2D rect = c.Allocate(-1.f, (std::max)(size.y, c.theme->row.height));
    c.ReportNaturalRight(rect.x + size.x + 40.f);
    c.lastId = 0;
    const auto style = UIHelpers_MakeTextStyle(UITextRole::Body, c.theme->sectionHeaderText,
        UITextAlign::Left, UITextVAlign::Middle, c.theme->textScale, UI_TEXT_CLIP);
    c.draw.AddText(rect, text, style);
    const float thickness = (std::max)(1.f, c.theme->panel.separatorThickness);
    const float x = rect.x + size.x + (text.empty() ? 0.f : c.theme->layout.itemGap);
    c.draw.AddRect(Rect2D(x, rect.y + (rect.height - thickness) * .5f,
        (std::max)(0.f, rect.x + rect.width - x), thickness), c.theme->separatorColor);
}

// ---------------------------------------------------------------- tables
namespace
{
    constexpr float kCellPadX = 6.f, kCellPadY = 3.f, kMinColumn = 24.f;
    constexpr float kOpenEnd = 1.0e6f;   // a cell's height is not known while it is filled

    Vec4 Tint(const UIContextImpl& c, float alpha)
    {
        // Light on dark themes, dark on light ones. Blending is linear, where a light tint on a
        // dark panel shows far more than a dark one on a light panel.
        Vec4 color = c.theme->bodyText;
        const bool light = color.x + color.y + color.z > 1.5f;
        color.w = light ? alpha * .3f : alpha;
        return color;
    }

    void PushClippedLayout(UIContextImpl& c, const Rect2D& bounds, const Rect2D& clip)
    {
        UIContextImpl::Layout l;
        l.bounds = bounds;
        l.x = bounds.x;
        l.y = l.rowBottom = l.contentTop = bounds.y;
        l.clipped = true;
        l.clipRect = clip;
        c.layouts.push_back(l);
        c.draw.PushClip(clip);
        c.input->hitClips.push_back({ (int)clip.x, (int)clip.y, (int)clip.width, (int)clip.height });
    }

    UIContextImpl::Layout PopClippedLayout(UIContextImpl& c)
    {
        auto l = c.layouts.back();
        c.layouts.pop_back();
        c.draw.PopClip();
        c.input->hitClips.pop_back();
        return l;
    }

    // Decides the column widths, at the first row: the user's, the asked, else last frame's contents.
    void ResolveColumns(UIContextImpl& c, UIContextImpl::TableFrame& t)
    {
        if (t.resolved) return;
        t.resolved = true;
        auto& state = c.owner.GetState<UIContextImpl::TableState>(t.id);
        const size_t count = static_cast<size_t>(t.count);
        if (state.natural.size() != count) state.natural.assign(count, 0.f);
        if (state.user.size() != count) state.user.assign(count, 0.f);
        t.widths.resize(count);
        t.total = 0.f;
        for (size_t i = 0; i < count; ++i)
        {
            const float asked = i < t.asked.size() ? t.asked[i] : 0.f;
            t.widths[i] = (std::max)(kMinColumn, state.user[i] > 0.f ? state.user[i] : asked > 0.f ? asked :
                state.natural[i] > 0.f ? state.natural[i] + 2 * kCellPadX : t.width / count);
            t.total += t.widths[i];
        }
        const bool scroll = (t.flags & UITable_ScrollX) != 0;
        if (!scroll && t.total > 0.f)
        {
            // Share the whole width in the proportions found; whole pixels, the last takes the rest.
            float used = 0.f;
            for (size_t i = 0; i + 1 < count; ++i)
            {
                t.widths[i] = std::floor(t.widths[i] * t.width / t.total);
                used += t.widths[i];
            }
            t.widths.back() = (std::max)(0.f, t.width - used);
            t.total = t.width;
        }
        else if (t.total < t.width)
        {
            t.widths.back() += t.width - t.total;
            t.total = t.width;
        }
        state.scroll = scroll ? std::clamp(state.scroll, 0.f, (std::max)(0.f, t.total - t.width)) : 0.f;
    }

    float ColumnX(UIContextImpl& c, const UIContextImpl::TableFrame& t, int column)
    {
        float x = t.x - c.owner.GetState<UIContextImpl::TableState>(t.id).scroll;
        for (int i = 0; i < column; ++i) x += t.widths[static_cast<size_t>(i)];
        return x;
    }

    float TextRowHeight(const UIContextImpl& c)
    {
        return (std::max)(c.Measure("Ag").y, c.theme->row.height) + 2 * kCellPadY;
    }

    // Room for the bar of TableScrollbar inside a table of fixed height.
    float SideBarRoom(const UIContextImpl& c, const UIContextImpl::TableFrame& t)
    {
        return (t.flags & UITable_ScrollX) && t.total > t.width + .5f ? (std::max)(8.f, c.theme->scrollbar.width) + 2.f : 0.f;
    }

    // The scrolling part of a table of fixed height: everything below the header.
    void OpenBody(UIContextImpl& c, UIContextImpl::TableFrame& t)
    {
        if (t.height <= 0.f || t.bodyOpen) return;
        auto& l = c.layouts.back();
        l.x = t.x;
        l.y = t.y;
        l.columns.clear();
        c.owner.BeginChild("##rows", Vec2(t.width + t.gutter, (std::max)(1.f, t.top + t.height - SideBarRoom(c, t) - t.y)));
        t.y = c.layouts.back().y;
        t.bodyOpen = true;
    }

    void CloseBody(UIContextImpl& c, UIContextImpl::TableFrame& t)
    {
        if (t.clipEnd >= 0.f) t.y = t.clipEnd;
        if (!t.bodyOpen) return;
        c.layouts.back().rowBottom = t.y;
        c.owner.EndChild();
        t.bodyOpen = false;
        t.y = t.top + t.height - SideBarRoom(c, t);
    }

    void CloseCell(UIContextImpl& c, UIContextImpl::TableFrame& t)
    {
        if (!t.cellOpen) return;
        t.cellOpen = false;
        const auto l = PopClippedLayout(c);
        t.rowBottom = (std::max)(t.rowBottom, l.rowBottom + kCellPadY);
        auto& natural = t.natural[static_cast<size_t>(t.column)];
        natural = (std::max)(natural, l.naturalRight - l.bounds.x);
    }

    void CloseRow(UIContextImpl& c, UIContextImpl::TableFrame& t)
    {
        if (!t.rowOpen) return;
        CloseCell(c, t);
        t.rowOpen = false;
        if (t.clipRow > 0.f && !t.headerRow) t.rowBottom = t.rowTop + t.clipRow;
        const Rect2D row(t.x, t.rowTop, t.width, t.rowBottom - t.rowTop);
        if (t.headerRow)
            c.draw.AddRect(row, Tint(c, .12f), UIDrawLayer::PanelBack);
        else if ((t.flags & UITable_RowBackground) && t.row % 2 == 1)
            c.draw.AddRect(row, Tint(c, .05f), UIDrawLayer::PanelBack);
        if (t.rowFill.w > 0.f)
            c.draw.AddRect(row, t.rowFill, UIDrawLayer::PanelBack, 1);
        t.rowFill.w = 0.f;
        if (t.flags & UITable_Borders)
            c.draw.AddRect(Rect2D(t.x, t.rowBottom - 1.f, t.width, 1.f), Tint(c, .18f), UIDrawLayer::ContentFront);
        if (t.headerRow) t.headerBottom = t.rowBottom;
        else ++t.row;
        t.headerRow = false;
        t.y = t.rowBottom;
    }

    void OpenRow(UIContextImpl& c, UIContextImpl::TableFrame& t, bool header = false)
    {
        ResolveColumns(c, t);
        CloseRow(c, t);
        if (!header) OpenBody(c, t);
        t.rowOpen = true;
        t.column = -1;
        t.rowTop = t.y;
        t.rowBottom = t.rowTop + c.Measure("Ag").y + 2 * kCellPadY;
    }

    // Column edges that can be dragged.
    void ColumnGrips(UIContextImpl& c, UIContextImpl::TableFrame& t)
    {
        auto& state = c.owner.GetState<UIContextImpl::TableState>(t.id);
        const bool scroll = (t.flags & UITable_ScrollX) != 0;
        const float bottom = t.hasHeader ? t.headerBottom : t.y;
        const float mouse = static_cast<float>(c.input->mouse.pos.x);
        for (int i = 0; i < t.count; ++i)
        {
            if (!scroll && i + 1 == t.count) break;   // the last one ends at the table's edge
            const size_t at = static_cast<size_t>(i);
            const float edge = ColumnX(c, t, i + 1);
            c.owner.PushId(i);
            const UIId id = c.owner.GetId("##column-edge");
            c.owner.PopId();
            const bool heldBefore = c.active == id;
            c.GripInteract(id, Rect2D(edge - 4.f, t.top, 8.f, (std::max)(0.f, bottom - t.top)));
            if (c.active == id && !heldBefore)
            {
                state.user = t.widths;   // from here on all widths are the user's
                state.grabX = mouse;
                state.grabA = t.widths[at];
                state.grabB = i + 1 < t.count ? t.widths[at + 1] : 0.f;
            }
            if (c.active == id && state.user.size() == t.widths.size())
            {
                float moved = (std::max)(mouse - state.grabX, kMinColumn - state.grabA);
                if (!scroll)
                {
                    moved = (std::min)(moved, (std::max)(0.f, state.grabB - kMinColumn));
                    state.user[at + 1] = state.grabB - moved;
                }
                state.user[at] = state.grabA + moved;
            }
            if (c.hot == id || c.active == id)
            {
                UIPlatform_Get()->SetMouseCursor(UIMouseCursor::ResizeH);
                c.draw.AddRect(Rect2D(edge - 1.f, t.top, 2.f, (std::max)(0.f, bottom - t.top)),
                    c.theme->button.colors.hoveredBorder, UIDrawLayer::ContentFront, 2);
            }
        }
    }

    // The bar under a table whose columns are wider than it is.
    void TableScrollbar(UIContextImpl& c, UIContextImpl::TableFrame& t)
    {
        if (!(t.flags & UITable_ScrollX) || t.total <= t.width + .5f) return;
        auto& state = c.owner.GetState<UIContextImpl::TableState>(t.id);
        const Rect2D track(t.x, t.y + 2.f, t.width, (std::max)(8.f, c.theme->scrollbar.width));
        const float range = t.total - t.width;
        const float thumbWidth = (std::max)(24.f, track.width * t.width / t.total);
        const float span = (std::max)(1.f, track.width - thumbWidth);
        const UIId id = c.owner.GetId("##scroll-x");
        const bool heldBefore = c.active == id;
        c.GripInteract(id, track);
        const float mouse = static_cast<float>(c.input->mouse.pos.x);
        float thumb = track.x + span * state.scroll / range;
        if (c.active == id)
        {
            if (!heldBefore)   // on the thumb: keep where it was taken; beside it: centre it there
                state.grabX = mouse >= thumb && mouse < thumb + thumbWidth ? mouse - thumb : thumbWidth * .5f;
            state.scroll = std::clamp((mouse - state.grabX - track.x) / span, 0.f, 1.f) * range;
            thumb = track.x + span * state.scroll / range;
        }
        const UIVisualState visual = c.active == id ? UIVisualState::Pressed : c.hot == id ? UIVisualState::Hovered : UIVisualState::Normal;
        UIEmit_StatefulRect(c.draw, track, UIVisualState::Normal, c.theme->scrollbar.trackColors,
            c.theme->scrollbar.borderThickness, UIDrawLayer::ContentBack, 0, UIDrawLayer::ContentFront, 0);
        UIEmit_StatefulRect(c.draw, Rect2D(thumb, track.y, thumbWidth, track.height), visual, c.theme->scrollbar.thumbColors,
            c.theme->scrollbar.borderThickness, UIDrawLayer::ContentFront, 1, UIDrawLayer::ContentFront, 2);
        t.y = track.y + track.height;
    }
}

bool UIContext::BeginTable(const char* id, int columns, unsigned flags, float width, float height)
{
    auto& c = *impl_;
    assert(columns > 0 && !c.layouts.empty());
    if (columns < 1) return false;
    PushId(id);
    UIContextImpl::TableFrame t;
    t.id = GetId("table");
    t.flags = flags;
    t.count = columns;
    t.natural.assign(static_cast<size_t>(columns), 0.f);
    t.fill = width <= 0.f;
    const auto& l = c.layouts.back();
    t.x = l.x;
    t.top = t.y = l.y;
    t.width = (std::max)(1.f, t.fill ? c.RightEdge() - l.x : width);
    t.height = (std::max)(0.f, height);
    t.gutter = t.height > 0.f ? c.theme->scrollbar.width + 4.f : 0.f;
    t.width = (std::max)(1.f, t.width - t.gutter);
    GetState<UIContextImpl::TableState>(t.id);
    states_[t.id].persistent = true;   // the widths the user dragged outlive a closed window
    const Rect2D area(t.x, t.y, t.width + t.gutter, kOpenEnd);
    PushClippedLayout(c, area, area);
    c.tables.push_back(std::move(t));
    return true;
}

void UIContext::TableColumn(const char* label, float width, bool sortable)
{
    auto& t = impl_->tables.back();
    assert(!t.resolved);   // before the first row
    t.labels.push_back(VisibleLabel(label));
    t.asked.push_back(width);
    t.sortable.push_back(sortable);
}

void UIContext::TableHeaderRow()
{
    auto& c = *impl_;
    OpenRow(c, c.tables.back(), true);
    c.tables.back().headerRow = c.tables.back().hasHeader = true;
    for (int i = 0; i < c.tables.back().count; ++i)
    {
        TableNextColumn();
        const auto& labels = c.tables.back().labels;
        const std::string label = static_cast<size_t>(i) < labels.size() ? labels[static_cast<size_t>(i)] : std::string();
        TextShortened(label.c_str());
    }
}

bool UIContext::TableHeaderRow(int& sortColumn, bool& descending)
{
    auto& c = *impl_;
    OpenRow(c, c.tables.back(), true);
    c.tables.back().headerRow = c.tables.back().hasHeader = true;
    bool changed = false;
    for (int i = 0; i < c.tables.back().count; ++i)
    {
        TableNextColumn();
        const auto& t = c.tables.back();
        const size_t at = static_cast<size_t>(i);
        const std::string label = at < t.labels.size() ? t.labels[at] : std::string();
        const bool sortable = at >= t.sortable.size() || t.sortable[at];
        if (!sortable)
        {
            TextShortened(label.c_str());
            continue;
        }
        constexpr float kArrow = 16.f;
        const Rect2D cell(ColumnX(c, t, i), t.rowTop, t.widths[at], TextRowHeight(c));
        const float room = (std::max)(1.f, t.widths[at] - 2 * kCellPadX - (sortColumn == i ? kArrow : 0.f));
        PushId(i);
        c.itemLabel = "table header";
        const UIId id = GetId("##sort");
        const bool clicked = c.Interact(id, cell);
        PopId();
        if (c.hot == id || c.focus == id)
            c.draw.AddRect(cell, Tint(c, .14f), UIDrawLayer::PanelBack, 2);
        TextShortened(label.c_str(), room);
        c.ReportNaturalRight(cell.x + kCellPadX + c.Measure(label).x + kArrow);
        if (clicked)
        {
            descending = sortColumn == i && !descending;
            sortColumn = i;
            changed = true;
        }
        if (sortColumn == i)
        {
            const float x = cell.x + cell.width - kCellPadX - 5.f, y = cell.y + cell.height * .5f, up = descending ? -2.5f : 2.5f;
            c.draw.AddLine(Vec2(x - 4.f, y + up), Vec2(x, y - up), c.theme->bodyText, 1.5f, UIDrawLayer::ContentFront, 1);
            c.draw.AddLine(Vec2(x, y - up), Vec2(x + 4.f, y + up), c.theme->bodyText, 1.5f, UIDrawLayer::ContentFront, 1);
        }
    }
    return changed;
}

bool UIContext::TableRowSelectable(const char* id, bool selected)
{
    UIContextImpl::InspectionScope inspection(*impl_, id);
    auto& c = *impl_;
    auto& t = c.tables.back();
    assert(t.rowOpen && t.column < 0);   // before the row's first column
    const bool clicked = c.Interact(GetId(id), Rect2D(t.x, t.rowTop, t.width, t.clipRow > 0.f ? t.clipRow : TextRowHeight(c)));
    t.rowFill = c.theme->row.colors.FillFor(Visual(c, selected));
    return clicked;
}

UIContext::ListClipper UIContext::TableClipRows(int count, float rowHeight)
{
    auto& c = *impl_;
    auto& t = c.tables.back();
    ResolveColumns(c, t);
    CloseRow(c, t);
    OpenBody(c, t);
    count = (std::max)(0, count);
    t.clipRow = rowHeight > 0.f ? rowHeight : TextRowHeight(c);
    t.clipEnd = t.y + count * t.clipRow;
    const UIContextImpl::Layout* view = nullptr;   // what scrolls the table: its own body or a child around it
    for (auto it = c.layouts.rbegin(); it != c.layouts.rend() && !view; ++it)
        if (it->child) view = &*it;
    if (!view) return { 0, count };
    int first = std::clamp(static_cast<int>(std::floor((view->bounds.y - t.y) / t.clipRow)), 0, count);
    int last = std::clamp(static_cast<int>(std::ceil((view->bounds.y + view->bounds.height - t.y) / t.clipRow)), first, count);
    if (c.focus)   // two rows more on each side for the keyboard, as in ClipList
        if (const auto* focused = c.PreviousItem(c.focus))
            if (focused->scope == view->id)
            {
                first = (std::max)(0, first - 2);
                last = (std::min)(count, last + 2);
            }
    t.y += first * t.clipRow;
    t.row = first;
    return { first, last };
}

void UIContext::TableNextRow()
{
    OpenRow(*impl_, impl_->tables.back());
}

void UIContext::TableNextColumn()
{
    auto& c = *impl_;
    auto& t = c.tables.back();
    if (!t.rowOpen || t.column + 1 >= t.count) OpenRow(c, t);
    CloseCell(c, t);
    ++t.column;
    t.cellOpen = true;
    const float x = ColumnX(c, t, t.column), w = t.widths[static_cast<size_t>(t.column)];
    PushClippedLayout(c, Rect2D(x + kCellPadX, t.rowTop + kCellPadY, (std::max)(0.f, w - 2 * kCellPadX), kOpenEnd),
        Rect2D(x, t.rowTop, w, kOpenEnd));
}

void UIContext::EndTable()
{
    auto& c = *impl_;
    assert(!c.tables.empty());
    auto t = c.tables.back();
    ResolveColumns(c, t);
    CloseRow(c, t);
    OpenBody(c, t);   // an empty table still has its height
    CloseBody(c, t);
    const float bottom = t.y;
    if (t.flags & UITable_Borders)
    {
        for (int i = 1; i < t.count; ++i)
            c.draw.AddRect(Rect2D(ColumnX(c, t, i) - 1.f, t.top, 1.f, bottom - t.top), Tint(c, .18f), UIDrawLayer::ContentFront);
        c.draw.AddBorder(Rect2D(t.x, t.top, t.width, bottom - t.top), Tint(c, .30f), 1.f, UIDrawLayer::ContentFront, 1);
    }
    if (t.flags & UITable_Resizable) ColumnGrips(c, t);
    TableScrollbar(c, t);
    GetState<UIContextImpl::TableState>(t.id).natural = t.natural;
    PopClippedLayout(c);
    c.tables.pop_back();
    PopId();
    float natural = 0.f;
    for (const float w : t.natural) natural += w + 2 * kCellPadX;
    const Rect2D rect = c.Allocate(t.fill ? -1.f : t.width + t.gutter, t.y - t.top);
    if (t.fill) c.ReportNaturalRight(rect.x + natural);
    c.lastId = 0;
}
