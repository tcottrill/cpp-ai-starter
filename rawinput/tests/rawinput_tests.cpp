// Tests for the shared rawinput library. No real devices are needed: records
// are built by hand and fed through RawInput_Inject into a message-only
// window's session. A null hDevice is the merged stream; a made-up handle
// stands in for one physical device.
//
// The machine's own mice and keyboards are still enumerated by Initialize, so
// every per-device test reads the device count first and works relative to it.
//
//   rawinput_tests.exe            runs everything
//   rawinput_tests.exe --child    helper: exits without calling Shutdown
//   rawinput_tests.exe --child-sync
#include "microtest.h"
#include "../rawinput.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// ---------------------------------------------------------------------------
// The legacy KEY_* names must keep the values of the classic header.
// ---------------------------------------------------------------------------
static_assert(KEY_A == 0x41 && KEY_B == 0x42 && KEY_C == 0x43 && KEY_D == 0x44 && KEY_E == 0x45 &&
              KEY_F == 0x46 && KEY_G == 0x47 && KEY_H == 0x48 && KEY_I == 0x49 && KEY_J == 0x4a &&
              KEY_K == 0x4b && KEY_L == 0x4c && KEY_M == 0x4d && KEY_N == 0x4e && KEY_O == 0x4f &&
              KEY_P == 0x50 && KEY_Q == 0x51 && KEY_R == 0x52 && KEY_S == 0x53 && KEY_T == 0x54 &&
              KEY_U == 0x55 && KEY_V == 0x56 && KEY_W == 0x57 && KEY_X == 0x58 && KEY_Y == 0x59 &&
              KEY_Z == 0x5a, "letters");
static_assert(KEY_0 == 0x30 && KEY_1 == 0x31 && KEY_2 == 0x32 && KEY_3 == 0x33 && KEY_4 == 0x34 &&
              KEY_5 == 0x35 && KEY_6 == 0x36 && KEY_7 == 0x37 && KEY_8 == 0x38 && KEY_9 == 0x39,
              "digits");
static_assert(KEY_0_PAD == VK_NUMPAD0 && KEY_1_PAD == VK_NUMPAD1 && KEY_2_PAD == VK_NUMPAD2 &&
              KEY_3_PAD == VK_NUMPAD3 && KEY_4_PAD == VK_NUMPAD4 && KEY_5_PAD == VK_NUMPAD5 &&
              KEY_6_PAD == VK_NUMPAD6 && KEY_7_PAD == VK_NUMPAD7 && KEY_8_PAD == VK_NUMPAD8 &&
              KEY_9_PAD == VK_NUMPAD9, "numpad digits");
static_assert(KEY_F1 == VK_F1 && KEY_F2 == VK_F2 && KEY_F3 == VK_F3 && KEY_F4 == VK_F4 &&
              KEY_F5 == VK_F5 && KEY_F6 == VK_F6 && KEY_F7 == VK_F7 && KEY_F8 == VK_F8 &&
              KEY_F9 == VK_F9 && KEY_F10 == VK_F10 && KEY_F11 == VK_F11 && KEY_F12 == VK_F12,
              "function keys");
static_assert(KEY_ESC == VK_ESCAPE && KEY_TILDE == 0xc0 && KEY_MINUS == 0xbd && KEY_EQUALS == 0xbb &&
              KEY_BACKSPACE == VK_BACK && KEY_TAB == VK_TAB && KEY_OPENBRACE == 0xdb &&
              KEY_CLOSEBRACE == 0xdd && KEY_ENTER == VK_RETURN && KEY_COLON == 0xba &&
              KEY_QUOTE == 0xde && KEY_BACKSLASH == 0xdc && KEY_BACKSLASH2 == 0xdc &&
              KEY_COMMA == 0xbc && KEY_STOP == 0xbe && KEY_SLASH == 0xbf && KEY_SPACE == VK_SPACE,
              "main block");
static_assert(KEY_INSERT == VK_INSERT && KEY_DEL == VK_DELETE && KEY_HOME == VK_HOME &&
              KEY_END == VK_END && KEY_PGUP == VK_PRIOR && KEY_PGDN == VK_NEXT &&
              KEY_LEFT == VK_LEFT && KEY_RIGHT == VK_RIGHT && KEY_UP == VK_UP &&
              KEY_DOWN == VK_DOWN, "navigation");
static_assert(KEY_SLASH_PAD == VK_DIVIDE && KEY_ASTERISK == VK_MULTIPLY &&
              KEY_MINUS_PAD == VK_SUBTRACT && KEY_PLUS_PAD == VK_ADD &&
              KEY_DEL_PAD == VK_DECIMAL && KEY_ENTER_PAD == VK_SEPARATOR &&
              KEY_PRTSCR == VK_SNAPSHOT && KEY_PAUSE == VK_PAUSE, "numpad operators");
static_assert(KEY_ABNT_C1 == 0xc1 && KEY_YEN == 125 && KEY_KANA == VK_KANA && KEY_CONVERT == 121 &&
              KEY_NOCONVERT == 123 && KEY_AT == 145 && KEY_CIRCUMFLEX == 144 && KEY_COLON2 == 146 &&
              KEY_KANJI == 148 && KEY_EQUALS_PAD == 0x00 && KEY_BACKQUOTE == 192 &&
              KEY_SEMICOLON == 0xba, "international keys");
static_assert(KEY_LSHIFT == VK_LSHIFT && KEY_RSHIFT == VK_RSHIFT && KEY_LCONTROL == VK_LCONTROL &&
              KEY_RCONTROL == VK_RCONTROL && KEY_ALT == VK_LMENU && KEY_LMENU == VK_LMENU &&
              KEY_RMENU == VK_RMENU && KEY_ALTGR == VK_RMENU && KEY_LWIN == VK_LWIN &&
              KEY_RWIN == VK_RWIN && KEY_MENU == VK_MENU && KEY_SCRLOCK == VK_SCROLL &&
              KEY_NUMLOCK == VK_NUMLOCK && KEY_CAPSLOCK == VK_CAPITAL && KEY_MAX == 0xEF,
              "modifiers and locks");

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

static HWND g_hwnd = nullptr;

static HWND createMessageWindow() {
    return CreateWindowExW(0, L"STATIC", L"rawinput_tests", 0, 0, 0, 0, 0,
                           HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);
}

// A device handle no real device has. Device-info calls fail for it, so it
// registers with the fallback name and an empty path.
static HANDLE fakeDevice(unsigned n) {
    return reinterpret_cast<HANDLE>(static_cast<uintptr_t>(0x70000000u + n));
}

static RAWINPUT keyRecord(HANDLE device, USHORT vk, USHORT make, USHORT flags) {
    RAWINPUT r = {};
    r.header.dwType = RIM_TYPEKEYBOARD;
    r.header.dwSize = sizeof(RAWINPUT);
    r.header.hDevice = device;
    r.data.keyboard.VKey = vk;
    r.data.keyboard.MakeCode = make;
    r.data.keyboard.Flags = flags;
    return r;
}

static RAWINPUT mouseRecord(HANDLE device, long dx, long dy, USHORT buttonFlags = 0, USHORT buttonData = 0) {
    RAWINPUT r = {};
    r.header.dwType = RIM_TYPEMOUSE;
    r.header.dwSize = sizeof(RAWINPUT);
    r.header.hDevice = device;
    r.data.mouse.lLastX = dx;
    r.data.mouse.lLastY = dy;
    r.data.mouse.usButtonFlags = buttonFlags;
    r.data.mouse.usButtonData = buttonData;
    return r;
}

static void feed(const RAWINPUT& r) {
    RawInput_Inject(r);
    RawInput_Drain();
}

static int keysDown() {
    int n = 0;
    for (int i = 0; i < 256; i++)
        if (key[i]) n++;
    return n;
}

static bool isRdpPath(const char* path) {
    return std::strstr(path, "RDP_MOU") || std::strstr(path, "RDP_KBD") || std::strstr(path, "Root#RDP");
}

static void resetSettings() {
    SetKeyCallback(nullptr);
    SetMouseButtonCallback(nullptr);
    SetCursorPositionCallback(nullptr);
    RawInput_SetLogCallback(nullptr);
    RawInput_SetUsbIdsPath(nullptr);
    set_mouse_mickey_scale(1.0f);
}

// Starts a fresh session in the given mode with every setting at its default.
static void startSession(bool synchronous) {
    resetSettings();
    RawInput_SetPaused(false);
    RawInput_SetSynchronous(synchronous);
    CHECK(SUCCEEDED(RawInput_Initialize(g_hwnd)));
    // The per-device tests register a few made-up devices after the real ones.
    if (RawInput_GetMouseCount() + 3 > RI_MAX_MICE || RawInput_GetKeyboardCount() + 3 > RI_MAX_KBDS)
        std::printf("NOTE: this machine already fills the device tables (%d mice, %d keyboards)\n",
                    RawInput_GetMouseCount(), RawInput_GetKeyboardCount());
    CHECK(RawInput_GetMouseCount() + 3 <= RI_MAX_MICE);
    CHECK(RawInput_GetKeyboardCount() + 3 <= RI_MAX_KBDS);
}

// ---------------------------------------------------------------------------
// Captured callback calls (the callbacks may run on the worker thread)
// ---------------------------------------------------------------------------

struct KeyEvent    { int vk, scancode, action, mods; std::thread::id thread; };
struct ButtonEvent { int button, action, mods; std::thread::id thread; };
struct CursorEvent { double x, y; std::thread::id thread; };

static std::mutex g_captureMutex;
static std::vector<KeyEvent> g_keyEvents;
static std::vector<ButtonEvent> g_buttonEvents;
static std::vector<CursorEvent> g_cursorEvents;

static void onKey(int vk, int scancode, int action, int mods) {
    std::lock_guard<std::mutex> lock(g_captureMutex);
    g_keyEvents.push_back({ vk, scancode, action, mods, std::this_thread::get_id() });
}

static void onButton(int button, int action, int mods) {
    std::lock_guard<std::mutex> lock(g_captureMutex);
    g_buttonEvents.push_back({ button, action, mods, std::this_thread::get_id() });
}

static void onCursor(double x, double y) {
    std::lock_guard<std::mutex> lock(g_captureMutex);
    g_cursorEvents.push_back({ x, y, std::this_thread::get_id() });
}

static void clearCaptured() {
    std::lock_guard<std::mutex> lock(g_captureMutex);
    g_keyEvents.clear();
    g_buttonEvents.clear();
    g_cursorEvents.clear();
}

static std::vector<KeyEvent> capturedKeys() {
    std::lock_guard<std::mutex> lock(g_captureMutex);
    return g_keyEvents;
}

static std::vector<ButtonEvent> capturedButtons() {
    std::lock_guard<std::mutex> lock(g_captureMutex);
    return g_buttonEvents;
}

static std::vector<CursorEvent> capturedCursors() {
    std::lock_guard<std::mutex> lock(g_captureMutex);
    return g_cursorEvents;
}

// ---------------------------------------------------------------------------
// Keyboard
// ---------------------------------------------------------------------------

static void testKeyDownUpHeld() {
    feed(keyRecord(nullptr, 0x41, 0x1e, 0));
    CHECK_EQ(key[0x41], 1);
    CHECK(IsKeyDown(KEY_A));
    CHECK(!IsKeyUp(KEY_A));
    CHECK_EQ(isKeyHeld(KEY_A), 1);

    feed(keyRecord(nullptr, 0x41, 0x1e, 0));          // auto-repeat
    CHECK_EQ(isKeyHeld(KEY_A), 2);
    CHECK_EQ(keysDown(), 1);

    feed(keyRecord(nullptr, 0x41, 0x1e, RI_KEY_BREAK));
    CHECK_EQ(key[0x41], 0);
    CHECK(IsKeyUp(KEY_A));
    CHECK_EQ(isKeyHeld(KEY_A), 0);

    // a null device never registers a keyboard
    const int kbds = RawInput_GetKeyboardCount();
    feed(keyRecord(nullptr, 0x42, 0x30, 0));
    CHECK_EQ(RawInput_GetKeyboardCount(), kbds);
    test_clr();
    CHECK_EQ(keysDown(), 0);
    CHECK_EQ(isKeyHeld(KEY_B), 0);
}

static void testKeyFixups() {
    struct Case { USHORT vk; USHORT make; USHORT flags; USHORT expected; };
    const USHORT E0 = RI_KEY_E0;
    const Case cases[] = {
        { VK_CONTROL, 0x1d, 0,  VK_LCONTROL }, { VK_CONTROL, 0x1d, E0, VK_RCONTROL },
        { VK_MENU,    0x38, 0,  VK_LMENU },    { VK_MENU,    0x38, E0, VK_RMENU },
        { VK_RETURN,  0x1c, 0,  VK_RETURN },   { VK_RETURN,  0x1c, E0, VK_SEPARATOR },
        { VK_INSERT,  0x52, 0,  VK_NUMPAD0 },  { VK_INSERT,  0x52, E0, VK_INSERT },
        { VK_DELETE,  0x53, 0,  VK_DECIMAL },  { VK_DELETE,  0x53, E0, VK_DELETE },
        { VK_HOME,    0x47, 0,  VK_NUMPAD7 },  { VK_HOME,    0x47, E0, VK_HOME },
        { VK_END,     0x4f, 0,  VK_NUMPAD1 },  { VK_END,     0x4f, E0, VK_END },
        { VK_PRIOR,   0x49, 0,  VK_NUMPAD9 },  { VK_PRIOR,   0x49, E0, VK_PRIOR },
        { VK_NEXT,    0x51, 0,  VK_NUMPAD3 },  { VK_NEXT,    0x51, E0, VK_NEXT },
        { VK_LEFT,    0x4b, 0,  VK_NUMPAD4 },  { VK_LEFT,    0x4b, E0, VK_LEFT },
        { VK_RIGHT,   0x4d, 0,  VK_NUMPAD6 },  { VK_RIGHT,   0x4d, E0, VK_RIGHT },
        { VK_UP,      0x48, 0,  VK_NUMPAD8 },  { VK_UP,      0x48, E0, VK_UP },
        { VK_DOWN,    0x50, 0,  VK_NUMPAD2 },  { VK_DOWN,    0x50, E0, VK_DOWN },
        { VK_CLEAR,   0x4c, 0,  VK_NUMPAD5 },  { VK_CLEAR,   0x4c, E0, VK_CLEAR },
        { VK_SHIFT,   0x2a, 0,  VK_LSHIFT },   { VK_SHIFT,   0x36, 0,  VK_RSHIFT },
        { VK_SPACE,   0x39, 0,  VK_SPACE },
    };
    for (const Case& c : cases) {
        feed(keyRecord(nullptr, c.vk, c.make, c.flags));
        CHECK_EQ(key[c.expected], 1);
        CHECK_EQ(keysDown(), 1);
        feed(keyRecord(nullptr, c.vk, c.make, static_cast<USHORT>(c.flags | RI_KEY_BREAK)));
        CHECK_EQ(keysDown(), 0);
    }
}

static void testScanCodes() {
    SetKeyCallback(onKey);
    clearCaptured();

    feed(keyRecord(nullptr, VK_NUMLOCK, 0x45, 0));                  // NumLock gets bit 8
    feed(keyRecord(nullptr, VK_PAUSE, 0x1d, RI_KEY_E1));            // Pause is E1 with a fixed scan code
    feed(keyRecord(nullptr, VK_RETURN, 0x99, RI_KEY_E1));           // other E1 keys: looked up from the VK

    const std::vector<KeyEvent> events = capturedKeys();
    CHECK_EQ(events.size(), 3u);
    if (events.size() == 3) {
        CHECK_EQ(events[0].vk, VK_NUMLOCK);
        CHECK_EQ(events[0].scancode, 0x145);
        CHECK_EQ(events[1].vk, VK_PAUSE);
        CHECK_EQ(events[1].scancode, 0x45);
        CHECK_EQ(events[2].scancode, static_cast<int>(MapVirtualKey(VK_RETURN, MAPVK_VK_TO_VSC)));
    }
    SetKeyCallback(nullptr);
    test_clr();
}

static void testKey255AndFakeShift() {
    SetKeyCallback(onKey);
    clearCaptured();

    feed(keyRecord(nullptr, 255, 0x00, 0));
    feed(keyRecord(nullptr, 255, 0x00, RI_KEY_BREAK));
    // Windows wraps cursor keys in fake Shift events: E0 with 0x2A / 0x36.
    feed(keyRecord(nullptr, VK_SHIFT, 0x2a, RI_KEY_E0));
    feed(keyRecord(nullptr, VK_SHIFT, 0x2a, RI_KEY_E0 | RI_KEY_BREAK));
    feed(keyRecord(nullptr, VK_SHIFT, 0x36, RI_KEY_E0));
    feed(keyRecord(nullptr, VK_SHIFT, 0x36, RI_KEY_E0 | RI_KEY_BREAK));
    CHECK_EQ(keysDown(), 0);
    CHECK(capturedKeys().empty());

    // a real Shift has no E0 and still works
    feed(keyRecord(nullptr, VK_SHIFT, 0x2a, 0));
    CHECK_EQ(key[VK_LSHIFT], 1);
    CHECK_EQ(capturedKeys().size(), 1u);
    feed(keyRecord(nullptr, VK_SHIFT, 0x2a, RI_KEY_BREAK));
    CHECK_EQ(keysDown(), 0);

    SetKeyCallback(nullptr);
}

static void testOutOfRangeKeys() {
    SetKeyCallback(onKey);
    clearCaptured();

    // 0x241 is not a VK code; every table index is masked to 0..255
    feed(keyRecord(nullptr, 0x241, 0x1e, 0));
    CHECK_EQ(key[0x41], 1);
    CHECK_EQ(keysDown(), 1);
    CHECK(IsKeyDown(0x341));
    CHECK(IsKeyDown(-191));                        // -191 & 0xff == 0x41
    CHECK(!IsKeyUp(0x141));
    CHECK_EQ(isKeyHeld(0x241), isKeyHeld(0x41));
    CHECK_EQ(isKeyHeld(0x241), 1);
    CHECK_EQ(RawInput_IsKeyDownEx(-1, 0x541), 1);
    const std::vector<KeyEvent> events = capturedKeys();
    CHECK_EQ(events.size(), 1u);
    if (!events.empty()) CHECK_EQ(events[0].vk, 0x41);

    feed(keyRecord(nullptr, 0x241, 0x1e, RI_KEY_BREAK));
    CHECK_EQ(keysDown(), 0);
    SetKeyCallback(nullptr);
}

static void testKeyboardDevices() {
    const int base = RawInput_GetKeyboardCount();
    const HANDLE a = fakeDevice(0x101), b = fakeDevice(0x102);

    feed(keyRecord(a, 0x41, 0x1e, 0));
    CHECK_EQ(RawInput_GetKeyboardCount(), base + 1);
    feed(keyRecord(b, 0x42, 0x30, 0));
    CHECK_EQ(RawInput_GetKeyboardCount(), base + 2);
    feed(keyRecord(a, 0x43, 0x2e, 0));
    CHECK_EQ(RawInput_GetKeyboardCount(), base + 2);   // same device, same slot

    CHECK_EQ(RawInput_IsKeyDownEx(base, 0x41), 1);
    CHECK_EQ(RawInput_IsKeyDownEx(base, 0x43), 1);
    CHECK_EQ(RawInput_IsKeyDownEx(base, 0x42), 0);
    CHECK_EQ(RawInput_IsKeyDownEx(base + 1, 0x42), 1);
    CHECK_EQ(RawInput_IsKeyDownEx(base + 1, 0x41), 0);
    CHECK_EQ(RawInput_IsKeyDownEx(-1, 0x41), 1);       // merged sees all
    CHECK_EQ(RawInput_IsKeyDownEx(-1, 0x42), 1);
    CHECK_EQ(RawInput_IsKeyDownEx(base + 2, 0x41), 0); // no such keyboard
    CHECK_EQ(RawInput_KeyboardSeenInput(base), 1);
    CHECK_EQ(RawInput_KeyboardSeenInput(base + 2), 0);

    // an unknown handle registers with the fallback name and an empty path
    CHECK(std::strcmp(RawInput_GetKeyboardName(base), "UNKNOWN DEVICE") == 0);
    CHECK(std::strcmp(RawInput_GetKeyboardPath(base), "") == 0);
    CHECK(std::strcmp(RawInput_GetKeyboardName(RI_MAX_KBDS + 5), "NONE") == 0);
    CHECK(std::strcmp(RawInput_GetKeyboardName(-1), "NONE") == 0);
    CHECK(std::strcmp(RawInput_GetKeyboardPath(-1), "") == 0);
    CHECK_EQ(RawInput_FindKeyboardByPath(""), -1);
    CHECK_EQ(RawInput_FindKeyboardByPath(nullptr), -1);
    CHECK_EQ(RawInput_FindKeyboardByPath("no_such_path"), -1);

    // the name pointer of a slot does not move when more devices register
    const char* name = RawInput_GetKeyboardName(base);
    feed(keyRecord(fakeDevice(0x103), 0x44, 0x20, 0));
    CHECK(name == RawInput_GetKeyboardName(base));
    CHECK(std::strcmp(name, "UNKNOWN DEVICE") == 0);

    feed(keyRecord(a, 0x41, 0x1e, RI_KEY_BREAK));
    CHECK_EQ(RawInput_IsKeyDownEx(base, 0x41), 0);
    CHECK_EQ(RawInput_IsKeyDownEx(-1, 0x41), 0);
    test_clr();
}

// ---------------------------------------------------------------------------
// Mouse
// ---------------------------------------------------------------------------

static void testWheelSign() {
    const USHORT down = static_cast<USHORT>(static_cast<SHORT>(-120));   // scrolling down
    const USHORT up = 120;

    feed(mouseRecord(nullptr, 0, 0, RI_MOUSE_WHEEL, down));
    CHECK_EQ(GetMouseWheelChange(), -120);
    CHECK_EQ(GetMouseWheel(), -120);
    feed(mouseRecord(nullptr, 0, 0, RI_MOUSE_WHEEL, up));
    CHECK_EQ(GetMouseWheelChange(), 0);
    CHECK_EQ(GetMouseWheel(), 0);
    feed(mouseRecord(nullptr, 0, 0, RI_MOUSE_WHEEL, up));
    CHECK_EQ(GetMouseWheel(), 120);
    SetMouseWheel(5);
    CHECK_EQ(GetMouseWheel(), 5);

    // the wheel data is only read when the wheel flag is set
    feed(mouseRecord(nullptr, 0, 0, 0, down));
    CHECK_EQ(GetMouseWheel(), 5);

    // a device's wheel record also moves the merged wheel, and is not mickeys
    const int base = RawInput_GetMouseCount();
    int mx = 0, my = 0;
    SetMouseWheel(0);
    feed(mouseRecord(fakeDevice(0x201), 0, 0, RI_MOUSE_WHEEL, down));
    CHECK_EQ(RawInput_GetMouseCount(), base + 1);
    CHECK_EQ(GetMouseWheel(), -120);
    get_mouse_mickeys_ex(base, &mx, &my);
    CHECK(mx == 0 && my == 0);
}

static void testMouseDeltas() {
    feed(mouseRecord(nullptr, 3, -2));
    feed(mouseRecord(nullptr, 3, -2));
    CHECK_EQ(GetMouseXChange(), 6);
    CHECK_EQ(GetMouseYChange(), -4);
    CHECK_EQ(GetMouseXChange(), 6);                     // reading does not reset
    CHECK_EQ(GetMouseX(), 6);
    CHECK_EQ(GetMouseY(), -4);

    int mx = 0, my = 0;
    set_mouse_mickey_scale(2.5f);
    get_mouse_mickeys(&mx, &my);
    CHECK_EQ(mx, 15);
    CHECK_EQ(my, -10);
    get_mouse_mickeys(&mx, &my);                        // reset by the read
    CHECK(mx == 0 && my == 0);
    CHECK_EQ(GetMouseXChange(), 0);
    CHECK_EQ(GetMouseX(), 6);                           // the absolute position stays

    set_mouse_mickey_scale(1.0f);
    SetMouseX(100);
    SetMouseY(-50);
    feed(mouseRecord(nullptr, 5, 5));
    CHECK_EQ(GetMouseX(), 105);                         // advances by this record's delta only
    CHECK_EQ(GetMouseY(), -45);
    get_mouse_mickeys(&mx, &my);
    CHECK(mx == 5 && my == 5);

    // index -1 is the merged stream
    feed(mouseRecord(nullptr, 7, 8));
    get_mouse_mickeys_ex(-1, &mx, &my);
    CHECK(mx == 7 && my == 8);
    get_mouse_mickeys_ex(RI_MAX_MICE + 3, &mx, &my);    // no such mouse
    CHECK(mx == 0 && my == 0);

    // get_mouse_win works with the message window and never fails
    int wx = 0, wy = 0;
    get_mouse_win(&wx, &wy);
}

static void testMouseButtons() {
    CHECK(IsMouseLButtonUp() && IsMouseRButtonUp() && IsMouseMButtonUp());

    feed(mouseRecord(nullptr, 0, 0, RI_MOUSE_LEFT_BUTTON_DOWN));
    CHECK_EQ(mouse_b, 1);
    CHECK(IsMouseLButtonDown());
    feed(mouseRecord(nullptr, 0, 0, RI_MOUSE_RIGHT_BUTTON_DOWN));
    CHECK_EQ(mouse_b, 3);
    feed(mouseRecord(nullptr, 0, 0, RI_MOUSE_MIDDLE_BUTTON_DOWN));
    CHECK_EQ(mouse_b, 7);
    CHECK(IsMouseRButtonDown() && IsMouseMButtonDown());
    feed(mouseRecord(nullptr, 0, 0, RI_MOUSE_LEFT_BUTTON_UP));
    CHECK_EQ(mouse_b, 6);
    CHECK(IsMouseLButtonUp());
    CHECK_EQ(RawInput_GetMouseButtons(-1), 6);
    feed(mouseRecord(nullptr, 0, 0, RI_MOUSE_RIGHT_BUTTON_UP | RI_MOUSE_MIDDLE_BUTTON_UP));
    CHECK_EQ(mouse_b, 0);

    // several buttons in one record are all handled
    feed(mouseRecord(nullptr, 0, 0, RI_MOUSE_LEFT_BUTTON_DOWN | RI_MOUSE_RIGHT_BUTTON_DOWN));
    CHECK_EQ(mouse_b, 3);
    feed(mouseRecord(nullptr, 0, 0, RI_MOUSE_LEFT_BUTTON_UP | RI_MOUSE_RIGHT_BUTTON_UP));
    CHECK_EQ(mouse_b, 0);
}

static void testMouseDevices() {
    const int base = RawInput_GetMouseCount();
    const HANDLE a = fakeDevice(0x301), b = fakeDevice(0x302);
    int mx = 0, my = 0;

    feed(mouseRecord(a, 5, 1, RI_MOUSE_LEFT_BUTTON_DOWN));
    feed(mouseRecord(b, 7, 2, RI_MOUSE_RIGHT_BUTTON_DOWN));
    feed(mouseRecord(a, 0, 0));
    CHECK_EQ(RawInput_GetMouseCount(), base + 2);

    CHECK_EQ(RawInput_GetMouseButtons(base), 1);
    CHECK_EQ(RawInput_GetMouseButtons(base + 1), 2);
    CHECK_EQ(RawInput_GetMouseButtons(-1), 3);
    CHECK_EQ(RawInput_GetMouseButtons(base + 2), 0);
    CHECK_EQ(RawInput_MouseSeenInput(base), 1);
    CHECK_EQ(RawInput_MouseSeenInput(base + 1), 1);
    CHECK_EQ(RawInput_MouseSeenInput(base + 2), 0);

    get_mouse_mickeys_ex(base, &mx, &my);
    CHECK(mx == 5 && my == 1);
    get_mouse_mickeys_ex(base, &mx, &my);               // read and reset
    CHECK(mx == 0 && my == 0);
    get_mouse_mickeys_ex(base + 1, &mx, &my);
    CHECK(mx == 7 && my == 2);
    get_mouse_mickeys_ex(-1, &mx, &my);                 // merged saw both
    CHECK(mx == 12 && my == 3);

    set_mouse_mickey_scale(2.0f);
    feed(mouseRecord(b, 3, 4));
    get_mouse_mickeys_ex(base + 1, &mx, &my);
    CHECK(mx == 6 && my == 8);
    set_mouse_mickey_scale(1.0f);

    // a null device only updates the merged stream
    feed(mouseRecord(nullptr, 9, 9, RI_MOUSE_MIDDLE_BUTTON_DOWN));
    CHECK_EQ(RawInput_GetMouseCount(), base + 2);
    CHECK_EQ(mouse_b, 7);
    CHECK_EQ(RawInput_GetMouseButtons(base), 1);
    feed(mouseRecord(nullptr, 0, 0, RI_MOUSE_MIDDLE_BUTTON_UP));

    CHECK(std::strcmp(RawInput_GetMouseName(base), "UNKNOWN DEVICE") == 0);
    CHECK(std::strcmp(RawInput_GetMousePath(base), "") == 0);
    CHECK(std::strcmp(RawInput_GetMouseName(-1), "NONE") == 0);
    CHECK(std::strcmp(RawInput_GetMouseName(base + 2), "NONE") == 0);
    CHECK(std::strcmp(RawInput_GetMousePath(base + 2), "") == 0);
    CHECK_EQ(RawInput_FindMouseByPath(""), -1);
    CHECK_EQ(RawInput_FindMouseByPath(nullptr), -1);
    CHECK_EQ(RawInput_FindMouseByPath("no_such_path"), -1);

    const char* name = RawInput_GetMouseName(base);
    feed(mouseRecord(fakeDevice(0x303), 1, 1));
    CHECK(name == RawInput_GetMouseName(base));
    CHECK(std::strcmp(name, "UNKNOWN DEVICE") == 0);

    // up events release the per-device buttons
    feed(mouseRecord(a, 0, 0, RI_MOUSE_LEFT_BUTTON_UP));
    feed(mouseRecord(b, 0, 0, RI_MOUSE_RIGHT_BUTTON_UP));
    CHECK_EQ(RawInput_GetMouseButtons(base), 0);
    CHECK_EQ(RawInput_GetMouseButtons(base + 1), 0);
    CHECK_EQ(mouse_b, 0);
}

static void testDeviceTablesFull() {
    // more distinct mice than the table holds: the table stays at its limit and
    // the extra devices still feed the merged stream
    int mx = 0, my = 0;
    get_mouse_mickeys(&mx, &my);                        // start from zero
    for (unsigned i = 0; i < RI_MAX_MICE + 4; i++)
        feed(mouseRecord(fakeDevice(0x400 + i), 1, 0));
    CHECK_EQ(RawInput_GetMouseCount(), RI_MAX_MICE);
    CHECK_EQ(GetMouseXChange(), RI_MAX_MICE + 4);
    feed(mouseRecord(fakeDevice(0x400 + RI_MAX_MICE + 2), 10, 0));
    get_mouse_mickeys(&mx, &my);
    CHECK_EQ(mx, RI_MAX_MICE + 4 + 10);
    CHECK_EQ(RawInput_GetMouseCount(), RI_MAX_MICE);

    for (unsigned i = 0; i < RI_MAX_KBDS + 4; i++)
        feed(keyRecord(fakeDevice(0x500 + i), 0x41, 0x1e, 0));
    CHECK_EQ(RawInput_GetKeyboardCount(), RI_MAX_KBDS);
    CHECK_EQ(key[0x41], 1);
    test_clr();
}

// ---------------------------------------------------------------------------
// Callbacks
// ---------------------------------------------------------------------------

static void testCallbacks(bool synchronous) {
    SetKeyCallback(onKey);
    SetMouseButtonCallback(onButton);
    SetCursorPositionCallback(onCursor);
    clearCaptured();
    const std::thread::id me = std::this_thread::get_id();

    feed(keyRecord(nullptr, 0x41, 0x1e, 0));
    feed(keyRecord(nullptr, 0x41, 0x1e, RI_KEY_BREAK));
    feed(mouseRecord(nullptr, 3, 4));
    feed(mouseRecord(nullptr, 3, 4, RI_MOUSE_LEFT_BUTTON_DOWN | RI_MOUSE_RIGHT_BUTTON_DOWN));
    feed(mouseRecord(nullptr, 0, 0, RI_MOUSE_LEFT_BUTTON_UP));

    const std::vector<KeyEvent> keys = capturedKeys();
    CHECK_EQ(keys.size(), 2u);
    if (keys.size() == 2) {
        CHECK(keys[0].vk == 0x41 && keys[0].scancode == 0x1e && keys[0].action == 1);
        CHECK(keys[1].vk == 0x41 && keys[1].action == 0);
        CHECK((keys[0].mods & ~0x0f) == 0);
    }

    const std::vector<CursorEvent> cursors = capturedCursors();
    CHECK_EQ(cursors.size(), 3u);
    if (cursors.size() == 3) {
        CHECK(cursors[0].x == 3.0 && cursors[0].y == 4.0);   // accumulated raw position
        CHECK(cursors[1].x == 6.0 && cursors[1].y == 8.0);
        CHECK(cursors[2].x == 6.0 && cursors[2].y == 8.0);
    }

    const std::vector<ButtonEvent> buttons = capturedButtons();
    CHECK_EQ(buttons.size(), 3u);
    if (buttons.size() == 3) {
        CHECK(buttons[0].button == 0 && buttons[0].action == 1);
        CHECK(buttons[1].button == 1 && buttons[1].action == 1);
        CHECK(buttons[2].button == 0 && buttons[2].action == 0);
        CHECK((buttons[0].mods & ~0x0f) == 0);
    }

    // synchronous: on the calling thread; threaded: on the worker thread
    bool threadsOk = !keys.empty() && !buttons.empty() && !cursors.empty();
    for (const KeyEvent& e : keys) threadsOk = threadsOk && ((e.thread == me) == synchronous);
    for (const ButtonEvent& e : buttons) threadsOk = threadsOk && ((e.thread == me) == synchronous);
    for (const CursorEvent& e : cursors) threadsOk = threadsOk && ((e.thread == me) == synchronous);
    CHECK(threadsOk);

    // removing a callback stops the calls
    SetKeyCallback(nullptr);
    clearCaptured();
    feed(keyRecord(nullptr, 0x41, 0x1e, 0));
    CHECK(capturedKeys().empty());
    SetMouseButtonCallback(nullptr);
    SetCursorPositionCallback(nullptr);
    test_clr();
    feed(mouseRecord(nullptr, 0, 0, RI_MOUSE_RIGHT_BUTTON_UP));
}

static std::atomic<int> g_reentrantCalls{ 0 };

// Calls back into the library from inside a callback. Callbacks run with no
// library lock held, so none of this may deadlock.
static void onKeyReentrant(int, int, int, int) {
    if (g_reentrantCalls.fetch_add(1) != 0) return;
    RawInput_Inject(keyRecord(nullptr, 0x42, 0x30, 0));
    RawInput_Drain();
    RawInput_SetPaused(false);
    RawInput_IsKeyDownEx(-1, 0x41);
    RawInput_GetKeyboardCount();
    RawInput_GetMouseName(0);
    SetMouseX(7);
    test_clr();
}

static void testReentrantCallback() {
    g_reentrantCalls = 0;
    SetKeyCallback(onKeyReentrant);
    feed(keyRecord(nullptr, 0x41, 0x1e, 0));
    RawInput_Drain();
    CHECK_EQ(g_reentrantCalls.load(), 2);               // the injected record was handled too
    CHECK_EQ(GetMouseX(), 7);
    SetKeyCallback(nullptr);
    SetMouseX(0);
    test_clr();
}

// ---------------------------------------------------------------------------
// Pause
// ---------------------------------------------------------------------------

static void testPause() {
    const HANDLE kd = fakeDevice(0x601), md = fakeDevice(0x602);
    const int kbd = RawInput_GetKeyboardCount();
    const int mouse = RawInput_GetMouseCount();

    feed(keyRecord(kd, 0x41, 0x1e, 0));
    feed(mouseRecord(md, 4, 4, RI_MOUSE_LEFT_BUTTON_DOWN | RI_MOUSE_MIDDLE_BUTTON_DOWN, 0));
    feed(mouseRecord(nullptr, 0, 0, RI_MOUSE_WHEEL, 120));
    CHECK_EQ(key[0x41], 1);
    CHECK_EQ(mouse_b, 5);

    RawInput_SetPaused(true);
    CHECK_EQ(keysDown(), 0);
    CHECK_EQ(isKeyHeld(0x41), 0);
    CHECK_EQ(mouse_b, 0);
    CHECK(IsMouseLButtonUp());
    CHECK_EQ(GetMouseXChange(), 0);
    CHECK_EQ(GetMouseYChange(), 0);
    CHECK_EQ(GetMouseWheelChange(), 0);
    CHECK_EQ(RawInput_IsKeyDownEx(kbd, 0x41), 0);
    CHECK_EQ(RawInput_GetMouseButtons(mouse), 0);
    int mx = 1, my = 1;
    get_mouse_mickeys_ex(mouse, &mx, &my);
    CHECK(mx == 0 && my == 0);
    CHECK_EQ(GetMouseX(), 4);                           // the absolute position is not input state

    // while paused, input is discarded and nothing hangs
    feed(keyRecord(kd, 0x42, 0x30, 0));
    feed(mouseRecord(md, 9, 9, RI_MOUSE_RIGHT_BUTTON_DOWN));
    CHECK_EQ(keysDown(), 0);
    CHECK_EQ(mouse_b, 0);
    CHECK_EQ(GetMouseXChange(), 0);
    RawInput_Drain();
    RawInput_SetPaused(true);                           // already paused: a no-op
    CHECK_EQ(keysDown(), 0);

    RawInput_SetPaused(false);
    feed(keyRecord(kd, 0x42, 0x30, 0));
    CHECK_EQ(key[0x42], 1);
    RawInput_SetPaused(false);                          // already running: a no-op
    CHECK_EQ(key[0x42], 1);
    test_clr();
}

// Pause while another thread keeps injecting. Right after SetPaused(true)
// returns, no record - not even one that was queued earlier - may set a key,
// a button or motion again.
static void testPauseUnderLoad() {
    const HANDLE kd = fakeDevice(0x701), md = fakeDevice(0x702);
    const int kbd = RawInput_GetKeyboardCount();
    const int mouse = RawInput_GetMouseCount();
    feed(keyRecord(kd, 0x42, 0x30, 0));                 // registers both devices
    feed(keyRecord(kd, 0x42, 0x30, RI_KEY_BREAK));
    feed(mouseRecord(md, 0, 0));

    std::atomic<bool> stop{ false };
    std::thread injector([&] {
        unsigned n = 0;
        while (!stop.load()) {
            RawInput_Inject(keyRecord(kd, 0x41, 0x1e, 0));
            RawInput_Inject(mouseRecord(md, 1, 1, RI_MOUSE_LEFT_BUTTON_DOWN));
            if (++n % 64 == 0) std::this_thread::yield();
        }
    });

    int stalled = 0, dirty = 0;
    for (int round = 0; round < 200; round++) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (!key[0x41] && std::chrono::steady_clock::now() < deadline)
            std::this_thread::yield();
        if (!key[0x41]) stalled++;

        RawInput_SetPaused(true);
        for (int look = 0; look < 100; look++) {
            int mx = 0, my = 0;
            get_mouse_mickeys_ex(mouse, &mx, &my);
            if (key[0x41] || mouse_b || GetMouseXChange() || GetMouseYChange() || mx || my ||
                RawInput_IsKeyDownEx(kbd, 0x41) || RawInput_GetMouseButtons(mouse))
                dirty++;
            std::this_thread::yield();
        }
        RawInput_SetPaused(false);
    }
    stop = true;
    injector.join();
    RawInput_SetPaused(true);                           // leave nothing set
    RawInput_Drain();
    RawInput_SetPaused(false);
    CHECK_EQ(dirty, 0);
    CHECK_EQ(stalled, 0);
}

// ---------------------------------------------------------------------------
// Lost motion
// ---------------------------------------------------------------------------

static void testMillionRecords() {
    const HANDLE md = fakeDevice(0x801);
    const int mouse = RawInput_GetMouseCount();
    feed(mouseRecord(md, 1, 0));                        // registers the device
    int mx = 0, my = 0;
    get_mouse_mickeys(&mx, &my);
    get_mouse_mickeys_ex(mouse, &mx, &my);
    SetMouseX(0);

    // readers that read and reset all the time while records arrive
    std::atomic<bool> stop{ false };
    std::atomic<long> mergedSum{ 0 }, deviceSum{ 0 };
    std::thread mergedReader([&] {
        int x = 0, y = 0;
        while (!stop.load()) { get_mouse_mickeys(&x, &y); mergedSum += x; }
    });
    std::thread deviceReader([&] {
        int x = 0, y = 0;
        while (!stop.load()) { get_mouse_mickeys_ex(mouse, &x, &y); deviceSum += x; }
    });

    constexpr int kRecords = 1000000;
    const RAWINPUT record = mouseRecord(md, 1, 0);
    for (int i = 0; i < kRecords; i++)
        RawInput_Inject(record);
    RawInput_Drain();
    stop = true;
    mergedReader.join();
    deviceReader.join();

    get_mouse_mickeys(&mx, &my);
    mergedSum += mx;
    get_mouse_mickeys_ex(mouse, &mx, &my);
    deviceSum += mx;
    CHECK_EQ(mergedSum.load(), kRecords);
    CHECK_EQ(deviceSum.load(), kRecords);
    CHECK_EQ(GetMouseX(), kRecords);
}

// ---------------------------------------------------------------------------
// Real devices: the identity rule
// ---------------------------------------------------------------------------

// The rule saved player assignments were stored with: the ANSI device path with
// every character that is not a letter or digit replaced by '_'.
static std::string expectedIdentity(HANDLE device) {
    char buffer[2048] = {};
    UINT size = sizeof(buffer);
    if (GetRawInputDeviceInfoA(device, RIDI_DEVICENAME, buffer, &size) == static_cast<UINT>(-1))
        return std::string();
    if (isRdpPath(buffer)) return std::string();
    std::string id(buffer);
    for (char& c : id) {
        const bool ok = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        if (!ok) c = '_';
    }
    return id;
}

static void testRealDevicePaths() {
    startSession(true);

    UINT count = 0;
    GetRawInputDeviceList(nullptr, &count, sizeof(RAWINPUTDEVICELIST));
    std::vector<RAWINPUTDEVICELIST> list(count);
    count = GetRawInputDeviceList(list.data(), &count, sizeof(RAWINPUTDEVICELIST));
    CHECK(count != static_cast<UINT>(-1));
    if (count == static_cast<UINT>(-1)) return;

    int mice = 0, kbds = 0, miceFound = 0, kbdsFound = 0;
    for (UINT i = 0; i < count; i++) {
        const std::string id = expectedIdentity(list[i].hDevice);
        if (id.empty()) continue;
        if (list[i].dwType == RIM_TYPEMOUSE) {
            mice++;
            const int index = RawInput_FindMouseByPath(id.c_str());
            if (index >= 0) { miceFound++; CHECK(std::strcmp(RawInput_GetMousePath(index), id.c_str()) == 0); }
        } else if (list[i].dwType == RIM_TYPEKEYBOARD) {
            kbds++;
            const int index = RawInput_FindKeyboardByPath(id.c_str());
            if (index >= 0) { kbdsFound++; CHECK(std::strcmp(RawInput_GetKeyboardPath(index), id.c_str()) == 0); }
        }
    }
    std::printf("real devices: %d mice, %d keyboards (tables hold %d / %d)\n",
                mice, kbds, RawInput_GetMouseCount(), RawInput_GetKeyboardCount());
    CHECK_EQ(RawInput_GetMouseCount(), mice < RI_MAX_MICE ? mice : RI_MAX_MICE);
    CHECK_EQ(RawInput_GetKeyboardCount(), kbds < RI_MAX_KBDS ? kbds : RI_MAX_KBDS);
    CHECK_EQ(miceFound, RawInput_GetMouseCount());
    CHECK_EQ(kbdsFound, RawInput_GetKeyboardCount());

    for (int i = 0; i < RawInput_GetMouseCount(); i++) {
        CHECK(RawInput_GetMouseName(i)[0] != 0);
        for (const char* p = RawInput_GetMousePath(i); *p; p++)
            CHECK((*p >= '0' && *p <= '9') || (*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') || *p == '_');
    }
    for (int i = 0; i < RawInput_GetKeyboardCount(); i++)
        CHECK(RawInput_GetKeyboardName(i)[0] != 0);
    RawInput_Shutdown();
}

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------

static bool usagesRegisteredFor(HWND hwnd) {
    UINT count = 0;
    GetRegisteredRawInputDevices(nullptr, &count, sizeof(RAWINPUTDEVICE));
    std::vector<RAWINPUTDEVICE> devices(count ? count : 1);
    if (GetRegisteredRawInputDevices(devices.data(), &count, sizeof(RAWINPUTDEVICE)) == static_cast<UINT>(-1))
        return false;
    bool mouse = false, keyboard = false;
    for (UINT i = 0; i < count; i++) {
        if (devices[i].hwndTarget != hwnd || devices[i].usUsagePage != 0x01) continue;
        if (devices[i].usUsage == 0x02) mouse = true;
        if (devices[i].usUsage == 0x06) keyboard = true;
    }
    return mouse && keyboard;
}

// Everything that has to work before the first Initialize.
static void testBeforeInitialize() {
    RawInput_Shutdown();                                // no session: a no-op
    RawInput_Drain();                                   // nothing to wait for
    RawInput_SetPaused(false);
    RawInput_Inject(keyRecord(nullptr, 0x41, 0x1e, 0));
    RawInput_Inject(mouseRecord(nullptr, 5, 5));
    CHECK_EQ(keysDown(), 0);
    CHECK_EQ(GetMouseX(), 0);
    CHECK_EQ(RawInput_GetMouseCount(), 0);
    CHECK_EQ(RawInput_GetKeyboardCount(), 0);
    CHECK(std::strcmp(RawInput_GetMouseName(0), "NONE") == 0);
    CHECK(!IsKeyDown(KEY_A));

    // a record from a window message that GetRawInputData rejects is dropped
    RawInput_ProcessInput(g_hwnd, 0, static_cast<LPARAM>(0x1234));
    CHECK_EQ(keysDown(), 0);
}

static void testLifecycle() {
    startSession(false);
    CHECK(usagesRegisteredFor(g_hwnd));

    feed(keyRecord(nullptr, 0x41, 0x1e, 0));
    CHECK_EQ(key[0x41], 1);

    // a bad window message changes nothing, also in a running session
    RawInput_ProcessInput(g_hwnd, 0, static_cast<LPARAM>(0x1234));
    RawInput_Drain();
    CHECK_EQ(keysDown(), 1);

    RawInput_Shutdown();
    CHECK(!usagesRegisteredFor(g_hwnd));
    RawInput_Shutdown();                                // twice
    RawInput_Drain();
    RawInput_Inject(keyRecord(nullptr, 0x42, 0x30, 0)); // no session: discarded
    RawInput_Drain();
    CHECK_EQ(key[0x42], 0);

    // initialize again: state is cleared, devices are enumerated afresh
    CHECK(SUCCEEDED(RawInput_Initialize(g_hwnd)));
    CHECK(usagesRegisteredFor(g_hwnd));
    CHECK_EQ(keysDown(), 0);
    feed(keyRecord(nullptr, 0x42, 0x30, 0));
    CHECK_EQ(key[0x42], 1);

    // initialize over a running session: the old one is shut down first
    feed(mouseRecord(fakeDevice(0x901), 5, 5));
    const int mice = RawInput_GetMouseCount();
    CHECK(SUCCEEDED(RawInput_Initialize(g_hwnd)));
    CHECK_EQ(keysDown(), 0);
    CHECK_EQ(GetMouseX(), 0);
    CHECK_EQ(RawInput_GetMouseCount(), mice - 1);       // the made-up mouse is gone
    feed(keyRecord(nullptr, 0x43, 0x2e, 0));
    CHECK_EQ(key[0x43], 1);

    // the mode is fixed per session; SetSynchronous applies to the next one
    SetKeyCallback(onKey);
    clearCaptured();
    RawInput_SetSynchronous(true);
    feed(keyRecord(nullptr, 0x44, 0x20, 0));
    std::vector<KeyEvent> events = capturedKeys();
    CHECK_EQ(events.size(), 1u);
    if (!events.empty()) CHECK(events[0].thread != std::this_thread::get_id());   // still the worker
    CHECK(SUCCEEDED(RawInput_Initialize(g_hwnd)));
    clearCaptured();
    feed(keyRecord(nullptr, 0x44, 0x20, 0));
    events = capturedKeys();
    CHECK_EQ(events.size(), 1u);
    if (!events.empty()) CHECK(events[0].thread == std::this_thread::get_id());   // now inline
    SetKeyCallback(nullptr);

    RawInput_Shutdown();
    RawInput_SetSynchronous(false);
}

// Starts this program as a child that never calls Shutdown, and checks that it
// exits cleanly (the atexit hook stops the worker thread).
static void testExitWithoutShutdown(const wchar_t* argument) {
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring commandLine = std::wstring(L"\"") + exe + L"\" " + argument;

    STARTUPINFOW startup = {};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process = {};
    const BOOL started = CreateProcessW(exe, &commandLine[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr,
                                        &startup, &process);
    CHECK(started);
    if (!started) return;

    const DWORD wait = WaitForSingleObject(process.hProcess, 30000);
    CHECK(wait == WAIT_OBJECT_0);
    DWORD code = 99;
    if (wait == WAIT_OBJECT_0)
        GetExitCodeProcess(process.hProcess, &code);
    else
        TerminateProcess(process.hProcess, 1);
    CHECK_EQ(code, 0u);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
}

static int runChild(bool synchronous) {
    HWND window = createMessageWindow();
    if (!window) return 2;
    RawInput_SetSynchronous(synchronous);
    if (FAILED(RawInput_Initialize(window))) return 3;
    for (int i = 0; i < 1000; i++)
        RawInput_Inject(mouseRecord(nullptr, 1, 1));
    return 0;                                           // no Shutdown on purpose
}

// ---------------------------------------------------------------------------
// Log callback and usb.ids
// ---------------------------------------------------------------------------

static std::mutex g_logMutex;
static std::vector<std::string> g_log;
static std::atomic<int> g_logReentrantRuns{ 0 };

static void onLog(const char* message) {
    std::lock_guard<std::mutex> lock(g_logMutex);
    g_log.push_back(message);
}

// Calls back into the library from the log callback.
static void onLogReentrant(const char* message) {
    onLog(message);
    g_logReentrantRuns++;
    RawInput_SetPaused(false);
    RawInput_GetMouseCount();
}

static std::vector<std::string> loggedLines() {
    std::lock_guard<std::mutex> lock(g_logMutex);
    return g_log;
}

static bool logHas(const std::vector<std::string>& lines, const char* text) {
    for (const std::string& line : lines)
        if (line.find(text) != std::string::npos) return true;
    return false;
}

static void testLogCallback(bool synchronous) {
    resetSettings();
    {
        std::lock_guard<std::mutex> lock(g_logMutex);
        g_log.clear();
    }
    RawInput_SetLogCallback(onLog);
    RawInput_SetSynchronous(synchronous);
    CHECK(SUCCEEDED(RawInput_Initialize(g_hwnd)));
    CHECK(logHas(loggedLines(), "initialized"));

    feed(mouseRecord(fakeDevice(0xa01), 1, 1));
    feed(keyRecord(fakeDevice(0xa02), 0x41, 0x1e, 0));
    std::vector<std::string> lines = loggedLines();
    CHECK(logHas(lines, "mouse") && logHas(lines, "registered: UNKNOWN DEVICE"));
    CHECK(logHas(lines, "keyboard"));
    test_clr();

    // a log callback that calls back into the library does not deadlock
    g_logReentrantRuns = 0;
    RawInput_SetLogCallback(onLogReentrant);
    feed(mouseRecord(fakeDevice(0xa03), 1, 1));
    CHECK(g_logReentrantRuns.load() >= 1);

    // no callback: silent
    RawInput_SetLogCallback(nullptr);
    const size_t before = loggedLines().size();
    feed(mouseRecord(fakeDevice(0xa04), 1, 1));
    CHECK_EQ(loggedLines().size(), before);
    RawInput_Shutdown();
    RawInput_Initialize(g_hwnd);
    RawInput_Shutdown();
    CHECK_EQ(loggedLines().size(), before);
}

// usb.ids is read lazily, and only when a real device needs a name from it, so
// this cannot force a load on every machine. It checks that any path is
// accepted, never breaks Initialize, and that whatever the library reports is
// consistent with the file that was given.
static void testUsbIdsPath() {
    wchar_t temp[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, temp);
    // a folder with a non-ASCII name: the path must be handled as UTF-8
    const std::wstring folder = std::wstring(temp) + L"rawinput_tests_\u00fc";
    CreateDirectoryW(folder.c_str(), nullptr);
    const std::wstring file = folder + L"\\usb.ids";
    const char text[] = "d209  Ultimarc\n\t0301  I-PAC Arcade Control Interface\n";
    HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(h, text, sizeof(text) - 1, &written, nullptr);
        CloseHandle(h);
    }
    char utf8[MAX_PATH * 4] = {};
    WideCharToMultiByte(CP_UTF8, 0, file.c_str(), -1, utf8, sizeof(utf8), nullptr, nullptr);

    struct Case { const char* path; const char* mustNotSay; };
    const Case cases[] = {
        { utf8,                                  "not found" },     // a real file
        { "C:\\no\\such\\folder\\usb.ids",       "loaded" },        // a missing file
        { "\xff\xfe not utf8",                   "loaded" },        // not UTF-8
        { "",                                    "usb.ids" },       // disabled
        { nullptr,                               "usb.ids" },       // disabled
    };
    for (const Case& c : cases) {
        resetSettings();
        {
            std::lock_guard<std::mutex> lock(g_logMutex);
            g_log.clear();
        }
        RawInput_SetLogCallback(onLog);
        RawInput_SetUsbIdsPath(c.path);
        RawInput_SetSynchronous(true);
        CHECK(SUCCEEDED(RawInput_Initialize(g_hwnd)));
        feed(mouseRecord(fakeDevice(0xb01), 1, 1));
        RawInput_Shutdown();
        for (const std::string& line : loggedLines())
            if (line.find("usb.ids") != std::string::npos)
                CHECK(line.find(c.mustNotSay) == std::string::npos);
    }

    resetSettings();
    DeleteFileW(file.c_str());
    RemoveDirectoryW(folder.c_str());
}

// ---------------------------------------------------------------------------
// Timing
// ---------------------------------------------------------------------------

static double nanosecondsPerRecord(bool synchronous) {
    startSession(synchronous);
    const HANDLE kd = fakeDevice(0xc01), md = fakeDevice(0xc02);
    feed(keyRecord(kd, 0x41, 0x1e, 0));
    feed(mouseRecord(md, 1, 1));

    constexpr int kRecords = 400000;
    const RAWINPUT down = keyRecord(kd, 0x41, 0x1e, 0);
    const RAWINPUT up = keyRecord(kd, 0x41, 0x1e, RI_KEY_BREAK);
    const RAWINPUT move = mouseRecord(md, 1, 1);

    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < kRecords; i += 4) {
        RawInput_Inject(down);
        RawInput_Inject(move);
        RawInput_Inject(up);
        RawInput_Inject(move);
    }
    RawInput_Drain();
    const auto elapsed = std::chrono::steady_clock::now() - start;
    RawInput_Shutdown();
    return static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count()) / kRecords;
}

// ---------------------------------------------------------------------------

// Everything that behaves the same in both modes.
static void runMode(bool synchronous) {
    std::printf("[%s]\n", synchronous ? "synchronous" : "threaded");
    startSession(synchronous);
    testKeyDownUpHeld();
    testKeyFixups();
    testScanCodes();
    testKey255AndFakeShift();
    testOutOfRangeKeys();
    testKeyboardDevices();
    testWheelSign();
    testMouseDeltas();
    testMouseButtons();
    testMouseDevices();
    testDeviceTablesFull();

    startSession(synchronous);
    testCallbacks(synchronous);
    testReentrantCallback();

    startSession(synchronous);
    testPause();
    testPauseUnderLoad();

    startSession(synchronous);
    testMillionRecords();

    testLogCallback(synchronous);
    RawInput_Shutdown();
}

static void run_all() {
    g_hwnd = createMessageWindow();
    CHECK(g_hwnd != nullptr);
    if (!g_hwnd) return;

    // This must be the first thing that touches the library.
    testBeforeInitialize();

    runMode(false);
    runMode(true);
    testLifecycle();
    testRealDevicePaths();
    testUsbIdsPath();
    testExitWithoutShutdown(L"--child");
    testExitWithoutShutdown(L"--child-sync");

    const double threaded = nanosecondsPerRecord(false);
    const double inlined = nanosecondsPerRecord(true);
    std::printf("timing: threaded %.1f ns/record, synchronous %.1f ns/record\n", threaded, inlined);

    RawInput_Shutdown();
    DestroyWindow(g_hwnd);
}

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "--child") == 0) return runChild(false);
    if (argc > 1 && std::strcmp(argv[1], "--child-sync") == 0) return runChild(true);

    // A hung test (a deadlock would be the likely cause) must not hang the build.
    std::thread([] {
        std::this_thread::sleep_for(std::chrono::seconds(240));
        std::printf("FAIL: the tests did not finish in 240 seconds (deadlock?)\n");
        std::fflush(stdout);
        std::_Exit(3);
    }).detach();

    run_all();
    std::printf("\n%d checks, %d failures\n", g_tests, g_fails);
    return g_fails ? 1 : 0;
}
