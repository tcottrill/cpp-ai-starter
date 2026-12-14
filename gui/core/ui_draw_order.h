// SPDX-License-Identifier: MIT
#pragma once
// ui_draw_order.h -- render order of a UIDrawList, shared by every backend.
//
// Draw commands render sorted by (stacking scope level, scope creation order,
// layer, zOrder), ties in emission order. Clip push/pop pairs are lexical in
// emission order, so each draw's effective clip (the intersection of every
// clip open when it was emitted, same math as the renderers' PushClipRect) is
// resolved BEFORE sorting and re-emitted around the sorted stream as single
// ClipPush/ClipPop pairs. A list that is already in order renders exactly as
// emitted, original clip commands included.
//
// Backends build one per Render and walk it like the command vector:
//   order.Build(list);
//   for (size_t i = 0; i < order.Size(); ++i) { const UIDrawCommand& c = order.At(list, i); ... }

#include "ui_draw.h"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

class UIDrawOrder
{
public:
    void Build(const UIDrawList& list);

    size_t Size() const { return seq_.size(); }
    const UIDrawCommand& At(const UIDrawList& list, size_t i) const;

    // True when sorting changed the emission order.
    bool Reordered() const { return reordered_; }

    // Diagnostics (used by UIDrawOrder_FindOverlapInversions and tests).
    int32_t ClipOf(size_t sourceIndex) const;               // -1 = unclipped
    const UIClipRect& ClipRect(int32_t clipId) const { return clipRects_[(size_t)clipId]; }
    size_t PositionOf(size_t sourceIndex) const { return position_[sourceIndex]; }

private:
    struct Entry
    {
        uint8_t  level;
        uint32_t scope;
        uint8_t  layer;
        int      zOrder;
        uint32_t index;
    };

    std::vector<int32_t>       seq_;        // >= 0 source index, -1 pop, <= -2 clips_[-(v + 2)]
    std::vector<UIDrawCommand> clips_;      // synthesized ClipPush per resolved clip
    UIDrawCommand              pop_;
    std::vector<UIClipRect>    clipRects_;
    std::vector<int32_t>       clipOf_;     // per source index
    std::vector<size_t>        position_;   // per source index: slot in seq_
    std::vector<Entry>         entries_;
    std::vector<int32_t>       clipStack_;
    bool                       reordered_ = false;
};

// Layer / zOrder of a command, whatever its type.
UIDrawLayer UIDrawCommand_Layer(const UIDrawCommand& cmd);
int         UIDrawCommand_ZOrder(const UIDrawCommand& cmd);

// Screen-space bounds of a drawable command; false for clip commands.
bool UIDrawCommand_Bounds(const UIDrawCommand& cmd, Rect2D& out);

const char* UIDrawCommandType_Name(UIDrawCommandType type);
const char* UIDrawLayer_Name(UIDrawLayer layer);

// Persistent UIContext windows stack by focus rank: their scope sequence is
// kUIDrawWindowRankBase + rank (higher = nearer the front).
constexpr uint32_t kUIDrawWindowRankBase = 0x80000000u;

// Human-readable stacking scope, e.g. "Content base", "Content window rank 5",
// "Overlay #12" (popups, by open order).
std::string UIDrawScope_Describe(UIDrawLayer level, uint32_t seq);

// Pairs (earlier, later) in emission order whose visible stacking the sort
// flipped: `earlier` now paints over `later` where their clipped bounds
// overlap. Empty means the sorted frame looks exactly like emission order.
// O(n^2) -- diagnostics and tests only.
void UIDrawOrder_FindOverlapInversions(const UIDrawList& list, const UIDrawOrder& order,
    std::vector<std::pair<size_t, size_t>>& out, size_t maxOut = 64);

// Opt-in audit (the host sets it, for example from a command-line switch). Backends call
// UIDrawOrder_AuditFrame after Build; each newly seen inversion is logged once
// as "[uiorder] ..." so screens that relied on emission order show up.
void UIDrawOrder_SetAuditEnabled(bool enabled);
bool UIDrawOrder_AuditEnabled();
void UIDrawOrder_AuditFrame(const UIDrawList& list, const UIDrawOrder& order);
