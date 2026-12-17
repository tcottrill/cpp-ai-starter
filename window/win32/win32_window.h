#pragma once
// ===========================================================================
// win32_window.h - Win32 implementation of ISystemWindow / IPresentSurface.
//
// PRIVATE to the Win32 backend. Programs reach the window through
// GetSystemWindow() (sys_window.h) and, for Win32-only glue, win32_private.h.
// ===========================================================================
#include "win32_private.h"

class Win32PresentSurface : public IPresentSurface {
public:
	void SwapBuffers() override;
	void GetDrawableSize(int* w, int* h) const override;
	const char* const* RequiredVkInstanceExtensions(uint32_t* count) const override;
	bool CreateVkSurface(void* instance, void* outSurface) override;
	bool QueryDisplayHdr(DisplayHdrInfo* out) const override;
};

class Win32Window : public ISystemWindow {
public:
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
	IPresentSurface* Presentation() override;

private:
	Win32PresentSurface m_presentSurface;
};
