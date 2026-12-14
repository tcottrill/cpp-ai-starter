// SPDX-License-Identifier: MIT
#pragma once
#include "ui_draw.h"
#include <cstdint>

class UIContext;
struct UIInputState;
struct UIInspectionStats
{
    uint64_t previousDrawCalls = 0;
    size_t commandCount = 0, popupCount = 0, stateCount = 0;
};
struct UIInspectionItem
{
    uint64_t id = 0, window = 0, navScope = 0;
    std::string label, stateType, text;
    Rect2D rect, clip;
    bool clipped = false, hot = false, active = false, focused = false;
    size_t first = 0, end = 0, commandIndex = 0;
    UIDrawCommandType commandType = UIDrawCommandType::None;
    UIDrawLayer layer = UIDrawLayer::Background, stackLevel = UIDrawLayer::Background;
    uint32_t stackScope = 0;
    int zOrder = 0;
    uint64_t tag = 0;
    uintptr_t source = 0; // Identity only, never dereferenced or retained in Selected().
};

// Owns values only. Capture precedes overlay submission and never touches input.
class UIInspector
{
public:
    static UIInspector& Get();
    void SetEnabled(bool enabled);
    bool Enabled() const { return enabled_; }
    void SetFrozen(bool frozen) { frozen_ = frozen; }
    bool Frozen() const { return frozen_; }
    void SetDeferredCapture(bool deferred) { deferred_ = deferred; }
    bool DeferredCapture() const { return deferred_; }
    void SetContextStats(size_t popups, size_t states) { popups_ += popups; states_ += states; }
    const UIInspectionItem& Selected() const { return selected_; }
    const UIInspectionStats& Stats() const { return stats_; }
    const std::vector<UIInspectionItem>& Items() const { return items_; }
    void BeginFrame();
    void Record(UIInspectionItem item, UIDrawList* source = nullptr);
    void DiscardFrom(size_t index, const UIDrawList* source = nullptr);
    void CaptureAndEmit(UIDrawList& draw, const UIInputState& input, size_t popups = 0, size_t states = 0);
private:
    bool enabled_ = false, frozen_ = false, deferred_ = false;
    size_t popups_ = 0, states_ = 0;
    uint64_t nextTag_ = 0;
    std::vector<UIInspectionItem> items_;
    UIInspectionItem selected_;
    UIInspectionStats stats_;
};
