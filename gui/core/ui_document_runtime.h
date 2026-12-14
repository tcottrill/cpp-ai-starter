// SPDX-License-Identifier: MIT
#pragma once
#include "ui_document_layout.h"
#include "ui_draw.h"
#include <map>
#include <memory>
struct UIInputState;
struct UIFontSet;
namespace UIDocument {
struct Host {
    std::map<std::string,Value> values;
    std::map<std::string,std::vector<Option>> options;
    std::map<std::string,std::function<void()>> actions;
};
MeasureText FontMeasure(UIFontSet&);
class Runtime {
public:
    Runtime();
    ~Runtime();
    void Reset(const Document&);
    void Frame(const Document&,Host&,const ResolvedTree&,UIInputState&,UIFontSet&,float dt,bool interactive);
    const UIDrawList& DrawList() const;
    const Diagnostics& Errors() const;
    bool OpenWindow(const std::string&);
    void CloseWindow(const std::string&);
    Rect2D WindowRect(const std::string&) const;
    Rect2D ItemRect(const std::string&) const;
    bool IsWindowOpen(const std::string&) const;
    void SetDesignSelection(const std::string&);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
