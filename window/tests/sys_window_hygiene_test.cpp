// The neutral window headers must not pull in any platform header. This file
// includes them (window_keys.h first, with nothing before it) and fails to
// compile if one of them did. sys_window.h must also be self-sufficient: it is
// the first include of the program's own code, so it may not rely on one.
#include "window_keys.h"
#include "sys_window.h"
#include "window_layout.h"
#include "window_args.h"

#if defined(_WINDOWS_) || defined(_INC_WINDOWS) || defined(_X11_XLIB_H_)
#error "a neutral window header pulled in a platform header"
#endif

// The contract additions exist and have the agreed shape.
namespace {
struct Probe : IWindowEvents {
	void OnKeyUp(uint32_t) override {}
	void OnPointerMove(int, int) override {}
	void OnPointerRelative(double, double) override {}
	void OnPointerButton(PointerButton, bool, int, int) override {}
	void OnPointerWheel(double, double) override {}
	void OnPointerHover(bool) override {}
};
static_assert(static_cast<int>(PointerButton::Left) == 0 && static_cast<int>(PointerButton::X2) == 4, "PointerButton order");
}

int main()
{
	WindowConfig c;
	WindowState s;
	Probe p;
	p.OnKeyUp(WKEY_A);
	IWindowEvents base;                  // the defaults of the base class must be callable
	base.OnKeyUp(WKEY_A);
	base.OnPointerMove(1, 2);
	base.OnPointerRelative(1.0, 2.0);
	base.OnPointerButton(PointerButton::Left, true, 1, 2);
	base.OnPointerWheel(0.0, 1.0);
	base.OnPointerHover(true);
	(void)s;
	return c.cursorVisible ? 0 : 1;
}
