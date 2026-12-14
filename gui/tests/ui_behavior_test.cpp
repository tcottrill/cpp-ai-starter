// SPDX-License-Identifier: MIT
// Real widget state machines; no GPU/context is needed for draw-list emission.
#define WINFONT_IMPLEMENTATION
#include "joystick.h"   // JOYSTICK_INFO for the platform stubs below
#include "ui_text_input.h"
#include "ui_button.h"
#include "ui_checkbox.h"
#include "ui_slider.h"
#include "ui_focus_group.h"
#include "confirm_dialog.h"
#include "ui_retained_host.h"
#include "ui_style_editor.h"
#include "vk_present_policy.h"   // vk_core\ (the vendored module)
#include "ui_scroll_box.h"
#include "ui_input.h"
#include "ui_input_mapper_adapter.h"
#include "input_mapper.h"
#include "window_keys.h"   // WKEY_* (the Windows virtual-key values)
#include <cmath>
#include <cstdio>
#include <cstdlib>

// g_screenTheme and g_uiTheme are defined by the module (ui/screen_theme.cpp);
// the dialog's draw list, input and fonts come from the UIRetainedHost below.
// The style editor is not exercised here; screen_theme.cpp only needs these two.
UIStyleEditor& UIStyleEditor::Get() { static UIStyleEditor instance; return instance; }
void UIStyleEditor::Activate(const ScreenTheme&, ScreenTheme&, UITheme&) {}
static UIDrawList s_hostDraw;
static UIInputState s_hostInput;
static UIFontSet s_hostFonts;
// Raw device polling is the platform boundary; tests feed mapper keys directly.
unsigned char key[256]{};
int mouse_b = 0;
int num_joysticks = 0;
JOYSTICK_INFO joy[MAX_JOYSTICKS]{};
int poll_joystick() { return 0; }
long GetMouseWheel() { return 0; }
// The mapper reads snapshots from a backend; this one mirrors the key[] stub.
struct KeyArrayBackend : InputBackend {
    void Poll(InputSnapshot& out) override {
        for (int i = 0; i < kInputMaxKeys; ++i) out.key[i] = key[i] != 0;
    }
};
static KeyArrayBackend g_keyBackend;
// The behavior tests use unskinned widgets. Atlas loading needs a GPU.
bool UIAtlas_FindRegion(const std::string&, const std::string&, UIAtlasRegion&) { return false; }

static int failures = 0;
static void Check(bool ok, const char* name) {
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) ++failures;
}

int main() {
    UIRetainedHost_Set({ &s_hostDraw, &s_hostInput, &s_hostFonts, Vec2(1920.f, 1080.f) });
    {
        UINavigationRepeat repeat;
        std::vector<UINavigationKey> edges;
        repeat.Append(.01f, { UINavigationKey::Down }, edges);
        Check(edges.size() == 1, "navigation repeat emits initial held edge");
        edges.clear();
        repeat.Append(.38f, { UINavigationKey::Down }, edges);
        Check(edges.empty(), "navigation repeat waits 0.4 seconds");
        repeat.Append(.01f, { UINavigationKey::Down }, edges);
        Check(edges.size() == 1, "navigation repeat fires at 0.4 seconds");
        edges.clear();
        repeat.Append(.08f, { UINavigationKey::Down, UINavigationKey::Right }, edges);
        Check(edges.size() == 2, "second held direction does not reset first repeat clock");
        repeat.Reset(); edges.clear();
        repeat.Append(.5f, { UINavigationKey::Accept }, edges);
        repeat.Append(.5f, { UINavigationKey::Accept }, edges);
        Check(edges.size() == 1, "navigation repeat never repeats accept");
    }
    auto theme = MakeDefaultUITheme();
    // The engine asks vk_core for VkPresentPref::LowLatency (game.cpp VkInitInfo).
    {
        const VkPresentModeKHR fifoMailbox[] = {VK_PRESENT_MODE_FIFO_KHR, VK_PRESENT_MODE_MAILBOX_KHR};
        const VkPresentModeKHR fifoImmediate[] = {VK_PRESENT_MODE_FIFO_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR};
        const VkPresentPref pref = VkPresentPref::LowLatency;
        Check(VK_ChoosePresentMode(true, pref, fifoMailbox, 2) ==
              VK_PRESENT_MODE_MAILBOX_KHR, "vsync uses latest tear-free frame when mailbox is supported");
        Check(VK_ChoosePresentMode(true, pref, fifoImmediate, 2) ==
              VK_PRESENT_MODE_FIFO_KHR, "vsync never falls back to a tearing present mode");
        Check(VK_ChoosePresentMode(false, pref, fifoImmediate, 2) ==
              VK_PRESENT_MODE_IMMEDIATE_KHR, "vsync-off immediate fallback is preserved");
        Check(VK_ChoosePresentMode(true, pref, nullptr, 0) == VK_PRESENT_MODE_FIFO_KHR,
              "unavailable mode query keeps guaranteed FIFO fallback");
    }
    UIInputState ui;
    ui.mouse.pos = {20, 20};
    UIElement button;
    button.rect = Rect2D(0, 0, 100, 40);
    ui.mouse.leftDown = ui.mouse.leftPressed = true;
    UIElement_Update(button, ui);
    Check(button.pressStarted && button.pressed, "press captures a normal button");
    ui.mouse.leftPressed = false;
    ui.inputConsumed = true;
    UIElement_Update(button, ui);
    Check(!button.pressed && !button.captured_, "modal takeover cancels existing capture");
    ui.mouse.leftDown = false;
    ui.mouse.leftReleased = true;
    UIElement_Update(button, ui);
    Check(!button.clicked, "release beneath modal does not click captured button");

    UITextInputState first, second;
    InputMapper mapper;
    mapper.Initialize(1);
    mapper.SetBackend(&g_keyBackend);
    // The GUI sees the mapper only through the adapter: it forwards text-field
    // suppression to mapper.SetSuppressed and fills actionNav from it.
    UIInputMapperAdapter_Install(&mapper);
    UIInputState navIn;   // the state the focus groups and dialogs below read
    auto pump = [&](float dt) { mapper.Update(dt); UIInputMapperAdapter_Fill(navIn); };
    first.focused = true;
    UITextInput_UpdateFocusGlobal(first, true);
    UITextInput_UpdateFocusGlobal(second, true);
    Check(UITextInputEvents::AnyFocused() && mapper.IsSuppressed(),
          "unfocused field does not clear another field's text focus");
    second.focused = true;
    UITextInput_UpdateFocusGlobal(second, true);
    first.focused = false;
    UITextInput_UpdateFocusGlobal(first, true);
    Check(UITextInputEvents::AnyFocused() && mapper.IsSuppressed(),
          "focus handoff survives old owner's later update");
    second.focused = false;
    UITextInput_UpdateFocusGlobal(second, true);
    Check(!UITextInputEvents::AnyFocused() && !mapper.IsSuppressed(),
          "final focus loss restores gameplay input");

    auto bind = [&](const char* name, int vk) {
        InputBinding binding;
        binding.source = InputSource::Key;
        binding.code = vk;
        mapper.AddAction(name, "ui", name, false);
        mapper.AddBinding(name, 0, binding);
    };
    bind("ui_accept", WKEY_RETURN);
    bind("ui_right", WKEY_RIGHT);
    bind("ui_back", WKEY_ESCAPE);
    {
        UIElement a, b, d;
        UIFocusGroup repeating;
        repeating.SetActionInput(&navIn);
        repeating.SetOrientation(UIFocusGroup::Orientation::Horizontal);
        repeating.Add(&a); repeating.Add(&b); repeating.Add(&d);
        repeating.SetIndex(0); repeating.Activate();
        key[WKEY_RIGHT] = 1; pump(.016f); repeating.Update(.01f);
        Check(repeating.GetIndex() == 1, "retained focus group begins with normal key edge");
        pump(.016f); repeating.Update(.5f);
        Check(repeating.GetIndex() == 1, "retained focus group repeat is disabled by default");
        key[WKEY_RIGHT] = 0; pump(.016f); repeating.Update(.01f);
        repeating.SetNavigationRepeatEnabled(true);
        key[WKEY_RIGHT] = 1; pump(.016f); repeating.Update(.01f);
        Check(repeating.GetIndex() == 2, "opt-in focus repeat preserves initial key edge");
        pump(.016f); repeating.Update(.38f);
        Check(repeating.GetIndex() == 2, "opt-in focus repeat waits initial delay");
        repeating.Update(.01f);
        Check(repeating.GetIndex() == 0 && UIFocusGroup::WasRightPressed(),
            "opt-in focus repeat routes repeated key to group and widgets");
        key[WKEY_RIGHT] = 0; pump(.016f); repeating.Update(.01f);
    }
    UIFocusGroup focus;
    focus.SetActionInput(&navIn);
    UIButton disabled;
    disabled.element.rect = Rect2D(0, 0, 100, 40);
    disabled.element.enabled = false;
    int clicks = 0;
    disabled.onClick = [&](const UIButton&) { ++clicks; };
    focus.Add(&disabled.element);
    focus.SetIndex(0);
    focus.Activate();
    key[WKEY_RETURN] = 1;
    pump(.016f);
    focus.Update();
    disabled.element.focused = true; // Also protect externally assigned focus.
    UIDrawList draw;
    ui = UIInputState{};
    UIButton_Update(disabled, draw, ui, theme);
    Check(clicks == 0, "disabled keyboard button never invokes callback");
    disabled.element.enabled = true;
    ui.inputConsumed = true;
    UIButton_Update(disabled, draw, ui, theme);
    Check(clicks == 0, "modal blocks keyboard activation with stale focus");
    ui.inputConsumed = false;
    UIButton_Update(disabled, draw, ui, theme);
    Check(clicks == 1, "normal keyboard activation still invokes callback once");
    UICheckbox cb;
    cb.element.enabled = false;
    cb.element.focused = true;
    UICheckbox_Update(cb, draw, ui, theme);
    Check(!cb.GetChecked(), "disabled checkbox ignores keyboard toggle");
    UISlider slider;
    slider.element.rect = Rect2D(0, 0, 400, 30);
    slider.element.enabled = false;
    slider.element.focused = true;
    key[WKEY_RIGHT] = 1;
    pump(.016f);
    UISlider_Update(slider, draw, ui, theme);
    Check(slider.GetValue() == 0, "disabled slider ignores keyboard stepping");

    ConfirmDialog dialog;
    dialog.Init();
    dialog.SetActionInput(&navIn);
    clicks = 0;
    key[WKEY_RETURN] = key[WKEY_RIGHT] = 0;
    pump(.016f);
    key[WKEY_RETURN] = 1;
    pump(.016f);
    dialog.Open([&] { ++clicks; }, "Keep existing dialogs working?");
    dialog.Update(.016f);
    dialog.Render();
    Check(dialog.IsOpen() && clicks == 0, "confirmation swallows opening accept key");
    key[WKEY_RETURN] = 0;
    pump(.016f);
    dialog.Update(.016f);
    dialog.Render();
    key[WKEY_RETURN] = 1;
    pump(.016f);
    dialog.Update(.016f);
    dialog.Render();
    Check(!dialog.IsOpen() && clicks == 1, "confirmation accept closes and calls back exactly once");
    Check(UIFocusGroup::ActiveGroup() == &focus, "confirmation restores prior focus group");
    int cancels = 0;
    key[WKEY_RETURN] = 0;
    pump(.016f);
    dialog.Open([&] { ++clicks; }, "Cancel regression", [&] { ++cancels; });
    dialog.Update(.016f);
    dialog.Render();
    key[WKEY_ESCAPE] = 1;
    pump(.016f);
    dialog.Update(.016f);
    dialog.Render();
    Check(!dialog.IsOpen() && cancels == 1 && clicks == 1,
          "confirmation Escape cancels once without accepting");
    Check(UIFocusGroup::ActiveGroup() == &focus, "cancel also restores prior focus");
    key[WKEY_ESCAPE] = 0;
    pump(.016f);
    ui = UIInputState{};
    ui.mouse.pos = {20, 20};
    ui.mouse.leftDown = ui.mouse.leftPressed = true;
    UIButton_Update(disabled, draw, ui, theme);
    ui.mouse.leftDown = ui.mouse.leftPressed = false;
    ui.mouse.leftReleased = true;
    UIButton_Update(disabled, draw, ui, theme);
    ui.mouse.leftReleased = false;
    UIButton_Update(disabled, draw, ui, theme);
    Check(clicks == 2, "ordinary mouse press-release invokes callback exactly once");

    UISlider standalone;
    standalone.element.rect = Rect2D(100, 200, 400, 28);
    ui = UIInputState{};
    for (int frame = 0; frame < 8; ++frame)
        UISlider_Update(standalone, draw, ui, theme);
    Check(standalone.element.rect.x == 100 && standalone.element.rect.width == 400,
          "standalone slider preserves caller geometry across updates");

    UIInputState clippedInput;
    UIElement clippedElement;
    clippedElement.rect = Rect2D(0, 0, 100, 100);
    clippedInput.mouse.pos = {50, 50};
    {
        UIInputClipScope outerClip(clippedInput, UIRect{0, 0, 80, 80});
        UIElement_Update(clippedElement, clippedInput);
        Check(clippedElement.hovered, "point inside outer input clip remains hittable");
        {
            UIInputClipScope innerClip(clippedInput, UIRect{0, 0, 40, 40});
            UIElement_Update(clippedElement, clippedInput);
            Check(!clippedElement.hovered, "nested input clips intersect");
        }
        UIElement_Update(clippedElement, clippedInput);
        Check(clippedElement.hovered && clippedInput.hitClips.size() == 1,
              "inner input clip restores outer clip on scope exit");
    }
    UIElement_Update(clippedElement, clippedInput);
    Check(clippedElement.hovered && clippedInput.hitClips.empty(),
          "outer input clip is restored on scope exit");

    UIElement skipped, eligible;
    skipped.enabled = false;
    UIFocusGroup chain;
    bind("ui_next", WKEY_TAB);
    chain.SetActionInput(&navIn);
    chain.Add(&skipped);
    chain.Add(&eligible);
    UIElement nextEligible;
    chain.Add(&nextEligible);
    chain.SetIndex(0);
    chain.Activate();
    key[WKEY_TAB] = 1;
    pump(.016f);
    chain.Update();
    Check(!skipped.focused && eligible.focused && chain.GetIndex() == 1,
          "Tab advances once from a disabled focused entry");
    key[WKEY_TAB] = 0;
    pump(.016f);

    UIElement repairDisabled, repairEligible;
    repairDisabled.enabled = false;
    UIFocusGroup repair;
    repair.Add(&repairDisabled);
    repair.Add(&repairEligible);
    repair.SetIndex(0);
    repair.Activate();
    repair.Update();
    Check(!repairDisabled.focused && repairEligible.focused && repair.GetIndex() == 1,
          "disabled focus repairs on a frame without navigation");

    eligible.enabled = false;
    nextEligible.enabled = false;
    chain.Activate();
    chain.Update();
    Check(chain.GetIndex() == -1 && !eligible.focused,
          "all-disabled focus chain has no focused entry");

    UIScrollBox box;
    box.element.rect = Rect2D(0, 0, 100, 40);
    UIElement child;
    box.AddChild(UIBoxChildSpec::Fixed(60), [&](const Rect2D& r) {
        child.rect = r;
        UIElement_Update(child, ui);
    });
    ui.mouse.pos = {20, 50};
    ui.mouse.leftDown = ui.mouse.leftPressed = true;
    UIScrollBox_Update(box, draw, ui, theme);
    Check(!child.hovered && !child.captured_, "clipped portion of scroll child is not clickable");
    ui.mouse.pos = {20, 20};
    UIScrollBox_Update(box, draw, ui, theme);
    Check(child.hovered && child.captured_, "visible portion of scroll child still captures");
    ui.mouse.pos = {20, 50};
    ui.mouse.leftDown = false;
    ui.mouse.leftReleased = true;
    UIScrollBox_Update(box, draw, ui, theme);
    Check(!child.clicked && !child.captured_,
          "captured scroll child released outside viewport does not click");

    // ---- Scroll follows focus: layout arithmetic, not element rects ----
    {
        UIScrollBox follow;
        follow.element.rect = Rect2D(0, 0, 100, 40);
        follow.spacing = 4;
        for (int i = 0; i < 4; ++i)
            follow.AddChild(UIBoxChildSpec::Fixed(30), [](const Rect2D&) {});
        float h = 0.0f;
        Check(UIScrollBox_ChildTop(follow, 2, &h) == 68.0f && h == 30.0f,
              "scroll child top uses fixed sizes plus spacing");
        Check(UIScrollBox_ChildTop(follow, 4) < 0.0f && UIScrollBox_ChildTop(follow, -1) < 0.0f,
              "scroll child top rejects a bad index");
        Check(UIScrollBox_ScrollChildIntoView(follow, 1) && follow.GetScrollY() == 24.0f,
              "scrolling down shows the whole child at the bottom edge");
        Check(!UIScrollBox_ScrollChildIntoView(follow, 1) && follow.GetScrollY() == 24.0f,
              "an already visible child does not move the scroll");
        Check(UIScrollBox_ScrollChildIntoView(follow, 0) && follow.GetScrollY() == 0.0f,
              "scrolling up shows the child at the top edge");
        Check(UIScrollBox_ScrollChildIntoView(follow, 3) && follow.GetScrollY() == 92.0f,
              "last child scrolls to the maximum and no further");
        follow.SetScrollY(10.0f);
        Check(UIScrollBox_ScrollChildIntoView(follow, 0) && follow.GetScrollY() == 0.0f,
              "a wheel offset is only corrected when the focused child is hidden");
        UIScrollBox unsized;
        unsized.AddChild(UIBoxChildSpec::Fixed(30), [](const Rect2D&) {});
        Check(!UIScrollBox_ScrollChildIntoView(unsized, 0), "unsized viewport is left alone");
    }

    // ---- Dynamic focus chain: index survives a rebuild ----
    {
        // old: 5 head rows + 3 footer; new: 8 head rows + 3 footer
        Check(UIFocusGroup::RemapIndex(2, 5, 8, 11) == 2, "head index keeps its position");
        Check(UIFocusGroup::RemapIndex(5, 5, 8, 11) == 8, "footer index keeps its offset from the tail");
        Check(UIFocusGroup::RemapIndex(7, 5, 2, 5) == 4, "footer index follows a shrinking head");
        Check(UIFocusGroup::RemapIndex(4, 5, 2, 5) == 1, "head index clamps into a shrinking head");
        Check(UIFocusGroup::RemapIndex(-1, 5, 8, 11) == -1, "no focus stays no focus");
        Check(UIFocusGroup::RemapIndex(3, 5, 0, 3) == 0, "empty head falls on the first footer entry");
        Check(UIFocusGroup::RemapIndex(3, 5, 5, 0) == -1, "empty chain has no index");

        // Rebuild protocol: Clear while the old elements are alive, refill, restore the index.
        UIElement a, b, c, d;
        UIFocusGroup g;
        g.Add(&a); g.Add(&b); g.Add(&c);
        g.SetIndex(1); g.Activate(); g.Update();
        Check(b.focused, "chain focuses its index");
        const int saved = g.GetIndex();
        g.Clear();
        Check(!b.focused && g.Size() == 0 && g.Update() == false,
              "cleared chain is empty and ticks harmlessly");
        g.Add(&a); g.Add(&b); g.Add(&d); g.Add(&c);
        g.SetIndex(UIFocusGroup::RemapIndex(saved, 2, 3, g.Size()));
        g.Update();
        Check(g.GetIndex() == 1 && b.focused, "refilled chain keeps focus on the same index");
    }

    // Confirm dialog geometry follows the host canvas. The default-canvas rect
    // was recorded from the code before the canvas became a host setting.
    {
        auto boxRect = [&](Rect2D& out) {
            s_hostDraw.Clear();
            dialog.Render();
            for (const auto& c : s_hostDraw.Commands())
                if (c.type == UIDrawCommandType::Border) { out = c.border.rect; return true; }
            return false;
        };
        auto near = [](float x, float y) { return std::fabs(x - y) < 0.01f; };
        Rect2D box;
        dialog.Open([] {}, "Canvas check");
        dialog.Update(.016f);
        Check(boxRect(box) && near(box.x, 796.f) && near(box.y, 462.8f) &&
              near(box.width, 328.f) && near(box.height, 154.4f),
              "confirm dialog box keeps its 1920x1080 rect on the default canvas");
        dialog.Close();

        UIRetainedHost small = UIRetainedHost_Get();
        small.canvas = Vec2(1280.f, 720.f);
        UIRetainedHost_Set(small);
        dialog.Open([] {}, "Canvas check");
        dialog.Update(.016f);
        Check(boxRect(box) && near(box.x + box.width * .5f, 640.f) && near(box.y + box.height * .5f, 360.f),
              "confirm dialog box is centred on a 1280x720 canvas");
        Check(box.x >= 0.f && box.y >= 0.f && box.x + box.width <= 1280.01f && box.y + box.height <= 720.01f,
              "confirm dialog box lies inside the 1280x720 canvas");

        // The canvas changing while the dialog is open re-centres it on the next Render.
        small.canvas = Vec2(1000.f, 600.f);
        UIRetainedHost_Set(small);
        Check(boxRect(box) && near(box.x + box.width * .5f, 500.f) && near(box.y + box.height * .5f, 300.f),
              "open confirm dialog re-centres when the host canvas changes");
        dialog.Close();

        // No host wired: Render does nothing and does not crash.
        UIRetainedHost_Set(UIRetainedHost{});
        dialog.Open([] {}, "Unwired");
        s_hostDraw.Clear();
        dialog.Update(.016f);
        dialog.Render();
        Check(dialog.IsOpen() && s_hostDraw.Commands().empty(), "confirm dialog with an unwired host draws nothing");
        dialog.Close();
        UIRetainedHost_Set({ &s_hostDraw, &s_hostInput, &s_hostFonts, Vec2(1920.f, 1080.f) });
    }

    std::printf("UI behavior tests: %d failure(s)\n", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
