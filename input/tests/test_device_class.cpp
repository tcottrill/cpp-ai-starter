// Unit tests for device_class (gamepad / arcade / analog stick classification).
#include "microtest.h"
#include "../device_class.h"
#include <cstring>

static void test_table()
{
    JoyClass c = JoyClass::Gamepad;
    CHECK(joy_class_from_table(0xd209, 0x0306, &c) && c == JoyClass::Arcade);
    CHECK(joy_class_from_table(0xd209, 0x0501, &c) && c == JoyClass::AnalogStick);
    CHECK(!joy_class_from_table(0xd209, 0x9999, &c));
    CHECK(!joy_class_from_table(0, 0, &c));
    CHECK(!joy_class_from_table(0x045e, 0x028e, &c));
}

static void test_classify()
{
    JoyClassResult r = joy_classify(2, 0xd209, 0x0306, true);   // user beats table and gamepad
    CHECK(r.cls == JoyClass::AnalogStick && r.src == JoyClassSource::User);
    r = joy_classify(-1, 0xd209, 0x0501, false);
    CHECK(r.cls == JoyClass::AnalogStick && r.src == JoyClassSource::Table);
    r = joy_classify(-1, 0x1234, 0x5678, true);
    CHECK(r.cls == JoyClass::Gamepad && r.src == JoyClassSource::GamepadDb);
    r = joy_classify(-1, 0x1234, 0x5678, false);
    CHECK(r.cls == JoyClass::Arcade && r.src == JoyClassSource::Default);
    r = joy_classify(-1, 0xd209, 0x0306, true);                 // table beats is_gamepad
    CHECK(r.cls == JoyClass::Arcade && r.src == JoyClassSource::Table);
    r = joy_classify(7, 0x1234, 0x5678, true);                  // out of range = none
    CHECK(r.cls == JoyClass::Gamepad && r.src == JoyClassSource::GamepadDb);
    r = joy_classify(0, 0xd209, 0x0306, false);
    CHECK(r.cls == JoyClass::Gamepad && r.src == JoyClassSource::User);
}

static void test_text()
{
    const JoyClass all[] = { JoyClass::Gamepad, JoyClass::Arcade, JoyClass::AnalogStick };
    for (JoyClass c : all) {
        JoyClass back = JoyClass::Gamepad;
        CHECK(joy_class_parse(joy_class_token(c), &back) && back == c);
    }
    JoyClass c = JoyClass::Gamepad;
    CHECK(joy_class_parse("ANALOG", &c) && c == JoyClass::AnalogStick);
    CHECK(joy_class_parse("Arcade", &c) && c == JoyClass::Arcade);
    CHECK(!joy_class_parse("stick", &c));
    CHECK(!joy_class_parse("", &c));
    CHECK(!joy_class_parse(nullptr, &c));
    CHECK(!joy_class_parse("analogx", &c));
    CHECK(std::strcmp(joy_class_label(JoyClass::Gamepad), "GAMEPAD") == 0);
    CHECK(std::strcmp(joy_class_label(JoyClass::Arcade), "ARCADE") == 0);
    CHECK(std::strcmp(joy_class_label(JoyClass::AnalogStick), "ANALOG STICK") == 0);
    CHECK(std::strcmp(joy_class_source_text(JoyClassSource::User), "user") == 0);
    CHECK(std::strcmp(joy_class_source_text(JoyClassSource::Table), "table") == 0);
    CHECK(std::strcmp(joy_class_source_text(JoyClassSource::GamepadDb), "gamepad db") == 0);
    CHECK(std::strcmp(joy_class_source_text(JoyClassSource::Default), "default") == 0);
}

static void run_all()
{
    test_table();
    test_classify();
    test_text();
}

TEST_MAIN()
