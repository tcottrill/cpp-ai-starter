// SPDX-License-Identifier: MIT
#define WINFONT_IMPLEMENTATION
#include "joystick.h"   // JOYSTICK_INFO for the platform stubs below
#include "ui_text_input.h"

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

static bool IsUtf8Boundary(const std::string& text, int offset)
{
	return offset <= 0 || offset >= (int)text.size() ||
		(((unsigned char)text[(size_t)offset] & 0xC0) != 0x80);
}

static bool LinesPreserveUtf8(const std::string& text,
	const std::vector<UITextInput_WrappedLine>& lines)
{
	if (lines.empty()) return false;
	std::string rebuilt;
	for (const auto& line : lines)
	{
		if (!IsUtf8Boundary(text, line.byteStart) || !IsUtf8Boundary(text, line.byteEnd))
			return false;
		rebuilt.append(text, (size_t)line.byteStart,
			(size_t)(line.byteEnd - line.byteStart));
	}
	return rebuilt == text;
}

int main(int argc, char** argv)
{
	winfont::SetDefaultBackend(new TestFontBackend());
	if (argc != 2 || !Font_Init(Font_GetDefaultHandle(), 18, argv[1]))
		return EXIT_FAILURE;
	UITextInputState state;
	state.text = "abcd";
	state.focused = true;
	UIInputState input;
	UITextInputStyle style;
	style.showPrompt = false;
	const Rect2D rect(0, 0, 400, 100);
	const auto frame = [&]() {
		UITextInputHandleInput(state, input, rect, Font_GetDefaultHandle(), .016f,
			false, style, g_uiTheme);
	};
	input.mouse.pos = { 8, 12 };
	input.mouse.leftPressed = true;
	input.mouse.leftDown = true;
	frame();
	input.mouse.leftPressed = false;
	input.mouse.pos.x = 8 + (int)Font_MeasureTextWidthScaled(Font_GetDefaultHandle(), "ab", 1);
	frame();
	input.mouse.leftDown = false;
	input.typedCodepoints = { 'X' };
	frame();
	Check(state.text == "Xcd", "mouse drag selects text and typing replaces it");
	const auto reset = [&](const std::string& text, int caret) {
		state = UITextInputState{};
		state.text = text;
		state.caret = caret;
		state.focused = true;
		input = UIInputState{};
	};
	const auto keyEvent = [&](uint32_t keyValue, uint32_t modifiers = 0) {
		input.typedCodepoints.clear();
		input.textEvents = { { UITextInputEvents::EventType::EditKey, keyValue, modifiers } };
		frame();
		input.textEvents.clear();
	};
	const auto type = [&](uint32_t cp) {
		input.typedCodepoints = { cp };
		frame();
		input.typedCodepoints.clear();
	};
	reset(u8"Aé中😀B", 10);
	keyEvent(UIEditKey::Left, UI_KEYMOD_SHIFT);
	Check(state.caret == 6 && state.anchor == 10, "shift left selects one complete UTF-8 codepoint");
	type('X');
	Check(state.text == u8"Aé中XB", "typing replaces UTF-8 selection");
	keyEvent('Z', UI_KEYMOD_CTRL);
	Check(state.text == u8"Aé中😀B" && state.caret == 6 && state.anchor == 10,
		"undo restores text and selection");
	keyEvent('Z', UI_KEYMOD_CTRL | UI_KEYMOD_SHIFT);
	Check(state.text == u8"Aé中XB", "ctrl shift Z redoes replacement");
	reset("one two", 7);
	keyEvent(UIEditKey::Left, UI_KEYMOD_CTRL | UI_KEYMOD_SHIFT);
	Check(state.caret == 4 && state.anchor == 7, "ctrl shift left selects previous word");
	keyEvent(UIEditKey::Home, UI_KEYMOD_SHIFT);
	Check(state.caret == 0 && state.anchor == 7, "shift home extends to line start");
	keyEvent(UIEditKey::Right);
	Check(state.caret == 7 && state.anchor == 7, "right collapses selection to its right edge");
	keyEvent(UIEditKey::Home);
	keyEvent(UIEditKey::Right, UI_KEYMOD_CTRL);
	Check(state.caret == 4 && state.anchor == 4, "ctrl right skips word and spaces");
	keyEvent(UIEditKey::End, UI_KEYMOD_SHIFT);
	Check(state.caret == 7 && state.anchor == 4, "shift end extends to line end");
	keyEvent('A', UI_KEYMOD_CTRL);
	Check(state.caret == 7 && state.anchor == 0, "ctrl A selects all");
	keyEvent('C', UI_KEYMOD_CTRL);
	std::string clipboard;
	UIPlatform_Get()->GetClipboardText(clipboard);
	Check(clipboard == "one two" && state.text == clipboard, "copy round trips through default clipboard");
	keyEvent('X', UI_KEYMOD_CTRL);
	Check(state.text.empty(), "cut removes selection");
	keyEvent('V', UI_KEYMOD_CTRL);
	Check(state.text == "one two", "paste inserts clipboard contents");
	style.multiline = false;
	reset("old", 3);
	UIPlatform_Get()->SetClipboardText(u8"é\r\n中\n😀\rx");
	keyEvent('A', UI_KEYMOD_CTRL);
	state.maxLength = 6;
	keyEvent('V', UI_KEYMOD_CTRL);
	Check(state.text == u8"é中" && state.caret == 5 && state.anchor == 5,
		"single-line paste drops newlines and truncates only at UTF-8 boundaries");
	keyEvent(UIEditKey::Backspace);
	Check(state.text == u8"é", "backspace removes complete UTF-8 codepoint");
	keyEvent('Z', UI_KEYMOD_CTRL);
	Check(state.text == u8"é中" && state.caret == 5 && state.anchor == 5,
		"undo backspace restores unselected caret");
	keyEvent(UIEditKey::Home);
	keyEvent(UIEditKey::Delete);
	Check(state.text == u8"中", "delete removes complete UTF-8 codepoint");
	keyEvent('A', UI_KEYMOD_CTRL);
	keyEvent(UIEditKey::Delete);
	Check(state.text.empty(), "delete removes selection");
	reset("", 0);
	type('a');
	type('b');
	type('c');
	keyEvent('Z', UI_KEYMOD_CTRL);
	Check(state.text.empty(), "consecutive typing coalesces into one undo step");
	keyEvent('Y', UI_KEYMOD_CTRL);
	Check(state.text == "abc", "ctrl Y redoes typing group");
	input = UIInputState{};
	UITextInputHandleInput(state, input, rect, Font_GetDefaultHandle(), 1.1f,
		false, style, g_uiTheme);
	type('d');
	keyEvent('Z', UI_KEYMOD_CTRL);
	Check(state.text == "abc", "one second pause breaks typing group");
	keyEvent(UIEditKey::Left);
	type('X');
	keyEvent('Z', UI_KEYMOD_CTRL);
	Check(state.text == "abc", "caret movement breaks typing group");
	keyEvent('Y', UI_KEYMOD_CTRL);
	keyEvent('Z', UI_KEYMOD_CTRL);
	type('Q');
	keyEvent('Y', UI_KEYMOD_CTRL);
	Check(state.text == "abQc", "new edit clears redo branch");
	state.text = "external";
	state.caret = 8;
	keyEvent('Z', UI_KEYMOD_CTRL);
	Check(state.text == "external" && state.anchor == state.caret,
		"external bound value clears history and selection");
	reset("abc", 3);
	frame();
	state.caret = 0;
	type('X');
	Check(state.text == "Xabc", "external caret-only writes preserve insertion behavior");
	reset("abc", 3);
	type('X');
	state.caret = 0;
	type('Y');
	keyEvent('Z', UI_KEYMOD_CTRL);
	Check(state.text == "abcX", "external caret jump breaks typing coalescing");
	reset("abc", 3);
	frame();
	keyEvent('A', UI_KEYMOD_CTRL | UI_KEYMOD_ALT);
	type(0xE9);
	Check(state.text == u8"abcé", "AltGr shortcut letters do not select or edit the buffer");
	reset("", 0);
	for (int i = 0; i < 105; ++i)
		keyEvent(UIEditKey::Enter);
	// Each paste is a separate non-typing edit.
	UIPlatform_Get()->SetClipboardText("x");
	for (int i = 0; i < 105; ++i)
		keyEvent('V', UI_KEYMOD_CTRL);
	for (int i = 0; i < 105; ++i)
		keyEvent('Z', UI_KEYMOD_CTRL);
	Check(state.text == "xxxxx", "undo retains only the most recent 100 edits");
	reset("safe", 4);
	keyEvent('A', UI_KEYMOD_CTRL);
	input.inputConsumed = true;
	keyEvent('V', UI_KEYMOD_CTRL);
	keyEvent('Z', UI_KEYMOD_CTRL);
	Check(state.text == "safe", "modal ownership blocks paste and undo");
	input.inputConsumed = false;
	style.multiline = true;
	reset("ab\ncd", 1);
	keyEvent(UIEditKey::Down, UI_KEYMOD_SHIFT);
	Check(state.caret == 4 && state.anchor == 1, "shift down selects across visual lines");
	keyEvent(UIEditKey::Up, UI_KEYMOD_SHIFT);
	Check(state.caret == 1 && state.anchor == 1, "shift up returns selection to anchor");
	reset("one two", 0);
	input.mouse.pos = { 9, 12 };
	input.mouse.leftPressed = true;
	input.mouse.leftDoubleClicked = true;
	input.mouse.leftDown = true;
	frame();
	Check(state.caret == 3 && state.anchor == 0, "double click selects word under pointer");
	input.mouse.leftPressed = false;
	input.mouse.leftDoubleClicked = false;
	frame();
	Check(state.caret == 3 && state.anchor == 0, "holding double click preserves selected word");
	input.mouse.leftDown = false;
	frame();
	Check(state.caret == 3 && state.anchor == 0, "releasing double click preserves selected word");
	input.mouse.leftPressed = true;
	input.mouse.leftDoubleClicked = false;
	input.keyMods = UI_KEYMOD_SHIFT;
	input.mouse.pos.x = 8 + (int)Font_MeasureTextWidthScaled(Font_GetDefaultHandle(), "one two", 1);
	frame();
	Check(state.caret == 7 && state.anchor == 0, "shift click extends existing anchor");
	UIDrawList selectedDraw;
	UIEmitTextInput(selectedDraw, state, Font_GetDefaultHandle(), rect, g_uiTheme, input, style);
	state.anchor = state.caret;
	UIDrawList plainDraw;
	UIEmitTextInput(plainDraw, state, Font_GetDefaultHandle(), rect, g_uiTheme, input, style);
	Check(selectedDraw.Commands().size() == plainDraw.Commands().size() + 1,
		"selection emits one highlight behind text without changing unselected drawing");
	reset("ab\ncd", 4);
	state.anchor = 1;
	UIDrawList multilineDraw;
	UIEmitTextInput(multilineDraw, state, Font_GetDefaultHandle(), rect, g_uiTheme, input, style);
	state.anchor = state.caret;
	UIDrawList multilinePlain;
	UIEmitTextInput(multilinePlain, state, Font_GetDefaultHandle(), rect, g_uiTheme, input, style);
	Check(multilineDraw.Commands().size() == multilinePlain.Commands().size() + 2,
		"multiline selection highlights every selected visual line");
	reset("abcdef", 6);
	keyEvent('A', UI_KEYMOD_CTRL);
	state.text = "xy";
	state.caret = 2;
	UIDrawList externalDraw;
	UIEmitTextInput(externalDraw, state, Font_GetDefaultHandle(), rect, g_uiTheme, input, style);
	state.anchor = state.caret;
	UIDrawList externalPlain;
	UIEmitTextInput(externalPlain, state, Font_GetDefaultHandle(), rect, g_uiTheme, input, style);
	Check(externalDraw.Commands().size() == externalPlain.Commands().size(),
		"external text replacement before emit cannot display stale selection");
	reset("ab", 2);
	type('c');
	state.maxLength = 1;
	keyEvent('Z', UI_KEYMOD_CTRL);
	Check(state.text == "abc", "undo refuses snapshots exceeding a tightened maxLength");
	reset("", 0);
	UIPlatform_Get()->SetClipboardText(std::string("A\xF0\x80\x80\x80") + u8"é");
	keyEvent('V', UI_KEYMOD_CTRL);
	Check(state.text == u8"Aé", "paste rejects malformed and overlong UTF-8");
	reset("", 0);
	type(0xD800);
	Check(state.text.empty(), "surrogate codepoints cannot enter UTF-8 text");
	struct CursorPlatform : UIPlatform
	{
		UIPlatform* clipboard = nullptr;
		UIMouseCursor cursor = UIMouseCursor::Arrow;
		bool GetClipboardText(std::string& text) override { return clipboard->GetClipboardText(text); }
		bool SetClipboardText(const std::string& text) override { return clipboard->SetClipboardText(text); }
		void SetMouseCursor(UIMouseCursor value) override { cursor = value; }
		float DoubleClickSeconds() override { return 0.5f; }
	} platform;
	platform.clipboard = UIPlatform_Get();
	UIPlatform_Set(&platform);
	input.mouse.pos = { 20, 20 };
	frame();
	Check(platform.cursor == UIMouseCursor::TextBeam, "hovered retained field requests text cursor");
	platform.cursor = UIMouseCursor::Arrow;
	input.inputConsumed = true;
	frame();
	Check(platform.cursor == UIMouseCursor::Arrow, "consumed field does not request text cursor");
	input.inputConsumed = false;
	input.mouse.pos = { 500, 500 };
	frame();
	Check(platform.cursor == UIMouseCursor::Arrow, "field outside pointer does not request text cursor");
	UIPlatform_Set(nullptr);

	// Text clears a nine-patch skin's frame: horizontally always, vertically
	// for multiline areas. Unskinned fields keep the style padding.
	{
		UITextInputState framed;
		framed.text = "Framed";
		UITextInputStyle frameStyle;
		frameStyle.showPrompt = false;
		frameStyle.multiline = true;
		const Rect2D frameRect(100.f, 100.f, 400.f, 200.f);
		auto firstText = [&](const UITextInputStyle& s) {
			UIDrawList list;
			UIEmitTextInput(list, framed, Font_GetDefaultHandle(), frameRect, g_uiTheme, UIInputState{}, s);
			for (const auto& cmd : list.Commands())
				if (cmd.type == UIDrawCommandType::Text) return cmd.text.rect;
			return Rect2D();
		};
		const Rect2D plain = firstText(frameStyle);
		Check(plain.x == frameRect.x + frameStyle.padding, "unskinned field keeps style padding");
		const UIChromeSkin savedSkin = g_screenTheme.textInputSkin;
		g_screenTheme.textInputSkin.enabled = true;
		g_screenTheme.textInputSkin.isNinePatch = true;
		for (int& b : g_screenTheme.textInputSkin.border) b = 8;
		const Rect2D skinned = firstText(frameStyle);
		Check(skinned.x >= frameRect.x + 8.f + 2.f && skinned.y >= frameRect.y + 8.f + 2.f,
			"multiline text clears the skin frame on both axes");
		frameStyle.multiline = false;
		const Rect2D single = firstText(frameStyle);
		Check(single.x >= frameRect.x + 8.f + 2.f && single.y == frameRect.y + frameStyle.padding,
			"single-line text clears the frame horizontally, keeps vertical padding");
		g_screenTheme.textInputSkin.contentInset = 20;
		Check(firstText(frameStyle).x == frameRect.x + 20.f, "skin contentInset overrides the slice border");
		g_screenTheme.textInputSkin = savedSkin;
	}

	{
		UITextInputState words;
		words.text = "one two  three";
		words.focused = true;
		words.caret = words.anchor = (int)words.text.size();
		const auto press = [&](uint32_t vk) {
			UIInputState in;
			in.textEvents.push_back({ UITextInputEvents::EventType::EditKey, vk, UI_KEYMOD_CTRL });
			UITextInputHandleInput(words, in, rect, Font_GetDefaultHandle(), .016f, false, style, g_uiTheme, false);
		};
		press(UIEditKey::Backspace);
		Check(words.text == "one two  ", "Ctrl+Backspace deletes the word before the caret");
		words.caret = words.anchor = 0;
		press(UIEditKey::Delete);
		Check(words.text.compare(0, 3, "two") == 0 || words.text.compare(0, 4, " two") == 0, "Ctrl+Delete deletes the word after the caret");
		press('Z');
		Check(words.text == "one two  ", "and it can be undone");
	}
	std::printf("Text editing failures: %d\n", failures);
	return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}



