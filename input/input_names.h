// input_names.h -- names for keys, pad elements and binding text.
//
// Binding text, one comma-separated list per action and player (order = slot
// order). Tokens are case-insensitive on read and lower case on write:
//
//   key:space   key:ctrl+shift+s   key:#123        keyboard (unknown codes as #code)
//   mouse:left|right|middle|x1|x2  mouse:wheel+  mouse:wheel-
//   pad:a   pad:leftx-   pad:lefty+   pad:lt (button)   pad:lt+ (analog trigger)
//   pad:back+a (chord: Back held, then A)
//   pad2:a   explicit player 2's pad (1-based in text)     pad*:a   any pad
//   joy:b12   joy:s1a0+   joy:h0.up   (raw device elements; same pad prefixes)
//   ...@0.30   dead zone      ...~   invert      none   an empty slot
//
// Pad button names: a b x y lb rb back start lstick rstick dpadup dpaddown
// dpadleft dpadright lt rt. Pad axis names: leftx lefty rightx righty lt rt,
// with an optional trailing - or + for one direction.
//
// Copyright Tim Cottrill. MIT License (see LICENSE).
#pragma once

#include "input_mapper.h"

#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// Key name table. The numeric codes are restated here (Windows VK values, the
// same numbers as AAEKEY_* in shared\rawinput\sys_input.h) so
// that this file needs no platform header. input_backend_native.cpp
// static_asserts every entry against sys_input.h. One entry per code: the
// aliases that sys_input.h gives some codes (TILDE/BACKQUOTE...) are accepted
// when reading (see input_names.cpp) but never written.
// ---------------------------------------------------------------------------
struct InputKeyEntry
{
    const char* name;      // written to files, lower case
    const char* display;   // shown to the user
    int code;
};

inline constexpr InputKeyEntry kInputKeyTable[] = {
    { "a", "A", 0x41 }, { "b", "B", 0x42 }, { "c", "C", 0x43 }, { "d", "D", 0x44 },
    { "e", "E", 0x45 }, { "f", "F", 0x46 }, { "g", "G", 0x47 }, { "h", "H", 0x48 },
    { "i", "I", 0x49 }, { "j", "J", 0x4a }, { "k", "K", 0x4b }, { "l", "L", 0x4c },
    { "m", "M", 0x4d }, { "n", "N", 0x4e }, { "o", "O", 0x4f }, { "p", "P", 0x50 },
    { "q", "Q", 0x51 }, { "r", "R", 0x52 }, { "s", "S", 0x53 }, { "t", "T", 0x54 },
    { "u", "U", 0x55 }, { "v", "V", 0x56 }, { "w", "W", 0x57 }, { "x", "X", 0x58 },
    { "y", "Y", 0x59 }, { "z", "Z", 0x5a },

    { "0", "0", 0x30 }, { "1", "1", 0x31 }, { "2", "2", 0x32 }, { "3", "3", 0x33 },
    { "4", "4", 0x34 }, { "5", "5", 0x35 }, { "6", "6", 0x36 }, { "7", "7", 0x37 },
    { "8", "8", 0x38 }, { "9", "9", 0x39 },

    { "num0", "Num 0", 0x60 }, { "num1", "Num 1", 0x61 }, { "num2", "Num 2", 0x62 },
    { "num3", "Num 3", 0x63 }, { "num4", "Num 4", 0x64 }, { "num5", "Num 5", 0x65 },
    { "num6", "Num 6", 0x66 }, { "num7", "Num 7", 0x67 }, { "num8", "Num 8", 0x68 },
    { "num9", "Num 9", 0x69 },

    { "f1", "F1", 0x70 }, { "f2", "F2", 0x71 }, { "f3", "F3", 0x72 }, { "f4", "F4", 0x73 },
    { "f5", "F5", 0x74 }, { "f6", "F6", 0x75 }, { "f7", "F7", 0x76 }, { "f8", "F8", 0x77 },
    { "f9", "F9", 0x78 }, { "f10", "F10", 0x79 }, { "f11", "F11", 0x7a }, { "f12", "F12", 0x7b },

    { "esc", "Esc", 0x1b },
    { "tilde", "Tilde", 0xc0 },
    { "minus", "-", 0xbd },
    { "equals", "=", 0xbb },
    { "backspace", "Backspace", 0x08 },
    { "tab", "Tab", 0x09 },
    { "lbracket", "[", 0xdb },
    { "rbracket", "]", 0xdd },
    { "enter", "Enter", 0x0d },
    { "semicolon", ";", 0xba },
    { "quote", "'", 0xde },
    { "backslash", "\\", 0xdc },
    { "comma", ",", 0xbc },
    { "period", ".", 0xbe },
    { "slash", "/", 0xbf },
    { "space", "Space", 0x20 },

    { "insert", "Insert", 0x2d }, { "delete", "Delete", 0x2e },
    { "home", "Home", 0x24 }, { "end", "End", 0x23 },
    { "pageup", "Page Up", 0x21 }, { "pagedown", "Page Down", 0x22 },
    { "left", "Left", 0x25 }, { "right", "Right", 0x27 },
    { "up", "Up", 0x26 }, { "down", "Down", 0x28 },

    { "numdivide", "Num /", 0x6f },
    { "nummultiply", "Num *", 0x6a },
    { "numminus", "Num -", 0x6d },
    { "numplus", "Num +", 0x6b },
    { "numdecimal", "Num .", 0x6e },
    { "numenter", "Num Enter", 0x6c },
    { "printscreen", "Print Screen", 0x2c },
    { "pause", "Pause", 0x13 },

    { "abnt_c1", "ABNT C1", 0xc1 },
    { "yen", "Yen", 0x7d },
    { "kana", "Kana", 0x15 },
    { "colon2", "Colon 2", 0x92 },
    { "kanji", "Kanji", 0x94 },

    { "lshift", "Left Shift", 0xa0 }, { "rshift", "Right Shift", 0xa1 },
    { "lctrl", "Left Ctrl", 0xa2 }, { "rctrl", "Right Ctrl", 0xa3 },
    { "lalt", "Left Alt", 0xa4 }, { "ralt", "Right Alt", 0xa5 },
    { "lwin", "Left Win", 0x5b }, { "rwin", "Right Win", 0x5c },
    { "menu", "Menu", 0x12 },
    { "scrolllock", "Scroll Lock", 0x91 },
    { "numlock", "Num Lock", 0x90 },
    { "capslock", "Caps Lock", 0x14 },
};
inline constexpr int kInputKeyTableCount = (int)(sizeof(kInputKeyTable) / sizeof(kInputKeyTable[0]));

// Compile-time lookup by name (-1 if absent), used by the static_asserts.
constexpr bool InputConstStrEq(const char* a, const char* b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}
constexpr int InputKeyCodeConst(const char* name)
{
    for (int i = 0; i < kInputKeyTableCount; ++i)
        if (InputConstStrEq(kInputKeyTable[i].name, name))
            return kInputKeyTable[i].code;
    return -1;
}

// nullptr when the code has no table entry.
const InputKeyEntry* InputKeyEntryByCode(int code);
// Case-insensitive; accepts aliases. -1 if unknown.
int InputKeyCodeFromName(const std::string& name);

// ---------------------------------------------------------------------------
// Binding text
// ---------------------------------------------------------------------------
std::string InputBindingToText(const InputBinding& b);               // None writes "none"
bool InputBindingFromText(const std::string& token, InputBinding& out);   // false on malformed
std::string InputBindingListToText(const std::vector<InputBinding>& list);   // empty list writes "none"
// Appends nothing on failure of a token; counts bad tokens. Returns the number
// of tokens that parsed (including "none" slots). Trailing None slots are
// trimmed, so "none" and "" both give an empty list. At most
// InputMapper::kMaxBindings slots are kept (extra tokens count as bad).
int InputBindingListFromText(const std::string& text, std::vector<InputBinding>& out,
                             int* badTokens = nullptr);

// "Ctrl+Shift+S", "Pad A", "Pad Left Stick Left", "P2 Pad A", "Mouse Left",
// "Joy Button 12", "Unbound".
std::string InputBindingDisplayName(const InputBinding& b);

const char* InputPadButtonName(int code);         // text name or nullptr
const char* InputPadAxisName(int code);
