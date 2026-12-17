// SPDX-License-Identifier: MIT
#include "ui_context_internal.h"
#include "ui_platform.h"
#include "atomic_file.h"
#include "json.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>

namespace
{
constexpr float resizeZone = 6.f;
constexpr float cornerReach = 24.f;    // an edge this close to a corner resizes both ways
constexpr float cornerInside = 14.f;   // and so does this square inside the bottom right corner

bool Contains(const Rect2D& rect, float x, float y)
{
    return x >= rect.x && y >= rect.y && x < rect.x + rect.width && y < rect.y + rect.height;
}

bool Finite(const Rect2D& rect)
{
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
        std::isfinite(rect.width) && std::isfinite(rect.height);
}

float TitleHeight(const UIContextImpl::Window& window, const UITheme& theme)
{
    return window.flags & UIWindow_NoTitleBar ? 0.f : theme.panel.titleHeight;
}

Rect2D VisibleRect(const UIContextImpl::Window& window, const UITheme& theme)
{
    auto rect = window.rect;
    if (window.collapsed)
        rect.height = TitleHeight(window, theme);
    return rect;
}

Vec2 Minimum(const UIContextImpl::Window& window, const UITheme& theme, Vec2 canvas)
{
    const float canvasWidth=canvas.x,canvasHeight=canvas.y;
    const auto padding = UIWindowArt_Padding(theme);
    return Vec2(std::clamp(std::max(window.minimum.x, std::max(64.f, window.titleWidth) + padding.left + padding.right), 1.f, canvasWidth),
        std::clamp(std::max(window.minimum.y, TitleHeight(window, theme) + padding.top + padding.bottom + 1.f), 1.f, canvasHeight));
}

void Clamp(UIContextImpl::Window& window, const UITheme& theme, Vec2 canvas, float menuTop)
{
    const float canvasWidth=canvas.x,canvasHeight=canvas.y;
    const auto minimum = Minimum(window, theme, canvas);
    auto& rect = window.rect;
    rect.width = std::clamp(rect.width, minimum.x, canvasWidth);
    rect.height = std::clamp(rect.height, minimum.y, canvasHeight);
    // Preserve a usable title grab area even when most of the body is outside.
    rect.x = std::clamp(rect.x, 64.f - rect.width, canvasWidth - 64.f);
    rect.y = std::clamp(rect.y, 0.f, std::max(0.f,canvasHeight - std::max(24.f, TitleHeight(window, theme))));
    if (menuTop > 0.f)
        rect.y = std::max(rect.y, menuTop);   // never under the main menu bar
}

int Edges(const UIContextImpl::Window& window, float x, float y)
{
    if (!(window.flags & UIWindow_Resizable) || window.collapsed)
        return 0;
    const auto& r = window.rect;
    if (x < r.x - resizeZone || y < r.y - resizeZone ||
        x > r.x + r.width + resizeZone || y > r.y + r.height + resizeZone)
        return 0;
    int edges = 0;
    if (std::abs(x - r.x) <= resizeZone)
        edges |= 1;
    if (std::abs(x - (r.x + r.width)) <= resizeZone)
        edges |= 2;
    if (std::abs(y - r.y) <= resizeZone)
        edges |= 4;
    if (std::abs(y - (r.y + r.height)) <= resizeZone)
        edges |= 8;
    // A corner is a bigger target than the crossing of two thin edges.
    const float reachX = std::min(cornerReach, r.width / 3.f), reachY = std::min(cornerReach, r.height / 3.f);
    if (edges & 12)
    {
        if (x <= r.x + reachX)
            edges |= 1;
        else if (x >= r.x + r.width - reachX)
            edges |= 2;
    }
    if (edges & 3)
    {
        if (y <= r.y + reachY)
            edges |= 4;
        else if (y >= r.y + r.height - reachY)
            edges |= 8;
    }
    if (!edges && x >= r.x + r.width - cornerInside && y >= r.y + r.height - cornerInside)
        edges = 2 | 8;
    return edges;
}

bool Different(const Rect2D& a, const Rect2D& b)
{
    return a.x != b.x || a.y != b.y || a.width != b.width || a.height != b.height;
}
}

void UIContext::SetCanvasSize(Vec2 size) {
    if(std::isfinite(size.x)&&std::isfinite(size.y)&&size.x>=64&&size.y>=64&&size.x<=16384&&size.y<=16384)impl_->canvasSize=size;
}
Vec2 UIContext::CanvasSize() const { return impl_->canvasSize; }
void UIContext::SetInteractionEnabled(bool enabled) { impl_->interactionEnabled=enabled; }
bool UIContext::InteractionEnabled() const { return impl_->interactionEnabled; }
Rect2D UIContext::CurrentWindowRect() const { auto* w=impl_->FindWindow(impl_->currentWindow);return w?w->rect:Rect2D{}; }
void UIContext::SetModalWindow(const char* label) {
    auto& p=*impl_;UIId id=label?GetId(label):0;if(p.modalWindow==id)return;
    if(!p.modalWindow&&id){p.modalRestoreFocus=p.focus;p.modalRestoreWindow=p.focusedWindow;}
    if(!id){p.focus=p.modalRestoreFocus;p.focusedWindow=p.modalRestoreWindow;}
    else {p.focus=0;p.focusedWindow=id;if(auto* w=p.FindWindow(id))w->rank=++p.windowRank;}
    p.modalWindow=id;p.draggingWindow=0;p.active=0;
    if(!p.popups.empty())p.CloseFrom(0);
}
void UIContext::RaiseWindow(const char* label) {
    auto& p=*impl_; auto id=GetId(label);
    if(auto* w=p.FindWindow(id)) { w->rank=++p.windowRank; p.focusedWindow=id; }
}
void UIContext::CancelWindowInteraction(const char* label) {
    auto& p=*impl_; if(p.draggingWindow==GetId(label)) { p.draggingWindow=0; p.resizeEdges=0; p.active=0; }
}
void UIContext::SetNextItemRect(const Rect2D& r) { if(Finite(r)&&r.width>=0&&r.height>=0) { impl_->nextItemRect=r; impl_->nextItemRectSet=true; } }
void UIContext::ReportItemRect(const Rect2D& r){SetNextItemRect(r);impl_->Allocate(0,0);impl_->lastId=0;}
bool UIContext::MenuRadioItem(const char* label,const char* shortcut,bool selected) {
    const bool clicked=MenuItem(label,shortcut,false);
    if(selected) { const auto r=LastItemRect(); impl_->draw.AddCircle(Vec2(r.x+r.width-12,r.y+r.height*.5f),3.f,impl_->theme->bodyText,UIDrawLayer::ContentFront); }
    return clicked;
}

UIContextImpl::Window* UIContextImpl::FindWindow(UIId id)
{
    auto it = owner.states_.find(id);
    if (it == owner.states_.end())
        return nullptr;
    return std::any_cast<Window>(&it->second.value);
}

const UIContextImpl::Window* UIContextImpl::FindWindow(UIId id) const
{
    auto it = owner.states_.find(id);
    if (it == owner.states_.end())
        return nullptr;
    return std::any_cast<Window>(&it->second.value);
}

bool UIContextImpl::PointerAllowed() const
{
    if (!popupScopes.empty())
        return true;
    if (draggingWindow)
        return false;
    return pointerWindow == currentWindow;
}

void UIContextImpl::DirtyLayout()
{
    layoutDirty = true;
    layoutIdle = 0.f;
}

void UIContextImpl::LoadLayout()
{
    if (layoutLoaded)
        return;
    layoutLoaded = true;
    std::ifstream stream(layoutPath);
    if (!stream)
        return;
    try
    {
        const auto data = nlohmann::json::parse(stream);
        if (!data.is_object() || !data.contains("windows") || !data["windows"].is_object())
            return;
        for (auto it = data["windows"].begin(); it != data["windows"].end(); ++it)
        {
            try
            {
                size_t consumed = 0;
                const UIId id = std::stoull(it.key(), &consumed);
                if (!id || consumed != it.key().size())
                    continue;
                const auto& entry = it.value();
                if (!entry.is_object())
                    continue;
                const char* fields[] = { "x", "y", "width", "height" };
                bool valid = true;
                for (const char* field : fields)
                    valid = valid && entry.contains(field) && entry[field].is_number();
                if (!valid || !entry.contains("collapsed") || !entry["collapsed"].is_boolean())
                    continue;
                Rect2D rect(entry["x"].get<float>(), entry["y"].get<float>(),
                    entry["width"].get<float>(), entry["height"].get<float>());
                if (!Finite(rect) || rect.width <= 0.f || rect.height <= 0.f)
                    continue;
                savedWindows[id] = { rect, entry["collapsed"].get<bool>() };
            }
            catch (const std::exception&) { /* A bad entry does not discard valid siblings. */ }
        }
    }
    catch (const std::exception&) { /* Missing or corrupt layout uses caller defaults. */ }
}

void UIContextImpl::PrepareWindows()
{
    currentWindow = 0;
    pointerWindow = 0;
    uint32_t highest = 0;
    const float x = static_cast<float>(input->mouse.pos.x);
    const float y = static_cast<float>(input->mouse.pos.y);
    for (UIId id : windows)
    {
        auto* window = FindWindow(id);
        if (!window)
            continue;
        window->inputReady = window->submitted + 1 == owner.frame_;
        if (!window->inputReady)
            continue;
        if(modalWindow && id!=modalWindow)continue;
        if (window->flags & UIWindow_NoInput)
            continue;
        if ((Contains(VisibleRect(*window, *theme), x, y) || Edges(*window, x, y)) && Rank(*window) >= highest)
        {
            pointerWindow = id;
            highest = Rank(*window);
        }
    }
    // The main menu bar lies over the windows.
    if (MenuTop() > 0.f && Contains(mainMenuRect, x, y))
        pointerWindow = 0;
    auto* capture = FindWindow(draggingWindow);
    if (capture && (!capture->inputReady || consumed || !popups.empty() || (modalWindow && draggingWindow!=modalWindow)))
    {
        draggingWindow = 0;
        capture = nullptr;
    }
    if (capture)
    {
        pointerWindow = draggingWindow;
        const auto before = capture->rect;
        const float dx = x - dragMouse.x;
        const float dy = y - dragMouse.y;
        const auto minimum = Minimum(*capture, *theme, canvasSize);
        capture->rect = dragRect;
        auto& r = capture->rect;
        if (!resizeEdges)
        {
            r.x += dx;
            r.y += dy;
        }
        else
        {
            if (resizeEdges & 1)
            {
                r.width = std::max(minimum.x, dragRect.width - dx);
                r.x = dragRect.x + dragRect.width - r.width;
            }
            if (resizeEdges & 2)
                r.width = std::max(minimum.x, dragRect.width + dx);
            if (resizeEdges & 4)
            {
                r.height = std::max(minimum.y, dragRect.height - dy);
                r.y = dragRect.y + dragRect.height - r.height;
            }
            if (resizeEdges & 8)
                r.height = std::max(minimum.y, dragRect.height + dy);
        }
        Clamp(*capture, *theme, canvasSize, MenuTop());
        if (Different(before, r))
            capture->wanted = r;
        if (Different(before, r) && !(capture->flags & UIWindow_NoSavedLayout))
            DirtyLayout();
        if (input->mouse.leftReleased || !input->mouse.leftDown)
            draggingWindow = 0;
    }
    auto* window = FindWindow(pointerWindow);
    if (!window || consumed || !popups.empty())
        return;
    const int edges = draggingWindow ? resizeEdges : Edges(*window, x, y);
    const float title = TitleHeight(*window, *theme);
    const bool overTitle = title > 0.f && Contains(Rect2D(window->rect.x, window->rect.y, window->rect.width, title), x, y) && !((window->flags&UIWindow_CloseButton)&&x>=window->rect.x+window->rect.width-32);
    if (edges)
    {
        const bool horizontal = (edges & 3) != 0;
        if (horizontal && (edges & 12))
            UIPlatform_Get()->SetMouseCursor(edges == (1 | 4) || edges == (2 | 8) ? UIMouseCursor::ResizeNWSE : UIMouseCursor::ResizeNESW);
        else
            UIPlatform_Get()->SetMouseCursor(horizontal ? UIMouseCursor::ResizeH : UIMouseCursor::ResizeV);
    }
    else if (draggingWindow || (overTitle && (window->flags & UIWindow_Movable)))
        UIPlatform_Get()->SetMouseCursor(UIMouseCursor::Move);
    if (!input->mouse.leftPressed)
        return;
    window->rank = ++windowRank;
    if (focusedWindow != pointerWindow)
        focus = 0;
    focusedWindow = pointerWindow;
    if (!edges && overTitle && (window->flags & UIWindow_Collapsible) && x < window->rect.x + title)
    {
        window->collapsed = !window->collapsed;
        active = 0;
        if (!(window->flags & UIWindow_NoSavedLayout))
            DirtyLayout();
        return;
    }
    if (edges || (overTitle && (window->flags & UIWindow_Movable)))
    {
        draggingWindow = pointerWindow;
        resizeEdges = edges;
        dragMouse = Vec2(x, y);
        dragRect = window->rect;
        active = 0;
    }
}

void UIContext::SetNextWindowRect(const Rect2D& rect)
{
    impl_->nextWindowRect = rect;
    impl_->nextWindowRectSet = true;
}

void UIContext::SetNextWindowOpacity(float opacity)
{
    impl_->nextWindowOpacity = std::isfinite(opacity) ? std::clamp(opacity, 0.f, 1.f) : 1.f;
}

void UIContext::SetNextWindowMinSize(Vec2 size)
{
    impl_->nextWindowMin = size;
    impl_->nextWindowMinSet = true;
}

Rect2D UIContext::WindowRect(const char* id) const
{
    const auto* window = impl_->FindWindow(GetId(id));
    return window ? window->rect : Rect2D();
}

bool UIContext::IsWindowCollapsed(const char* id) const
{
    const auto* window = impl_->FindWindow(GetId(id));
    return window && window->collapsed;
}

void UIContext::SetLayoutPath(const std::string& path)
{
    auto& c = *impl_;
    if (c.layoutPath == path)
        return;
    FlushLayout();
    c.layoutPath = path;
    c.layoutLoaded = false;
    c.savedWindows.clear();
}

bool UIContext::FlushLayout()
{
    auto& c = *impl_;
    if (!c.layoutDirty)
        return true;
    // Conditional tools may not open during this run. Keep their valid loaded
    // layouts, then overlay submitted state and explicit NoSaved exclusions.
    auto saved = c.savedWindows;
    for (UIId id : c.windows)
    {
        const auto* window = c.FindWindow(id);
        if (!window || !window->initialized)
            continue;
        if (window->flags & UIWindow_NoSavedLayout)
        {
            saved.erase(id);
            continue;
        }
        saved[id] = { window->rect, window->collapsed };
    }
    nlohmann::json data;
    data["windows"] = nlohmann::json::object();
    for (const auto& entry : saved)
    {
        const auto& r = entry.second.rect;
        data["windows"][std::to_string(entry.first)] = {
            {"x", r.x}, {"y", r.y}, {"width", r.width},
            {"height", r.height}, {"collapsed", entry.second.collapsed}
        };
    }
    if (!AtomicFile::Write(c.layoutPath, data.dump(2) + "\n", c.layoutError))
        return false;
    c.savedWindows = std::move(saved);
    c.layoutDirty = false;
    c.layoutIdle = 0.f;
    return true;
}

bool UIContextImpl::BeginStatefulWindow(const char* label, const Rect2D& rect, unsigned flags)
{
    LoadLayout();
    const UIId id = owner.GetId(label);
    auto& window = owner.GetState<Window>(id);
    owner.states_[id].persistent = true;
    const auto before = window.rect;
    const bool wasCollapsed = window.collapsed;
    if (!window.initialized)
    {
        windows.push_back(id);
        window.rect = Finite(rect) ? rect : Rect2D(0, 0, 300, 250);
        window.rank = ++windowRank;
        auto saved = savedWindows.find(id);
        if (!(flags & UIWindow_NoSavedLayout) && saved != savedWindows.end())
        {
            window.rect = saved->second.rect;
            window.collapsed = saved->second.collapsed;
        }
        window.wanted = window.rect;
        window.initialized = true;
    }
    else if ((window.fittedTo.x != canvasSize.x || window.fittedTo.y != canvasSize.y) && draggingWindow != id)
    {
        window.rect = window.wanted;
    }
    window.flags = flags;
    if ((flags & UIWindow_NoSavedLayout) && savedWindows.erase(id) > 0)
        DirtyLayout();
    const float toggleWidth = flags & UIWindow_Collapsible ? theme->panel.titleHeight : 12.f;
    window.titleWidth = flags & UIWindow_NoTitleBar ? 0.f : Measure(UIContext::VisibleLabel(label)).x + toggleWidth + 12.f;
    if(flags&UIWindow_CloseButton)window.titleWidth+=32.f;
    if ((flags & UIWindow_NoTitleBar) || !(flags & UIWindow_Collapsible))
        window.collapsed = false;
    if (nextWindowRectSet && Finite(nextWindowRect))
        window.rect = window.wanted = nextWindowRect;
    if (nextWindowMinSet && std::isfinite(nextWindowMin.x) && std::isfinite(nextWindowMin.y))
        window.minimum = nextWindowMin;
    nextWindowRectSet = false;
    nextWindowMinSet = false;
    Clamp(window, *theme, canvasSize, MenuTop());
    window.fittedTo = canvasSize;
    if ((Different(before, window.rect) || wasCollapsed != window.collapsed) && !(flags & UIWindow_NoSavedLayout))
        DirtyLayout();
    if (window.submitted + 1 != owner.frame_)
        window.defaultFocusGiven = false;   // it has just appeared
    window.submitted = owner.frame_;
    owner.PushId(label);
    bool* const open = windowOpen;
    windowOpen = nullptr;
    draw.PushStack(UIDrawLayer::Content, Rank(window));
    const float opacity = nextWindowOpacity;
    nextWindowOpacity = 1.f;
    if(id==modalWindow)draw.AddRect(Rect2D(0,0,canvasSize.x,canvasSize.y),theme->overlay.modalDimColor,UIDrawLayer::Background);
    const auto visible = VisibleRect(window, *theme);
    const size_t inspectStart = draw.Size();
    const bool focusedLook = id == focusedWindow;
    if (!(flags & UIWindow_NoBackground) && (opacity < 1.f || !UIWindowArt_DrawBody(draw, visible, focusedLook)))
    {
        Vec4 fill = UITheme_FloatingFill(*theme), border = theme->panel.colors.normalBorder;
        fill.w *= opacity;
        border.w *= opacity;
        draw.AddRect(visible, fill, UIDrawLayer::PanelBack);
        draw.AddBorder(visible, border, theme->panel.borderThickness, UIDrawLayer::PanelChrome);
    }
    const float title = TitleHeight(window, *theme);
    if (title > 0.f)
    {
        UIWindowArt_DrawTitle(draw, Rect2D(visible.x, visible.y, visible.width, title), focusedLook);
        if (flags & UIWindow_Collapsible)
            Text(Rect2D(visible.x + 8, visible.y + 4, title - 8, title), window.collapsed ? ">" : "v");
        const float inset = flags & UIWindow_Collapsible ? title : 12.f;
        Text(Rect2D(visible.x + inset, visible.y + 8, std::max(0.f,visible.width - inset - 12 - (flags&UIWindow_CloseButton?32.f:0.f)), title), UIContext::VisibleLabel(label));
    }
    Layout layout;
    const auto padding = UIWindowArt_Padding(*theme);
    layout.bounds = Rect2D(window.rect.x + padding.left, window.rect.y + title + padding.top,
        std::max(0.f, window.rect.width - padding.left - padding.right),
        std::max(0.f, window.rect.height - title - padding.top - padding.bottom));
    layout.x = layout.bounds.x;
    layout.y = layout.bounds.y;
    layout.rowBottom = layout.bounds.y;
    layout.contentTop = layout.bounds.y;
    layout.window = id;
    layout.previousWindow = currentWindow;
    layout.previousScope = scope;
    layout.id = owner.GetId("scope");
    currentWindow = id;
    scope = layout.id;
    InspectChrome(label, id, visible, inspectStart, id, scope);
    layouts.push_back(layout);
    if (open && title > 0.f)
    {
        const float size = std::min(22.f, title);
        const Rect2D box(visible.x + visible.width - size - 6.f, visible.y + (title - size) * .5f + 2.f, size, size);
        const UIId closeId = owner.GetId("##close");
        const bool pressedBefore = active == closeId;
        GripInteract(closeId, box);
        if (pressedBefore && input->mouse.leftReleased && Hover(box))
            *open = false;
        const bool lit = hot == closeId || active == closeId;
        if (lit)
            draw.AddRect(box, theme->button.colors.hoveredFill, UIDrawLayer::ContentBack, 0, theme->button.cornerRadii.topLeft);
        const Vec4 color = lit ? theme->button.colors.hoveredText : theme->bodyText;
        const float in = size * .3f;
        draw.AddLine(Vec2(box.x + in, box.y + in), Vec2(box.x + size - in, box.y + size - in), color, 1.5f);
        draw.AddLine(Vec2(box.x + size - in, box.y + in), Vec2(box.x + in, box.y + size - in), color, 1.5f);
    }
    if (window.collapsed)
        return false;
    layouts.back().windowBody = true;
    // Share the child-scroll implementation, including clip/input stacks and
    // scrollbar capture. Auto-size measures natural widths before stretching.
    owner.BeginChild("##window-body", Vec2(layout.bounds.width, layout.bounds.height));
    return true;
}

void UIContextImpl::EndStatefulWindow()
{
    auto* window = FindWindow(currentWindow);
    if (!window)
        return;
    if (layouts.back().child)
    {
        const auto body = layouts.back();
        if (window->flags & UIWindow_AutoSize)
        {
            const auto padding = UIWindowArt_Padding(*theme);
            const float gutter = theme->scrollbar.width + 4.f;
            const auto before = window->rect;
            window->rect.width = std::max(0.f, body.naturalRight - body.bounds.x) + padding.left + padding.right + gutter;
            window->rect.height = std::max(0.f, body.rowBottom - body.contentTop) + TitleHeight(*window, *theme) + padding.top + padding.bottom;
            window->wanted.width = window->rect.width;
            window->wanted.height = window->rect.height;
            Clamp(*window, *theme, canvasSize, MenuTop());
            if (Different(before, window->rect) && !(window->flags & UIWindow_NoSavedLayout))
                DirtyLayout();
        }
        owner.EndChild();
    }
    const auto layout = layouts.back();
    scope = layout.previousScope;
    currentWindow = layout.previousWindow;
    layouts.pop_back();
    draw.PopStack();
    owner.PopId();
}
