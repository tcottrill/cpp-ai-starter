// SPDX-License-Identifier: MIT
#include "ui_platform.h"
#include "ui_double_click.h"
#include "ui_key_mods.h"
#include "ui_edit_keys.h"
#include "ui_input.h"
#include <cassert>
#include <iostream>

namespace
{
    UIInputSample sample;
    UIInputSample Sample(bool) { return sample; }
    struct Platform : UIPlatform
    {
        UIMouseCursor cursor = UIMouseCursor::Arrow;
        bool GetClipboardText(std::string& out) override { out = "custom"; return true; }
        bool SetClipboardText(const std::string&) override { return false; }
        void SetMouseCursor(UIMouseCursor value) override { cursor = value; }
        float DoubleClickSeconds() override { return 0.25f; }
    };
}

int main()
{
    assert(UIKeyMods_IsShortcut(UI_KEYMOD_CTRL));
    assert(UIKeyMods_IsShortcut(UI_KEYMOD_CTRL | UI_KEYMOD_SHIFT));
    assert(!UIKeyMods_IsShortcut(UI_KEYMOD_CTRL | UI_KEYMOD_ALT));
    assert(!UIKeyMods_IsShortcut(UI_KEYMOD_CTRL | UI_KEYMOD_ALT | UI_KEYMOD_SHIFT));
    assert(!UIKeyMods_IsShortcut(UI_KEYMOD_ALT));
    assert(!UIKeyMods_IsShortcut(0));
    UIPlatform_Set(nullptr);
    std::string text;
    assert(UIPlatform_Get()->SetClipboardText(u8"clipboard \u03bb \U0001f600"));
    assert(UIPlatform_Get()->GetClipboardText(text));
    assert(text == u8"clipboard \u03bb \U0001f600");
    assert(UIPlatform_Get()->DoubleClickSeconds() == 0.5f);
    Platform platform;
    UIPlatform_Set(&platform);
    assert(UIPlatform_Get()->GetClipboardText(text) && text == "custom");
    assert(!UIPlatform_Get()->SetClipboardText("failure"));

    UIDoubleClickDetector clicks;
    assert(!clicks.Update(true, 10, 10, 1.0, 0.5));
    assert(!clicks.Update(false, 10, 10, 1.1, 0.5));
    assert(clicks.Update(true, 14, 10, 1.5, 0.5));
    assert(!clicks.Update(true, 14, 10, 1.6, 0.5));
    clicks.Reset();
    assert(!clicks.Update(true, 0, 0, 0.0, 0.5));
    assert(!clicks.Update(true, 3, 3, 0.1, 0.5));
    assert(!clicks.Update(true, 3, 3, 0.7, 0.5));
    assert(!clicks.Update(true, 3, 3, 0.6, 0.5));

    UITextInputEvents::PushEditKey(UIEditKey::Left, UI_KEYMOD_CTRL | UI_KEYMOD_SHIFT);
    UITextInputEvents::PushChar('x');
    UIInput_SetSampler(Sample);
    UIInputState input;
    sample.clientWidth = sample.clientHeight = 100;
    sample.keyMods = UI_KEYMOD_ALT;
    sample.timeSeconds = 1.0;
    platform.cursor = UIMouseCursor::TextBeam;
    input.inputConsumed = true;
    input.BeginFrame();
    assert(platform.cursor == UIMouseCursor::Arrow);
    assert(!input.inputConsumed && input.keyMods == UI_KEYMOD_ALT);
    assert(input.textEvents.size() == 2);
    assert(input.textEvents[0].modifiers == (UI_KEYMOD_CTRL | UI_KEYMOD_SHIFT));
    assert(input.textEvents[1].modifiers == 0);
    sample.leftDown = true;
    sample.timeSeconds = 1.1;
    input.BeginFrame();
    assert(input.mouse.leftPressed && !input.mouse.leftDoubleClicked);
    sample.leftDown = false;
    input.BeginFrame();
    sample.leftDown = true;
    sample.timeSeconds = 1.3;
    input.BeginFrame();
    assert(input.mouse.leftDoubleClicked);
    input.Reset();
    assert(input.keyMods == 0 && !input.mouse.leftDoubleClicked);
    UIInput_SetSampler(nullptr);
    UIPlatform_Set(nullptr);
    assert(UIPlatform_Get()->GetClipboardText(text) && text == u8"clipboard \u03bb \U0001f600");
    std::cout << "ui platform tests passed\n";
}
