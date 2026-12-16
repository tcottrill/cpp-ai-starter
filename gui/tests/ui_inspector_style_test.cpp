// SPDX-License-Identifier: MIT
#define UI_TEST_REAL_SKIN_SOURCES
#define main windows_test_main
#include "ui_context_windows_test.cpp"
#undef main
#include "ui_inspector.h"
#include "ui_style_editor.h"
#include "game_input_bindings.h"
#include "json.hpp"
#include "ui_draw_gpu_stats.h"
#include "ui_skin_file.h"
#include "ui_atlas_cache.h"
#include "ui_theme_fields.h"
#include "ui_widgets.h"
#include <filesystem>
bool IsKeyDown(int code) { return code >= 0 && code < 256 && key[code] != 0; }

void InspectorOrdering()
{
    UIInspector inspector;
    inspector.SetEnabled(true);
    UIDrawList draw;
    UIInputState input;
    input.mouse.pos = { 30, 30 };
    draw.PushStack(UIDrawLayer::Content, 7);
    draw.AddRect(Rect2D(0, 0, 100, 100), Vec4(1, 1, 1, 1), UIDrawLayer::Content, 42);
    draw.PopStack();
    draw.PushStack(UIDrawLayer::Content, 1);
    draw.AddRect(Rect2D(0, 0, 100, 100), Vec4(1, 1, 1, 1), UIDrawLayer::Content, 10);
    draw.PopStack();
    inspector.CaptureAndEmit(draw, input);
    Check(inspector.Selected().commandIndex == 0 && inspector.Selected().zOrder == 42,
        "retained pick follows final scope order rather than emission");
    Check(inspector.Selected().stackScope == 7 && inspector.Selected().commandType == UIDrawCommandType::Rect,
        "retained pick reports command and stacking metadata");
    draw.Clear(); inspector.BeginFrame();
    draw.AddRect(Rect2D(0, 0, 100, 100), Vec4(1, 1, 1, 1));
    draw.PushClip(Rect2D(50, 50, 20, 20));
    draw.AddRect(Rect2D(0, 0, 100, 100), Vec4(1, 1, 1, 1), UIDrawLayer::Overlay);
    draw.PopClip();
    inspector.CaptureAndEmit(draw, input);
    Check(inspector.Selected().commandIndex == 0, "clipped command cannot win outside effective clip");
    input.mouse.pos = { 55, 55 };
    draw.Truncate(4);
    inspector.CaptureAndEmit(draw, input);
    Check(inspector.Selected().commandIndex == 2 && inspector.Selected().clipped && inspector.Selected().clip.width == 20,
        "pick reports intersected effective clip");
    UIDrawOrder overlayOrder;
    overlayOrder.Build(draw);
    bool clippedHighlight = false, readablePanel = false;
    for (size_t index = 4; index < draw.Size(); ++index)
    {
        const auto& command = draw.Commands()[index];
        if (command.type == UIDrawCommandType::Border && command.stackLevel == UIDrawLayer::Debug)
        {
            const int clip = overlayOrder.ClipOf(index);
            clippedHighlight = clip >= 0 && overlayOrder.ClipRect(clip).x == 50 &&
                overlayOrder.ClipRect(clip).w == 20 && inspector.Selected().rect.width == 100.f;
        }
        if (command.type == UIDrawCommandType::Text && command.text.text.find("UI Inspector") == 0)
            readablePanel = command.text.style.role == UITextRole::Body && command.text.rect.height >= 350.f &&
                (command.text.style.flags & UI_TEXT_WRAP) && (command.text.style.flags & UI_TEXT_CLIP);
    }
    Check(clippedHighlight, "hover highlight preserves original rect and obeys selected effective clip");
    Check(readablePanel, "inspector panel uses readable body text with wrapping clipping and adequate height");
    draw.Clear(); inspector.BeginFrame();
    draw.AddRect(Rect2D(0, 0, 100, 100), Vec4(1, 1, 1, 1));
    UIInspectionItem outer, inner;
    outer.id = 1; outer.first = 0; outer.end = 3;
    inner.id = 2; inner.first = 0; inner.end = 1;
    inspector.Record(inner); inspector.Record(outer);
    inspector.CaptureAndEmit(draw, input);
    Check(inspector.Selected().id == 2, "narrowest nested item owns final command");

    Fixture f; f.ui.SetInspector(&inspector);
    f.Frame(130, 165); f.Window(0); const auto label = f.ui.GetId("Passive label");
    f.ui.Label("Passive label"); f.End();
    Check(inspector.Selected().id == label && inspector.Selected().label == "Passive label",
        "noninteractive context label metadata collected");
    f.Frame(130, 120); const auto window = f.ui.GetId("Window"); f.Window(0); f.ui.Label("Body"); f.End();
    Check(inspector.Selected().id == window && inspector.Selected().window == window && inspector.Selected().rect.y == 100,
        "window chrome reports window identity and geometry");

    f.Frame(); f.Window(0); const auto popup = f.ui.GetId("popup"); f.ui.OpenPopup(popup);
    if (f.ui.BeginPopup(popup)) { f.ui.Button("Hidden first frame"); f.ui.EndPopup(); }
    f.ui.Button("After hidden popup"); f.End();
    bool hidden = false;
    for (const auto& item : inspector.Items()) hidden |= item.label == "Hidden first frame";
    Check(!hidden, "hidden measuring popup discards metadata before source index reuse");

    Fixture stateFixture;
    stateFixture.ui.SetInspector(&inspector);
    stateFixture.Frame(130, 165, true, true); stateFixture.Window(0); std::string value = "edit";
    stateFixture.ui.InputText("##editor", value); stateFixture.End();
    Check(inspector.Selected().hot && inspector.Selected().active && inspector.Selected().focused &&
        inspector.Selected().stateType != "none" && inspector.Selected().window == window && inspector.Selected().navScope != 0,
        "context metadata includes interaction state type window and nav scope");

    UIDrawGPUStats::Get().last = 17;
    inspector.BeginFrame(); draw.Clear();
    draw.AddText(Rect2D(0, 0, 100, 100), "retained text", UITextStyle{});
    inspector.CaptureAndEmit(draw, input, 3, 9);
    Check(inspector.Stats().previousDrawCalls == 17 && inspector.Stats().commandCount == 1 &&
        inspector.Stats().popupCount == 3 && inspector.Stats().stateCount == 9,
        "stats snapshot precedes inspector commands and uses actual previous draw count");
    Check(inspector.Selected().text == "retained text", "retained pick copies text");
    inspector.SetFrozen(true); inspector.BeginFrame(); draw.Clear();
    input.mouse.pos = { -1, -1 };
    inspector.CaptureAndEmit(draw, input);
    Check(inspector.Selected().text == "retained text" && inspector.Stats().commandCount == 1,
        "freeze preserves owned text and frame statistics");
    UIDrawOrder order; order.Build(draw);
    Check(order.At(draw, order.Size() - 1).stackLevel == UIDrawLayer::Debug,
        "inspector overlay uses final Debug stacking scope");

    UIInspector deferred;
    deferred.SetEnabled(true); deferred.SetDeferredCapture(true); deferred.BeginFrame();
    Fixture first, second;
    first.ui.SetInspector(&deferred); second.ui.SetInspector(&deferred);
    first.Frame(); first.Window(0); first.ui.Button("First context");
    first.ui.GetState<int>(first.ui.GetId("first-state")) = 1;
    first.End();
    UIDrawList merged = first.ui.DrawList();
    second.Frame(); second.Window(0); second.ui.Button("Second context");
    second.ui.GetState<int>(second.ui.GetId("second-state")) = 2;
    second.ui.GetState<int>(second.ui.GetId("another-state")) = 3;
    second.End();
    // A retained command before copied context commands shifts every source index.
    UIDrawList final;
    final.AddRect(Rect2D(1500, 900, 20, 20), Vec4(1, 1, 1, 1));
    final.Append(merged);
    input.mouse.pos = { 130, 165 };
    deferred.CaptureAndEmit(final, input);
    Check(deferred.Selected().label == "First context", "command ownership survives copied lists shifted source indices and multiple contexts");
    Check(deferred.Stats().stateCount == first.ui.StateCount() + second.ui.StateCount(),
        "deferred context stats accumulate before final capture");
}

void CompositeOwnership()
{
    UIInspector inspector;
    inspector.SetEnabled(true);
    Fixture menu;
    menu.ui.SetInspector(&inspector);
    Rect2D shortcut;
    UIId saveId = 0, popupId = 0;
    for (int frame = 0; frame < 4; ++frame)
    {
        menu.Frame(frame ? (int)shortcut.x + 2 : -100, frame ? (int)shortcut.y + 2 : -100);
        menu.Window(0);
        popupId = menu.ui.GetId("Menu popup");
        if (frame == 0) menu.ui.OpenPopup(popupId);
        if (menu.ui.BeginPopup(popupId))
        {
            saveId = menu.ui.GetId("Save");
            menu.ui.MenuItem("Save", "Ctrl+S");
            menu.ui.EndPopup();
        }
        menu.End();
        for (const auto& command : menu.ui.DrawList().Commands())
            if (command.type == UIDrawCommandType::Text && command.text.text == "Ctrl+S") shortcut = command.text.rect;
    }
    Check(inspector.Selected().id == saveId && inspector.Selected().label == "Save" &&
        inspector.Selected().window != 0 && inspector.Selected().navScope == popupId && inspector.Selected().stateType == "none",
        "menu shortcut retains composite item identity window nav and state metadata");
    Check(inspector.Selected().text == "Ctrl+S", "menu shortcut remains winning final command");

    Fixture scrolling;
    scrolling.ui.SetInspector(&inspector);
    UIId childId = 0, windowId = 0;
    for (int frame = 0; frame < 3; ++frame)
    {
        scrolling.Frame(383, 190);
        windowId = scrolling.ui.GetId("Window");
        scrolling.Window();
        childId = scrolling.ui.GetId("child");
        for (int row = 0; row < 30; ++row) scrolling.ui.Label("Overflow row");
        scrolling.End();
    }
    Check(inspector.Selected().id == childId && inspector.Selected().window == windowId &&
        inspector.Selected().navScope == childId && inspector.Selected().stateType.find("Child") != std::string::npos,
        "window child scrollbar retains child identity state window and nav metadata");
}

void StyleAndSettings()
{
    UIStyleEditor editor;
    editor.SetPath("style-validation.json");
    std::filesystem::remove("style-validation.json");
    ScreenTheme defaults;
    defaults.colors = MakeDefaultUITheme();
    defaults.name = "one";
    editor.Activate(defaults, g_screenTheme, g_uiTheme);
    Check(!editor.SetField("textScale", std::numeric_limits<float>::infinity()), "nonfinite style edit rejected");
    Check(!editor.SetField("unknown", 1.f), "unknown style field rejected");
    editor.SetField("textScale", 99.f);
    editor.ApplyPending(g_screenTheme, g_uiTheme);
    Check(g_uiTheme.textScale == 2.f, "style values clamp to curated range");
    editor.SetField("textField.skin.contentInset", 18.f);
    editor.SetField("button.fill.r", .25f);
    editor.Save();
    nlohmann::json document;
    { std::ifstream file("style-validation.json"); auto saved = nlohmann::json::parse(file, nullptr, false); document = saved.is_object() ? saved : nlohmann::json::object(); }
    Check(document["one"].size() == 3 && !document["one"].contains("row.gap"), "save writes only changed fields");
    ScreenTheme other = defaults; other.name = "two"; other.colors.textScale = 1.25f;
    editor.Activate(other, g_screenTheme, g_uiTheme);
    editor.SetField("row.gap", 12.f); editor.Save();
    { std::ifstream file("style-validation.json"); auto saved = nlohmann::json::parse(file, nullptr, false); document = saved.is_object() ? saved : nlohmann::json::object(); }
    Check(document.contains("one") && document.contains("two"), "saving current theme preserves other themes");
    editor.Activate(defaults, g_screenTheme, g_uiTheme);
    Check(g_screenTheme.textInputSkin.contentInset == 18 && std::fabs(g_uiTheme.button.colors.normalFill.x - .25f) < 1e-6f,
        "table round trip includes integer skin and colour channels");
    editor.Revert(); editor.ApplyPending(g_screenTheme, g_uiTheme);
    Check(g_uiTheme.textScale == 1.f, "theme switch revert uses original code defaults");
    { std::ofstream file("style-validation.json"); file << R"({"one":{"textScale":"wrong","row.gap":999,"textField.skin.contentInset":2.5,"button.fill.r":false}})"; }
    editor.Activate(defaults, g_screenTheme, g_uiTheme);
    Check(g_uiTheme.textScale == 1.f && g_uiTheme.row.gap == 32.f && g_screenTheme.textInputSkin.contentInset == 0,
        "load rejects wrong types fractional integers and clamps numeric ranges");
    { std::ofstream file("style-validation.json"); file << "{broken"; }
    editor.Activate(defaults, g_screenTheme, g_uiTheme);
    Check(g_uiTheme.row.gap == defaults.colors.row.gap, "corrupt overrides preserve code defaults");

    Fixture f;
    f.Frame(); f.Window(0); f.ui.Button("Scaled button"); const auto initial = f.ui.LastItemRect(); f.End();
    g_uiTheme.textScale = 2.f;
    f.Frame(); f.Window(0); f.ui.Button("Scaled button"); const auto scaled = f.ui.LastItemRect(); f.End();
    float emittedScale = 0.f;
    for (const auto& command : f.ui.DrawList().Commands())
        if (command.type == UIDrawCommandType::Text && command.text.text == "Scaled button") emittedScale = command.text.style.scale;
    Check(scaled.width > initial.width + 40.f && emittedScale == 2.f, "text scale measurement and drawing agree");
    g_uiTheme.textScale = 1.f;
    g_uiTheme.button.cornerRadii.topLeft = 13.f;
    f.Frame(); f.Window(0); f.ui.Button("Rounded"); f.End();
    bool rounded = false;
    for (const auto& command : f.ui.DrawList().Commands())
        if (command.type == UIDrawCommandType::Rect) rounded |= command.rect.style.cornerRadius == 13.f;
    Check(rounded, "radius affects context fallback chrome");
    g_uiTheme = MakeDefaultUITheme();

    InputMapper mapper;
    mapper.Initialize(4); RegisterDefaultInputActions(mapper);
    {
        const int inspect = mapper.FindAction("ui_inspector"), freeze = mapper.FindAction("ui_inspector_freeze");
        Check(inspect >= 0 && freeze >= 0 &&
              mapper.GetBindings(inspect, 0).at(0).code == 119 && mapper.GetBindings(freeze, 0).at(0).code == 118,
            "inspector actions use F8 and F7 bindings");
    }
    // The mapper has no RemoveAction: build the "before" mapper without the two tool actions.
    InputMapper old;
    old.Initialize(4);
    for (int i = 0; i < kDefaultInputActionCount; ++i)
    {
        const std::string name = kDefaultInputActions[i].name;
        if (name != "ui_inspector" && name != "ui_inspector_freeze")
            old.RegisterActions(&kDefaultInputActions[i], 1);
    }
    InputSettingsMenu baseline, added;
    baseline.Initialize(&old); SetupDefaultActionLabels(baseline); baseline.Open();
    added.Initialize(&mapper); SetupDefaultActionLabels(added); added.Open();
    bool same = baseline.GetRows().size() == added.GetRows().size();
    for (size_t i = 0; same && i < baseline.GetRows().size(); ++i)
        same = baseline.GetRows()[i].label == added.GetRows()[i].label &&
               baseline.GetRows()[i].type == added.GetRows()[i].type;
    Check(same, "hidden tool actions preserve existing settings rows");
    // Unhidden, an action not in the display order is appended: 2 binding slots + its reset row.
    added.SetActionHidden("ui_inspector", false);
    Check(added.GetRows().size() == baseline.GetRows().size() + 3, "generic hidden action can be unhidden");

    editor.SetPath("custom-defaults.json");
    std::filesystem::remove("custom-defaults.json");
    defaults.colors.button.padding.left = 80.f;
    editor.Activate(defaults, g_screenTheme, g_uiTheme);
    editor.SetField("button.padding.left", 20.f);
    editor.Revert(); editor.ApplyPending(g_screenTheme, g_uiTheme);
    Check(g_uiTheme.button.padding.left == 80.f, "revert restores code defaults outside curated ranges exactly");
    editor.open = true;
    Fixture editorFixture;
    editorFixture.Frame();
    editor.Emit(editorFixture.ui, UIWindow_NoSavedLayout);
    editorFixture.ui.End();
    editor.ApplyPending(g_screenTheme, g_uiTheme);
    Check(g_uiTheme.button.padding.left == 80.f, "opening style editor does not normalize code defaults");
    Check(editorFixture.ui.WindowRect("Style editor##ui-style-editor").width > 0.f,
        "style editor emits its reusable window on caller context");
    g_uiTheme = MakeDefaultUITheme();
}

// ---- Skins: Save as skin and the border editor ------------------------------

namespace skin_tools_test {
struct FakeBackend : UITextureBackend
{
    bool Load(const std::string&, bool, UITextureId& id, int& w, int& h) override { id = 321; w = 64; h = 32; return true; }
    void Destroy(UITextureId) override {}
    bool FlippedV() const override { return false; }
};
// 32 x 16 art "r" with an authored border, 8 x 8 art "s".
const char* kAtlasJson =
    "{\"frames\":[{\"filename\":\"r\",\"frame\":{\"x\":0,\"y\":0,\"w\":32,\"h\":16},\"border\":[3,2,5,4]},"
    "{\"filename\":\"s\",\"frame\":{\"x\":32,\"y\":0,\"w\":8,\"h\":8}}],\"meta\":{\"size\":{\"w\":64,\"h\":32}}}";
void Write(const std::filesystem::path& p, const std::string& text)
{
    std::filesystem::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    f << text;
}
bool HasText(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }
std::string ReadAll(const std::filesystem::path& p)
{
    std::ifstream f(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}
// The rectangle of the first text the last frame drew that contains `part` (empty rect and false when none).
bool FindDrawnText(UIContext& ui, const char* part, Rect2D* where = nullptr, bool exact = false)
{
    for (const auto& command : ui.DrawList().Commands())
        if (command.type == UIDrawCommandType::Text && (exact ? command.text.text == part : command.text.text.find(part) != std::string::npos))
        {
            if (where) *where = command.text.rect;
            return true;
        }
    return false;
}
// One frame of the editor window with the pointer where given.
void EditorFrame(Fixture& f, UIStyleEditor& editor, int x, int y, bool press, bool down, bool release)
{
    f.Frame(x, y, press, down, release);
    editor.Emit(f.ui, UIWindow_NoSavedLayout);
    f.ui.End();
}
// Presses the editor window's button labelled `label`: a frame to find it, then hover, press and release on it.
bool PressEditorButton(Fixture& f, UIStyleEditor& editor, const char* label)
{
    EditorFrame(f, editor, -50, -50, false, false, false);
    Rect2D where;
    if (!FindDrawnText(f.ui, label, &where, true))
        return false;
    const int x = (int)(where.x + where.width * .5f), y = (int)(where.y + where.height * .5f);
    EditorFrame(f, editor, x, y, false, false, false);
    EditorFrame(f, editor, x, y, true, true, false);
    EditorFrame(f, editor, x, y, false, false, true);
    EditorFrame(f, editor, -50, -50, false, false, false);   // the frame after the press shows its result
    return true;
}
// Clicks into the editor window's "skin name" box and types / presses edit keys there (synthetic input).
bool TypeInNameBox(Fixture& f, UIStyleEditor& editor, const std::vector<uint32_t>& codepoints, const std::vector<uint32_t>& editKeys)
{
    EditorFrame(f, editor, -50, -50, false, false, false);
    EditorFrame(f, editor, -50, -50, false, false, false);
    Rect2D where;
    if (!FindDrawnText(f.ui, "skin name", &where))
        return false;
    const int x = (int)(where.x + where.width + 60.f), y = (int)(where.y + where.height * .5f);   // the label is on the left, the box to its right
    EditorFrame(f, editor, x, y, false, false, false);
    EditorFrame(f, editor, x, y, true, true, false);
    EditorFrame(f, editor, x, y, false, false, true);
    f.input = UIInputState{};
    f.input.mouse.pos = { x, y };
    f.input.typedCodepoints = codepoints;
    f.input.pressedEditKeys = editKeys;
    f.ui.Begin(.016f);
    editor.Emit(f.ui, UIWindow_NoSavedLayout);
    f.ui.End();
    // The box shows what was typed (a frame later): the characters must be on screen.
    if (!codepoints.empty())
    {
        std::string typed;
        for (uint32_t cp : codepoints) typed += (char)cp;
        EditorFrame(f, editor, x, y, false, false, false);
        return FindDrawnText(f.ui, typed.c_str(), nullptr, true);
    }
    return true;
}
struct ZeroBackend : UITextureBackend
{
    bool Load(const std::string&, bool, UITextureId& id, int& w, int& h) override { id = 0; w = 16; h = 16; return true; }
    void Destroy(UITextureId) override {}
    bool FlippedV() const override { return false; }
};

// One frame of the panel with the given pointer state.
void PanelFrame(Fixture& f, UIStyleEditor& editor, ScreenTheme& theme, int x, int y, bool press, bool down, bool release)
{
    f.Frame(x, y, press, down, release);
    editor.DrawSkinArtPanel(f.ui, theme);
    f.ui.End();
}
}

void SkinTools()
{
    using namespace skin_tools_test;
    namespace fs = std::filesystem;
    const fs::path root = fs::absolute("skin_tools_scratch");
    std::error_code ignored;
    fs::remove_all(root, ignored);
    FakeBackend backend;
    UIAtlas_SetTextureBackend(&backend);
    RegisterAllScreenThemes();

    // ---- Save as skin: save, load, dumps equal.
    {
        UIStyleEditor editor;
        editor.SetPath("skin-tools-overrides.json");
        std::filesystem::remove("skin-tools-overrides.json");
        ScreenTheme defaults = MakeDefaultScreenTheme();
        editor.Activate(defaults, g_screenTheme, g_uiTheme);
        editor.SetField("row.height", 50.f);
        editor.SetField("button.fill.r", .5f);
        editor.ApplyPending(g_screenTheme, g_uiTheme);
        const fs::path file = root / "made" / "t_made.skin.json";
        std::string error;
        Check(editor.SaveAsSkin(file.generic_string(), "t_made", "default", &error) && error.empty() && fs::exists(file), "Save as skin writes a file");
        Check(UISkin_LoadFile(file.generic_string()), "the saved skin loads");
        ScreenTheme expected = g_screenTheme;
        expected.name = "t_made";
        Check(UIThemeFields_Dump(MakeScreenThemeByName("t_made")) == UIThemeFields_Dump(expected) &&
              ScreenTheme_FirstDifference(MakeScreenThemeByName("t_made"), expected, 1e-6f).empty(),
              "the loaded skin and the edited theme have equal dumps");

        Check(!editor.SaveAsSkin((root / "made" / "x.skin.json").generic_string(), "windows-dark", "default", &error) && HasText(error, "built-in"),
              "a built-in name is refused");
        Check(!editor.SaveAsSkin((root / "made" / "y.skin.json").generic_string(), "", "default", &error) && !error.empty(), "an empty name is refused");
        Check(!editor.SaveAsSkin((root / "made" / "z.skin.json").generic_string(), "t_made", "default", &error) && HasText(error, "already loaded"),
              "a name loaded from another file is refused");
        Check(!fs::exists(root / "made" / "x.skin.json") && !fs::exists(root / "made" / "y.skin.json") && !fs::exists(root / "made" / "z.skin.json"),
              "a refused save writes nothing");

        // A file that is there is never replaced silently.
        const fs::path existing = root / "made" / "existing.skin.json";
        const std::string handWritten = "// written by hand\n{ \"skin\": 1, \"name\": \"t_existing\", \"style\": { \"row.height\": 40 } }\n";
        Write(existing, handWritten);
        Check(editor.WouldOverwrite(existing.generic_string()) && !editor.WouldOverwrite((root / "made" / "nothing_here.skin.json").generic_string()),
              "WouldOverwrite is true for a file that exists and false for one that does not");
        Check(!editor.SaveAsSkin(existing.generic_string(), "t_over", "default", &error) && HasText(error, "already exists") &&
              HasText(error, "existing.skin.json"),
              "saving onto an existing unrelated file is refused, naming the file");
        Check(ReadAll(existing) == handWritten, "a refused overwrite leaves the file byte-identical");
        error.clear();
        Check(editor.SaveAsSkin(existing.generic_string(), "t_over", "default", &error, true) && error.empty() &&
              ReadAll(existing) != handWritten && HasText(ReadAll(existing), "t_over") && !HasText(ReadAll(existing), "written by hand"),
              "with the overwrite flag the file is replaced (comments of the old file are gone)");
    }

    // ---- Save as skin keeps the atlases of the skin being edited (and saves a loaded skin back to its own file).
    {
        Write(root / "src" / "a.png", "");
        Write(root / "src" / "a.json", kAtlasJson);
        Write(root / "src" / "t_src.skin.json",
              "{ \"skin\": 1, \"name\": \"t_src\", \"atlases\": [ { \"name\": \"t_art\", \"image\": \"a.png\", \"regions\": \"a.json\" } ],"
              " \"style\": { \"button.skin.enabled\": true, \"button.skin.atlas\": \"t_art\", \"button.skin.region\": \"r\", \"button.skin.nineSlice\": true } }");
        UISkinMessages messages;
        Check(UISkin_LoadFile((root / "src" / "t_src.skin.json").generic_string(), &messages) && UIAtlas_IsRegistered("t_art"), "the skin to edit loads with its atlas");

        UIStyleEditor editor;
        editor.SetPath("skin-tools-overrides.json");
        editor.Activate(MakeScreenThemeByName("t_src"), g_screenTheme, g_uiTheme);
        editor.SetField("row.height", 44.f);
        editor.ApplyPending(g_screenTheme, g_uiTheme);
        std::string error;
        const fs::path copy = root / "copy" / "deeper" / "t_copy.skin.json";
        Check(editor.SaveAsSkin(copy.generic_string(), "t_copy", "default", &error), "a copy goes to another folder");
        std::ifstream in(copy);
        const nlohmann::json written = nlohmann::json::parse(in, nullptr, false);
        Check(written.is_object() && written.contains("atlases") && written["atlases"].size() == 1 && written["atlases"][0]["name"] == "t_art" &&
              written["atlases"][0]["image"] == "../../src/a.png" && written["atlases"][0]["regions"] == "../../src/a.json",
              "its atlas paths are relative to the new file");
        UISkinMessages copyMessages;
        Check(UISkin_LoadFile(copy.generic_string(), &copyMessages) && copyMessages.empty() &&
              MakeScreenThemeByName("t_copy").buttonSkin.atlasName == "t_art" && MakeScreenThemeByName("t_copy").colors.row.height == 44.f,
              "the copy loads, shares the atlas without a message, and carries the edit");

        // Back to its own file, under its own name.
        Check(editor.SaveAsSkin((root / "src" / "t_src.skin.json").generic_string(), "t_src", "default", &error) && error.empty(),
              "a loaded skin is saved back to its own file under its own name");
        Check(!editor.WouldOverwrite((root / "src" / "t_src.skin.json").generic_string()) &&
              !editor.WouldOverwrite((root / "copy" / ".." / "src" / "t_src.skin.json").generic_string()) &&
              editor.WouldOverwrite(copy.generic_string()),
              "the file the skin was loaded from is not an overwrite however the path is spelled; another existing file is");
        const fs::path stamp = root / "src" / "t_src.skin.json";
        fs::last_write_time(stamp, fs::last_write_time(stamp) + std::chrono::seconds(30));
        UISkinMessages reload;
        Check(UISkin_ReloadChanged(&reload) >= 1 && MakeScreenThemeByName("t_src").colors.row.height == 44.f, "and the file reloads with the edit");
        Check(!editor.SaveAsSkin((root / "src" / "other.skin.json").generic_string(), "t_src", "default", &error), "the same name in another file is refused");

        // Saving a loaded skin into its own file never renames it: a name that differs only by letter case is
        // saved under the loaded name (the next reload would otherwise fail with the name-change message);
        // any other name is refused with the advice to save to a new file.
        {
            const fs::path own = root / "src" / "t_src.skin.json";
            auto nameInFile = [&](const fs::path& file)
            {
                std::ifstream in(file);
                const nlohmann::json doc = nlohmann::json::parse(in, nullptr, false);
                return doc.is_object() && doc.contains("name") ? doc["name"].get<std::string>() : std::string("?");
            };
            error.clear();
            Check(editor.SaveAsSkin(own.generic_string(), "T_SRC", "default", &error) && error.empty() && nameInFile(own) == "t_src",
                  "own file, name differing by letter case only: saved under the loaded name (t_src)");
            fs::last_write_time(own, fs::last_write_time(own) + std::chrono::seconds(90));
            UISkinMessages after;
            bool nameMessage = false;
            const int reloaded = UISkin_ReloadChanged(&after);
            for (const auto& m : after) nameMessage = nameMessage || m.text.find("cannot change the skin's name") != std::string::npos;
            Check(reloaded >= 1 && !nameMessage && ScreenTheme_IsRegistered("t_src"), "and that file reloads without the name-change message");
            const std::string kept = ReadAll(own);
            error.clear();
            Check(!editor.SaveAsSkin(own.generic_string(), "t_renamed", "default", &error) && HasText(error, "new file") && HasText(error, "t_src") && ReadAll(own) == kept,
                  "own file, a name that differs by more than case: refused with the advice to save to a new file, the file untouched");
            Check(!editor.SaveAsSkin(own.generic_string(), "t_src_2", "default", &error) && ReadAll(own) == kept, "a name with an added suffix is refused too");
            // Another file is not affected by the rule: any name goes there (and a new file is a new skin).
            error.clear();
            const fs::path elsewhere = root / "src" / "t_renamed_copy.skin.json";
            Check(editor.SaveAsSkin(elsewhere.generic_string(), "t_renamed_copy", "default", &error) && error.empty() && nameInFile(elsewhere) == "t_renamed_copy",
                  "another file takes the name asked for");
            // The same file spelled with other letter case (the same file by identity on Windows).
            std::error_code eq;
            const fs::path upper = root / "src" / "T_SRC.skin.json";
            if (fs::exists(upper, eq) && fs::equivalent(upper, own, eq) && !eq)
            {
                error.clear();
                Check(editor.SaveAsSkin(upper.generic_string(), "T_SRC", "default", &error) && nameInFile(own) == "t_src",
                      "the own file found through another spelling of its path: still saved under the loaded name");
                // The editor window: the name box says "T_SRC", the button writes the own file as t_src.
                UIStyleEditor caseEditor;
                caseEditor.SetPath("skin-tools-overrides.json");
                caseEditor.SetSkinFolder((root / "src").generic_string());
                caseEditor.Activate(MakeScreenThemeByName("t_src"), g_screenTheme, g_uiTheme);
                caseEditor.open = true;
                caseEditor.skinTools = true;
                Fixture caseFrames;
                Check(TypeInNameBox(caseFrames, caseEditor, { 'T', '_', 'S', 'R', 'C' }, {}) && PressEditorButton(caseFrames, caseEditor, "Save as skin") &&
                      FindDrawnText(caseFrames.ui, "Saved") && nameInFile(own) == "t_src" && !FindDrawnText(caseFrames.ui, "Overwrite", nullptr, true),
                      "the Save as skin button with the name typed in other letter case writes the own file under the loaded name, with no Overwrite offer");
            }
        }

        // The editor window's skin tools: off by default, so the window is unchanged.
        UIStyleEditor tools;
        tools.SetPath("skin-tools-overrides.json");
        tools.SetSkinFolder((root / "ui_made").generic_string());
        tools.Activate(MakeScreenThemeByName("t_src"), g_screenTheme, g_uiTheme);
        tools.open = true;
        Fixture plain;
        plain.Frame(); tools.Emit(plain.ui, UIWindow_NoSavedLayout); plain.ui.End();
        const size_t plainCommands = plain.ui.DrawList().Size();
        tools.skinTools = true;
        Fixture more;
        more.Frame(); tools.Emit(more.ui, UIWindow_NoSavedLayout); more.ui.End();
        Check(more.ui.DrawList().Size() > plainCommands, "skinTools adds controls to the editor window");
        Fixture again;
        tools.skinTools = false;
        again.Frame(); tools.Emit(again.ui, UIWindow_NoSavedLayout); again.ui.End();
        Check(again.ui.DrawList().Size() == plainCommands, "with skinTools off the editor window is as it was");
        Check(!tools.skinArtOpen, "the skin art panel is closed by default");

        // The "Save as skin" button, by synthetic pointer input: a new name saves; the same name
        // again is refused (file untouched) with an Overwrite button on offer; Overwrite replaces it.
        UIStyleEditor pressed;
        pressed.SetPath("skin-tools-overrides.json");
        pressed.SetSkinFolder((root / "ui_pressed").generic_string());
        pressed.Activate(MakeScreenThemeByName("t_src"), g_screenTheme, g_uiTheme);
        pressed.open = true;
        pressed.skinTools = true;
        const fs::path target = root / "ui_pressed" / "t_src-edit.skin.json";
        Fixture buttons;
        Check(PressEditorButton(buttons, pressed, "Save as skin") && fs::exists(target) && FindDrawnText(buttons.ui, "Saved") &&
              !FindDrawnText(buttons.ui, "Overwrite", nullptr, true),
              "the Save as skin button writes <folder>/<skin>-edit.skin.json and says so, with no Overwrite button");
        pressed.SetField("row.height", 41.f);
        const std::string first = ReadAll(target);
        Check(PressEditorButton(buttons, pressed, "Save as skin") && ReadAll(target) == first && FindDrawnText(buttons.ui, "already exists") &&
              FindDrawnText(buttons.ui, "Overwrite", nullptr, true),
              "pressing it again is refused: the message is shown, the file is untouched and an Overwrite button is offered");
        Check(PressEditorButton(buttons, pressed, "Overwrite") && ReadAll(target) != first &&
              MakeScreenThemeByName("t_src-edit").colors.row.height == 41.f && FindDrawnText(buttons.ui, "Saved") &&
              !FindDrawnText(buttons.ui, "Overwrite", nullptr, true),
              "the second, deliberate press (Overwrite) replaces the file; the offer goes away");

        // A stale offer: refused again, then another skin is activated, then this one again. The offer
        // belonged to the first activation and must not come back on its own.
        Check(PressEditorButton(buttons, pressed, "Save as skin") && FindDrawnText(buttons.ui, "Overwrite", nullptr, true),
              "refused once more: an Overwrite button is on offer");
        pressed.Activate(MakeScreenThemeByName("t_copy"), g_screenTheme, g_uiTheme);
        EditorFrame(buttons, pressed, -50, -50, false, false, false);
        Check(!FindDrawnText(buttons.ui, "Overwrite", nullptr, true), "activating another skin withdraws the Overwrite offer");
        pressed.Activate(MakeScreenThemeByName("t_src"), g_screenTheme, g_uiTheme);
        EditorFrame(buttons, pressed, -50, -50, false, false, false);
        Check(!FindDrawnText(buttons.ui, "Overwrite", nullptr, true),
              "and activating the first skin again does not bring the stale offer back (the target path is the same again)");

        // A stale offer through the name box: type into the field (synthetic pointer and text input).
        Check(PressEditorButton(buttons, pressed, "Save as skin") && FindDrawnText(buttons.ui, "Overwrite", nullptr, true),
              "refused again after re-activation: the offer is back for the new refusal");
        Check(TypeInNameBox(buttons, pressed, { 'x' }, {}), "the name box can be typed into");
        EditorFrame(buttons, pressed, -50, -50, false, false, false);
        Check(!FindDrawnText(buttons.ui, "Overwrite", nullptr, true), "typing in the name box points the target elsewhere: the offer is withdrawn");
        Check(TypeInNameBox(buttons, pressed, {}, { UIEditKey::Backspace }), "the typed letter can be deleted again");
        EditorFrame(buttons, pressed, -50, -50, false, false, false);
        Check(!FindDrawnText(buttons.ui, "Overwrite", nullptr, true),
              "with the name back to what it was the withdrawn offer does not return");
    }

    // ---- Re-activating the active skin discards unsaved editor edits (the guide says so).
    {
        UIStyleEditor& editor = UIStyleEditor::Get();
        editor.SetPath("skin-tools-overrides.json");
        std::filesystem::remove("skin-tools-overrides.json");
        SetActiveScreenTheme("t_src");
        editor.SetField("row.height", 61.f);
        editor.ApplyPending(g_screenTheme, g_uiTheme);
        Check(g_uiTheme.row.height == 61.f, "an edit reaches the live theme through ApplyPending");
        const fs::path file = root / "src" / "t_src.skin.json";
        fs::last_write_time(file, fs::last_write_time(file) + std::chrono::seconds(60));
        UISkinMessages reload;
        Check(UISkin_ReloadChanged(&reload) >= 1 && g_screenTheme.name == "t_src" && g_uiTheme.row.height == 44.f,
              "a reload of the active skin's file re-activates it and drops the unsaved edit (back to the file's 44)");
        editor.ApplyPending(g_screenTheme, g_uiTheme);
        Check(g_uiTheme.row.height == 44.f, "and no edit is left pending");
        editor.SetField("row.height", 62.f);
        editor.ApplyPending(g_screenTheme, g_uiTheme);
        Check(UISkin_LoadFile(file.generic_string()) && g_uiTheme.row.height == 44.f,
              "loading the active skin's file again drops the unsaved edit as well");
        // A skin saved under a NEW name does not re-activate anything: the edit stays.
        editor.SetField("row.height", 63.f);
        editor.ApplyPending(g_screenTheme, g_uiTheme);
        std::string error;
        Check(editor.SaveAsSkin((root / "fresh" / "t_fresh.skin.json").generic_string(), "t_fresh", "default", &error) &&
              UISkin_LoadFile((root / "fresh" / "t_fresh.skin.json").generic_string()) && g_uiTheme.row.height == 63.f,
              "saving under a new name leaves the active theme and its edits alone");
    }

    // ---- The border editor.
    {
        g_screenTheme = MakeDefaultScreenTheme();   // earlier checks left a skinned theme active
        g_uiTheme = MakeDefaultUITheme();
        UIStyleEditor editor;
        editor.SetPath("skin-tools-overrides.json");
        ScreenTheme theme = MakeDefaultScreenTheme();
        theme.name = "t_edit";
        theme.buttonSkin.enabled = true;
        theme.buttonSkin.atlasName = "t_art";
        theme.buttonSkin.regionName = "r";
        theme.buttonSkin.isNinePatch = true;
        theme.buttonSkin.border[0] = 4; theme.buttonSkin.border[1] = 4; theme.buttonSkin.border[2] = 4; theme.buttonSkin.border[3] = 4;
        Check(editor.SetSkinSlot("button.skin") && !editor.SetSkinSlot("no.such.slot") && UIStyleEditor::SkinSlotNames().size() == 18, "the slot dropdown lists the 18 skin slots");

        // Closed: nothing is drawn.
        {
            Fixture f;
            f.Frame(); editor.DrawSkinArtPanel(f.ui, theme); f.ui.End();
            Check(f.ui.DrawList().Size() == 0 && !editor.LastSkinArtView().hasImage, "a closed panel draws nothing");
        }
        editor.skinArtOpen = true;
        Fixture f;
        PanelFrame(f, editor, theme, -50, -50, false, false, false);
        PanelFrame(f, editor, theme, -50, -50, false, false, false);
        UIStyleEditor::SkinArtView view = editor.LastSkinArtView();
        Check(view.hasImage && view.regionWidth == 32 && view.regionHeight == 16 && view.zoom == 8 && view.image.width == 256.f && view.image.height == 128.f,
              "the region is drawn at the largest integer zoom that fits (32 x 16 at 8)");
        int sprites = 0;
        for (const auto& command : f.ui.DrawList().Commands())
            if (command.type == UIDrawCommandType::SpriteRect) ++sprites;
        Check(sprites == 1 + 27, "the image and the nine-slice preview at three sizes are drawn (1 + 3 x 9 sprites)");
        Check(!view.nineSliceOff && !FindDrawnText(f.ui, "nineSlice is off") && FindDrawnText(f.ui, "small 72 x 28") && FindDrawnText(f.ui, "Preview"),
              "a nine-sliced slot gets no 'nineSlice is off' notice; the previews have a heading and a caption each");
        theme.buttonSkin.isNinePatch = false;
        PanelFrame(f, editor, theme, -50, -50, false, false, false);
        Check(editor.LastSkinArtView().nineSliceOff && FindDrawnText(f.ui, "nineSlice is off"), "a slot whose nineSlice is off says its borders have no effect");
        theme.buttonSkin.isNinePatch = true;
        PanelFrame(f, editor, theme, -50, -50, false, false, false);

        // Drag the left guide by 2 source pixels (16 screen pixels).
        const int zoom = view.zoom;
        const float guideX = view.image.x + 4.f * zoom, y = view.image.y + 64.f;   // clear of the top and bottom guides
        PanelFrame(f, editor, theme, (int)guideX, (int)y, true, true, false);
        PanelFrame(f, editor, theme, (int)guideX + 2 * zoom, (int)y, false, true, false);
        Check(theme.buttonSkin.border[0] == 6, "dragging the left guide by 2 source pixels moves border.left from 4 to 6");
        PanelFrame(f, editor, theme, (int)guideX + 2 * zoom, (int)y, false, false, true);
        Check(theme.buttonSkin.border[1] == 4 && theme.buttonSkin.border[2] == 4 && theme.buttonSkin.border[3] == 4, "the other borders are untouched");
        // A press 3 pixels beside the guide still grabs it without a jump; moving by N zoomed pixels moves by N / zoom.
        view = editor.LastSkinArtView();
        const float guide6 = view.image.x + 6.f * zoom;
        PanelFrame(f, editor, theme, (int)guide6 + 3, (int)y, true, true, false);
        PanelFrame(f, editor, theme, (int)guide6 + 3 - 3 * zoom, (int)y, false, true, false);
        PanelFrame(f, editor, theme, (int)guide6 + 3 - 3 * zoom, (int)y, false, false, true);
        Check(theme.buttonSkin.border[0] == 3, "a press near the guide keeps its offset: moving left by 3 zoomed steps gives 3");
        // Clamp to 0 and to the region's width.
        PanelFrame(f, editor, theme, (int)(view.image.x + 3.f * zoom), (int)y, true, true, false);
        PanelFrame(f, editor, theme, -900, (int)y, false, true, false);
        PanelFrame(f, editor, theme, -900, (int)y, false, false, true);
        Check(theme.buttonSkin.border[0] == 0, "dragging far to the left clamps border.left to 0");
        PanelFrame(f, editor, theme, (int)view.image.x, (int)y, true, true, false);   // the left guide is at 0 now
        PanelFrame(f, editor, theme, 5000, (int)y, false, true, false);
        PanelFrame(f, editor, theme, 5000, (int)y, false, false, true);
        Check(theme.buttonSkin.border[0] == 32, "dragging far to the right clamps border.left to the region's width (32)");
        // Top and right guides use their own axes: right is measured from the right edge.
        theme.buttonSkin.border[0] = 4; theme.buttonSkin.border[2] = 4;
        PanelFrame(f, editor, theme, -50, -50, false, false, false);
        view = editor.LastSkinArtView();
        const float rightX = view.image.x + (32.f - 4.f) * zoom, topY = view.image.y + 4.f * zoom;
        PanelFrame(f, editor, theme, (int)rightX, (int)(view.image.y + 60.f), true, true, false);
        PanelFrame(f, editor, theme, (int)rightX - 2 * zoom, (int)(view.image.y + 60.f), false, true, false);
        PanelFrame(f, editor, theme, (int)rightX - 2 * zoom, (int)(view.image.y + 60.f), false, false, true);
        Check(theme.buttonSkin.border[2] == 6, "dragging the right guide left by 2 source pixels grows border.right by 2");
        PanelFrame(f, editor, theme, (int)(view.image.x + 100.f), (int)topY, true, true, false);
        PanelFrame(f, editor, theme, (int)(view.image.x + 100.f), (int)topY + 1 * zoom, false, true, false);
        PanelFrame(f, editor, theme, (int)(view.image.x + 100.f), (int)topY + 1 * zoom, false, false, true);
        Check(theme.buttonSkin.border[1] == 5, "dragging the top guide down by 1 source pixel gives border.top 5");

        // The number fields: a focused field is nudged one source pixel by an arrow key.
        theme.buttonSkin.border[0] = 4;
        PanelFrame(f, editor, theme, -50, -50, false, false, false);
        view = editor.LastSkinArtView();
        f.ui.SetFocus(view.borderField[0]);
        f.input = UIInputState{};
        f.input.mouse.pos = { -50, -50 };
        f.input.pressedNavigationKeys = { UINavigationKey::Right };
        f.ui.Begin(.016f); editor.DrawSkinArtPanel(f.ui, theme); f.ui.End();
        Check(theme.buttonSkin.border[0] == 5, "a focused number field is nudged one source pixel by an arrow key");

        // Edits show in the preview: corner scaling changes the drawn cell sizes.
        theme.buttonSkin.cornerScale = 0.f;
        theme.buttonSkin.border[0] = 8; theme.buttonSkin.border[1] = 8; theme.buttonSkin.border[2] = 8; theme.buttonSkin.border[3] = 8;
        PanelFrame(f, editor, theme, -50, -50, false, false, false);
        float widest = 0.f;
        for (const auto& command : f.ui.DrawList().Commands())
            if (command.type == UIDrawCommandType::SpriteRect && command.spriteRect.rect.y > view.image.y + view.image.height)
                widest = std::max(widest, command.spriteRect.rect.width);
        theme.buttonSkin.cornerScale = 0.25f;
        PanelFrame(f, editor, theme, -50, -50, false, false, false);
        float narrowCorner = 1e9f;
        for (const auto& command : f.ui.DrawList().Commands())
            if (command.type == UIDrawCommandType::SpriteRect && command.spriteRect.rect.y > view.image.y + view.image.height &&
                command.spriteRect.rect.width < narrowCorner)
                narrowCorner = command.spriteRect.rect.width;
        Check(widest > 0.f && narrowCorner < 8.f, "the preview follows cornerScale (corners drawn smaller than the 8 px border)");

        // The region picker lists the atlas's regions and the choice goes to the theme.
        Check(UIAtlas_RegionNames("t_art").size() == 2, "the picker has the atlas's two regions");

        // A slot with no art shows a message and does not crash.
        Check(editor.SetSkinSlot("tooltip.skin"), "another slot can be chosen");
        PanelFrame(f, editor, theme, -50, -50, false, false, false);
        bool message = false;
        for (const auto& command : f.ui.DrawList().Commands())
            if (command.type == UIDrawCommandType::Text && command.text.text.find("no art") != std::string::npos) message = true;
        Check(message && !editor.LastSkinArtView().hasImage, "a slot without art shows a message instead of an image");
        theme.tooltipSkin.atlasName = "t_art";
        theme.tooltipSkin.regionName = "missing_region";
        PanelFrame(f, editor, theme, -50, -50, false, false, false);
        Check(!editor.LastSkinArtView().hasImage && HasText(editor.LastSkinArtView().message, "missing_region"), "a region that is not in the atlas is named in the message");
        theme.tooltipSkin.atlasName = "t_no_atlas";
        PanelFrame(f, editor, theme, -50, -50, false, false, false);
        Check(!editor.LastSkinArtView().hasImage && HasText(editor.LastSkinArtView().message, "t_no_atlas"), "an atlas that is not registered is named in the message");

        // A region that is found but cannot be shown (no size, or a texture id of 0) says so instead of leaving the panel blank.
        Write(root / "zero" / "z.png", "");
        Write(root / "zero" / "z.json",
              "{\"frames\":[{\"filename\":\"flat\",\"frame\":{\"x\":0,\"y\":0,\"w\":0,\"h\":16}},{\"filename\":\"ok\",\"frame\":{\"x\":0,\"y\":0,\"w\":16,\"h\":16}}],"
              "\"meta\":{\"size\":{\"w\":16,\"h\":16}}}");
        Check(UIAtlas_Register("t_zero", (root / "zero" / "z.png").generic_string(), (root / "zero" / "z.json").generic_string(), UIATLAS_FILTER_LINEAR),
              "the zero-size test atlas registers");
        theme.tooltipSkin.atlasName = "t_zero";
        theme.tooltipSkin.regionName = "flat";
        PanelFrame(f, editor, theme, -50, -50, false, false, false);
        Check(!editor.LastSkinArtView().hasImage && HasText(editor.LastSkinArtView().message, "flat") && FindDrawnText(f.ui, "cannot be shown"),
              "a region with no size shows a message in the panel, not a blank");
        theme.tooltipSkin.regionName = "ok";
        PanelFrame(f, editor, theme, -50, -50, false, false, false);
        Check(editor.LastSkinArtView().hasImage && editor.LastSkinArtView().message.empty(), "the same atlas's sized region still shows its image");
        ZeroBackend zero;
        UIAtlas_SetTextureBackend(&zero);
        Check(UIAtlas_Register("t_notex", (root / "zero" / "z.png").generic_string(), (root / "zero" / "z.json").generic_string(), UIATLAS_FILTER_LINEAR),
              "the texture-less test atlas registers");
        UIAtlas_SetTextureBackend(&backend);
        theme.tooltipSkin.atlasName = "t_notex";
        PanelFrame(f, editor, theme, -50, -50, false, false, false);
        Check(!editor.LastSkinArtView().hasImage && HasText(editor.LastSkinArtView().message, "ok") && FindDrawnText(f.ui, "cannot be shown"),
              "a region whose texture id is 0 shows a message in the panel, not a blank");
    }
    UIAtlas_ShutdownAll();
    UIAtlas_SetTextureBackend(nullptr);
}

int main(int argc, char** argv)
{
    winfont::SetDefaultBackend(new TestFontBackend());
    if (argc != 2 || !Font_Init(Font_GetDefaultHandle(), 18, argv[1])) return 2;
    g_uiFonts.ui = Font_GetDefaultHandle();
    Fixture f;
    UIInspector inspector;
    f.ui.SetInspector(&inspector);
    inspector.SetEnabled(true);
    f.Frame(130, 165);
    f.Window(0);
    const UIId button = f.ui.GetId("Inspect me");
    f.ui.Button("Inspect me");
    const auto rect = f.ui.LastItemRect();
    f.End();
    Check(inspector.Selected().id == button, "inspector picks context identity");
    Check(inspector.Selected().rect.x == rect.x, "inspector records item rectangle");
    Check(!f.input.inputConsumed, "inspector is passive");
    inspector.SetFrozen(true);
    f.Frame(); f.Window(0); f.ui.Button("Other"); f.End();
    Check(inspector.Selected().id == button, "freeze owns selected snapshot");
    inspector.SetFrozen(false);
    inspector.SetEnabled(false);
    f.Frame(); f.Window(0); f.ui.Button("Off"); f.End();
    Check(inspector.Items().empty(), "disabled inspector collects nothing");
    Check(f.ui.DrawList().InspectionStorageCapacity() > 0, "enabled inspector uses optional sidecar");
    Fixture disabled;
    disabled.Frame(); disabled.Window(0); disabled.ui.Button("No inspector"); disabled.End();
    Check(disabled.ui.DrawList().InspectionStorageCapacity() == 0, "disabled inspector allocates no command sidecar");
    inspector.SetEnabled(true);
    inspector.SetFrozen(true);
    inspector.SetEnabled(false);
    inspector.SetEnabled(true);
    f.Frame(130, 165); f.Window(0); f.ui.Button("Reopened live"); f.End();
    Check(!inspector.Frozen() && inspector.Selected().label == "Reopened live",
        "reopening a disabled frozen inspector starts live");

    UIStyleEditor editor;
    editor.SetPath("test-style.json");
    std::filesystem::remove("test-style.json");
    ScreenTheme defaults;
    defaults.colors = MakeDefaultUITheme();
    editor.Activate(defaults, g_screenTheme, g_uiTheme);
    Check(editor.SetField("textScale", 1.5f), "style table exposes text scale");
    Check(g_uiTheme.textScale == 1.f, "style edits deferred until next frame");
    editor.ApplyPending(g_screenTheme, g_uiTheme);
    Check(g_uiTheme.textScale == 1.5f, "pending edits apply next frame");
    Check(editor.Save(), "style table saves overrides");
    editor.Activate(defaults, g_screenTheme, g_uiTheme);
    Check(g_uiTheme.textScale == 1.5f, "style override round trip");
    editor.Revert(); editor.ApplyPending(g_screenTheme, g_uiTheme);
    Check(g_uiTheme.textScale == 1.f, "revert restores code defaults");
    InspectorOrdering();
    CompositeOwnership();
    StyleAndSettings();
    SkinTools();
    std::printf("Inspector/style tests: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
