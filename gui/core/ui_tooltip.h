// SPDX-License-Identifier: MIT
#pragma once

#ifndef UI_TOOLTIP_H
#define UI_TOOLTIP_H

#include <string>
#include <memory>

#include "rect2d.h"

// Forward declarations to keep this header light.
class UIDrawList;
struct UIInputState;
struct UITheme;
namespace winfont { struct Font; }
using FontHandle = winfont::Font*;

// -----------------------------------------------------------------------------
// ui_tooltip.h
//
// Lightweight hint tooltips. Not modal, not interactive, not focus-stealing.
// The usage pattern per frame is:
//
//   1. Near the top of the frame, after ui.BeginFrame():
//        UITooltip_BeginFrame();
//
//   2. Any widget (or any code) that wants a tooltip on a rect calls:
//        UITooltip_ForRect(rect, "Helpful hint text");
//      ...every frame the mouse is over 'rect'. If multiple rects report
//      hover this frame, the LAST registration wins -- that's how nested
//      widgets can override outer ones naturally (inner widget's call comes
//      after the outer's).
//
//   3. Near the end of the frame, after all widget draws:
//        UITooltip_EndFrameAndEmit(drawList, ui, theme, font,
//                                  screenW, screenH, dt);
//      This emits the tooltip into the draw list if the dwell timer has
//      elapsed on the current hovered rect. Single-line, no wrap, no fade.
//
// The tooltip system does NOT consume input, does NOT take focus, and does
// NOT interfere with other UI. It only draws.
//
// Dwell rule (D1, matches Windows menu behavior): the timer resets whenever
// the hovered rect changes. You must dwell on the same rect for the full
// delay to see its tooltip. Jumping between rects faster than the delay
// means no tooltip shows.
// -----------------------------------------------------------------------------


// -----------------------------------------------------------------------------
// UITooltip_BeginFrame
// Call once per frame, near the top (after ui.BeginFrame()). Resets the
// per-frame "registered rect" state so ForRect registrations are fresh.
// -----------------------------------------------------------------------------
void UITooltip_BeginFrame();


// -----------------------------------------------------------------------------
// UITooltip_ForRect
// Register a tooltip for 'rect' this frame. Safe to call unconditionally;
// the tooltip only actually appears when:
//
//   1. The mouse is inside 'rect' this frame.
//   2. The mouse has been over this same rect for the dwell delay.
//
// If multiple ForRect calls match hover this frame, the last one wins.
// Callers typically invoke this every frame in which they are drawn,
// without checking hover themselves.
// -----------------------------------------------------------------------------
void UITooltip_ForRect(const Rect2D& rect, const std::string& text);


// -----------------------------------------------------------------------------
// UITooltip_EndFrameAndEmit
// Call once per frame, late, after all widgets have run their input+draw.
// Advances the dwell timer and draws the tooltip if one is active.
//
//   drawList  The draw list to emit into. Tooltip draws on UIDrawLayer::Overlay
//             with a high zOrder so it sits above other UI.
//   ui        Mouse position is read from here.
//   theme     Colors / padding come from theme.tooltip.
//   font      Font used to measure and draw the tooltip text (typically fonts.ui).
//   screenW   Used for edge-of-screen clamping.
//   screenH   Used for edge-of-screen flip (below -> above if needed).
//   dt        Seconds since last frame. Drives the dwell timer.
// -----------------------------------------------------------------------------
void UITooltip_EndFrameAndEmit(
	UIDrawList& drawList,
	const UIInputState& ui,
	const UITheme& theme,
	FontHandle font,
	int screenW,
	int screenH,
	float dt);


// -----------------------------------------------------------------------------
// UITooltip_SetDwellSeconds
// Override the default 0.5-second dwell delay. Persists until changed.
// Negative or zero values clamp to a very small positive epsilon (tooltip
// still has to "settle" for one frame so transient hovers during menu
// navigation don't flash a tooltip).
// -----------------------------------------------------------------------------
void UITooltip_SetDwellSeconds(float seconds);

// Immediate contexts share the existing tooltip renderer but keep independent
// registration/dwell state. Retained callers continue using the free functions.
class UITooltipContext
{
public:
    UITooltipContext();
    ~UITooltipContext();
    UITooltipContext(const UITooltipContext&) = delete;
    UITooltipContext& operator=(const UITooltipContext&) = delete;
    void BeginFrame();
    void ForRect(const Rect2D& rect, const std::string& text);
    void EndFrameAndEmit(UIDrawList& drawList, const UIInputState& input,
        const UITheme& theme, FontHandle font, int width, int height, float dt);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};


#endif // UI_TOOLTIP_H
