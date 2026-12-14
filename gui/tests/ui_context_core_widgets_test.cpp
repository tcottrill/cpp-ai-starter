// SPDX-License-Identifier: MIT
#define WINFONT_IMPLEMENTATION
#include "joystick.h"   // JOYSTICK_INFO for the platform stubs below
#include "ui_context.h"
#include "ui_text_input.h"
#include "ui_tooltip.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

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
class TestFontBackend : public winfont::IFontBackend
{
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
namespace
{
    int checks = 0;
    int failures = 0;
    void Check(bool result, const char* name)
    {
        ++checks;
        if (!result) ++failures;
        std::printf("%s: %s\n", result ? "PASS" : "FAIL", name);
    }
    bool Near(float a, float b) { return std::abs(a - b) < .01f; }
    struct Fixture
    {
        UIContext ui;
        UIInputState input;
        Fixture() { ui.Bind(input, g_uiTheme, g_uiFonts); }
        void Begin(float dt = .016f)
        {
            ui.Begin(dt);
            ui.BeginWindow("Core", Rect2D(0, 0, 700, 650));
        }
        void End() { ui.EndWindow(); ui.End(); }
        void Reset() { input = UIInputState{}; }
        void At(const Rect2D& rect)
        {
            input.mouse.pos = { static_cast<int>(rect.x + rect.width * .5f),
                                static_cast<int>(rect.y + rect.height * .5f) };
        }
        void Key(UIId id, UINavigationKey key)
        {
            Reset();
            ui.SetFocus(id);
            input.pressedNavigationKeys = { key };
        }
    };
    bool HasText(const UIContext& unused, UIDrawList& draw, const char* text)
    {
        for (const auto& cmd : draw.Commands())
            if (cmd.type == UIDrawCommandType::Text && cmd.text.text == text) return true;
        return false;
    }
    void Trees()
    {
        Fixture f;
        f.Begin();
        Check(!f.ui.TreeNode("Tree"), "tree initially closed");
        const UIId tree = f.ui.LastItemId();
        const Rect2D treeRect = f.ui.LastItemRect();
        Check(f.ui.CollapsingHeader("Header", true), "header honors default open");
        const UIId header = f.ui.LastItemId();
        f.End();
        f.Key(tree, UINavigationKey::Right);
        f.Begin();
        const bool open = f.ui.TreeNode("Tree");
        Check(open && f.ui.FocusedId() == tree, "Right expands tree without moving focus");
        if (open)
        {
            f.ui.Button("Child");
            Check(f.ui.LastItemRect().x > treeRect.x, "tree indents children");
            f.ui.TreePop();
        }
        f.ui.Button("Sibling");
        Check(Near(f.ui.LastItemRect().x, treeRect.x), "TreePop restores indent");
        f.ui.CollapsingHeader("Header", true);
        f.End();
        f.Reset();
        f.Begin();
        Check(f.ui.TreeNode("Tree"), "tree open state persists");
        f.ui.TreePop();
        f.ui.CollapsingHeader("Header", true);
        f.End();
        f.Key(tree, UINavigationKey::Left);
        f.Begin();
        Check(!f.ui.TreeNode("Tree") && f.ui.FocusedId() == tree,
            "Left collapses tree without moving focus");
        f.ui.CollapsingHeader("Header", true);
        f.End();
        f.Key(header, UINavigationKey::Accept);
        f.Begin();
        f.ui.TreeNode("Tree");
        Check(!f.ui.CollapsingHeader("Header", true), "header can collapse after default open");
        f.End();
    }
    void LabelColumnsAndFloatingFill()
    {
        Fixture f;
        float a = .5f, b = .5f;
        f.Begin();
        f.ui.SliderFloat("x", a, 0.f, 1.f);
        const float measuredShort = f.ui.LastItemRect().x;
        f.ui.PushLabelWidth(200.f);
        f.ui.SliderFloat("x", a, 0.f, 1.f);
        const float alignedShort = f.ui.LastItemRect().x;
        f.ui.SliderFloat("a much longer label", b, 0.f, 1.f);
        const float alignedLong = f.ui.LastItemRect().x;
        f.ui.PopLabelWidth();
        f.End();
        Check(Near(alignedShort, alignedLong) && alignedShort > measuredShort,
            "pushed label width lines up fields with different labels");

        // Popups and flagged windows use the floating fill, not the panel fill.
        auto backingFill = [&](UIDrawLayer level) {
            for (const auto& cmd : f.ui.DrawList().Commands())
                if (cmd.type == UIDrawCommandType::Rect && cmd.stackLevel == level &&
                    cmd.rect.layer == UIDrawLayer::PanelBack)
                    return cmd.rect.style.fillColor;
            return Vec4(-1, -1, -1, -1);
        };
        const Vec4 panel = g_uiTheme.panel.colors.normalFill;
        const Vec4 floating = UITheme_FloatingFill(g_uiTheme);
        const UIId popup = f.ui.GetId("Fill popup");
        f.Begin(); f.ui.Button("Fill anchor"); f.ui.OpenPopup(popup); f.End();
        for (int frame = 0; frame < 2; ++frame)  // first frame only measures
        {
            f.Reset();
            f.Begin(); f.ui.Button("Fill anchor");
            if (f.ui.BeginPopup(popup)) { f.ui.Button("Inside"); f.ui.EndPopup(); }
            f.End();
        }
        const Vec4 popupFill = backingFill(UIDrawLayer::Overlay);
        Check(popupFill.w == 1.f && popupFill.x == floating.x && popupFill.x != panel.x,
            "popup backing uses the opaque floating fill");
        f.Reset();
        f.ui.Begin(.016f);
        f.ui.BeginWindow("Floating fill", Rect2D(800, 100, 300, 200), UIWindow_Movable);
        f.ui.EndWindow();
        f.ui.End();
        Check(backingFill(UIDrawLayer::Content).x == floating.x, "movable window backing uses the floating fill");
        UITheme custom = g_uiTheme;
        custom.overlay.floatingFill = Vec4(.1f, .2f, .3f, 1.f);
        Check(UITheme_FloatingFill(custom).y == .2f, "theme floatingFill overrides the derived fill");
    }
    void Multiline()
    {
        Fixture f;
        std::string notes = "first";
        f.Begin();
        f.ui.InputTextMultiline("Notes", notes, Vec2(-1, 120));
        const Rect2D box = f.ui.LastItemRect();
        const bool labelled = HasText(f.ui, f.ui.DrawList(), "Notes");
        f.End();
        Check(labelled && box.height == 120 && box.width > 300 && box.x + box.width <= 700,
            "multiline fills the content width at the requested height, label above");
        f.Reset(); f.At(box); f.input.mouse.leftPressed = f.input.mouse.leftDown = true;
        f.Begin(); f.ui.InputTextMultiline("Notes", notes, Vec2(-1, 120)); f.End();
        f.Reset();
        f.input.textEvents = { { UITextInputEvents::EventType::EditKey, UIEditKey::End },
            { UITextInputEvents::EventType::EditKey, UIEditKey::Enter },
            { UITextInputEvents::EventType::Character, 's' } };
        f.Begin();
        const bool changed = f.ui.InputTextMultiline("Notes", notes, Vec2(-1, 120));
        f.End();
        Check(changed && notes == "first\ns", "multiline Enter inserts a newline into the bound text");
        notes = "replaced";
        f.Reset(); f.Begin(); f.ui.InputTextMultiline("Notes", notes, Vec2(-1, 120)); f.End();
        Check(notes == "replaced", "external change to the bound text is kept");
    }
    void RadioAndImages()
    {
        Fixture f;
        int value = 1;
        f.Begin();
        f.ui.RadioButton("One", value, 1);
        f.ui.RadioButton("Two", value, 2);
        const UIId two = f.ui.LastItemId();
        f.End();
        f.Key(two, UINavigationKey::Accept);
        f.Begin();
        f.ui.RadioButton("One", value, 1);
        Check(f.ui.RadioButton("Two", value, 2) && value == 2, "radio changes exclusive integer value");
        f.End();
        f.Reset();
        f.Begin();
        const UITextureId image = 1;
        f.ui.Image(image, Vec2(80, 40), Vec4(.1f, .2f, .8f, .9f), Vec4(.5f, .6f, .7f, .8f));
        const auto rect = f.ui.LastItemRect();
        const auto& cmd = f.ui.DrawList().Commands().back();
        Check(Near(rect.width, 80) && Near(rect.height, 40) &&
            cmd.type == UIDrawCommandType::SpriteRect && cmd.spriteRect.texture == image &&
            Near(cmd.spriteRect.uv.y, .2f) && Near(cmd.spriteRect.tint.w, .8f),
            "image forwards size texture UV and tint to shared draw command");
        f.ui.ImageButton("Picture", image, Vec2(64, 32));
        const UIId button = f.ui.LastItemId();
        const Rect2D buttonRect = f.ui.LastItemRect();
        f.End();
        f.Reset();
        f.Begin();
        f.ui.ImageButton("Picture", image, Vec2(64, 32));
        const Rect2D stableButtonRect = f.ui.LastItemRect();
        f.End();
        f.Reset();
        f.At(stableButtonRect);
        f.input.mouse.leftPressed = f.input.mouse.leftDown = true;
        f.Begin();
        Check(!f.ui.ImageButton("Picture", image, Vec2(64, 32)), "image button captures press");
        f.End();
        f.Reset();
        f.At(stableButtonRect);
        f.input.mouse.leftReleased = true;
        f.Begin();
        Check(f.ui.ImageButton("Picture", image, Vec2(64, 32)), "image button mouse release activates");
        f.End();
        f.Key(button, UINavigationKey::Accept);
        f.Begin();
        Check(f.ui.ImageButton("Picture", image, Vec2(64, 32)), "image button semantic Accept activates");
        f.End();
    }
    void Lists()
    {
        Fixture f;
        std::vector<int> selection;
        Rect2D rows[6];
        UIId ids[6];
        auto list = [&]
        {
            if (f.ui.BeginListBox("Choices", Vec2(300, 250)))
            {
                for (int i = 0; i < 6; ++i)
                {
                    f.ui.MultiSelect(("Choice " + std::to_string(i)).c_str(), i, selection);
                    rows[i] = f.ui.LastItemRect();
                    ids[i] = f.ui.LastItemId();
                }
                f.ui.EndListBox();
            }
        };
        f.Begin(); list(); f.End();
        auto click = [&](int row, unsigned mods)
        {
            const Rect2D target = rows[row];
            f.Reset(); f.At(target); f.input.keyMods = mods;
            f.input.mouse.leftPressed = f.input.mouse.leftDown = true;
            f.Begin(); list(); f.End();
            f.Reset(); f.At(target); f.input.keyMods = mods;
            f.input.mouse.leftReleased = true;
            f.Begin(); list(); f.End();
        };
        click(1, 0);
        Check(selection == std::vector<int>{1}, "list click selects one");
        click(3, UI_KEYMOD_CTRL);
        Check(selection == std::vector<int>({1, 3}), "Ctrl click adds selection");
        click(1, UI_KEYMOD_CTRL);
        Check(selection == std::vector<int>{3}, "Ctrl click toggles selection off");
        click(4, UI_KEYMOD_SHIFT);
        Check(selection == std::vector<int>({1, 2, 3, 4}), "Shift click selects range from anchor");
        f.Key(ids[4], UINavigationKey::Down);
        f.input.keyMods = UI_KEYMOD_SHIFT;
        f.Begin(); list(); f.End();
        Check(selection == std::vector<int>({1, 2, 3, 4, 5}), "Shift Down extends list range");
        f.Key(ids[5], UINavigationKey::Up);
        f.input.keyMods = UI_KEYMOD_SHIFT;
        f.Begin(); list(); f.End();
        Check(selection == std::vector<int>({1, 2, 3, 4}), "Shift Up shrinks list range");
    }
    void Tabs()
    {
        Fixture f;
        bool first = false, second = false;
        UIId firstId = 0, secondId = 0;
        Rect2D firstRect, secondRect;
        auto tabs = [&]
        {
            if (f.ui.BeginTabBar("Pages"))
            {
                first = f.ui.BeginTabItem("First");
                firstId = f.ui.LastItemId();
                firstRect = f.ui.LastItemRect();
                if (first) { f.ui.Label("First page"); f.ui.EndTabItem(); }
                second = f.ui.BeginTabItem("Second");
                secondId = f.ui.LastItemId();
                secondRect = f.ui.LastItemRect();
                if (second) { f.ui.Label("Second page"); f.ui.EndTabItem(); }
                f.ui.EndTabBar();
            }
        };
        f.Begin(); tabs(); f.End();
        Check(first && !second, "first tab selected by default");
        f.Key(secondId, UINavigationKey::Accept);
        f.Begin(); tabs(); f.End();
        Check(!first && second, "Accept selects focused tab");
        f.Reset();
        f.Begin(); tabs(); f.End();
        Check(!first && second, "tab selection persists");
        f.Key(secondId, UINavigationKey::Left);
        f.Begin(); tabs(); f.End();
        Check(first && !second && f.ui.FocusedId() == firstId, "Left switches tabs");
        Check(Near(firstRect.y, secondRect.y) && secondRect.x > firstRect.x,
            "tab heads share a horizontal strip above content");
        f.Reset(); f.At(secondRect);
        f.input.mouse.leftPressed = f.input.mouse.leftDown = true;
        f.Begin(); tabs(); f.End();
        f.Reset(); f.At(secondRect); f.input.mouse.leftReleased = true;
        f.Begin(); tabs(); f.End();
        Check(!first && second, "mouse tab activation submits only newly selected content");
    }
    void ScrollingMultiSelect()
    {
        const auto& padding = g_uiTheme.button.padding;
        const float height = (std::max)(g_uiTheme.button.height,
            Font_MeasureTextHeightScaled(g_uiFonts.ui, "Ag", 1.f) + padding.top + padding.bottom);
        const float stride = height + g_uiTheme.row.gap;
        for (bool clipped : { true, false })
        {
            Fixture f;
            std::vector<int> selection;
            UIId ids[30]{};
            Rect2D rows[30];
            Rect2D viewport;
            int first = 0, last = 0;
            auto list = [&]
            {
                f.ui.BeginListBox("Scrolling choices", Vec2(300.f, stride * 8));
                for (int i = 0; i < 30; ++i)
                    ids[i] = f.ui.GetId(("Virtual " + std::to_string(i)).c_str());
                const auto range = clipped ? f.ui.ClipList(30, stride) : UIContext::ListClipper{ 0, 30 };
                first = range.begin;
                last = range.end;
                for (int i = range.begin; i < range.end; ++i)
                {
                    f.ui.MultiSelect(("Virtual " + std::to_string(i)).c_str(), i, selection);
                    rows[i] = f.ui.LastItemRect();
                }
                if (clipped) f.ui.EndList(30, stride);
                f.ui.EndListBox();
                viewport = f.ui.LastItemRect();
            };
            f.Begin(); list(); f.End();
            const float viewportTop = rows[0].y;
            const float viewportBottom = viewportTop + stride * 8;
            f.Key(ids[7], UINavigationKey::Accept);
            f.Begin(); list(); f.End();
            f.Key(ids[7], UINavigationKey::Down);
            f.input.keyMods = UI_KEYMOD_SHIFT;
            f.Begin(); list(); f.End();
            Check(selection == std::vector<int>({7, 8}) && f.ui.FocusedId() == ids[8],
                clipped ? "clipped Shift Down reveals next logical row without wrapping" :
                    "unclipped Shift Down extends logical range");
            Check(rows[8].y + height <= viewportBottom + .01f && (!clipped || (first <= 8 && last > 8)),
                clipped ? "clipper submits newly focused row in same frame" :
                    "unclipped keyboard focus scrolls into view");
            for (int i = 9; i <= 19; ++i)
            {
                f.Key(ids[i - 1], UINavigationKey::Down);
                f.input.keyMods = UI_KEYMOD_SHIFT;
                f.Begin(); list(); f.End();
            }
            Check(selection.size() == 13 && selection.front() == 7 && selection.back() == 19 &&
                f.ui.FocusedId() == ids[19] && rows[19].y + height <= viewportBottom + .01f,
                clipped ? "clipped Shift Down crosses multiple viewports" :
                    "unclipped Shift Down crosses multiple viewports");
            f.Key(ids[19], UINavigationKey::Up);
            f.input.keyMods = UI_KEYMOD_SHIFT;
            f.Begin(); list(); f.End();
            Check(selection.size() == 12 && selection.back() == 18 && f.ui.FocusedId() == ids[18],
                clipped ? "clipped Shift Up shrinks range from stable anchor" :
                    "unclipped Shift Up shrinks range from stable anchor");
            for (int i = 17; i >= 2; --i)
            {
                f.Key(ids[i + 1], UINavigationKey::Up);
                f.input.keyMods = UI_KEYMOD_SHIFT;
                f.Begin(); list(); f.End();
            }
            Check(selection == std::vector<int>({2, 3, 4, 5, 6, 7}) &&
                f.ui.FocusedId() == ids[2] && rows[2].y >= viewportTop - .01f && (!clipped || first <= 2),
                clipped ? "clipped Shift Up reveals earlier viewport" :
                    "unclipped Shift Up reveals earlier viewport");
            for (int i = 3; i <= 10; ++i)
            {
                f.Key(ids[i - 1], UINavigationKey::Down);
                f.Begin(); list(); f.End();
            }
            Check(f.ui.FocusedId() == ids[10] && rows[10].y + height <= viewportBottom + .01f &&
                selection == std::vector<int>({2, 3, 4, 5, 6, 7}),
                clipped ? "clipped plain Down reveals focus without changing selection" :
                    "unclipped plain Down reveals focus without changing selection");
        }
        Fixture plain;
        UIId plainIds[3];
        auto simple = [&]
        {
            plain.ui.BeginListBox("Plain choices", Vec2(300, 200));
            for (int i = 0; i < 3; ++i)
            {
                plain.ui.Selectable(("Plain " + std::to_string(i)).c_str());
                plainIds[i] = plain.ui.LastItemId();
            }
            plain.ui.EndListBox();
        };
        plain.Begin(); simple(); plain.End();
        plain.Key(plainIds[0], UINavigationKey::Down);
        plain.Begin(); simple(); plain.End();
        Check(plain.ui.FocusedId() == plainIds[1], "plain Selectable list retains ordinary submission navigation");
    }
    void Combo()
    {
        Fixture f;
        std::vector<std::string> items;
        for (int i = 0; i < 30; ++i) items.push_back("Option " + std::to_string(i));
        int selected = 25;
        f.Begin();
        f.ui.Combo("Choose", selected, items);
        const UIId combo = f.ui.LastItemId();
        const float comboWidth = f.ui.LastItemRect().width;
        f.End();
        f.Key(combo, UINavigationKey::Accept);
        f.Begin(); f.ui.Combo("Choose", selected, items); f.End();
        Check(f.ui.PopupCount() == 1, "combo opens on existing popup stack");
        Check(!HasText(f.ui, f.ui.DrawList(), "Option 24"), "combo first frame remains hidden for measuring");
        f.Reset();
        f.Begin(); f.ui.Combo("Choose", selected, items); f.End();
        Check(HasText(f.ui, f.ui.DrawList(), "Option 25"), "combo scrolls current item into view");
        bool wideEnough = false;
        for (const auto& cmd : f.ui.DrawList().Commands())
            if (cmd.type == UIDrawCommandType::Rect && cmd.stackLevel == UIDrawLayer::Overlay &&
                cmd.rect.layer == UIDrawLayer::PanelBack) wideEnough = cmd.rect.rect.width >= comboWidth;
        Check(wideEnough, "combo popup is at least as wide as its anchor");
        int submitted = 0;
        for (const auto& cmd : f.ui.DrawList().Commands())
            if (cmd.type == UIDrawCommandType::Text && cmd.text.text.find("Option ") == 0) ++submitted;
        Check(submitted <= 10, "long combo clips submission to about eight rows");
        f.Reset(); f.input.pressedNavigationKeys = { UINavigationKey::Down };
        f.Begin(); f.ui.Combo("Choose", selected, items); f.End();
        f.Reset(); f.input.pressedNavigationKeys = { UINavigationKey::Accept };
        f.Begin();
        Check(f.ui.Combo("Choose", selected, items) && selected == 26,
            "combo Down and Accept choose next item");
        f.End();
        Check(f.ui.PopupCount() == 0, "combo selection closes popup");
        f.Key(combo, UINavigationKey::Accept);
        f.Begin(); f.ui.Combo("Choose", selected, items); f.End();
        f.Reset(); f.input.pressedNavigationKeys = { UINavigationKey::Cancel };
        f.Begin(); f.ui.Combo("Choose", selected, items); f.End();
        Check(f.ui.PopupCount() == 0 && selected == 26, "Cancel closes combo without changing selection");
        f.Key(combo, UINavigationKey::Accept);
        f.Begin(); f.ui.Combo("Choose", selected, items); f.End();
        f.Reset(); f.Begin(); f.ui.Combo("Choose", selected, items); f.End();
        for (int i = 0; i < 20; ++i)
        {
            f.Reset(); f.input.pressedNavigationKeys = { UINavigationKey::Up };
            f.Begin(); f.ui.Combo("Choose", selected, items); f.End();
        }
        Check(HasText(f.ui, f.ui.DrawList(), "Option 6"),
            "combo navigation scrolls focused candidate across clipped boundaries");
        f.Reset(); f.input.pressedNavigationKeys = { UINavigationKey::Accept };
        f.Begin();
        Check(f.ui.Combo("Choose", selected, items) && selected == 6,
            "combo accepts candidate reached beyond initial visible rows");
        f.End();
        f.Key(combo, UINavigationKey::Accept);
        f.Begin(); f.ui.Combo("Choose", selected, items); f.End();
        f.Reset(); f.Begin(); f.ui.Combo("Choose", selected, items); f.End();
        Rect2D option;
        for (const auto& cmd : f.ui.DrawList().Commands())
            if (cmd.type == UIDrawCommandType::Text && cmd.text.text == "Option 7") option = cmd.text.rect;
        f.Reset(); f.At(option); f.input.mouse.leftPressed = f.input.mouse.leftDown = true;
        f.Begin(); f.ui.Combo("Choose", selected, items); f.End();
        f.Reset(); f.At(option); f.input.mouse.leftReleased = true;
        f.Begin();
        Check(f.ui.Combo("Choose", selected, items) && selected == 7 && f.ui.PopupCount() == 0,
            "Combo helper picks visible row by mouse");
        f.End();

        Fixture custom;
        bool picked = false;
        Rect2D row;
        auto submit = [&]
        {
            if (custom.ui.BeginCombo("Custom", "Preview"))
            {
                if (custom.ui.Selectable("Pick me"))
                {
                    picked = true;
                    custom.ui.CloseCurrentPopup();
                }
                row = custom.ui.LastItemRect();
                custom.ui.EndCombo();
            }
        };
        custom.Begin(); submit(); const UIId customId = custom.ui.LastItemId(); custom.End();
        custom.Key(customId, UINavigationKey::Accept);
        custom.Begin(); submit(); custom.End();
        custom.Reset(); custom.Begin(); submit(); custom.End();
        custom.Reset(); custom.At(row);
        custom.input.mouse.leftPressed = custom.input.mouse.leftDown = true;
        custom.Begin(); submit(); custom.End();
        custom.Reset(); custom.At(row); custom.input.mouse.leftReleased = true;
        custom.Begin(); submit(); custom.End();
        Check(picked && custom.ui.PopupCount() == 0, "BeginCombo content picks through normal mouse interaction");
    }
    void TooltipAndProgress()
    {
        Fixture f;
        f.Begin(); f.ui.Button("Hint target"); const Rect2D target = f.ui.LastItemRect(); f.End();
        auto frame = [&](float dt)
        {
            f.Reset(); f.At(target);
            f.Begin(dt); f.ui.Button("Hint target"); f.ui.SetItemTooltip("Dwell hint"); f.End();
            return HasText(f.ui, f.ui.DrawList(), "Dwell hint");
        };
        Check(!frame(.01f) && !frame(.49f), "item tooltip waits full dwell interval");
        Check(frame(.02f), "item tooltip appears through existing tooltip path");
        bool tooltipStack = false;
        for (const auto& cmd : f.ui.DrawList().Commands())
            if (cmd.type == UIDrawCommandType::Text && cmd.text.text == "Dwell hint")
                tooltipStack = cmd.stackLevel == UIDrawLayer::Tooltip;
        Check(tooltipStack, "item tooltip uses Tooltip stacking scope");
        f.Reset(); f.Begin();
        f.ui.ProgressBar(.5f, Vec2(200, 24), "Half done");
        Check(Near(f.ui.LastItemRect().width, 200) && HasText(f.ui, f.ui.DrawList(), "Half done"),
            "progress bar honors explicit size and overlay");
        const auto& commands = f.ui.DrawList().Commands();
        bool halfFill = false;
        for (const auto& cmd : commands)
            if (cmd.type == UIDrawCommandType::Rect && Near(cmd.rect.rect.width, 100) &&
                Near(cmd.rect.rect.height, 24)) halfFill = true;
        Check(halfFill, "progress bar draws proportional fill");
        f.ui.ProgressBar(2.f, Vec2(200, 24));
        Check(HasText(f.ui, f.ui.DrawList(), "100%"), "progress bar clamps fraction to one");
        f.End();
    }
    void ColumnsWithComboAndTabs()
    {
        Fixture f;
        Rect2D anchor, radio, firstTab, body, sibling;
        UIId comboId = 0, returnedId = 0;
        Rect2D returnedAnchor;
        std::vector<std::string> items{ "First choice", "Second choice" };
        int selected = 0, mode = 0;
        auto columns = [&]
        {
            f.ui.BeginColumns(3);
            f.ui.Label("Left column");
            f.ui.NextColumn();
            comboId = f.ui.GetId("Column combo");
            f.ui.SetNextItemWidth(-1.f);
            f.ui.Combo("Column combo", selected, items);
            returnedId = f.ui.LastItemId();
            returnedAnchor = f.ui.LastItemRect();
            f.ui.RadioButton("Mode A", mode, 0);
            radio = f.ui.LastItemRect();
            f.ui.SameLine();
            f.ui.RadioButton("Mode B", mode, 1);
            f.ui.BeginTabBar("Column tabs");
            if (f.ui.BeginTabItem("Overview"))
            {
                firstTab = f.ui.LastItemRect();
                f.ui.Label("Tab body");
                body = f.ui.LastItemRect();
                f.ui.EndTabItem();
            }
            if (f.ui.BeginTabItem("Options")) f.ui.EndTabItem();
            f.ui.EndTabBar();
            f.ui.Button("After tabs");
            sibling = f.ui.LastItemRect();
            f.ui.NextColumn();
            f.ui.Label("Right column");
            f.ui.EndColumns();
        };
        f.Begin(); columns(); f.End();
        anchor = returnedAnchor;
        Check(Near(body.x, anchor.x) && Near(sibling.x, anchor.x) && Near(firstTab.x, anchor.x),
            "tab body and following sibling stay in active column");
        const float radioY = radio.y;
        f.Key(comboId, UINavigationKey::Accept);
        f.Begin(); columns(); f.End();
        Check(returnedId == comboId && Near(returnedAnchor.x, anchor.x) && Near(returnedAnchor.y, anchor.y) &&
            Near(returnedAnchor.height, anchor.height), "opening combo preserves anchor LastItemRect and ID");
        f.Reset(); f.Begin(); columns(); f.End();
        Check(returnedId == comboId && Near(returnedAnchor.y, anchor.y) && Near(radio.y, radioY) &&
            Near(body.x, anchor.x) && Near(sibling.x, anchor.x),
            "visible combo popup preserves surrounding column flow");
    }
}
int main(int argc, char** argv)
{
    winfont::SetDefaultBackend(new TestFontBackend());
    if (argc != 2 || !Font_Init(Font_GetDefaultHandle(), 18, argv[1])) return 2;
    g_uiFonts.ui = Font_GetDefaultHandle();
    Trees(); Multiline(); LabelColumnsAndFloatingFill(); RadioAndImages(); Lists(); ScrollingMultiSelect(); Tabs(); Combo(); TooltipAndProgress();
    ColumnsWithComboAndTabs();
    std::printf("Core widgets: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
