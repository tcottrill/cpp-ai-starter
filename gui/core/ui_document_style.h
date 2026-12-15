// SPDX-License-Identifier: MIT
#pragma once
#include "ui_document.h"
#include "screen_theme.h"
#include "ui_theme_fields.h"
#include <unordered_map>
namespace UIDocument {
// The field table lives in ui_theme_fields.h; the document names it StyleField.
using StyleField = UIThemeField;
const std::vector<StyleField>& StyleFields();
bool ApplyStyle(ScreenTheme&, const Json&, Diagnostics* errors = nullptr);
ScreenTheme ResolveTheme(const Document&, const Node* = nullptr);
// Per-pass ResolveTheme memo: nodes without overrides share the screen theme,
// overridden nodes are keyed by their (validated, unique) ID. Build one per
// pass; it does not notice later edits to the document.
class ThemeCache {
public:
    explicit ThemeCache(const Document&);
    const ScreenTheme& Get(const Node* = nullptr);
private:
    ScreenTheme screen_;
    std::unordered_map<std::string, ScreenTheme> nodes_;
};
}
