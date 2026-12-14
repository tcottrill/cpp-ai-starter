// SPDX-License-Identifier: MIT
#pragma once
#include "ui_document.h"
#include <functional>
namespace UIDocument {
struct TextProperties { float scale = 1, wrapWidth=0; std::string font = "ui", role = "body", align = "left"; bool wrap = false; };
using MeasureText = std::function<Vec2(const std::string&, const TextProperties&)>;
struct ResolvedNode {
    std::string id;
    Rect2D rect, clip, content;
    Vec2 minimum;
    std::vector<ResolvedNode> children;
};
struct ResolvedTree {
    ResolvedNode root;
    Diagnostics diagnostics;
    const ResolvedNode* Find(const std::string&) const;
};
TextProperties TextFor(const Document&, const Node&);
ResolvedTree Resolve(const Document&, Vec2 canvas, const MeasureText&);
// Design canvas press: the node a press at a logical point selects and drags,
// or empty when it lands on bare canvas. A resize-handle press keeps the
// selection. Startup-hidden windows count while they contain the selection,
// matching what the design view draws.
std::string DesignPressTarget(const Document&, const ResolvedTree&, Vec2 point, const std::string& selected, bool onResizeHandle);
}
