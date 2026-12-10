#pragma once
// ===========================================================================
// linux_private.h - Linux-only window API: backend choice, GL context, X11
// handles and crash-handler hooks.
//
// For the Linux backends and for a program's own Linux-only glue. Everything
// else uses sys_window.h. No X11, Wayland or GL header is included here.
// ===========================================================================
#include <cstdint>
#include "sys_window.h"

enum class LinuxBackend { Auto, X11, Wayland };
void         LinuxWindow_SetBackendPreference(LinuxBackend);   // before Create
LinuxBackend LinuxWindow_ActiveBackend();                      // after Create: what was actually made
LinuxBackend LinuxWindow_BackendPreference();                  // what SetBackendPreference / ApplyArgs last set
bool         LinuxWindow_ApplyArgs(int argc, char** argv);     // -x11, -wayland; the last one wins, true if either was seen

struct LinuxGlRequest { int major = 3, minor = 3; bool coreProfile = true;
                        int depthBits = 24, stencilBits = 8, samples = 0; };
void  LinuxWindow_RequestGl(const LinuxGlRequest&);  // before Create; absent = no GL
bool  LinuxGl_CreateContext();                       // after Create
bool  LinuxGl_MakeCurrent();
void* LinuxGl_GetProcAddress(const char* name);
void  LinuxGl_SetSwapInterval(int interval);
void  LinuxGl_DestroyContext();

void* LinuxWindow_X11Display();   // nullptr on Wayland
unsigned long LinuxWindow_X11Window();
void  LinuxWindow_SetIcon(const uint32_t* argb, int w, int h);  // X11 _NET_WM_ICON; a logged no-op on Wayland
// Asks for a client size in physical pixels (a program's own resolution setting;
// the test host). The window manager or compositor may clamp it; the answer
// arrives as OnResize. False when no window exists or the request was refused.
bool  LinuxWindow_RequestClientSize(int w, int h);
double LinuxWindow_RefreshHz();   // refresh of the monitor the window is on, 0 = unknown (Display_QueryRefreshHz)
void  Linux_EmergencyRestore();   // crash handlers: ungrab, show cursor, undo root cursor
