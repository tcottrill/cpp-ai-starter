//==========================================================================
// AAE - Another Arcade Emulator
// Copyright (C) 2026 Tim Cottrill - MIT License (see LICENSE).
//==========================================================================
//==============================================================================
// evdev_input.h -- lifecycle for the Linux input backend.
//
// sys_input.h is the neutral CONTRACT and deliberately declares no init or
// shutdown: those are backend-shaped (Win32's take an HWND and live in
// rawinput.h). These three are the Linux equivalents, called from
// the host's Linux entry point exactly where its Windows entry point calls RawInput_Initialize /
// RawInput_Shutdown.
//
// The `RawInput_` prefix is deliberately NOT extended here - sys_input.h asks
// new code not to spread it, since it names a Windows API the evdev backend
// has nothing to do with.
//==============================================================================
#pragma once

// Enumerates and opens every usable input node. Returns false only when
// nothing could be opened at all; a machine with no gamepad (or no devices at
// all) is not an error, and the reason is logged either way.
bool EvdevInput_Initialize();

// Drains every device fd and updates key[], mouse_b and the per-device state.
//
// Call once per frame from the main loop. There is NO background thread: the
// Win32 backend uses one because WM_INPUT arrives on the message pump and had
// to be moved off the render path, which sys_input.h notes is a backend design
// choice and not part of the contract. Polling non-blocking fds on the game
// thread is the natural shape for evdev, and it removes the cross-thread
// publication of key[]/mouse_b altogether - the ordering problem sys_input.h
// warns does not carry from x86 to ARM simply does not arise. It also matches
// the Teensy target, which has no threads.
//
// Nothing is lost between calls: the kernel buffers events per fd, so a frame
// that takes 30ms still sees every event in order.
void EvdevInput_Poll();

// Closes every device. Named to match the contract's existing shutdown entry
// point so the Linux and Windows entry points read the same.
void RawInput_Shutdown();

// Cursor position in client coordinates, supplied by the host.
//
// get_mouse_win() (sys_input.h) has no portable source on evdev: evdev reports
// relative motion, not where the pointer is on a window. The host, which owns
// the window, installs a callback that writes the pointer position in client
// coordinates. The pointer is atomic, so it may be set before
// EvdevInput_Initialize() and changed at any time. nullptr removes it.
//
// With no callback set, get_mouse_win() returns the backend's own accumulated
// pointer position (the same values as GetMouseX()/GetMouseY(): relative motion
// summed since start, or whatever SetMouseX/SetMouseY last stored).
typedef void (*EvdevMousePosCallback)(int* x, int* y);
void evdev_set_mouse_pos_callback(EvdevMousePosCallback cb);

// Keyboard LED lamps (the keyboards' Num / Caps / Scroll Lock indicators,
// usable as cabinet button lamps). Self-contained: they need only the open
// devices of this backend, so a host without the osdepend.h these names come
// from can declare nothing and call them from here. There is no service
// thread; the writes happen inline and on EvdevInput_Poll().
//   osd_led_service_start()  snapshot each keyboard's LEDs, start driving them
//   osd_led_service_stop()   put the snapshot back (the desktop's own state)
//   osd_set_leds(state)      bit0 Num, bit1 Caps, bit2 Scroll
//   osd_get_leds()           the mask last REQUESTED, not read back from hardware
// Call them after EvdevInput_Initialize() succeeded and before
// RawInput_Shutdown(); they are no-ops on a keyboard that cannot take LED writes.
void osd_led_service_start();
void osd_led_service_stop();
void osd_set_leds(int state);
int  osd_get_leds();
