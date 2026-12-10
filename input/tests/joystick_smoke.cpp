// Headless smoke test for the Windows joystick backend: installs the driver,
// polls it a few times, prints what it found and shuts down. Opens no window
// and sends no input (no rumble). Exits 0 with or without controllers attached.
#include "../joystick.h"
#include <cstdio>

static int s_lines = 0;

static void on_log(int level, const char* message)
{
    static const char* const kNames[3] = { "info", "warn", "error" };
    s_lines++;
    std::printf("  [log %s] %s\n", (level >= 0 && level <= 2) ? kNames[level] : "?", message);
}

int main()
{
    joystick_set_log_callback(on_log);

    const int rc = install_joystick();
    if (rc != 0) {
        std::printf("install_joystick failed (%d)\n", rc);
        return 1;
    }

    for (int i = 0; i < 5; i++) {
        if (poll_joystick() != 0) {
            std::printf("poll_joystick failed on pass %d\n", i);
            remove_joystick();
            return 1;
        }
    }

    std::printf("driver: %s\n", joystick_driver_name());
    std::printf("devices: %d (num_joysticks %d, any connected: %s)\n",
                joystick_device_count(), num_joysticks, joystick_any_connected() ? "yes" : "no");
    for (int i = 0; i < joystick_device_count(); i++)
        std::printf("  slot %d: %s id=%s connected=%d\n", i,
                    joystick_get_display_name(i), joystick_get_id(i), joystick_is_connected(i));
    std::printf("log lines received: %d\n", s_lines);

    remove_joystick();
    joystick_set_log_callback(nullptr);
    std::printf("smoke test OK\n");
    return 0;
}
