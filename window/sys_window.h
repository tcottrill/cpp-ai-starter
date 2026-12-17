#pragma once
// ===========================================================================
// sys_window.h - the platform-neutral window contract.
//
// The only window header the rest of a program includes. Nothing here may
// reference windows.h, X11, Wayland or any other platform type.
//
// Master copy: shared\window\ (programs vendor a copy).
// ===========================================================================
#include <cstdint>
#include <string>
#include <vector>

// Rectangle with EDGE semantics, matching Win32 RECT field-for-field so
// arithmetic like `rect.right - rect.left` keeps its meaning. Deliberately not
// an x/y/w/h type: an edges/extents mix-up compiles cleanly and inverts
// geometry silently.
struct SysRect {
	int left = 0, top = 0, right = 0, bottom = 0;
	int width()  const { return right - left; }
	int height() const { return bottom - top; }
};

struct SysPoint {
	int x = 0, y = 0;
};

// -----------------------------------------------------------------------------
// WindowConfig - what the program asks for. Filled once (from an ini file,
// command line, or code) and handed to ISystemWindow::Create. The window never
// writes to it.
//
// Sizes are the CLIENT area in PHYSICAL pixels: 1920x1080 means 1920x1080 real
// pixels on any monitor at any display scaling. The window never multiplies a
// size by the DPI scale; WindowState::dpiScale is reported for the program's
// own UI to use.
// -----------------------------------------------------------------------------
struct WindowConfig {
	std::string title = "Game";                    // UTF-8
	std::string nativeClassName = "SharedGameWindow";
	int   clientWidth = 1280, clientHeight = 720;
	int   minClientWidth = 320, minClientHeight = 240;
	bool  fullscreen = false;                      // borderless, on the window's monitor
	bool  center = true;                           // false = at the work area's origin
	bool  resizable = true;
	bool  lockAspect = true;                       // keep the client aspect while resizing
	float aspectRatio = 0.0f;                      // width / height; 0 = clientWidth / clientHeight
	bool  fitAspectToWorkArea = false;             // largest window of aspectRatio that fits
	bool  dpiAware = true;                         // false = let the OS scale the window (blurry)
	bool  altEnterTogglesFullscreen = true;
	bool  cursorClip = false;                      // confine the cursor while active
	bool  cursorClipAllowed = true;                // false = never confine, whatever is asked later
	bool  keepAwakeWhileActive = true;             // no screensaver / display sleep
	bool  cursorVisible = true;                    // the starting state; SetCursorVisible changes it later
	bool  suppressAccessibilityPrompts = true;     // StickyKeys etc. shortcut prompts
	int   startingMonitor = 1;                     // 1 = primary, 2.. = left to right
	std::string startingMonitorId;                 // stable device id; wins when connected
	bool  disableNC = false;                       // Windows 11 only
	bool  disableRoundedCorners = false;           // Windows 11 only
	int   iconResourceId = 0;                      // 0 = platform default
};

// -----------------------------------------------------------------------------
// PointerShape - the standard pointers a program can ask for over its client
// area. Not named CursorShape: X11/X.h defines that word as a macro.
// -----------------------------------------------------------------------------
enum class PointerShape { Arrow, TextBeam, ResizeH, ResizeV, Move, ResizeNWSE, ResizeNESW };

// -----------------------------------------------------------------------------
// WindowState - what is true right now. Owned and updated by the window; the
// program reads it through ISystemWindow::State().
// -----------------------------------------------------------------------------
struct WindowState {
	int   clientWidth = 0, clientHeight = 0;       // 0 x 0 while minimized
	float dpiScale = 1.0f;                         // 1.5 = 150% display scaling
	bool  fullscreen = false;
	bool  minimized = false;
	bool  focused = false;
	bool  cursorClipped = false;
	SysRect windowedRect{};                        // last outer rect in windowed mode
};

enum class PointerButton { Left, Right, Middle, X1, X2 };

// -----------------------------------------------------------------------------
// IWindowEvents - what the window tells the program. Every method has a
// default so a program overrides only what it needs. Called on the thread
// that pumps events.
// -----------------------------------------------------------------------------
struct IWindowEvents {
	virtual ~IWindowEvents() = default;

	virtual void OnResize(int clientW, int clientH) { (void)clientW; (void)clientH; }
	virtual void OnDpiChanged(float scale) { (void)scale; }
	virtual void OnFocusChanged(bool focused) { (void)focused; }

	// The user asked to close the window. Return true to quit, false to keep
	// running (the program is showing its own confirmation, for example).
	virtual bool OnCloseRequested() { return true; }

	// One UTF-16 code unit of typed text (possibly half of a surrogate pair).
	virtual void OnTextInput(uint32_t utf16Unit) { (void)utf16Unit; }

	// nativeKey is a WKEY_* value (window_keys.h) on every platform. Return
	// true if the program consumed the key.
	virtual bool OnKeyDown(uint32_t nativeKey, bool repeat) { (void)nativeKey; (void)repeat; return false; }

	// The key was released, or the window lost focus while it was down (every
	// key reported down is then reported up, before OnFocusChanged(false)).
	// A release can arrive for a key that was never reported down: on Win32
	// the system keys (Alt, F10, a key pressed with Alt held) send no
	// OnKeyDown, as before, but do send OnKeyUp. Treat it as "not held".
	virtual void OnKeyUp(uint32_t nativeKey) { (void)nativeKey; }

	// Pointer position, client coordinates in physical pixels.
	virtual void OnPointerMove(int x, int y) { (void)x; (void)y; }

	// Unaccelerated device motion, for cameras. Not tied to the cursor
	// position. Not sent by the Win32 backend (use a raw input message hook).
	virtual void OnPointerRelative(double dx, double dy) { (void)dx; (void)dy; }

	// A button changed state at client position x, y. On focus loss every
	// button reported down is reported up, before OnFocusChanged(false).
	virtual void OnPointerButton(PointerButton button, bool pressed, int x, int y)
	{ (void)button; (void)pressed; (void)x; (void)y; }

	// Wheel steps: 1.0 is one notch; fractions come from precise scrolling.
	// Positive dy is away from the user, positive dx is right.
	virtual void OnPointerWheel(double dx, double dy) { (void)dx; (void)dy; }

	// The pointer entered (true) or left (false) the client area.
	virtual void OnPointerHover(bool inside) { (void)inside; }

	// Files were dropped on the window at client position x, y. UTF-8 paths.
	virtual void OnFilesDropped(const std::vector<std::string>& paths, int x, int y)
	{ (void)paths; (void)x; (void)y; }

	// The platform is inside a modal loop (the user is dragging or resizing
	// the window, or a system menu is open) and PumpEvents will not return
	// until it ends. Run one frame here so the game and its audio keep going.
	virtual void OnModalFrame() {}
};

// Display HDR state as the platform reports it for the monitor the window is
// on. known=false means the platform could not tell.
struct DisplayHdrInfo {
	bool  known;
	bool  hdrEnabled;
	float maxNits;
};

// Implemented only by backends that actually present to a display. Kept
// separate from ISystemWindow so a headless backend can satisfy the window
// contract honestly instead of stubbing a swapchain it has no concept of.
class IPresentSurface {
public:
	virtual ~IPresentSurface() = default;

	// Whether the display under the window currently has HDR on. The default
	// returns false (state unknown); platforms that can tell override it.
	virtual bool QueryDisplayHdr(DisplayHdrInfo* out) const { (void)out; return false; }

	virtual void SwapBuffers() = 0;
	virtual void GetDrawableSize(int* w, int* h) const = 0;

	// Instance extensions this platform requires (VK_KHR_surface plus one
	// platform extension), returned as a NULL-terminated array.
	virtual const char* const* RequiredVkInstanceExtensions(uint32_t* count) const = 0;

	// The void* are VkInstance and VkSurfaceKHR*, kept opaque so this header
	// needs no Vulkan include. Returns false on failure.
	virtual bool CreateVkSurface(void* instance, void* outSurface) = 0;
};

// -----------------------------------------------------------------------------
// ISystemWindow - the window contract.
// -----------------------------------------------------------------------------
class ISystemWindow {
public:
	virtual ~ISystemWindow() = default;

	// events may be null. It must outlive the window.
	virtual bool Create(const WindowConfig& config, IWindowEvents* events) = 0;
	virtual void Destroy() = 0;

	// Drains the platform event queue. Returns false once a quit has been
	// requested (RequestQuit, or a close the program allowed).
	virtual bool PumpEvents() = 0;

	virtual const WindowState& State() const = 0;
	virtual int   ClientWidth()  const = 0;
	virtual int   ClientHeight() const = 0;
	virtual float DpiScale()     const = 0;

	virtual void SetFullscreen(bool fullscreen) = 0;   // no-op if already there
	virtual void ToggleBorderlessFullscreen() = 0;
	virtual void SetTitle(const char* utf8) = 0;

	virtual void SetCursorVisible(bool visible) = 0;
	virtual void EnableCursorClip(bool enable) = 0;
	virtual void ForceCursorClipUpdate() = 0;
	virtual void SetMousePos(int x, int y) = 0;        // client coordinates
	virtual void GetMousePos(int* x, int* y) const = 0;

	// Replaces the pointer shown over the client area with an image.
	// Premultiplied ARGB, physical pixels, top row first. nullptr restores the
	// platform's default pointer. The window copies the pixels.
	virtual void SetCursorImage(const uint32_t* argb, int w, int h, int hotX, int hotY) = 0;

	// The standard pointer shown over the client area, from the user's own
	// cursor theme. May be called every frame, also several times: Windows
	// shows it at once, Linux shows the last one asked for at the next
	// PumpEvents. A hidden cursor stays hidden and a SetCursorImage image wins;
	// the shape is remembered and shown when they end. Arrow is the start.
	virtual void SetCursorShape(PointerShape shape) = 0;

	// The system clipboard, UTF-8 text. Get returns false when it holds no text, or
	// (X11) when the program that holds it does not answer within half a second. On
	// Wayland a program sees the clipboard only while it has the keyboard focus, and can
	// copy only after a key or click of the user. On Linux the text a program copied is
	// gone when that program ends, unless the desktop keeps it.
	virtual bool GetClipboardText(std::string& utf8) = 0;
	virtual bool SetClipboardText(const std::string& utf8) = 0;

	virtual void RequestQuit(int exitCode) = 0;
	virtual int  ExitCode() const = 0;

	// The platform window handle (HWND on Win32), for libraries that need one.
	virtual void* NativeHandle() const = 0;

	// nullptr means this backend does not present to a display.
	virtual IPresentSurface* Presentation() { return nullptr; }
};

// The one window. Valid for the life of the process.
ISystemWindow& GetSystemWindow();

// Where the window module sends its log lines. level: 0 info, 1 warning,
// 2 error. Without a callback the module is silent.
void Window_SetLogCallback(void (*callback)(int level, const char* message));
