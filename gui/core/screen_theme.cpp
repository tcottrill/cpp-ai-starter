// SPDX-License-Identifier: MIT
// screen_theme.cpp
//
// Named-preset registry + active-theme global. Adding a new preset is two
// edits: (1) declare/implement the factory, (2) add a RegisterScreenTheme
// line inside RegisterAllScreenThemes -- the top-of-header comment has the
// recipe.
//
// SetActiveScreenTheme keeps g_uiTheme in sync with the active bundle's
// color half so existing widgets (UIButton_Update, settings menu, etc.)
// don't need to learn about ScreenTheme to react to theme changes.
//
// ASCII-only comments.

#include "screen_theme.h"
#include "ui_style_editor.h"

#include <unordered_map>
#include <utility>

#include "sys_log.h"

// ---- Global state -----------------------------------------------------------

// Active bundle. Initialized to the default at startup; scenes flip it via
// SetActiveScreenTheme().
ScreenTheme g_screenTheme = MakeDefaultScreenTheme();

// Mirror of the color half of the active bundle. Owned by the module; theme
// switches assign to it and widgets read it.
UITheme g_uiTheme = MakeDefaultUITheme();

// ---- Default ----------------------------------------------------------------

ScreenTheme MakeDefaultScreenTheme()
{
    ScreenTheme t;
    t.name   = "default";
    t.colors = MakeDefaultUITheme();
    // buttonSkin stays disabled -- buttons render via the color-drawn path
    // until a theme opts into skinning.
    return t;
}

// ---- Windows-style monochrome starters --------------------------------------

namespace {
ScreenTheme MakeWindowsScreenTheme(bool dark)
{
    ScreenTheme t;
    t.name = dark ? "windows-dark" : "windows-light";
    t.colors = MakeDefaultUITheme();
    // Invert sRGB swatches before conversion, rather than inverting linear light.
    auto gray = [dark](unsigned value) {
        if (dark) value = 255 - value;
        return SRGBHex((value << 16) | (value << 8) | value);
    };
    auto states = [&](unsigned normal, unsigned hover, unsigned pressed, unsigned selected) {
        UIColorSet c;
        c.normalFill = gray(normal); c.hoveredFill = gray(hover);
        c.pressedFill = gray(pressed); c.selectedFill = gray(selected);
        c.disabledFill = gray(238); c.capturingFill = gray(selected);
        c.normalBorder = gray(128); c.hoveredBorder = gray(32);
        c.pressedBorder = gray(16); c.selectedBorder = gray(16);
        c.disabledBorder = gray(190); c.capturingBorder = gray(16);
        c.normalText = c.hoveredText = c.pressedText = c.selectedText = c.capturingText = gray(16);
        c.disabledText = gray(112);
        return c;
    };
    auto& c = t.colors;
    c.panel.colors = states(247, 247, 247, 247);
    c.button.colors = states(255, 230, 204, 216);
    c.row.colors = states(247, 230, 204, 216);
    c.tooltip.colors = states(255, 255, 255, 255);
    c.scrollbar.trackColors = states(238, 238, 238, 238);
    c.scrollbar.thumbColors = states(160, 128, 96, 128);
    c.titleBarFill = gray(232);
    c.titleText = c.bodyText = c.valueText = c.sectionHeaderText = gray(16);
    c.footerText = c.statusText = gray(16);
    c.disabledText = gray(112); c.separatorColor = gray(176);
    c.overlay.floatingFill = gray(255);
    c.overlay.modalDimColor = SRGBHex(0x000000, .45f);
    c.textInput.selectionFill = gray(184);
    c.button.cornerRadii = UICornerRadii(0);
    c.panel.cornerRadii = UICornerRadii(0);
    // All skins stay disabled: no atlas assets are required by either starter.
    return t;
}
}

ScreenTheme MakeWindowsLightScreenTheme() { return MakeWindowsScreenTheme(false); }
ScreenTheme MakeWindowsDarkScreenTheme() { return MakeWindowsScreenTheme(true); }


// ---- Registry ---------------------------------------------------------------

namespace
{
    // One registry entry: a factory, or a theme value (a skin file's theme).
    // An entry holds one or the other; registering one kind replaces the other.
    struct Entry
    {
        ScreenThemeFactory factory = nullptr;
        bool               hasValue = false;
        ScreenTheme        value;
    };

    // Map of name -> entry. Populated by RegisterAllScreenThemes() at
    // start-up. Until then, MakeScreenThemeByName falls back to default for
    // any non-empty name (with a log) -- and to default silently for empty.
    std::unordered_map<std::string, Entry>& Registry_()
    {
        // Construct-on-first-use to avoid any static-init-order surprises
        // (g_screenTheme is also defined in this TU and constructs from
        // MakeDefaultScreenTheme directly, not via the registry).
        static std::unordered_map<std::string, Entry> r;
        return r;
    }
}

void RegisterScreenTheme(const std::string& name, ScreenThemeFactory factory)
{
    if (name.empty() || !factory)
    {
        LOG_ERROR("RegisterScreenTheme: refusing to register "
                  "empty-name=%d / null-factory=%d entry",
                  (int)name.empty(), (int)(factory == nullptr));
        return;
    }
    Entry entry;
    entry.factory = factory;
    Registry_()[name] = std::move(entry);
}

void RegisterScreenThemeValue(const ScreenTheme& theme)
{
    if (theme.name.empty())
    {
        LOG_ERROR("RegisterScreenThemeValue: refusing to register a theme with an empty name");
        return;
    }
    Entry entry;
    entry.hasValue = true;
    entry.value = theme;
    Registry_()[theme.name] = std::move(entry);
}

bool ScreenTheme_IsRegistered(const std::string& name)
{
    return Registry_().count(name) != 0;
}

void RegisterAllScreenThemes()
{
    // One canonical list of built-in presets. To add a new preset, declare
    // and implement its factory above, then add one line here. No other
    // edits required.
    RegisterScreenTheme("default", &MakeDefaultScreenTheme);
    RegisterScreenTheme("windows-light", &MakeWindowsLightScreenTheme);
    RegisterScreenTheme("windows-dark", &MakeWindowsDarkScreenTheme);
}


// ---- Name lookup ------------------------------------------------------------

ScreenTheme MakeScreenThemeByName(const std::string& name)
{
    // Empty name == "no theme set" == default. Quiet, by design.
    if (name.empty())
        return MakeDefaultScreenTheme();

    auto& reg = Registry_();
    auto it = reg.find(name);
    if (it != reg.end() && it->second.hasValue)
        return it->second.value;
    if (it != reg.end() && it->second.factory)
        return it->second.factory();

    LOG_ERROR("MakeScreenThemeByName: unknown theme \"%s\"; using default. "
              "(Did RegisterAllScreenThemes() run yet?)",
              name.c_str());
    return MakeDefaultScreenTheme();
}

// ---- Active-theme switch ----------------------------------------------------

void SetActiveScreenTheme(const std::string& name)
{
    g_screenTheme = MakeScreenThemeByName(name);
    const ScreenTheme defaults = g_screenTheme;
    UIStyleEditor::Get().Activate(defaults, g_screenTheme, g_uiTheme);
    LOG_INFO("SetActiveScreenTheme: \"%s\"", g_screenTheme.name.c_str());
}
