// SPDX-License-Identifier: MIT
// Navigation without the input mapper: the GUI reads the ui_* actions only from
// UIInputState::actionNav. The InputMapper is linked for the adapter cases only.
#define WINFONT_IMPLEMENTATION
#include "joystick.h"   // JOYSTICK_INFO for the platform stubs below
#include "ui_context.h"
#include "ui_focus_group.h"
#include "ui_text_input.h"
#include "ui_input_mapper_adapter.h"
#include "input_mapper.h"
#include <cstdio>
#include <cstdlib>

ScreenTheme g_screenTheme;
UIDrawList g_uiDrawList;
UIInputState g_uiInput;
UITheme g_uiTheme = MakeDefaultUITheme();
UIFontSet g_uiFonts;
unsigned char key[256]{};
int mouse_b = 0;
int num_joysticks = 0;
JOYSTICK_INFO joy[MAX_JOYSTICKS]{};
int poll_joystick() { return 0; }
long GetMouseWheel() { return 0; }
bool UIAtlas_FindRegion(const std::string&, const std::string&, UIAtlasRegion&) { return false; }
class TestFontBackend : public winfont::IFontBackend {
public:
    AtlasId CreateAtlas(const uint8_t*, int, int) override { return 1; }
    void DestroyAtlas(AtlasId) override {}
    void BindAtlas(AtlasId) override {}
    void BeginPass(const winfont::Mat4&, AtlasId) override {}
    void DrawGeometry(const winfont::FontVertex*, size_t) override {}
    void EndPass() override {}
    void SetScissor(int, int, int, int) override {}
    void DisableScissor() override {}
};

static int failures = 0;
static void Check(bool ok, const char* name) {
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) ++failures;
}

static int hookCalls = 0;
static bool hookLast = false;
static void RecordHook(bool suppressed) { ++hookCalls; hookLast = suppressed; }

// Mirrors UIInputState::BeginFrame's drain of the raw navigation queue.
static void PushRaw(UIInputState& in, UINavigationKey k) {
    UINavigationEvents::Clear();
    UINavigationEvents::Push(k, false);
    UINavigationEvents::DrainFrame(in.pressedNavigationKeys, in.navigationEdges);
    in.navigationEdgesAvailable = true;
}

int main(int argc, char** argv) {
    winfont::SetDefaultBackend(new TestFontBackend());
    if (argc != 2 || !Font_Init(Font_GetDefaultHandle(), 18, argv[1])) return 2;
    g_uiFonts.ui = Font_GetDefaultHandle();

    // ---- UIFocusGroup reads only the action fields ----
    {
        UIElement a, b, c;
        UIInputState in;
        UIFocusGroup group;
        group.SetActionInput(&in);
        group.SetOrientation(UIFocusGroup::Orientation::Vertical);
        group.Add(&a); group.Add(&b); group.Add(&c);
        group.SetIndex(0); group.Activate();

        PushRaw(in, UINavigationKey::Down);
        group.Update();
        Check(group.GetIndex() == 0, "a raw Down key does not move a focus group");

        in = UIInputState{};
        in.actionNav.pressed[(int)UIActionKey::Down] = true;
        group.Update();
        Check(group.GetIndex() == 1, "the Down action moves a focus group by one");
        Check(UIFocusGroup::WasDownPressed() && !UIFocusGroup::WasUpPressed(),
              "static helpers read the active group's action fields");

        in = UIInputState{};
        group.Update();
        Check(group.GetIndex() == 1 && !UIFocusGroup::WasDownPressed(), "no action, no movement");

        // Back: only the action counts, never a raw Backspace.
        PushRaw(in, UINavigationKey::Back);
        in.pressedEditKeys = { 0x08 };
        group.Update();
        Check(!UIFocusGroup::WasBackPressed(), "a raw Backspace is not a focus group back");
        in = UIInputState{};
        in.actionNav.pressed[(int)UIActionKey::Back] = true;
        group.Update();
        Check(UIFocusGroup::WasBackPressed(), "the Back action triggers a focus group back");

        // Opt-in repeat reads the held fields.
        in = UIInputState{};
        group.SetNavigationRepeatEnabled(true);
        group.SetIndex(0);
        in.actionNav.down[(int)UIActionKey::Down] = true;
        in.actionNav.pressed[(int)UIActionKey::Down] = true;
        group.Update(.01f);
        Check(group.GetIndex() == 1, "repeat starts from the held Down action");
        in.actionNav.pressed[(int)UIActionKey::Down] = false;
        group.Update(.5f);
        Check(group.GetIndex() == 2, "repeat continues from the held Down action");
        group.SetNavigationRepeatEnabled(false);

        group.SetActionInput(nullptr);
        in.actionNav.pressed[(int)UIActionKey::Down] = true;
        const int before = group.GetIndex();
        group.Update();
        Check(group.GetIndex() == before && !UIFocusGroup::WasDownPressed(),
              "an unwired focus group does nothing and does not crash");
    }

    // ---- Nothing installed: empty actionNav ----
    {
        UIInputMapperAdapter_Install(nullptr);
        UIInputState input;
        UIInputMapperAdapter_Fill(input);
        UIContext ui;
        ui.Bind(input, g_uiTheme, g_uiFonts);
        const Rect2D window(0, 0, 600, 500);
        auto begin = [&] { ui.Begin(1.f / 60); ui.BeginWindow("Test", window); };
        auto end = [&] { ui.EndWindow(); ui.End(); };
        begin(); ui.Button("First"); const UIId first = ui.LastItemId(); ui.Button("Second"); const UIId second = ui.LastItemId(); end();
        ui.SetFocus(first);
        PushRaw(input, UINavigationKey::Down);
        begin(); ui.Button("First"); ui.Button("Second");
        Check(ui.FocusedId() == second, "with no adapter a context still moves focus on a raw Down key"); end();

        // The Back action is Cancel inside a context.
        input = UIInputState{};
        begin(); ui.Button("Anchor"); const UIId popup = ui.GetId("Popup"); ui.OpenPopup(popup);
        if (ui.BeginPopup(popup)) { ui.Button("Inside"); ui.EndPopup(); } end();
        input = UIInputState{};
        begin(); if (ui.BeginPopup(popup)) ui.EndPopup(); end();
        Check(ui.IsPopupOpen(popup), "a popup stays open without a key");
        input = UIInputState{};
        input.actionNav.pressed[(int)UIActionKey::Back] = true;
        begin(); Check(ui.PopupCount() == 0, "the Back action closes the topmost popup"); end();

        // Action navigation off: only raw keys.
        input = UIInputState{};
        begin(); ui.Button("First"); ui.Button("Second"); end();
        ui.SetFocus(first);
        ui.SetActionNavigation(false);
        input.actionNav.pressed[(int)UIActionKey::Down] = true;
        begin(); ui.Button("First"); ui.Button("Second");
        Check(ui.FocusedId() == first, "SetActionNavigation(false) ignores the action fields"); end();
        PushRaw(input, UINavigationKey::Down);
        input.actionNav = UIActionNav{};
        begin(); ui.Button("First"); ui.Button("Second");
        Check(ui.FocusedId() == second, "SetActionNavigation(false) keeps raw keys working"); end();
        ui.SetActionNavigation(true);
        input = UIInputState{};
        ui.SetFocus(first);
        input.actionNav.pressed[(int)UIActionKey::Down] = true;
        begin(); ui.Button("First"); ui.Button("Second");
        Check(ui.FocusedId() == second, "the Down action moves context focus when enabled"); end();

        // Backspace edits a focused text field and does not dismiss its popup.
        input = UIInputState{};
        begin(); auto editing = ui.GetId("Editing popup"); ui.OpenPopup(editing); ui.BeginPopupModal(editing, "Editor");
        std::string text = "abc"; ui.InputText("Text", text); const UIId textId = ui.LastItemId(); ui.EndPopup(); end();
        input = UIInputState{}; ui.SetFocus(textId);
        input.pressedNavigationKeys = { UINavigationKey::Back };
        input.textEvents = { {UITextInputEvents::EventType::EditKey, 0x23}, {UITextInputEvents::EventType::EditKey, 0x08} };
        begin(); bool open = ui.BeginPopupModal(editing, "Editor");
        if (open) { ui.InputText("Text", text); ui.EndPopup(); }
        Check(open && text == "ab", "a raw Backspace edits a focused text field without closing its popup"); end();
        input = UIInputState{};
        input.actionNav.pressed[(int)UIActionKey::Back] = true;
        begin(); Check(ui.PopupCount() == 0, "the Back action still cancels while a text field is focused"); end();
    }

    // ---- Suppression hook ----
    {
        UITextInputState state;
        UITextInputStyle style;
        UIInputState in;
        const Rect2D rect(0, 0, 200, 30);
        in.mouse.pos = { 10, 10 };
        in.mouse.leftPressed = in.mouse.leftDown = true;

        UIInput_SetNavSuppressHook(nullptr);
        UITextInputHandleInput(state, in, rect, Font_GetDefaultHandle(), .016f, true, style, g_uiTheme);
        Check(state.focused && UIInput_NavSuppressed(), "focus with no hook installed stores the flag and does not crash");
        UITextInputState other;
        in.mouse.pos = { 500, 500 };
        UITextInputHandleInput(state, in, rect, Font_GetDefaultHandle(), .016f, true, style, g_uiTheme);
        Check(!state.focused && !UIInput_NavSuppressed(), "focus loss with no hook clears the flag");

        UIInput_SetNavSuppressHook(&RecordHook);
        hookCalls = 0; hookLast = false;
        in.mouse.pos = { 10, 10 };
        UITextInputHandleInput(state, in, rect, Font_GetDefaultHandle(), .016f, true, style, g_uiTheme);
        Check(state.focused && hookCalls >= 1 && hookLast, "gaining focus calls the hook with true in the same call");
        hookCalls = 0;
        in.mouse.pos = { 500, 500 };
        UITextInputHandleInput(state, in, rect, Font_GetDefaultHandle(), .016f, true, style, g_uiTheme);
        Check(!state.focused && hookCalls >= 1 && !hookLast, "losing focus calls the hook with false in the same call");

        // Not opted in, or a context-managed field: the hook is never touched.
        hookCalls = 0;
        in.mouse.pos = { 10, 10 };
        UITextInputHandleInput(state, in, rect, Font_GetDefaultHandle(), .016f, false, style, g_uiTheme);
        Check(state.focused && hookCalls == 0, "suppressNavigation=false never calls the hook");
        UITextInputState managed;
        UITextInputHandleInput(managed, in, rect, Font_GetDefaultHandle(), .016f, true, style, g_uiTheme, false);
        Check(managed.focused && hookCalls == 0, "manageGlobalFocus=false never calls the hook");
        UIInput_SetNavSuppressHook(nullptr);
        UITextInputEvents::Clear();
        UIInput_SetNavSuppressed(false);
    }

    // ---- Adapter against a real InputMapper ----
    {
        static const InputActionSpec specs[] = {
            { "ui_up",   "ui", "Up",   false, "" },
            { "ui_down", "ui", "Down", false, "key:down,pad*:dpaddown" },
        };
        InputMapper mapper; mapper.Initialize(1); mapper.RegisterActions(specs, 2);
        UIInputMapperAdapter_Install(&mapper);
        UIInputState in;
        InputSnapshot neutral, upKey, downKey, downPad;
        upKey.key[0x26] = true;
        downKey.key[0x28] = true;
        for (InputSnapshot* s : { &neutral, &upKey, &downKey, &downPad })
        {
            s->pad[0].connected = true; s->pad[0].isGamepad = true; s->pad[0].id = "TEST:0";
        }
        downPad.pad[0].button[11] = true;   // dpad down
        auto step = [&](const InputSnapshot& s) { mapper.Update(s, .016f); UIInputMapperAdapter_Fill(in); };

        step(neutral); step(neutral);
        step(upKey);
        Check(!in.ActionPressed(UIActionKey::Up), "an action with no binding is never pressed");
        step(neutral);
        step(downKey);
        Check(in.ActionPressed(UIActionKey::Down) && in.ActionDown(UIActionKey::Down),
              "a bound key gives pressed and down through the adapter");
        step(downKey);
        Check(!in.ActionPressed(UIActionKey::Down) && in.ActionDown(UIActionKey::Down),
              "a held key is down but not pressed again");
        step(neutral);
        step(downPad);
        Check(in.ActionPressed(UIActionKey::Down), "the pad binding gives the Down action");
        step(neutral);

        // Suppression reaches the mapper through the hook: keyboard stops, pad does not.
        UIInput_SetNavSuppressed(true);
        Check(mapper.IsSuppressed(), "the adapter forwards suppression to the mapper at once");
        step(neutral);
        step(downKey);
        Check(!in.ActionPressed(UIActionKey::Down), "while suppressed a keyboard press no longer gives the action");
        step(neutral);
        step(downPad);
        Check(in.ActionPressed(UIActionKey::Down), "while suppressed a pad press still gives the action");
        step(neutral);
        UIInput_SetNavSuppressed(false);
        Check(!mapper.IsSuppressed(), "clearing suppression reaches the mapper at once");
        step(neutral);
        step(downKey);
        Check(in.ActionPressed(UIActionKey::Down), "after suppression ends the keyboard works again");

        UIInputMapperAdapter_Install(nullptr);
        UIInputMapperAdapter_Fill(in);
        Check(!in.ActionDown(UIActionKey::Down) && !in.ActionPressed(UIActionKey::Down),
              "with the adapter uninstalled the fields are cleared");
        UIInput_SetNavSuppressed(true);
        Check(UIInput_NavSuppressed(), "the flag is stored with no hook installed");
        UIInput_SetNavSuppressed(false);
    }

    std::printf("UI action nav tests: %d failure(s)\n", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
