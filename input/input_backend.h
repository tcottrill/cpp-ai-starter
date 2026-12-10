// input_backend.h -- what the mapper reads each frame, and who fills it.
//
// The mapper core never touches the keyboard, mouse or gamepad layers. A
// backend turns the live devices into one InputSnapshot per frame; tests
// build snapshots by hand. The real backend is in input_backend_native.cpp.
//
// Copyright Tim Cottrill. MIT License (see LICENSE).
#pragma once

#include <string>

constexpr int kInputMaxKeys = 256;
constexpr int kInputMaxMouseButtons = 5;
constexpr int kInputMaxPads = 8;
constexpr int kInputMaxPadButtons = 32;
constexpr int kInputMaxPadSticks = 9;
constexpr int kInputMaxPadAxes = 3;

struct InputPadState
{
    bool connected = false;
    bool isGamepad = false;      // fills the standard layout below
    // Axis values that already had dead zone/shaping applied, per stick (the
    // mapper then skips its own dead zone for that stick) and for the triggers.
    bool stickShaped[kInputMaxPadSticks]{};
    bool triggersShaped = false;
    std::string id;              // stable identity, e.g. "XINPUT:0", "DI:{guid}"
    std::string name;            // display name

    // Raw layout (any device). Buttons 0..15 of a gamepad follow the canonical
    // order A,B,X,Y,LB,RB,Back,Start,LStick,RStick,DPadUp,DPadDown,DPadLeft,
    // DPadRight,LT,RT.
    int numButtons = 0;
    bool button[kInputMaxPadButtons]{};
    int numSticks = 0;
    int numAxes[kInputMaxPadSticks]{};
    float axis[kInputMaxPadSticks][kInputMaxPadAxes]{};   // -1..1, Y negative = up

    // Standard-gamepad extras. Stick 0 = left stick, stick 1 = right stick.
    float trigger[2]{};          // 0..1
    int dpadX = 0, dpadY = 0;    // -1/0/+1, Y negative = up
};

struct InputSnapshot
{
    bool key[kInputMaxKeys]{};
    bool mouseButton[kInputMaxMouseButtons]{};
    int wheelDelta = 0;          // this frame only (positive = away from the user)
    InputPadState pad[kInputMaxPads];
};

class InputBackend
{
public:
    virtual ~InputBackend() = default;
    // Fill every field of `out` for this frame. The caller reuses the same
    // object each frame, so a backend should assign into it rather than
    // construct a new one (the id/name strings then keep their storage).
    virtual void Poll(InputSnapshot& out) = 0;
};

// Defined in input_backend_native.cpp: keyboard/mouse from the shared rawinput
// library, gamepads from the joystick layer. The caller owns the result.
InputBackend* CreateNativeInputBackend(bool pollJoystick = true);
