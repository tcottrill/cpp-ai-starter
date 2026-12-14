// SPDX-License-Identifier: MIT
#include "ui_inspector.h"
#include "ui_draw_order.h"
#include "ui_input.h"
#include "ui_draw_gpu_stats.h"
#include <algorithm>
#include <cstdio>

namespace
{
bool Contains(const Rect2D& r, float x, float y)
{
    return x >= r.x && y >= r.y && x < r.x + r.width && y < r.y + r.height;
}
}
UIInspector& UIInspector::Get()
{
    static UIInspector inspector;
    return inspector;
}
void UIInspector::SetEnabled(bool enabled)
{
    enabled_ = enabled;
    if (!enabled)
    {
        frozen_ = false;
        items_.clear();
        selected_ = {};
    }
}
void UIInspector::BeginFrame()
{
    if (enabled_ && !frozen_)
    {
        items_.clear();
        popups_ = states_ = 0;
    }
}
void UIInspector::Record(UIInspectionItem item, UIDrawList* source)
{
    if (!enabled_ || frozen_)
        return;
    if (source)
    {
        item.tag = ++nextTag_;
        item.source = reinterpret_cast<uintptr_t>(source);
        source->MarkInspection(item.first, item.end, item.tag);
    }
    items_.push_back(std::move(item));
}
void UIInspector::DiscardFrom(size_t index, const UIDrawList* source)
{
    if (!enabled_ || frozen_)
        return;
    const uintptr_t identity = reinterpret_cast<uintptr_t>(source);
    items_.erase(std::remove_if(items_.begin(), items_.end(),
        [index, identity](const UIInspectionItem& item) { return item.source == identity && item.first >= index; }), items_.end());
    for (auto& item : items_)
        if (item.source == identity)
            item.end = std::min(item.end, index);
}
void UIInspector::CaptureAndEmit(UIDrawList& draw, const UIInputState& input, size_t popups, size_t states)
{
    if (!enabled_)
        return;
    if (deferred_)
    {
        popups = popups_;
        states = states_;
    }
    const size_t commands = draw.Size();
    if (!frozen_)
    {
        stats_ = { UIDrawGPUStats::LastRender(), commands, popups, states };
        UIDrawOrder order;
        order.Build(draw);
        size_t best = 0;
        bool found = false;
        selected_ = {};
        for (size_t index = 0; index < commands; ++index)
        {
            const auto& command = draw.Commands()[index];
            Rect2D bounds;
            if (!UIDrawCommand_Bounds(command, bounds))
                continue;
            const float x = (float)input.mouse.pos.x, y = (float)input.mouse.pos.y;
            if (!Contains(bounds, x, y))
                continue;
            const int clipId = order.ClipOf(index);
            Rect2D clip;
            if (clipId >= 0)
            {
                const auto& c = order.ClipRect(clipId);
                clip = Rect2D((float)c.x, (float)c.y, (float)c.w, (float)c.h);
                if (!Contains(clip, x, y))
                    continue;
            }
            const size_t position = order.PositionOf(index);
            if (found && position < best)
                continue;
            found = true;
            best = position;
            selected_ = {};
            // Nested scopes can overlap; the narrowest recorded span owns a draw.
            size_t span = commands + 1;
            for (const auto& item : items_)
            {
                const uint64_t tag = draw.InspectionTagAt(index);
                const bool owns = tag ? item.tag == tag :
                    !item.source && item.first <= index && index < item.end;
                if (owns && item.end - item.first < span)
                {
                    selected_ = item;
                    span = item.end - item.first;
                }
            }
            if (!selected_.id)
                selected_.rect = bounds;
            selected_.source = 0;
            selected_.clipped = clipId >= 0;
            selected_.clip = clip;
            selected_.commandIndex = index;
            selected_.commandType = command.type;
            selected_.layer = UIDrawCommand_Layer(command);
            selected_.zOrder = UIDrawCommand_ZOrder(command);
            selected_.stackLevel = command.stackLevel;
            selected_.stackScope = command.stackSeq;
            if (command.type == UIDrawCommandType::Text)
                selected_.text = command.text.text;
        }
    }
    draw.PushStack(UIDrawLayer::Debug);
    if (selected_.commandType != UIDrawCommandType::None)
    {
        if (selected_.clipped)
            draw.PushClip(selected_.clip);
        draw.AddBorder(selected_.rect, Vec4(1, 1, 0, 1), 2.f, UIDrawLayer::Debug);
        if (selected_.clipped)
            draw.PopClip();
    }
    draw.AddRect(Rect2D(1120, 24, 780, 400), Vec4(.01f, .015f, .025f, .96f), UIDrawLayer::Debug);
    // Scope as a level name plus base / window rank / popup order, rather than
    // the raw sequence number (window ranks start at 2^31).
    const std::string scope = UIDrawScope_Describe(selected_.stackLevel, selected_.stackScope);
    char text[2048];
    std::snprintf(text, sizeof(text),
        "UI Inspector%s  [F8 toggle / F7 freeze]\n%s  ID %016llx\nrect %.0f %.0f %.0f %.0f  clip %s %.0f %.0f %.0f %.0f\nwindow %016llx  nav %016llx\n%s hot=%d active=%d focused=%d\n%s layer %s z=%d  scope %s  %s\nprevious draws=%llu commands=%zu popups=%zu states=%zu",
        frozen_ ? " [frozen]" : "", selected_.label.c_str(), (unsigned long long)selected_.id,
        selected_.rect.x, selected_.rect.y, selected_.rect.width, selected_.rect.height,
        selected_.clipped ? "yes" : "no", selected_.clip.x, selected_.clip.y, selected_.clip.width, selected_.clip.height,
        (unsigned long long)selected_.window, (unsigned long long)selected_.navScope,
        selected_.stateType.c_str(), selected_.hot, selected_.active, selected_.focused,
        UIDrawCommandType_Name(selected_.commandType), UIDrawLayer_Name(selected_.layer), selected_.zOrder,
        scope.c_str(), selected_.text.c_str(),
        (unsigned long long)stats_.previousDrawCalls, stats_.commandCount, stats_.popupCount, stats_.stateCount);
    UITextStyle style;
    style.role = UITextRole::Body;
    style.color = Vec4(1, 1, 1, 1);
    style.flags = UI_TEXT_WRAP | UI_TEXT_CLIP;
    draw.AddText(Rect2D(1132, 36, 756, 376), text, style, UIDrawLayer::Debug);
    draw.PopStack();
}
