// SPDX-License-Identifier: MIT
#pragma once
#include "screen_theme.h"
#include <vector>
class UIContext;

class UIStyleEditor
{
public:
    static UIStyleEditor& Get();
    bool open = false;
    void SetPath(const std::string& path) { path_ = path; }
    void Activate(const ScreenTheme& defaults, ScreenTheme& screen, UITheme& colors);
    void ApplyPending(ScreenTheme& screen, UITheme& colors);
    void Emit(UIContext& context, unsigned windowFlags = 0);
    bool SetField(const std::string& name, float value);
    bool Save();
    void Revert();
private:
    ScreenTheme defaults_, edited_;
    bool pending_ = false;
    std::string path_ = "ui_theme_overrides.json";
};
