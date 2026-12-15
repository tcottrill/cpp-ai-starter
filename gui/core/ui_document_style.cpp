// SPDX-License-Identifier: MIT
#include "ui_document_style.h"
namespace UIDocument {
const std::vector<StyleField>& StyleFields()
{
    return UIThemeFields();
}
bool ApplyStyle(ScreenTheme& theme,const Json& values,Diagnostics* errors)
{
    std::vector<UIThemeFieldError> local;
    const bool applied=UIThemeFields_Apply(theme,values,&local);
    if(errors) for(const auto& error:local) errors->push_back({"",error.field,error.message});
    return applied;
}
}
