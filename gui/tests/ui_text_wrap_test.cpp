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
	{
		std::fprintf(stderr, "Could not initialize test font\n");
		return EXIT_FAILURE;
	}

	FontHandle font = Font_GetDefaultHandle();
	std::vector<UITextInput_WrappedLine> lines;
	const char* utf8Cases[] = { u8"éA", u8"中A", u8"😀A" };
	const char* utf8Names[] = { "2-byte", "3-byte", "4-byte" };
	for (int i = 0; i < 3; ++i)
	{
		const std::string sample = utf8Cases[i];
		UITextInput_WrapText(font, sample, 0.5f, 1.0f, lines);
		Check(LinesPreserveUtf8(sample, lines), utf8Names[i]);
	}

	const std::string mixedWord = u8"AéB";
	const float widthAfterA = Font_MeasureTextWidthScaled(font, "A", 1.0f) + 1.0f;
	UITextInput_WrapText(font, mixedWord, widthAfterA, 1.0f, lines);
	Check(LinesPreserveUtf8(mixedWord, lines),
		"mixed UTF-8 long word preserves every codepoint at wrap");

	const std::string longWord = u8"éééé";
	UITextInput_WrapText(font, longWord, 0.5f, 1.0f, lines);
	Check(LinesPreserveUtf8(longWord, lines) && lines.size() > 1,
		"long UTF-8 words hard-break only at codepoint boundaries");

	const std::string utf8 = u8"Aé中😀B";
	UITextInput_WrappedLine caretLine{ 0, (int)utf8.size(), 0.0f, false };
	const int caretAtGlyph = UITextInput_ColumnByteForX(font, utf8, caretLine,
		Font_MeasureTextWidthScaled(font, u8"Aé", 1.0f), 1.0f);
	Check(IsUtf8Boundary(utf8, caretAtGlyph), "mouse caret mapping returns UTF-8 byte boundary");
	Check(IsUtf8Boundary(utf8, UITextInput_Utf8PrevStart(utf8, 3)) &&
		IsUtf8Boundary(utf8, UITextInput_Utf8NextStart(utf8, 3)),
		"left/right caret helpers preserve UTF-8 boundaries");

	UITextInput_WrapText(font, "ab cd\nxy", 1000.0f, 1.0f, lines);
	Check(lines.size() == 2 && lines[0].byteStart == 0 && lines[0].byteEnd == 5 &&
		lines[0].originalNewline && lines[1].byteStart == 6 && lines[1].byteEnd == 8,
		"ASCII spaces and hard newline retain existing layout");
	UITextInput_WrapText(font, "abcdefgh", 1.0f, 1.0f, lines);
	Check(lines.size() == 8 && lines.front().byteEnd == 1 && lines.back().byteStart == 7,
		"ASCII long-word wrapping retains one-byte narrow-width behavior");
	UITextInput_WrapText(font, "tail  \n", 1000.0f, 1.0f, lines);
	Check(lines.size() == 2 && lines[0].byteEnd == 6 && lines[0].originalNewline &&
		lines[1].byteStart == 7 && lines[1].byteEnd == 7,
		"trailing spaces and newline keep their caret line boundaries");

	Font_Destroy(font);
	std::printf("UI text wrap tests: %d failure(s)\n", failures);
	return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
