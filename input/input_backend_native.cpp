// input_backend_native.cpp -- fills an InputSnapshot from the shared rawinput
// library (keyboard, mouse) and the joystick layer (gamepads). This is the only
// file of the mapper that includes sys_input.h and joystick.h.
//
// It does not need windows.h: sys_input.h is the platform-neutral contract, so
// this file compiles anywhere the two libraries do. Link rawinput.cpp and
// Joystick.cpp in the program.
#include "input_backend.h"
#include "input_names.h"

#include "sys_input.h"
#include "joystick.h"

#include <algorithm>
#include <cstdint>

// ---------------------------------------------------------------------------
// The key table in input_names.h restates the codes of sys_input.h so that
// input_names.cpp needs no platform header. Every entry is checked here, at
// compile time, against the AAEKEY_* constant it stands for.
// ---------------------------------------------------------------------------
namespace
{
constexpr int kKeyChecksBase = __COUNTER__;
}
#define KEYCHK(n, aae) \
    static_assert(InputKeyCodeConst(n) == (int)(aae), "input_names key table disagrees with sys_input.h: " n); \
    static_assert(__COUNTER__ >= 0, "")

KEYCHK("a", AAEKEY_A); KEYCHK("b", AAEKEY_B); KEYCHK("c", AAEKEY_C); KEYCHK("d", AAEKEY_D);
KEYCHK("e", AAEKEY_E); KEYCHK("f", AAEKEY_F); KEYCHK("g", AAEKEY_G); KEYCHK("h", AAEKEY_H);
KEYCHK("i", AAEKEY_I); KEYCHK("j", AAEKEY_J); KEYCHK("k", AAEKEY_K); KEYCHK("l", AAEKEY_L);
KEYCHK("m", AAEKEY_M); KEYCHK("n", AAEKEY_N); KEYCHK("o", AAEKEY_O); KEYCHK("p", AAEKEY_P);
KEYCHK("q", AAEKEY_Q); KEYCHK("r", AAEKEY_R); KEYCHK("s", AAEKEY_S); KEYCHK("t", AAEKEY_T);
KEYCHK("u", AAEKEY_U); KEYCHK("v", AAEKEY_V); KEYCHK("w", AAEKEY_W); KEYCHK("x", AAEKEY_X);
KEYCHK("y", AAEKEY_Y); KEYCHK("z", AAEKEY_Z);

KEYCHK("0", AAEKEY_0); KEYCHK("1", AAEKEY_1); KEYCHK("2", AAEKEY_2); KEYCHK("3", AAEKEY_3);
KEYCHK("4", AAEKEY_4); KEYCHK("5", AAEKEY_5); KEYCHK("6", AAEKEY_6); KEYCHK("7", AAEKEY_7);
KEYCHK("8", AAEKEY_8); KEYCHK("9", AAEKEY_9);

KEYCHK("num0", AAEKEY_0_PAD); KEYCHK("num1", AAEKEY_1_PAD); KEYCHK("num2", AAEKEY_2_PAD);
KEYCHK("num3", AAEKEY_3_PAD); KEYCHK("num4", AAEKEY_4_PAD); KEYCHK("num5", AAEKEY_5_PAD);
KEYCHK("num6", AAEKEY_6_PAD); KEYCHK("num7", AAEKEY_7_PAD); KEYCHK("num8", AAEKEY_8_PAD);
KEYCHK("num9", AAEKEY_9_PAD);

KEYCHK("f1", AAEKEY_F1); KEYCHK("f2", AAEKEY_F2); KEYCHK("f3", AAEKEY_F3); KEYCHK("f4", AAEKEY_F4);
KEYCHK("f5", AAEKEY_F5); KEYCHK("f6", AAEKEY_F6); KEYCHK("f7", AAEKEY_F7); KEYCHK("f8", AAEKEY_F8);
KEYCHK("f9", AAEKEY_F9); KEYCHK("f10", AAEKEY_F10); KEYCHK("f11", AAEKEY_F11); KEYCHK("f12", AAEKEY_F12);

KEYCHK("esc", AAEKEY_ESC); KEYCHK("tilde", AAEKEY_TILDE); KEYCHK("minus", AAEKEY_MINUS);
KEYCHK("equals", AAEKEY_EQUALS); KEYCHK("backspace", AAEKEY_BACKSPACE); KEYCHK("tab", AAEKEY_TAB);
KEYCHK("lbracket", AAEKEY_OPENBRACE); KEYCHK("rbracket", AAEKEY_CLOSEBRACE);
KEYCHK("enter", AAEKEY_ENTER); KEYCHK("semicolon", AAEKEY_SEMICOLON); KEYCHK("quote", AAEKEY_QUOTE);
KEYCHK("backslash", AAEKEY_BACKSLASH); KEYCHK("comma", AAEKEY_COMMA); KEYCHK("period", AAEKEY_STOP);
KEYCHK("slash", AAEKEY_SLASH); KEYCHK("space", AAEKEY_SPACE);

KEYCHK("insert", AAEKEY_INSERT); KEYCHK("delete", AAEKEY_DEL); KEYCHK("home", AAEKEY_HOME);
KEYCHK("end", AAEKEY_END); KEYCHK("pageup", AAEKEY_PGUP); KEYCHK("pagedown", AAEKEY_PGDN);
KEYCHK("left", AAEKEY_LEFT); KEYCHK("right", AAEKEY_RIGHT); KEYCHK("up", AAEKEY_UP); KEYCHK("down", AAEKEY_DOWN);

KEYCHK("numdivide", AAEKEY_SLASH_PAD); KEYCHK("nummultiply", AAEKEY_ASTERISK);
KEYCHK("numminus", AAEKEY_MINUS_PAD); KEYCHK("numplus", AAEKEY_PLUS_PAD);
KEYCHK("numdecimal", AAEKEY_DEL_PAD); KEYCHK("numenter", AAEKEY_ENTER_PAD);
KEYCHK("printscreen", AAEKEY_PRTSCR); KEYCHK("pause", AAEKEY_PAUSE);

KEYCHK("abnt_c1", AAEKEY_ABNT_C1); KEYCHK("yen", AAEKEY_YEN); KEYCHK("kana", AAEKEY_KANA);
KEYCHK("colon2", AAEKEY_COLON2); KEYCHK("kanji", AAEKEY_KANJI);

KEYCHK("lshift", AAEKEY_LSHIFT); KEYCHK("rshift", AAEKEY_RSHIFT);
KEYCHK("lctrl", AAEKEY_LCONTROL); KEYCHK("rctrl", AAEKEY_RCONTROL);
KEYCHK("lalt", AAEKEY_LMENU); KEYCHK("ralt", AAEKEY_RMENU);
KEYCHK("lwin", AAEKEY_LWIN); KEYCHK("rwin", AAEKEY_RWIN); KEYCHK("menu", AAEKEY_MENU);
KEYCHK("scrolllock", AAEKEY_SCRLOCK); KEYCHK("numlock", AAEKEY_NUMLOCK); KEYCHK("capslock", AAEKEY_CAPSLOCK);

// Every table entry must have been checked above (each KEYCHK takes one counter value).
namespace
{
constexpr int kKeyChecksEnd = __COUNTER__;
static_assert(kKeyChecksEnd - kKeyChecksBase - 1 == kInputKeyTableCount,
              "a key table entry has no static_assert against sys_input.h, or one was added twice");
}

static_assert(kInputKeyLShift == AAEKEY_LSHIFT && kInputKeyRShift == AAEKEY_RSHIFT, "modifier codes");
static_assert(kInputKeyLCtrl == AAEKEY_LCONTROL && kInputKeyRCtrl == AAEKEY_RCONTROL, "modifier codes");
static_assert(kInputKeyLAlt == AAEKEY_LMENU && kInputKeyRAlt == AAEKEY_RMENU, "modifier codes");
static_assert(kInputKeyEscape == AAEKEY_ESC, "escape code");
static_assert(kInputMaxPads <= MAX_JOYSTICKS, "snapshot must not hold more pads than the joystick layer");
static_assert(kInputMaxPadButtons == MAX_JOYSTICK_BUTTONS, "button count");
static_assert(kInputMaxPadSticks == MAX_JOYSTICK_STICKS, "stick count");
static_assert(kInputMaxPadAxes == MAX_JOYSTICK_AXIS, "axis count");

namespace
{

float NormalizeAxis(int raw, int flags)
{
    float v;
    if (flags & JOYFLAG_SIGNED)
        v = (raw < 0) ? (float)raw / 128.0f : (float)raw / 127.0f;
    else
        v = ((float)raw - 127.5f) / 127.5f;
    return std::max(-1.0f, std::min(1.0f, v));
}

void ClearPad(InputPadState& p)
{
    p.connected = false;
    p.isGamepad = false;
    p.triggersShaped = false;
    for (bool& b : p.stickShaped) b = false;
    p.id.clear();
    p.name.clear();
    p.numButtons = 0;
    p.numSticks = 0;
    p.dpadX = p.dpadY = 0;
    p.trigger[0] = p.trigger[1] = 0.0f;
    for (bool& b : p.button) b = false;
    for (int s = 0; s < kInputMaxPadSticks; ++s)
    {
        p.numAxes[s] = 0;
        for (int a = 0; a < kInputMaxPadAxes; ++a) p.axis[s][a] = 0.0f;
    }
}

// Assign only when different, so a steady id costs no allocation per frame.
void SetString(std::string& dst, const char* src)
{
    if (!src) src = "";
    if (dst != src) dst = src;
}

class NativeInputBackend : public InputBackend
{
public:
    explicit NativeInputBackend(bool pollJoystick) : pollJoystick_(pollJoystick) {}

    void Poll(InputSnapshot& out) override
    {
        for (int k = 0; k < kInputMaxKeys; ++k)
            out.key[k] = (key[k] != 0);

        const int mb = mouse_b;                       // bit0 left, 1 right, 2 middle, 3 X1, 4 X2
        for (int i = 0; i < kInputMaxMouseButtons; ++i)
            out.mouseButton[i] = ((mb >> i) & 1) != 0;

        // GetMouseWheel() is a running sum, not a per-frame value. The first
        // read only takes the starting point, so nothing is reported for the
        // wheel position the program already had.
        const int32_t w = GetMouseWheel();
        out.wheelDelta = haveWheel_ ? (int)(w - prevWheel_) : 0;
        prevWheel_ = w;
        haveWheel_ = true;

        if (pollJoystick_) poll_joystick();
        for (int i = 0; i < kInputMaxPads; ++i)
        {
            InputPadState& p = out.pad[i];
            if (!joystick_is_connected(i))
            {
                ClearPad(p);
                continue;
            }
            const JOYSTICK_INFO& j = joy[i];
            p.connected = true;
            p.isGamepad = j.is_gamepad != 0;
            SetString(p.id, joystick_get_id(i));
            SetString(p.name, joystick_get_display_name(i));

            p.numButtons = std::max(0, std::min(j.num_buttons, kInputMaxPadButtons));
            for (int b = 0; b < kInputMaxPadButtons; ++b)
                p.button[b] = (b < p.numButtons) && (j.button[b].b != 0);

            p.numSticks = std::max(0, std::min(j.num_sticks, kInputMaxPadSticks));
            for (int s = 0; s < kInputMaxPadSticks; ++s)
            {
                const bool used = s < p.numSticks;
                const JOYSTICK_STICK_INFO& st = j.stick[s];
                p.numAxes[s] = used ? std::max(0, std::min(st.num_axis, kInputMaxPadAxes)) : 0;
                p.stickShaped[s] = used && st.has_raw;
                for (int a = 0; a < kInputMaxPadAxes; ++a)
                {
                    float v = 0.0f;
                    if (a < p.numAxes[s])
                        v = st.has_raw ? std::max(-1.0f, std::min(1.0f, st.axis[a].shaped))
                                       : NormalizeAxis(st.axis[a].pos, st.flags);
                    p.axis[s][a] = v;
                }
            }
            p.triggersShaped = true;                  // trigger_shaped is what is read
            p.trigger[0] = std::max(0.0f, std::min(1.0f, j.trigger_shaped[0]));
            p.trigger[1] = std::max(0.0f, std::min(1.0f, j.trigger_shaped[1]));
            p.dpadX = j.dpad_x < 0 ? -1 : (j.dpad_x > 0 ? 1 : 0);
            p.dpadY = j.dpad_y < 0 ? -1 : (j.dpad_y > 0 ? 1 : 0);
        }
    }

private:
    bool pollJoystick_;
    bool haveWheel_ = false;
    int32_t prevWheel_ = 0;
};

} // namespace

InputBackend* CreateNativeInputBackend(bool pollJoystick)
{
    return new NativeInputBackend(pollJoystick);
}
