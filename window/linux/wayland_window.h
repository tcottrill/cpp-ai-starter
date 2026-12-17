#pragma once
// ===========================================================================
// wayland_window.h - the Wayland window: ISystemWindow and IPresentSurface for
// Linux sessions that have a compositor, on top of the sibling module
// native_window (namespace nw), which does the protocol work.
//
// Ported from AAE's wayland_window.cpp (the field-tested part: the capabilities
// log, the bounds refit, configure handling, the fullscreen reconcile, the
// confine state machine, the Vulkan surface) and the mp4 player's
// windowcode_wayland.cpp (keyboard, text, synchronized keys, input reset,
// pointer buttons and wheel), on the shared contract of sys_window.h.
//
// PRIVATE to the Linux backends; built only under SHARED_WINDOW_HAVE_WAYLAND.
//
// NO native_window HEADER IN THIS ONE. native_window has enumerators called
// None, and any header that reaches <X11/X.h> #defines None to 0L underneath
// them; the handles live behind an opaque Impl in the .cpp, and the .cpp
// includes native_window before anything else.
//
// Units. Wayland sizes windows in LOGICAL units and renders at logical * scale
// pixels. Everything this class takes or gives through the contract (client
// sizes, OnResize, pointer coordinates, GetDrawableSize) is PIXELS, as on the
// other backends; the logical size is derived with the scale of the output.
// ===========================================================================
#include <memory>
#include <string>

#include "linux_backend_window.h"

namespace nw { struct Event; }

class WaylandWindow : public LinuxBackendWindow, public IPresentSurface {
public:
	WaylandWindow();
	~WaylandWindow() override;

	// Connects to the compositor without making a window, so linux_backend.cpp
	// can fall back to X11 before anything is created. On failure returns false
	// and, if given, fills *error with the reason (it names WAYLAND_DISPLAY).
	// Safe to call more than once.
	bool Connect(std::string* error = nullptr);

	// ISystemWindow. Create calls Connect itself when it has not been called.
	bool Create(const WindowConfig& config, IWindowEvents* events) override;
	void Destroy() override;
	bool PumpEvents() override;

	const WindowState& State() const override;
	int   ClientWidth()  const override;
	int   ClientHeight() const override;
	float DpiScale()     const override;

	void SetFullscreen(bool fullscreen) override;
	void ToggleBorderlessFullscreen() override;
	void SetTitle(const char* utf8) override;

	void SetCursorVisible(bool visible) override;
	void EnableCursorClip(bool enable) override;
	void ForceCursorClipUpdate() override;
	void SetMousePos(int x, int y) override;
	void GetMousePos(int* x, int* y) const override;
	void SetCursorImage(const uint32_t* argb, int w, int h, int hotX, int hotY) override;
	void SetCursorShape(PointerShape shape) override;
	bool GetClipboardText(std::string& utf8) override;
	bool SetClipboardText(const std::string& utf8) override;

	void RequestQuit(int exitCode) override;
	int  ExitCode() const override;

	void* NativeHandle() const override;
	IPresentSurface* Presentation() override { return this; }

	// LinuxBackendWindow
	void  SetGlRequest(const LinuxGlRequest* request) override;
	bool  GlCreateContext() override;
	bool  GlMakeCurrent() override;
	void* GlGetProcAddress(const char* name) override;
	void  GlSetSwapInterval(int interval) override;
	void  GlDestroyContext() override;
	double RefreshHz() const override;
	void  SetIcon(const uint32_t* argb, int w, int h) override;
	bool  RequestClientSize(int w, int h) override;

	// IPresentSurface
	void SwapBuffers() override;
	void GetDrawableSize(int* w, int* h) const override;
	const char* const* RequiredVkInstanceExtensions(uint32_t* count) const override;
	bool CreateVkSurface(void* instance, void* outSurface) override;

	struct Impl;

private:
	void HandleEvent(const nw::Event& e);
	void HandleKey(const nw::Event& e);
	void HandleConfigure(const nw::Event& e);
	void ReleaseHeldInput();          // before OnFocusChanged(false), and on InputReset
	void ApplyCursorVisibility();     // hide, shown again while unfocused
	void UpdateConfinement();         // confine on transitions only
	void ReassertCursor();            // the library restored visibility and dropped the capture itself
	void UpdateKeepAwake();
	void RequestFullscreen(bool on, unsigned outputHint);

	std::unique_ptr<Impl> m_impl;
};
