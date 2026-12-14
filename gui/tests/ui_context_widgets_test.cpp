// SPDX-License-Identifier: MIT
#include "ui_context.h"
#include "ui_input.h"
#include "winfont.h"
#include "ui_text_input.h"
#include <cstdio>
#include <cmath>
#include <limits>

namespace
{
    int failures = 0;
    void Check(bool result, const char* name)
    {
        std::printf("%s: %s\n", result ? "PASS" : "FAIL", name);
        if (!result) ++failures;
    }
    void Begin(UIContext& c, UIInputState& input)
    {
        c.Begin(.016f);
        c.BeginWindow("widgets", Rect2D(20, 20, 600, 400));
    }
    void End(UIContext& c) { c.EndWindow(); c.End(); }
    void At(UIInputState& input, const Rect2D& r)
    {
        input.mouse.pos.x = static_cast<int>(r.x + r.width * .5f);
        input.mouse.pos.y = static_cast<int>(r.y + r.height * .5f);
    }
}

// Linked into run_ui_context_tests.py so these exercise the same context and
// input path as the structural ID/layout/popup tests.
int RunUIContextWidgetTests()
{
    failures = 0;
    UIInputState input;
    UITheme theme = MakeDefaultUITheme();
    UIFontSet fonts;
    UIContext c;
    c.Bind(input, theme, fonts);
    bool checked = false;
    Begin(c, input);
    c.Checkbox("Enabled", checked);
    Rect2D box = c.LastItemRect();
    const UIId checkbox = c.LastItemId();
    End(c);
    input = {};
    At(input, box);
    input.mouse.leftPressed = input.mouse.leftDown = true;
    Begin(c, input);
    Check(!c.Checkbox("Enabled", checked) && !checked, "checkbox waits for release");
    End(c);
    input = {};
    At(input, box);
    input.mouse.leftReleased = true;
    Begin(c, input);
    Check(c.Checkbox("Enabled", checked) && checked, "checkbox toggles on captured release");
    End(c);
    input = {};
    Begin(c, input);
    c.SetFocus(checkbox);
    input.pressedNavigationKeys = { UINavigationKey::Accept };
    // Navigation is latched by Begin, so exercise the keyboard activation on
    // the next frame instead of changing its queue halfway through a frame.
    c.Checkbox("Enabled", checked);
    End(c);
    Begin(c, input);
    Check(c.Checkbox("Enabled", checked) && !checked, "checkbox semantic accept toggles");
    End(c);

    int dragged = 100;
    input = {};
    Begin(c, input);
    c.DragInt("Count", dragged, .25f);
    Rect2D dragRect = c.LastItemRect();
    const UIId drag = c.LastItemId();
    End(c);
    input = {};
    At(input, dragRect);
    input.mouse.leftPressed = input.mouse.leftDown = true;
    Begin(c, input); c.DragInt("Count", dragged, .25f); End(c);
    input.mouse.leftPressed = false;
    input.mouse.pos.x += 8;
    Begin(c, input);
    Check(c.DragInt("Count", dragged, .25f) && dragged == 102,
        "integer drag accumulates fractional speed from press origin");
    End(c);
    input = {};
    Begin(c, input); c.SetFocus(drag); c.DragInt("Count", dragged); End(c);
    input.typedCodepoints = { '4', '2' };
    Begin(c, input); c.DragInt("Count", dragged); End(c);
    input = {};
    input.pressedNavigationKeys = { UINavigationKey::Accept };
    Begin(c, input);
    Check(c.DragInt("Count", dragged) && dragged == 42, "integer drag commits typed value on accept");
    End(c);

    input = {};
    input.typedCodepoints = { 'x' };
    Begin(c, input); c.SetFocus(drag); c.DragInt("Count", dragged); End(c);
    input = {};
    input.pressedNavigationKeys = { UINavigationKey::Accept };
    Begin(c, input);
    Check(!c.DragInt("Count", dragged) && dragged == 42, "numeric editor rejects invalid text");
    End(c);

    // The focus target is submitted before the numeric editor. Both keyboard
    // navigation and that earlier button's mouse handling change focus before
    // the editor gets a chance to settle its pending text.
    input = {};
    Begin(c, input); c.Button("Earlier"); const Rect2D earlier = c.LastItemRect();
    c.SetFocus(drag); c.DragInt("Count", dragged); End(c);
    input.typedCodepoints = { '7', '7' };
    Begin(c, input); c.Button("Earlier"); c.DragInt("Count", dragged); End(c);
    Check(UITextInputEvents::AnyFocused(), "numeric editing publishes context text focus immediately");
    input = {};
    input.pressedNavigationKeys = { UINavigationKey::Previous };
    Begin(c, input); c.Button("Earlier");
    Check(c.DragInt("Count", dragged) && dragged == 77, "numeric edit commits when Tab moves focus earlier");
    End(c);
    Check(!UITextInputEvents::AnyFocused(), "numeric blur clears published context text focus");
    input = {};
    input.typedCodepoints = { '8', '8' };
    Begin(c, input); c.Button("Earlier"); c.SetFocus(drag); c.DragInt("Count", dragged); End(c);
    input = {}; At(input, earlier);
    input.mouse.leftPressed = input.mouse.leftDown = true;
    Begin(c, input); c.Button("Earlier");
    Check(c.DragInt("Count", dragged) && dragged == 88, "numeric edit commits on earlier button mouse press");
    End(c);
    input = {};
    input.typedCodepoints = { '9', '9' };
    Begin(c, input); c.Button("Earlier"); c.SetFocus(drag); c.DragInt("Count", dragged); End(c);
    input = {}; input.pressedNavigationKeys = { UINavigationKey::Cancel };
    Begin(c, input); c.Button("Earlier");
    Check(!c.DragInt("Count", dragged) && dragged == 88, "numeric cancel discards pending text");
    End(c);
    input = {}; input.typedCodepoints = { '9', '9' };
    Begin(c, input); c.Button("Earlier"); c.SetFocus(drag); c.DragInt("Count", dragged); End(c);
    input = {};
    Begin(c, input); c.Button("Earlier"); const UIId popup = c.GetId("numeric blocker"); c.OpenPopup(popup);
    Check(!c.DragInt("Count", dragged) && dragged == 88, "popup takeover cancels pending numeric text");
    if (c.BeginPopup(popup)) { c.CloseCurrentPopup(); c.EndPopup(); }
    End(c);

    std::string value = "";
    input = {};
    Begin(c, input); c.InputText("Name", value); const UIId edit = c.LastItemId(); End(c);
    input.typedCodepoints = { 0x1f642 };
    Begin(c, input); c.SetFocus(edit);
    Check(c.InputText("Name", value) && value == "\xf0\x9f\x99\x82", "context text editor inserts UTF-8 codepoints");
    End(c);
    input = {};
    input.pressedEditKeys = { 0x08 };
    Begin(c, input);
    Check(c.InputText("Name", value) && value.empty(), "context text backspace removes whole UTF-8 codepoint");
    End(c);
    input = {};
    input.inputConsumed = true;
    input.typedCodepoints = { 'z' };
    Begin(c, input);
    Check(!c.InputText("Name", value) && value.empty(), "consumed input cannot edit focused text");
    End(c);

    input = {};
    int slider = 5;
    Begin(c, input); c.SliderInt("Level", slider, 0, 10); const UIId sliderId = c.LastItemId(); End(c);
    input.pressedNavigationKeys = { UINavigationKey::Right };
    Begin(c, input); c.SetFocus(sliderId);
    Check(c.SliderInt("Level", slider, 0, 10) && slider == 6, "integer slider semantic adjustment is at least one");
    c.Button("Sibling");
    End(c);
    Begin(c, input);
    Check(c.FocusedId() == sliderId && c.SliderInt("Level", slider, 0, 10) && slider == 7,
        "slider owns horizontal navigation with sibling present");
    c.Button("Sibling");
    End(c);
    input = {};
    slider = 100;
    Begin(c, input);
    Check(c.SliderInt("Level", slider, 0, 10) && slider == 10, "slider clamps external values to range");
    c.Separator();
    Check(c.LastItemRect().width > 500.f, "separator fills the current container width");
    End(c);

    input = {};
    std::string wrapped = "one two three four five six";
    Begin(c, input);
    c.SetNextItemWidth(100.f);
    c.InputText("##wrapped", wrapped);
    const UIId wrappedId = c.LastItemId();
    c.Button("After wrapped field");
    End(c);
    c.SetFocus(wrappedId);
    auto& wrappedState = c.GetState<UITextInputState>(wrappedId);
    wrappedState.caret = 0;
    wrappedState.anchor = 0;
    input = {};
    input.pressedNavigationKeys = { UINavigationKey::Down };
    input.textEvents = { { UITextInputEvents::EventType::EditKey, UIEditKey::Down, UI_KEYMOD_SHIFT } };
    Begin(c, input);
    c.SetNextItemWidth(100.f);
    c.InputText("##wrapped", wrapped);
    c.Button("After wrapped field");
    Check(c.FocusedId() == wrappedId && wrappedState.anchor == 0 && wrappedState.caret > 0,
        "context keeps Shift Down in the wrapped text editor");
    End(c);
    UIInputState otherInput;
    fonts.ui = Font_GetDefaultHandle();
    otherInput.mouse.pos = { -100, -100 };
    UIContext otherContext;
    otherContext.Bind(otherInput, theme, fonts);
    input = {};
    input.mouse.pos = { 40, 80 };
    bool independentTooltip = false;
    for (int i = 0; i < 10; ++i)
    {
        c.Begin(.1f);
        c.BeginWindow("Tooltip window", Rect2D(20, 20, 600, 400));
        c.Button("Tooltip target");
        c.SetItemTooltip("Independent tooltip");
        c.EndWindow();
        c.End();
        otherContext.Begin(.1f);
        otherContext.BeginWindow("Other window", Rect2D(700, 20, 600, 400));
        otherContext.Button("Unhovered");
        otherContext.EndWindow();
        otherContext.End();
        for (const auto& command : c.DrawList().Commands())
            if (command.type == UIDrawCommandType::Text && command.text.text == "Independent tooltip")
                independentTooltip = true;
    }
    Check(independentTooltip, "independent contexts preserve their own tooltip dwell");
    return failures;
}
