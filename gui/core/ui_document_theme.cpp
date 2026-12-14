// SPDX-License-Identifier: MIT
#include "ui_document_style.h"
namespace UIDocument {
ScreenTheme ResolveTheme(const Document& d,const Node* n)
{
    auto theme=MakeScreenThemeByName(d.theme);
    ApplyStyle(theme,d.style);
    if(n)ApplyStyle(theme,n->style);
    return theme;
}
ThemeCache::ThemeCache(const Document& d):screen_(ResolveTheme(d)) {}
const ScreenTheme& ThemeCache::Get(const Node* n)
{
    if(!n||!n->style.is_object()||n->style.empty())return screen_;
    auto found=nodes_.find(n->id);
    if(found!=nodes_.end())return found->second;
    auto theme=screen_;ApplyStyle(theme,n->style);
    return nodes_.emplace(n->id,std::move(theme)).first->second;
}
}
