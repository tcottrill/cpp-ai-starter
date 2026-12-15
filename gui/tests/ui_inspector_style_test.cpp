// SPDX-License-Identifier: MIT
#define main windows_test_main
#include "ui_context_windows_test.cpp"
#undef main
#include "ui_inspector.h"
#include "ui_style_editor.h"
#include "game_input_bindings.h"
#include "json.hpp"
#include "ui_draw_gpu_stats.h"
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
    std::printf("Inspector/style tests: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
