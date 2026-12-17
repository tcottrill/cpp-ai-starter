// SPDX-License-Identifier: MIT
#pragma once

#include <vector>
#include <cstdint>
#include <cstddef>
#include "ui_text_input_events.h"
#include "ui_coordinates.h"
#include "ui_navigation_events.h"
#include "ui_navigation_win32.h"
#include "ui_key_mods.h"
#include "ui_double_click.h"



struct UIPoint { int x = 0; int y = 0; };

// Sampled by the installed platform adapter; all coordinates are client pixels.
struct UIInputSample
{
    int x = 0;
    int y = 0;
    int clientWidth = 0;
    int clientHeight = 0;
    int wheelAccum = 0;
    bool leftDown = false;
    bool rightDown = false;
    bool middleDown = false;
    bool focused = true;
    uint32_t keyMods = 0;
    double timeSeconds = 0.0;
    // How often each button has gone down since the program started: count every press
    // in the window's button event. Then a press and release between two frames (a tap on
    // a touch screen or pad, or any click while a frame takes long) is still a click.
    // Left at 0, only what the buttons are at the moment of the sample is seen.
    uint32_t leftPresses = 0;
    uint32_t rightPresses = 0;
    uint32_t middlePresses = 0;
};
using UIInputSampler = UIInputSample (*)(bool asOpenGLCoords);
void UIInput_SetSampler(UIInputSampler sampler);

// -----------------------------------------------------------------------------
// UIRect
// Simple integer UI rectangle in client coordinates.
// -----------------------------------------------------------------------------
struct UIRect
{
	int x = 0;
	int y = 0;
	int w = 0;
	int h = 0;
};

// -----------------------------------------------------------------------------
// UIPointInRect
// Returns true if the point lies inside the rectangle.
// Left/top inclusive, right/bottom exclusive.
// -----------------------------------------------------------------------------
static inline bool UIPointInRect(int px, int py, const UIRect& r)
{
	return (px >= r.x) && (py >= r.y) && (px < (r.x + r.w)) && (py < (r.y + r.h));
}

// -----------------------------------------------------------------------------
// UIMouseState
// Per-frame latched mouse state for UI work.
// Uses GetMouseState() for real client-space cursor coordinates.
// Wheel is derived from cumulative raw wheel delta.
// -----------------------------------------------------------------------------
struct UIMouseState
{
	UIPoint pos{ 0, 0 };
	UIPoint prevPos{ 0, 0 };

	int dx = 0;
	int dy = 0;

	int wheelDelta = 0;
	int wheelAccum = 0;

	bool leftDown = false;
	bool rightDown = false;
	bool middleDown = false;

	bool leftPressed = false;
	bool rightPressed = false;
	bool middlePressed = false;

	bool leftReleased = false;
	bool rightReleased = false;
	bool middleReleased = false;

	bool leftClicked = false;
	bool leftDoubleClicked = false;
	bool rightClicked = false;
	bool middleClicked = false;

	bool draggingLeft = false;
	bool draggingRight = false;
	bool draggingMiddle = false;

	bool moved = false;
	bool coordinatesChanged = false;
	bool anyPressed = false;
	bool anyReleased = false;
};

// -----------------------------------------------------------------------------
// Named navigation actions. The host (an adapter) fills UIInputState::actionNav
// each frame after BeginFrame; the GUI reads only these fields.
// -----------------------------------------------------------------------------
enum class UIActionKey : uint8_t { Left, Right, Up, Down, Next, Prev, Accept, Back, Count };

struct UIActionNav
{
	bool pressed[(int)UIActionKey::Count] = {};   // went down this frame
	bool down[(int)UIActionKey::Count]    = {};   // held
};

// Navigation suppression (a focused text field). The flag is only forwarded to
// the host through the hook; nothing in the GUI reads it. Header-only so test
// programs need no extra source file.
namespace UIInputNavDetail
{
	inline void (*g_hook)(bool) = nullptr;
	inline bool g_suppressed = false;
}
inline void UIInput_SetNavSuppressHook(void (*hook)(bool suppressed)) { UIInputNavDetail::g_hook = hook; }
inline void UIInput_SetNavSuppressed(bool suppressed)
{
	UIInputNavDetail::g_suppressed = suppressed;
	if (UIInputNavDetail::g_hook) UIInputNavDetail::g_hook(suppressed);
}
inline bool UIInput_NavSuppressed() { return UIInputNavDetail::g_suppressed; }

// -----------------------------------------------------------------------------
// Every key press, for UIContext::Shortcut. The host pushes it from the window's
// key-down event, beside whatever else it does with the key. key is a Win32
// virtual-key value, as for edit keys.
// -----------------------------------------------------------------------------
struct UIKeyPress
{
	uint32_t key = 0;
	uint32_t mods = 0;      // UI_KEYMOD_*
	bool repeat = false;    // the keyboard's own repeat of a held key
};
namespace UIKeyEvents
{
	inline std::vector<UIKeyPress>& Queue()
	{
		static std::vector<UIKeyPress> presses;
		return presses;
	}
	inline void Push(uint32_t key, uint32_t mods, bool repeat = false) { Queue().push_back({ key, mods, repeat }); }
	inline void Clear() { Queue().clear(); }
}

// -----------------------------------------------------------------------------
// UIInputState
// Small UI input bridge.
// Call BeginFrame() once per frame before using any UI helpers.
// -----------------------------------------------------------------------------
struct UIInputState
{
	UIMouseState mouse{};
	uint32_t keyMods = 0;
	UIDoubleClickDetector doubleClick;

	bool useOpenGLCoords = false;
	bool initialized = false;
	mutable bool inputConsumed = false;

	int dragThreshold = 2;

	bool prevLeftDown = false;
	bool prevRightDown = false;
	bool prevMiddleDown = false;
	uint32_t seenPresses[3] = {};   // left, right, middle: presses already handed out

	int rawWheelLast = 0;
	UICoordinates::Tracker coordinates;
	UICoordinates::WheelTracker wheel;
	std::vector<UIKeyPress> keyPresses;      // UIKeyEvents, taken by Shortcut
	std::vector<uint32_t> typedCodepoints;   // filled each frame from WM_CHAR
	std::vector<uint32_t> pressedEditKeys;   // filled each frame from WM_KEYDOWN
	std::vector<UITextInputEvents::Event> textEvents; // ordered WM_CHAR / edit-key stream
	std::vector<UINavigationKey> pressedNavigationKeys;
	mutable std::vector<UIRect> hitClips;
	std::vector<UINavigationKey> navigationEdges;
	std::vector<UINavigationKey> heldNavigationKeys;
	bool navigationEdgesAvailable = false;
	UIActionNav actionNav;   // filled by the host adapter after BeginFrame

	bool ActionPressed(UIActionKey k) const { return actionNav.pressed[(int)k]; }
	bool ActionDown(UIActionKey k) const { return actionNav.down[(int)k]; }

	void Reset()
	{
		mouse = UIMouseState{};
		keyMods = 0;
		doubleClick.Reset();
		useOpenGLCoords = false;
		initialized = false;
		prevLeftDown = false;
		prevRightDown = false;
		prevMiddleDown = false;
		rawWheelLast = 0;
		coordinates.Reset();
		wheel.Reset();
		inputConsumed = false;
		keyPresses.clear();
		UIKeyEvents::Clear();
		textEvents.clear();
		typedCodepoints.clear();
		pressedEditKeys.clear();
		pressedNavigationKeys.clear();
		navigationEdges.clear();
		heldNavigationKeys.clear();
		navigationEdgesAvailable = false;
		actionNav = UIActionNav{};
		UINavigationEvents::Clear();
		hitClips.clear();
	}

	void BeginFrame(bool asOpenGLCoords = false, int logicalW = 0, int logicalH = 0);

	bool IsMouseOver(const UIRect& r) const
	{
		return UIPointInRect(mouse.pos.x, mouse.pos.y, r) &&
			IsPointVisible(mouse.pos.x, mouse.pos.y);
	}

	bool IsPointVisible(int x, int y) const
	{
		for (const UIRect& clip : hitClips)
			if (!UIPointInRect(x, y, clip)) return false;
		return true;
	}

	bool IsMouseOver(int x, int y, int w, int h) const
	{
		UIRect r{ x, y, w, h };
		return IsMouseOver(r);
	}

	bool IsLDown() const { return mouse.leftDown; }
	bool IsRDown() const { return mouse.rightDown; }
	bool IsMDown() const { return mouse.middleDown; }

	bool WasLPressed() const { return mouse.leftPressed; }
	bool WasRPressed() const { return mouse.rightPressed; }
	bool WasMPressed() const { return mouse.middlePressed; }

	bool WasLReleased() const { return mouse.leftReleased; }
	bool WasRReleased() const { return mouse.rightReleased; }
	bool WasMReleased() const { return mouse.middleReleased; }

	bool WasLClicked() const { return mouse.leftClicked; }
	bool WasRClicked() const { return mouse.rightClicked; }
	bool WasMClicked() const { return mouse.middleClicked; }

	bool WasWheelUp() const { return mouse.wheelDelta > 0; }
	bool WasWheelDown() const { return mouse.wheelDelta < 0; }

	bool IsLPressedIn(const UIRect& r) const
	{
		return mouse.leftPressed && IsMouseOver(r);
	}

	bool IsLClickedIn(const UIRect& r) const
	{
		return mouse.leftClicked && IsMouseOver(r);
	}

	bool IsRClickedIn(const UIRect& r) const
	{
		return mouse.rightClicked && IsMouseOver(r);
	}

	bool IsHoveredOrDownIn(const UIRect& r) const
	{
		return IsMouseOver(r) || (mouse.leftDown && IsMouseOver(r));
	}

	bool WasKeyPressed(uint32_t vk) const
	{
		for (std::size_t i = 0; i < pressedEditKeys.size(); ++i)
			if (pressedEditKeys[i] == vk) return true;
		return false;
	}

	int CountKeyPresses(uint32_t vk) const
	{
		int n = 0;
		for (std::size_t i = 0; i < pressedEditKeys.size(); ++i)
			if (pressedEditKeys[i] == vk) ++n;
		return n;
	}

	void GetNavigationKeys(std::vector<UINavigationKey>& out) const
	{
		out = pressedNavigationKeys;
		if (out.empty())
			UINavigationWin32::AppendLegacyEditKeys(pressedEditKeys, out);
	}

};

// Drawing and hit-test clips have matching lexical scopes. The original
// input reference is retained so caller-owned child thunks see the clip too.
class UIInputClipScope
{
	const UIInputState& ui_;
public:
	UIInputClipScope(const UIInputState& ui, const UIRect& clip) : ui_(ui)
	{
		ui_.hitClips.push_back(clip);
	}
	~UIInputClipScope() { ui_.hitClips.pop_back(); }
	UIInputClipScope(const UIInputClipScope&) = delete;
	UIInputClipScope& operator=(const UIInputClipScope&) = delete;
};

// -----------------------------------------------------------------------------
// Optional global-style helper
// -----------------------------------------------------------------------------
static inline bool UI_IsMouseOverRect(const UIInputState& ui, int x, int y, int w, int h)
{
	return ui.IsMouseOver(x, y, w, h);
}
