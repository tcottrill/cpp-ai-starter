// SPDX-License-Identifier: MIT
#define WINFONT_IMPLEMENTATION
#include "joystick.h"   // JOYSTICK_INFO for the platform stubs below
#include "ui_text_input.h"
#include "window_keys.h"   // WKEY_* (the Windows virtual-key values)

#include <cstdio>
#include <cstdlib>
#include <vector>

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

static int failures = 0;

static void Check(bool ok, const char* name)
{
	std::printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
	if (!ok) ++failures;
}

int main(int argc, char** argv)
{
	winfont::SetDefaultBackend(new TestFontBackend());
	if (argc != 2 || !Font_Init(Font_GetDefaultHandle(), 18, argv[1]))
		return EXIT_FAILURE;

	using namespace UITextInputEvents;
	std::vector<UITextInputEvents::Event> events;
	std::vector<uint32_t> codepoints;
	std::vector<uint32_t> keys;
	Clear();
	SetAnyFocused(true);
	PushChar('A');
	PushEditKey(0x25);
	PushChar('B');
	DrainFrameInput(events, codepoints, keys);
	Check(events.size() == 3 &&
		events[0].type == EventType::Character && events[0].value == 'A' &&
		events[1].type == EventType::EditKey && events[1].value == 0x25 &&
		events[2].type == EventType::Character && events[2].value == 'B',
		"character and edit events retain platform order");

	PushChar(0xD83D);
	Clear();
	PushChar(0xDE00);
	DrainFrameInput(events, codepoints, keys);
	Check(events.empty(), "Clear drops pending surrogate state and ordered events");

	PushChar('L');
	PushEditKey(0x25);
	DrainCodepoints(codepoints);
	DrainEditKeys(keys);
	const bool legacyValuesOk = codepoints.size() == 1 && codepoints[0] == 'L' &&
		keys.size() == 1 && keys[0] == 0x25;
	DrainFrameInput(events, codepoints, keys);
	Check(legacyValuesOk && events.empty(),
		"legacy typed and edit drains remain compatible without stale ordered events");

	UITextInputState state;
	state.focused = true;
	UIInputState ui;
	ui.textEvents = { { EventType::Character, 'A' },
		{ EventType::EditKey, 0x25 }, { EventType::Character, 'B' } };
	UITextInputStyle style;
	UITextInputHandleInput(state, ui, Rect2D(0, 0, 240, 80),
		Font_GetDefaultHandle(), 0.0f, false, style, g_uiTheme);
	Check(state.text == "BA", "text widget applies interleaved characters and edit keys in order");

	state = UITextInputState{};
	state.focused = true;
	ui.textEvents = { { EventType::Character, 'A' },
		{ EventType::EditKey, 0x08 }, { EventType::Character, 'B' } };
	UITextInputHandleInput(state, ui, Rect2D(0, 0, 240, 80),
		Font_GetDefaultHandle(), 0.0f, false, style, g_uiTheme);
	Check(state.text == "B", "Backspace between characters is applied at its event position");

	state = UITextInputState{};
	state.focused = true;
	ui.textEvents = { { EventType::Character, 'A' },
		{ EventType::EditKey, WKEY_RETURN }, { EventType::Character, 'B' } };
	UITextInputHandleInput(state, ui, Rect2D(0, 0, 240, 80),
		Font_GetDefaultHandle(), 0.0f, false, style, g_uiTheme);
	Check(state.text == "A\nB", "multiline Enter stays ordered between surrounding characters");

	state = UITextInputState{};
	state.focused = true;
	state.maxLength = 1;
	ui.textEvents = { { EventType::Character, 'A' },
		{ EventType::EditKey, 0x25 }, { EventType::Character, 'B' } };
	UITextInputHandleInput(state, ui, Rect2D(0, 0, 240, 80),
		Font_GetDefaultHandle(), 0.0f, false, style, g_uiTheme);
	Check(state.text == "A", "ordered typing enforces maxLength at each character event");

	state = UITextInputState{};
	state.focused = true;
	ui.textEvents.clear();
	ui.typedCodepoints = { 'A' };
	ui.pressedEditKeys = { 0x25 };
	UITextInputHandleInput(state, ui, Rect2D(0, 0, 240, 80),
		Font_GetDefaultHandle(), 0.0f, false, style, g_uiTheme);
	Check(state.text == "A", "legacy manually populated UIInputState arrays still work");

	Clear();
	PushChar(0xD83D);
	PushChar(0xDE00);
	DrainFrameInput(events, codepoints, keys);
	Check(events.size() == 1 && events[0].type == EventType::Character &&
		events[0].value == 0x1F600, "surrogate pair becomes one ordered Unicode codepoint");

	state = UITextInputState{};
	state.focused = true;
	ui.textEvents = { { EventType::Character, 'A' },
		{ EventType::EditKey, WKEY_ESCAPE }, { EventType::Character, 'B' } };
	UITextInputHandleInput(state, ui, Rect2D(0, 0, 240, 80),
		Font_GetDefaultHandle(), 0.0f, false, style, g_uiTheme);
	Check(state.text == "A" && !state.focused,
		"Escape stops later characters already queued for the same frame");

	state = UITextInputState{};
	state.focused = true;
	ui.pressedEditKeys = { WKEY_RETURN };
	ui.textEvents = { { EventType::Character, 'A' },
		{ EventType::EditKey, WKEY_RETURN }, { EventType::Character, 'B' } };
	style.multiline = false;
	UITextInputHandleInput(state, ui, Rect2D(0, 0, 240, 80),
		Font_GetDefaultHandle(), 0.0f, false, style, g_uiTheme);
	Check(state.text == "A" && UITextInputWasSubmitted(state, ui),
		"single-line submit excludes text events that follow Enter");
	ui.inputConsumed = true;
	Check(!UITextInputWasSubmitted(state, ui),
		"modal ownership blocks submission from a focused underlying field");

	return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
