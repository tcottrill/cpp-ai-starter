// SPDX-License-Identifier: MIT
// ui_draw_order.cpp -- see ui_draw_order.h.

#include "ui_draw_order.h"
#include "sys_log.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <unordered_set>

namespace
{
    bool IsClip(const UIDrawCommand& cmd)
    {
        return cmd.type == UIDrawCommandType::ClipPush || cmd.type == UIDrawCommandType::ClipPop;
    }

    // Matches UIRendererGL/VK::PushClipRect.
    UIClipRect Intersect(const UIClipRect& a, const UIClipRect& b)
    {
        const int x0 = (a.x > b.x) ? a.x : b.x;
        const int y0 = (a.y > b.y) ? a.y : b.y;
        const int x1 = ((a.x + a.w) < (b.x + b.w)) ? (a.x + a.w) : (b.x + b.w);
        const int y1 = ((a.y + a.h) < (b.y + b.h)) ? (a.y + a.h) : (b.y + b.h);
        UIClipRect r(x0, y0, x1 - x0, y1 - y0);
        if (r.w < 0) r.w = 0;
        if (r.h < 0) r.h = 0;
        return r;
    }
}

UIDrawLayer UIDrawCommand_Layer(const UIDrawCommand& cmd)
{
    switch (cmd.type)
    {
    case UIDrawCommandType::Rect:         return cmd.rect.layer;
    case UIDrawCommandType::Border:       return cmd.border.layer;
    case UIDrawCommandType::Line:         return cmd.line.layer;
    case UIDrawCommandType::Text:         return cmd.text.layer;
    case UIDrawCommandType::Circle:       return cmd.circle.layer;
    case UIDrawCommandType::CircleBorder: return cmd.circleBorder.layer;
    case UIDrawCommandType::SpriteRect:   return cmd.spriteRect.layer;
    case UIDrawCommandType::ClipPush:     return cmd.clipPush.layer;
    case UIDrawCommandType::ClipPop:      return cmd.clipPop.layer;
    default:                              return UIDrawLayer::Content;
    }
}

int UIDrawCommand_ZOrder(const UIDrawCommand& cmd)
{
    switch (cmd.type)
    {
    case UIDrawCommandType::Rect:         return cmd.rect.zOrder;
    case UIDrawCommandType::Border:       return cmd.border.zOrder;
    case UIDrawCommandType::Line:         return cmd.line.zOrder;
    case UIDrawCommandType::Text:         return cmd.text.zOrder;
    case UIDrawCommandType::Circle:       return cmd.circle.zOrder;
    case UIDrawCommandType::CircleBorder: return cmd.circleBorder.zOrder;
    case UIDrawCommandType::SpriteRect:   return cmd.spriteRect.zOrder;
    case UIDrawCommandType::ClipPush:     return cmd.clipPush.zOrder;
    case UIDrawCommandType::ClipPop:      return cmd.clipPop.zOrder;
    default:                              return 0;
    }
}

bool UIDrawCommand_Bounds(const UIDrawCommand& cmd, Rect2D& out)
{
    switch (cmd.type)
    {
    case UIDrawCommandType::Rect:       out = cmd.rect.rect;       return true;
    case UIDrawCommandType::Border:     out = cmd.border.rect;     return true;
    case UIDrawCommandType::Text:       out = cmd.text.rect;       return true;
    case UIDrawCommandType::SpriteRect: out = cmd.spriteRect.rect; return true;
    case UIDrawCommandType::Line:
    {
        const float h  = cmd.line.style.thickness * 0.5f;
        const float x0 = std::min(cmd.line.p0.x, cmd.line.p1.x) - h;
        const float y0 = std::min(cmd.line.p0.y, cmd.line.p1.y) - h;
        const float x1 = std::max(cmd.line.p0.x, cmd.line.p1.x) + h;
        const float y1 = std::max(cmd.line.p0.y, cmd.line.p1.y) + h;
        out = Rect2D(x0, y0, x1 - x0, y1 - y0);
        return true;
    }
    case UIDrawCommandType::Circle:
    {
        const float r = cmd.circle.radius;
        out = Rect2D(cmd.circle.center.x - r, cmd.circle.center.y - r, 2.0f * r, 2.0f * r);
        return true;
    }
    case UIDrawCommandType::CircleBorder:
    {
        const float r = cmd.circleBorder.radius;
        out = Rect2D(cmd.circleBorder.center.x - r, cmd.circleBorder.center.y - r, 2.0f * r, 2.0f * r);
        return true;
    }
    default:
        return false;
    }
}

const char* UIDrawCommandType_Name(UIDrawCommandType type)
{
    switch (type)
    {
    case UIDrawCommandType::Rect:         return "Rect";
    case UIDrawCommandType::Border:       return "Border";
    case UIDrawCommandType::Line:         return "Line";
    case UIDrawCommandType::Text:         return "Text";
    case UIDrawCommandType::Circle:       return "Circle";
    case UIDrawCommandType::CircleBorder: return "CircleBorder";
    case UIDrawCommandType::ClipPush:     return "ClipPush";
    case UIDrawCommandType::ClipPop:      return "ClipPop";
    case UIDrawCommandType::SpriteRect:   return "SpriteRect";
    default:                              return "None";
    }
}

const char* UIDrawLayer_Name(UIDrawLayer layer)
{
    switch (layer)
    {
    case UIDrawLayer::Background:   return "Background";
    case UIDrawLayer::PanelBack:    return "PanelBack";
    case UIDrawLayer::PanelChrome:  return "PanelChrome";
    case UIDrawLayer::ContentBack:  return "ContentBack";
    case UIDrawLayer::Content:      return "Content";
    case UIDrawLayer::ContentFront: return "ContentFront";
    case UIDrawLayer::Overlay:      return "Overlay";
    case UIDrawLayer::Tooltip:      return "Tooltip";
    case UIDrawLayer::Debug:        return "Debug";
    default:                        return "?";
    }
}

std::string UIDrawScope_Describe(UIDrawLayer level, uint32_t seq)
{
    char buf[64];
    if (seq == 0)
        std::snprintf(buf, sizeof(buf), "%s base", UIDrawLayer_Name(level));
    else if (seq >= kUIDrawWindowRankBase)
        std::snprintf(buf, sizeof(buf), "%s window rank %u", UIDrawLayer_Name(level),
            (unsigned)(seq - kUIDrawWindowRankBase));
    else
        std::snprintf(buf, sizeof(buf), "%s #%u", UIDrawLayer_Name(level), (unsigned)seq);
    return buf;
}

void UIDrawOrder::Build(const UIDrawList& list)
{
    const std::vector<UIDrawCommand>& cmds = list.Commands();
    const size_t n = cmds.size();

    seq_.clear();
    clips_.clear();
    clipRects_.clear();
    entries_.clear();
    clipStack_.clear();
    clipOf_.assign(n, -1);
    position_.assign(n, 0);
    reordered_ = false;
    pop_.type = UIDrawCommandType::ClipPop;

    // Resolve clips in emission order and collect drawables.
    for (size_t i = 0; i < n; ++i)
    {
        const UIDrawCommand& cmd = cmds[i];
        if (cmd.type == UIDrawCommandType::ClipPush)
        {
            const UIClipRect r = clipStack_.empty()
                ? cmd.clipPush.clipRect
                : Intersect(cmd.clipPush.clipRect, clipRects_[(size_t)clipStack_.back()]);
            clipRects_.push_back(r);
            clipStack_.push_back((int32_t)clipRects_.size() - 1);
            continue;
        }
        if (cmd.type == UIDrawCommandType::ClipPop)
        {
            if (!clipStack_.empty()) clipStack_.pop_back();
            continue;
        }
        clipOf_[i] = clipStack_.empty() ? -1 : clipStack_.back();
        entries_.push_back(Entry{ (uint8_t)cmd.stackLevel, cmd.stackSeq,
            (uint8_t)UIDrawCommand_Layer(cmd), UIDrawCommand_ZOrder(cmd), (uint32_t)i });
    }

    auto less = [](const Entry& a, const Entry& b)
    {
        if (a.level  != b.level)  return a.level  < b.level;
        if (a.scope  != b.scope)  return a.scope  < b.scope;
        if (a.layer  != b.layer)  return a.layer  < b.layer;
        return a.zOrder < b.zOrder;
    };

    for (size_t k = 1; k < entries_.size() && !reordered_; ++k)
        reordered_ = less(entries_[k], entries_[k - 1]);

    if (!reordered_)
    {
        // Already in order: render exactly as emitted.
        seq_.resize(n);
        for (size_t i = 0; i < n; ++i)
        {
            seq_[i] = (int32_t)i;
            position_[i] = i;
        }
        return;
    }

    std::stable_sort(entries_.begin(), entries_.end(), less);

    clips_.resize(clipRects_.size());
    for (size_t c = 0; c < clipRects_.size(); ++c)
    {
        clips_[c].type = UIDrawCommandType::ClipPush;
        clips_[c].clipPush.clipRect = clipRects_[c];
    }

    int32_t open = -1;
    for (const Entry& e : entries_)
    {
        const int32_t clip = clipOf_[e.index];
        if (clip != open)
        {
            if (open >= 0) seq_.push_back(-1);
            if (clip >= 0) seq_.push_back(-(clip + 2));
            open = clip;
        }
        position_[e.index] = seq_.size();
        seq_.push_back((int32_t)e.index);
    }
    if (open >= 0) seq_.push_back(-1);
}

const UIDrawCommand& UIDrawOrder::At(const UIDrawList& list, size_t i) const
{
    const int32_t v = seq_[i];
    if (v >= 0)  return list.Commands()[(size_t)v];
    if (v == -1) return pop_;
    return clips_[(size_t)(-(v + 2))];
}

int32_t UIDrawOrder::ClipOf(size_t sourceIndex) const
{
    return clipOf_[sourceIndex];
}

void UIDrawOrder_FindOverlapInversions(const UIDrawList& list, const UIDrawOrder& order,
    std::vector<std::pair<size_t, size_t>>& out, size_t maxOut)
{
    out.clear();
    if (!order.Reordered()) return;

    const std::vector<UIDrawCommand>& cmds = list.Commands();
    const size_t n = cmds.size();

    // Painted area per drawable, clipped: one rect, or a border's four ring
    // strips (a frame around inset content does not touch that content).
    struct Area { UIClipRect part[4]; int count = 0; };
    std::vector<Area> areas(n);
    for (size_t i = 0; i < n; ++i)
    {
        Rect2D r;
        if (IsClip(cmds[i]) || !UIDrawCommand_Bounds(cmds[i], r)) continue;
        const UIClipRect b((int)std::floor(r.x), (int)std::floor(r.y),
            (int)std::ceil(r.x + r.width) - (int)std::floor(r.x),
            (int)std::ceil(r.y + r.height) - (int)std::floor(r.y));

        UIClipRect parts[4];
        int partCount = 0;
        if (cmds[i].type == UIDrawCommandType::Border)
        {
            const int t = (int)std::ceil(cmds[i].border.style.thickness);
            parts[partCount++] = UIClipRect(b.x, b.y, b.w, t);
            parts[partCount++] = UIClipRect(b.x, b.y + b.h - t, b.w, t);
            parts[partCount++] = UIClipRect(b.x, b.y, t, b.h);
            parts[partCount++] = UIClipRect(b.x + b.w - t, b.y, t, b.h);
        }
        else
        {
            parts[partCount++] = b;
        }

        const int32_t clip = order.ClipOf(i);
        for (int k = 0; k < partCount; ++k)
        {
            const UIClipRect p = (clip >= 0) ? Intersect(parts[k], order.ClipRect(clip)) : parts[k];
            if (p.w > 0 && p.h > 0) areas[i].part[areas[i].count++] = p;
        }
    }

    auto overlaps = [&](size_t a, size_t b)
    {
        for (int x = 0; x < areas[a].count; ++x)
            for (int y = 0; y < areas[b].count; ++y)
            {
                const UIClipRect o = Intersect(areas[a].part[x], areas[b].part[y]);
                if (o.w > 0 && o.h > 0) return true;
            }
        return false;
    };

    for (size_t i = 0; i < n && out.size() < maxOut; ++i)
    {
        if (areas[i].count == 0) continue;
        for (size_t j = i + 1; j < n && out.size() < maxOut; ++j)
        {
            if (areas[j].count == 0) continue;
            if (order.PositionOf(i) < order.PositionOf(j)) continue;   // still beneath
            if (overlaps(i, j)) out.emplace_back(i, j);
        }
    }
}

namespace
{
    bool s_auditEnabled = false;

    std::string Describe(const UIDrawCommand& cmd)
    {
        Rect2D r;
        UIDrawCommand_Bounds(cmd, r);
        char buf[160];
        std::snprintf(buf, sizeof(buf), "%s layer=%d z=%d scope=%d/%u rect=(%.0f,%.0f %.0fx%.0f)",
            UIDrawCommandType_Name(cmd.type), (int)UIDrawCommand_Layer(cmd), UIDrawCommand_ZOrder(cmd),
            (int)cmd.stackLevel, (unsigned)cmd.stackSeq, r.x, r.y, r.width, r.height);
        std::string s = buf;
        if (cmd.type == UIDrawCommandType::Text)
            s += " \"" + cmd.text.text.substr(0, 40) + "\"";
        return s;
    }
}

void UIDrawOrder_SetAuditEnabled(bool enabled)
{
    s_auditEnabled = enabled;
}

bool UIDrawOrder_AuditEnabled()
{
    return s_auditEnabled;
}

void UIDrawOrder_AuditFrame(const UIDrawList& list, const UIDrawOrder& order)
{
    if (!s_auditEnabled || !order.Reordered()) return;

    static std::unordered_set<std::string> seen;
    static std::vector<std::pair<size_t, size_t>> inversions;
    if (seen.size() >= 500) return;

    UIDrawOrder_FindOverlapInversions(list, order, inversions);
    const std::vector<UIDrawCommand>& cmds = list.Commands();
    for (const auto& p : inversions)
    {
        const std::string over  = Describe(cmds[p.first]);
        const std::string under = Describe(cmds[p.second]);
        if (!seen.insert(over + "|" + under).second) continue;
        LOG_INFO("[uiorder] now OVER: %s", over.c_str());
        LOG_INFO("[uiorder]    under: %s", under.c_str());
    }
}
