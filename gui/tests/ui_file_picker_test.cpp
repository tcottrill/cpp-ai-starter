// SPDX-License-Identifier: MIT
#include "ui_file_picker.h"
#include "ui_draw.h"
#include "screen_theme.h"
#include "ui_input.h"
#include "sys_dir.h"
#include "winfont.h"

#ifdef _WIN32
#include <Windows.h>
#else
// Elsewhere only the process id and four Win32 virtual-key codes are needed,
// with the same values Windows gives them (the checks below compare against them).
#include <unistd.h>
static unsigned long GetCurrentProcessId() { return (unsigned long)getpid(); }
static const unsigned VK_NEXT = 0x22, VK_F1 = 0x70, VK_RETURN = 0x0D, VK_ESCAPE = 0x1B;
#endif
#include <cassert>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

ScreenTheme g_screenTheme;

bool UIAtlas_FindRegion(const std::string&, const std::string&, UIAtlasRegion&) { return false; }

namespace fs = std::filesystem;

struct Fixture
{
	fs::path root;
	Fixture()
	{
		const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
		root = fs::temp_directory_path() / fs::path("ui-picker-tests-" +
			std::to_string(GetCurrentProcessId()) + "-" + std::to_string(stamp));
		assert(fs::create_directory(root));
		fs::create_directory(root / "child");
		for (int i = 0; i < 80; ++i)
			std::ofstream(root / ("file" + (i < 10 ? std::string("0") : std::string()) +
				std::to_string(i) + ".txt")) << i;
	}
	~Fixture()
	{
		const fs::path temp = fs::temp_directory_path().lexically_normal();
		const std::string name = root.filename().string();
		if (root.parent_path().lexically_normal() == temp &&
			name.rfind("ui-picker-tests-", 0) == 0 && root != temp)
			fs::remove_all(root);
	}
};

static void Tick(UIFilePicker& picker, UIInputState& input, UIDrawList& draw,
	const UITheme& theme, const UIFontSet& fonts, int screenW = 1000, int screenH = 800)
{
	draw.Clear();
	picker.UpdateAndEmit(draw, input, theme, fonts, screenW, screenH, 1.0f / 60.0f);
	input.mouse.leftPressed = false;
	input.mouse.leftClicked = false;
	input.mouse.wheelDelta = 0;
	input.pressedEditKeys.clear();
	input.pressedNavigationKeys.clear();
}

static void TestNavigationQueueAndWin32Adapter()
{
	UINavigationEvents::Clear();
	UINavigationEvents::Push(UINavigationKey::Up);
	UINavigationEvents::Push(UINavigationKey::Accept);
	std::vector<UINavigationKey> keys;
	UINavigationEvents::Drain(keys);
	assert(keys.size() == 2 && keys[0] == UINavigationKey::Up &&
		keys[1] == UINavigationKey::Accept);
	UINavigationEvents::Drain(keys);
	assert(keys.empty());

	UINavigationKey mapped = UINavigationKey::Up;
	assert(UINavigationWin32::TryMapVirtualKey(VK_NEXT, mapped) &&
		mapped == UINavigationKey::PageDown);
	assert(!UINavigationWin32::TryMapVirtualKey(VK_F1, mapped));
}

static void TestClippedRowCannotBeActivatedFromFooter(const fs::path& path)
{
	UIFilePicker picker;
	std::string picked;
	int callbacks = 0;
	picker.OpenWithCallback("Files", UIFilePickerMode::PickFile, "*.txt", path.u8string(),
		[&](const std::string& value, bool cancelled) { if (!cancelled) picked = value; ++callbacks; });
	UIInputState input;
	UIDrawList draw;
	const UITheme theme = MakeDefaultUITheme();
	const UIFontSet fonts{};
	Tick(picker, input, draw, theme, fonts); // Consume the opening frame.

	// One wheel step leaves the last visible row partly below the list clip.
	input.mouse.pos = { 220, 400 };
	input.mouse.wheelDelta = -120;
	Tick(picker, input, draw, theme, fonts);
	input.mouse.pos = { 250, 612 }; // Blank footer space, just outside the list.
	input.mouse.leftPressed = true;
	Tick(picker, input, draw, theme, fonts);
	input.pressedEditKeys = { VK_RETURN };
	Tick(picker, input, draw, theme, fonts);
	assert(callbacks == 0 && picked.empty());
}

static void TestNeutralNavigationAndCallbackOnce(const fs::path& path)
{
	UIFilePicker picker;
	std::string picked;
	int callbacks = 0;
	bool cancelledResult = false;
	const auto callback = [&](const std::string& value, bool cancelled)
	{
		if (!cancelled) picked = value;
		cancelledResult = cancelled;
		++callbacks;
	};
	picker.OpenWithCallback("Files", UIFilePickerMode::PickFile, "*.txt", path.u8string(), callback);
	UIInputState input;
	UIDrawList draw;
	const UITheme theme = MakeDefaultUITheme();
	const UIFontSet fonts{};

	input.pressedNavigationKeys = { UINavigationKey::Accept, UINavigationKey::Cancel };
	Tick(picker, input, draw, theme, fonts);
	assert(picker.IsOpen() && callbacks == 0); // Opening-frame keys are swallowed.

	input.pressedNavigationKeys = {
		UINavigationKey::Home, UINavigationKey::Down, UINavigationKey::Accept };
	Tick(picker, input, draw, theme, fonts);
	assert(picker.IsOpen() && callbacks == 0); // Enter the child directory.
	input.pressedNavigationKeys = { UINavigationKey::Back };
	Tick(picker, input, draw, theme, fonts);
	assert(picker.IsOpen() && callbacks == 0); // Backspace returns to its parent.

	input.pressedNavigationKeys = {
		UINavigationKey::Home, UINavigationKey::Down, UINavigationKey::Down,
		UINavigationKey::Accept, UINavigationKey::Down };
	Tick(picker, input, draw, theme, fonts);
	assert(callbacks == 1 && picked == (path / "file00.txt").u8string());
	assert(!cancelledResult && !picker.IsOpen());
	Tick(picker, input, draw, theme, fonts);
	assert(callbacks == 1); // Closing prevents a repeated callback.

	picker.OpenWithCallback("Files", UIFilePickerMode::PickFile, "*.txt", path.u8string(), callback);
	Tick(picker, input, draw, theme, fonts);
	input.pressedNavigationKeys = {
		UINavigationKey::Home, UINavigationKey::Down,
		UINavigationKey::Accept, UINavigationKey::Cancel };
	Tick(picker, input, draw, theme, fonts);
	assert(callbacks == 2 && cancelledResult && !picker.IsOpen()); // Cancel wins over Accept.

	// Legacy callers that fill pressedEditKeys directly still reach the picker.
	picker.OpenWithCallback("Files", UIFilePickerMode::PickFile, "*.txt", path.u8string(), callback);
	Tick(picker, input, draw, theme, fonts);
	input.pressedEditKeys = { VK_ESCAPE };
	Tick(picker, input, draw, theme, fonts);
	assert(callbacks == 3 && cancelledResult && !picker.IsOpen());
}

static void TestVisibleDoubleClickAndManualWheel(const fs::path& path)
{
	UIFilePicker picker;
	std::string picked;
	int callbacks = 0;
	const auto callback = [&](const std::string& value, bool cancelled)
	{
		if (!cancelled) picked = value;
		++callbacks;
	};
	picker.OpenWithCallback("Files", UIFilePickerMode::PickFile, "*.txt", path.u8string(), callback);
	UIInputState input;
	UIDrawList draw;
	const UITheme theme = MakeDefaultUITheme();
	const UIFontSet fonts{};
	Tick(picker, input, draw, theme, fonts);

	// The directory entry is row 1; a double click still navigates into it.
	input.mouse.pos = { 220, 243 };
	input.mouse.leftPressed = true;
	Tick(picker, input, draw, theme, fonts);
	input.mouse.leftPressed = true;
	Tick(picker, input, draw, theme, fonts);
	assert(picker.IsOpen() && callbacks == 0);

	input.pressedNavigationKeys = { UINavigationKey::Back };
	Tick(picker, input, draw, theme, fonts);
	assert(picker.IsOpen() && callbacks == 0);

	// A visible file double click still accepts exactly once.
	input.mouse.pos = { 220, 267 };
	input.mouse.leftPressed = true;
	Tick(picker, input, draw, theme, fonts);
	input.mouse.leftPressed = true;
	Tick(picker, input, draw, theme, fonts);
	assert(callbacks == 1 && picked == (path / "file00.txt").u8string());

	// A selected row must not snap a manually scrolled list back to its top.
	picked.clear();
	picker.OpenWithCallback("Files", UIFilePickerMode::PickFile, "*.txt", path.u8string(), callback);
	Tick(picker, input, draw, theme, fonts);
	input.mouse.pos = { 220, 243 };
	input.mouse.leftPressed = true;
	Tick(picker, input, draw, theme, fonts);
	input.mouse.pos = { 220, 400 };
	input.mouse.wheelDelta = -120;
	Tick(picker, input, draw, theme, fonts);
	input.mouse.pos = { 220, 322 };
	input.mouse.leftPressed = true;
	Tick(picker, input, draw, theme, fonts);
	input.pressedNavigationKeys = { UINavigationKey::Accept };
	Tick(picker, input, draw, theme, fonts);
	assert(callbacks == 2 && picked == (path / "file06.txt").u8string());
}

int main()
{
	Fixture fixture;
	TestNavigationQueueAndWin32Adapter();
	TestClippedRowCannotBeActivatedFromFooter(fixture.root);
	TestNeutralNavigationAndCallbackOnce(fixture.root);
	TestVisibleDoubleClickAndManualWheel(fixture.root);
	std::cout << "Picker clipping, navigation, mouse activation, scrolling, and callback-once checks passed\n";
	return 0;
}
