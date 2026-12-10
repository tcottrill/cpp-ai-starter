// Headless smoke test for the Linux keyboard/mouse backend (evdev_input.cpp):
// initializes it, polls a few times, prints what it found and shuts it down.
// Linux only. It does not grab any device (no EVIOCGRAB), does not start the LED
// service, and sends no input. Exits 0 with no devices, or with no permission
// to read /dev/input.
#include "../linux/evdev_input.h"
#include "../joystick.h"
#include "sys_input.h"   // shared\rawinput
#include <cstdio>

static int s_lines = 0;

static void on_log(int level, const char* message)
{
    static const char* const kNames[3] = { "info", "warn", "error" };
    s_lines++;
    std::printf("  [log %s] %s\n", (level >= 0 && level <= 2) ? kNames[level] : "?", message);
}

static int s_posCalls = 0;
static void on_mouse_pos(int* x, int* y)
{
    s_posCalls++;
    *x = 123;
    *y = 456;
}

int main()
{
    joystick_set_log_callback(on_log);   // the library's one log sink

    const bool opened = EvdevInput_Initialize();
    std::printf("EvdevInput_Initialize: %s\n", opened ? "devices opened" : "nothing could be opened");

    for (int i = 0; i < 5; i++)
        EvdevInput_Poll();

    std::printf("keyboards: %d, mice: %d\n", RawInput_GetKeyboardCount(), RawInput_GetMouseCount());
    for (int i = 0; i < RawInput_GetKeyboardCount(); i++)
        std::printf("  keyboard %d: %s\n", i, RawInput_GetKeyboardName(i));
    for (int i = 0; i < RawInput_GetMouseCount(); i++)
        std::printf("  mouse %d: %s\n", i, RawInput_GetMouseName(i));

    // The mouse position fallback, then the host callback.
    int x = -1, y = -1;
    get_mouse_win(&x, &y);
    std::printf("get_mouse_win without callback: %d,%d (GetMouseX/Y: %d,%d)\n",
                x, y, (int)GetMouseX(), (int)GetMouseY());
    if (x != (int)GetMouseX() || y != (int)GetMouseY()) {
        std::printf("fallback does not match GetMouseX/Y\n");
        return 1;
    }
    evdev_set_mouse_pos_callback(on_mouse_pos);
    get_mouse_win(&x, &y);
    if (x != 123 || y != 456 || s_posCalls != 1) {
        std::printf("mouse position callback not honored\n");
        return 1;
    }
    evdev_set_mouse_pos_callback(nullptr);

    // Read-only LED query: the mask last requested (0), touches no hardware.
    std::printf("osd_get_leds: %d\n", osd_get_leds());
    std::printf("log lines received: %d\n", s_lines);

    RawInput_Shutdown();
    joystick_set_log_callback(nullptr);
    std::printf("linux input smoke test OK\n");
    return 0;
}
