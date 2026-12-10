// Unit tests for the log callback (joy_log.h / joy_log.cpp).
#include "microtest.h"
#include "../joy_log.h"
#include <cstring>
#include <string>

static int         s_calls = 0;
static int         s_level = -1;
static std::string s_text;

static void capture(int level, const char* message)
{
    s_calls++;
    s_level = level;
    s_text  = message ? message : "<null>";
}

static void reset()
{
    s_calls = 0;
    s_level = -1;
    s_text.clear();
}

static void run_all()
{
    // No callback set: logging is a safe no-op.
    joystick_set_log_callback(nullptr);
    reset();
    JOY_LOG_INFO("nobody listens %d", 1);
    JOY_LOG_WARN("still nobody");
    JOY_LOG_ERROR("%s", "really nobody");
    CHECK_EQ(s_calls, 0);

    // Message text and level arrive.
    joystick_set_log_callback(capture);
    JOY_LOG_INFO("XInput controller %d connected vid:pid=%04x:%04x", 2, 0x045eu, 0x028eu);
    CHECK_EQ(s_calls, 1);
    CHECK_EQ(s_level, 0);
    CHECK(s_text == "XInput controller 2 connected vid:pid=045e:028e");

    JOY_LOG_WARN("evdev: open(%s) failed: %s", "/dev/input/event3", "denied");
    CHECK_EQ(s_calls, 2);
    CHECK_EQ(s_level, 1);
    CHECK(s_text == "evdev: open(/dev/input/event3) failed: denied");

    JOY_LOG_ERROR("Failed to register joystick %d (%s)", 7, "Pad");
    CHECK_EQ(s_calls, 3);
    CHECK_EQ(s_level, 2);
    CHECK(s_text == "Failed to register joystick 7 (Pad)");

    // A format with no arguments.
    JOY_LOG_INFO("Initializing joystick system...");
    CHECK(s_text == "Initializing joystick system...");

    // A long message is truncated, not overflowed. The buffer is bounded; the
    // callback still receives a terminated string that is a prefix of the input.
    reset();
    std::string longText(5000, 'x');
    JOY_LOG_INFO("%s", longText.c_str());
    CHECK_EQ(s_calls, 1);
    CHECK(s_text.size() > 0);
    CHECK(s_text.size() < longText.size());
    CHECK(s_text.size() <= 1023);
    CHECK(s_text == longText.substr(0, s_text.size()));

    // Replacing the callback, then clearing it, is honored immediately.
    reset();
    joystick_set_log_callback(nullptr);
    JOY_LOG_INFO("gone");
    CHECK_EQ(s_calls, 0);
}

TEST_MAIN()
