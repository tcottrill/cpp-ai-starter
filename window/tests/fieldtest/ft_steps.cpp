// ft_steps.cpp - the step table. See ft_steps.h.
#include "ft_steps.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>

#include "display_refresh.h"
#include "ft_log.h"
#include "linux/linux_private.h"
#include "window_keys.h"

namespace {

// --- helpers --------------------------------------------------------------------
void ActCursor(Ctx& c, bool visible)
{
	FtLog::Get().Line("action", "SetCursorVisible(%s)", visible ? "true" : "false");
	c.win->SetCursorVisible(visible);
}
void ActClip(Ctx& c, bool on)
{
	FtLog::Get().Line("action", "EnableCursorClip(%s)", on ? "true" : "false");
	c.win->EnableCursorClip(on);
}
void ActFullscreen(Ctx& c, bool on)
{
	FtLog::Get().Line("action", "SetFullscreen(%s)", on ? "true" : "false");
	c.win->SetFullscreen(on);
}
void StepNote(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void StepNote(const char* fmt, ...)
{
	char buf[512];
	va_list ap;
	va_start(ap, fmt);
	std::vsnprintf(buf, sizeof buf, fmt, ap);
	va_end(ap);
	FtLog::Get().LineStr("step", buf);
}
std::string Fmt(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
std::string Fmt(const char* fmt, ...)
{
	char buf[512];
	va_list ap;
	va_start(ap, fmt);
	std::vsnprintf(buf, sizeof buf, fmt, ap);
	va_end(ap);
	return buf;
}

void LogStateSnapshot(Ctx& c, const char* what)
{
	const WindowState& s = c.win->State();
	FtLog::Get().Line("step", "%s: client %dx%d (ClientWidth/Height %dx%d) dpi %.2f focused=%d fullscreen=%d minimized=%d cursorClipped=%d",
	                  what, s.clientWidth, s.clientHeight, c.win->ClientWidth(), c.win->ClientHeight(),
	                  static_cast<double>(s.dpiScale), s.focused, s.fullscreen, s.minimized, s.cursorClipped);
}

// A 32x32 premultiplied ARGB cursor: a bright green ring with a red centre dot.
void MakeRingCursor(uint32_t* px)
{
	for (int y = 0; y < 32; ++y)
		for (int x = 0; x < 32; ++x) {
			const double dx = x + 0.5 - 16.0, dy = y + 0.5 - 16.0;
			const double d = std::sqrt(dx * dx + dy * dy);
			const double aRing = std::min(1.0, std::max(0.0, 2.5 - std::fabs(d - 11.5)));
			const double aDot = std::min(1.0, std::max(0.0, 3.5 - d));
			const double a = aDot + aRing * (1.0 - aDot);
			const double r = 255.0 * aDot;                    // premultiplied: color * alpha
			const double g = 255.0 * aRing * (1.0 - aDot);
			px[y * 32 + x] = (static_cast<uint32_t>(a * 255.0 + 0.5) << 24) | (static_cast<uint32_t>(r + 0.5) << 16) |
			                 (static_cast<uint32_t>(g + 0.5) << 8);
		}
}

// --- step functions -------------------------------------------------------------
const char* SetupEnv(Ctx& c)
{
	FtLog& log = FtLog::Get();
	for (const std::string& l : c.envInfo) log.LineStr("env", l);
	int n = 0;
	for (const std::string& l : log.ModuleLines()) log.Line("env", "module line %d: %s", ++n, l.c_str());
	c.dyn = c.envInfo;
	c.dynSmall = true;
	return nullptr;
}

const char* SetupHiddenAtStart(Ctx& c)
{
	LogStateSnapshot(c, "cursorVisible=false was requested in WindowConfig; state now");
	if (c.totalPointerEvents > 0) {
		c.note = "mouse moved before answer";
		StepNote("mouse moved before answer (%d pointer events arrived before this step began)", c.totalPointerEvents);
	}
	return nullptr;
}
Verdict TickHiddenAtStart(Ctx& c)
{
	if (c.prog[0] == 0 && c.obs.pointerEvents > 0) {
		c.prog[0] = 1;
		c.note = "mouse moved before answer";
		StepNote("mouse moved before answer (the answer is less meaningful)");
	}
	if (!c.note.empty()) c.dyn = { "WARNING: pointer events arrived before your answer." };
	return Verdict::Pending;
}

const char* SetupShowCursor(Ctx& c) { ActCursor(c, true); return nullptr; }

const char* SetupRing(Ctx& c)
{
	uint32_t px[32 * 32];
	MakeRingCursor(px);
	ActCursor(c, true);
	FtLog::Get().Line("action", "SetCursorImage(32x32 premultiplied ARGB ring, hotspot 16,16)");
	c.win->SetCursorImage(px, 32, 32, 16, 16);
	return nullptr;
}
const char* SetupRingHide(Ctx& c) { ActCursor(c, false); return nullptr; }
const char* SetupRingShow(Ctx& c) { ActCursor(c, true); return nullptr; }
const char* SetupRingDefault(Ctx& c)
{
	FtLog::Get().Line("action", "SetCursorImage(nullptr) - restore the default pointer");
	c.win->SetCursorImage(nullptr, 0, 0, 0, 0);
	ActCursor(c, true);
	return nullptr;
}

const char* SetupCycles(Ctx& c) { c.lockUntil = c.Scale(2.1); return nullptr; }
Verdict TickCycles(Ctx& c)
{
	while (c.prog[0] < 20 && c.stepT >= c.prog[0] * c.Scale(0.1)) {
		ActCursor(c, (c.prog[0] % 2) == 1);   // hide, show, hide, ... the 20th call shows
		++c.prog[0];
	}
	c.dyn = { Fmt("Toggling the pointer: %d of 20 calls done.", c.prog[0]) };
	return Verdict::Pending;
}
void FinishCycles(Ctx& c) { if (c.prog[0] < 20) ActCursor(c, true); }

struct KeyExp { uint32_t key; const char* label; };
const KeyExp kKeys[5] = {
	{ WKEY_A, "A" }, { WKEY_F9, "F9" }, { WKEY_LEFT, "Left Arrow" }, { WKEY_RSHIFT, "Right Shift" },
	{ WKEY_NUMPAD5, "Numpad 5 (optional)" },
};

Verdict TickKeys(Ctx& c)
{
	FtLog& log = FtLog::Get();
	for (; c.keyIdx < c.obs.keys.size(); ++c.keyIdx) {
		const KeyEv& e = c.obs.keys[c.keyIdx];
		int idx = -1;
		for (int i = 0; i < 5; ++i) if (kKeys[i].key == e.key) idx = i;
		if (idx < 0 && e.key == WKEY_SHIFT) {   // a backend that does not tell the sides apart
			idx = 3;
			c.note = "Right Shift arrived as generic WKEY_SHIFT (0x10)";
		}
		if (idx < 0) {
			if (e.key != WKEY_Y && e.key != WKEY_N && e.key != WKEY_S && !e.repeat)
				log.Line("step", "unexpected key %s %s", KeyName(e.key).c_str(), e.down ? "down" : "up");
			continue;
		}
		if (e.down && !e.repeat) { if (c.prog[idx] == 0) c.prog[idx] = 1; }
		else if (!e.down) {
			if (c.prog[idx] == 1) c.prog[idx] = 2;
			else if (c.prog[idx] == 0) log.Line("step", "key-up for %s arrived without a key-down", kKeys[idx].label);
		}
	}
	c.dyn.clear();
	for (int i = 0; i < 5; ++i)
		c.dyn.push_back(Fmt("%s  %s", c.prog[i] == 2 ? "[x]" : (c.prog[i] == 1 ? "[v]" : "[ ]"), kKeys[i].label));
	if (c.prog[0] == 2 && c.prog[1] == 2 && c.prog[2] == 2 && c.prog[3] == 2 && c.prog[4] == 0)
		c.dyn.push_back("No numpad? Press S to finish without it.");
	return (c.prog[0] == 2 && c.prog[1] == 2 && c.prog[2] == 2 && c.prog[3] == 2 && c.prog[4] == 2) ? Verdict::Pass : Verdict::Pending;
}
bool SkipPassesKeys(Ctx& c) { return c.prog[0] == 2 && c.prog[1] == 2 && c.prog[2] == 2 && c.prog[3] == 2; }

Verdict TickKeyRepeat(Ctx& c)
{
	int downs = 0, repeats = 0, ups = 0;
	for (const KeyEv& e : c.obs.keys) {
		if (e.key != WKEY_SPACE) continue;
		if (e.down && !e.repeat) ++downs;
		else if (e.down) ++repeats;
		else ++ups;
	}
	c.dyn = { Fmt("SPACE: first-down %d  repeats %d  up %d", downs, repeats, ups) };
	if (ups > 0) {
		if (downs == 1 && repeats >= 3) { StepNote("key repeat: %d repeats between one down and one up", repeats); return Verdict::Pass; }
		// Released too early (or no repeats): start over.
		StepNote("SPACE released with downs=%d repeats=%d; counting again", downs, repeats);
		c.obs.keys.clear();
		c.keyIdx = 0;
		c.dyn.push_back("Not enough repeats yet: hold SPACE longer.");
	}
	return Verdict::Pending;
}

const std::u32string kTarget = U"Hello, World! 123";
Verdict TickText(Ctx& c)
{
	c.dyn = { "Target: " + PrintableText(kTarget), "Typed : " + PrintableText(c.obs.typed) + "_" };
	return c.obs.typed == kTarget ? Verdict::Pass : Verdict::Pending;
}
Verdict TickTextFree(Ctx& c)
{
	std::u32string t = c.obs.typed;
	if (t.size() > 36) t = t.substr(t.size() - 36);
	c.dyn = { "Typed: " + PrintableText(t) + "_" };
	return Verdict::Pending;
}

const char* SetupVisible(Ctx& c) { ActCursor(c, true); return nullptr; }

Verdict TickButtons(Ctx& c)
{
	bool d[5] = {}, u[5] = {};
	for (const BtnEv& e : c.obs.buttons) (e.down ? d : u)[static_cast<int>(e.button)] = true;
	static const char* const names[5] = { "Left", "Right", "Middle", "X1 (side)", "X2 (side)" };
	c.dyn.clear();
	for (int i = 0; i < 3; ++i)
		c.dyn.push_back(Fmt("%-7s press %s  release %s", names[i], d[i] ? "[x]" : "[ ]", u[i] ? "[x]" : "[ ]"));
	return (d[0] && u[0] && d[1] && u[1] && d[2] && u[2]) ? Verdict::Pass : Verdict::Pending;
}
Verdict TickSideButtons(Ctx& c)
{
	bool d[5] = {}, u[5] = {};
	for (const BtnEv& e : c.obs.buttons) (e.down ? d : u)[static_cast<int>(e.button)] = true;
	static const char* const names[5] = { "Left", "Right", "Middle", "X1 (back)", "X2 (forward)" };
	c.dyn.clear();
	for (int i = 3; i < 5; ++i)
		c.dyn.push_back(Fmt("%-12s press %s  release %s", names[i], d[i] ? "[x]" : "[ ]", u[i] ? "[x]" : "[ ]"));
	return (d[3] && u[3] && d[4] && u[4]) ? Verdict::Pass : Verdict::Pending;
}

Verdict TickWheel(Ctx& c)
{
	const Obs& o = c.obs;
	c.dyn = { Fmt("Away (positive): %.2f of 3 notches", o.wheelPos), Fmt("Toward (negative): %.2f of 3 notches", o.wheelNeg),
	          Fmt("%d wheel events, dx total %.2f", o.wheelEvents, o.wheelDx) };
	if (o.wheelPos >= 2.999 && o.wheelNeg >= 2.999) {
		StepNote("wheel: positive total %.3f, negative total %.3f, first movement sign %+d (away from the user should be positive)",
		         o.wheelPos, o.wheelNeg, o.wheelFirstSign);
		// The order cannot tell the sign: people roll either way first. The
		// live lines above name each direction, which is what the user checks.
		c.note = Fmt("first movement sign %+d (positive = away from the user)", o.wheelFirstSign);
		return Verdict::Pass;
	}
	return Verdict::Pending;
}

Verdict TickPointerMove(Ctx& c)
{
	const Obs& o = c.obs;
	c.dyn = { Fmt("Corners: top-left %s  top-right %s", o.corner[0] ? "[x]" : "[ ]", o.corner[1] ? "[x]" : "[ ]"),
	          Fmt("         bottom-left %s  bottom-right %s", o.corner[2] ? "[x]" : "[ ]", o.corner[3] ? "[x]" : "[ ]"),
	          Fmt("x %d..%d  y %d..%d  (client %dx%d)", o.minX, o.maxX, o.minY, o.maxY, c.win->ClientWidth(), c.win->ClientHeight()) };
	if (o.corner[0] && o.corner[1] && o.corner[2] && o.corner[3]) {
		StepNote("pointer extents x %d..%d y %d..%d against client %dx%d (dpi %.2f): physical-pixel coordinates reach the corners",
		         o.minX, o.maxX, o.minY, o.maxY, c.win->ClientWidth(), c.win->ClientHeight(), static_cast<double>(c.win->DpiScale()));
		return Verdict::Pass;
	}
	return Verdict::Pending;
}

Verdict TickRelative(Ctx& c)
{
	const Obs& o = c.obs;
	const double now = c.stepStart + c.stepT;
	const double span = o.relFirstT >= 0 ? now - o.relFirstT : 0;
	c.dyn = { Fmt("Relative events %d  (left %d, right %d)", o.relCount, o.relNeg, o.relPos),
	          Fmt("Sum dx %.1f dy %.1f  after %.1f s", o.relSumX, o.relSumY, span) };
	if (o.relCount == 0 && c.stepT >= 10.0) {
		c.note = "no OnPointerRelative event in 10 s";
		StepNote("FAIL: no OnPointerRelative event arrived in 10 s");
		return Verdict::Fail;
	}
	if (o.relPos >= 5 && o.relNeg >= 5 && span >= 3.0) {
		StepNote("relative motion: %d events in %.2f s (%.1f/s), sum dx %.2f dy %.2f, %d right, %d left", o.relCount, span,
		         span > 0 ? o.relCount / span : 0.0, o.relSumX, o.relSumY, o.relPos, o.relNeg);
		return Verdict::Pass;
	}
	return Verdict::Pending;
}

const char* SetupConfine(Ctx& c) { ActCursor(c, true); ActClip(c, true); return nullptr; }
const char* SetupConfineRefocus(Ctx& c) { ActClip(c, true); LogStateSnapshot(c, "refocus test start"); return nullptr; }
const char* SetupConfineOff(Ctx& c) { ActClip(c, false); return nullptr; }

const char* SetupHiddenUnfocused(Ctx& c) { ActCursor(c, false); return nullptr; }
void FinishHiddenUnfocused(Ctx& c) { ActCursor(c, true); }

const char* SetupFsOn(Ctx& c) { ActFullscreen(c, true); c.lockUntil = c.Scale(2.5); return nullptr; }
const char* SetupFsOff(Ctx& c) { ActFullscreen(c, false); c.lockUntil = c.Scale(2.5); return nullptr; }
Verdict TickFsWait(Ctx& c)
{
	if (c.stepT < c.lockUntil) { c.dyn = { "Waiting for the window to settle..." }; return Verdict::Pending; }
	if (c.phase == 0) { c.phase = 1; LogStateSnapshot(c, "after the 2.5 s wait"); }
	c.dyn = { Fmt("Window is %dx%d, fullscreen=%s. Answer now.", c.win->ClientWidth(), c.win->ClientHeight(),
	              c.win->State().fullscreen ? "yes" : "no") };
	return Verdict::Pending;
}

const char* SetupAltEnter(Ctx& c)
{
	if (c.win->State().fullscreen) ActFullscreen(c, false);
	return nullptr;
}
Verdict TickAltEnter(Ctx& c)
{
	int returns = 0;
	for (const KeyEv& e : c.obs.keys) if (e.key == WKEY_RETURN && e.down) ++returns;
	const bool fs = c.win->State().fullscreen;
	if (c.phase == 0 && fs) { c.phase = 1; StepNote("Alt+Enter: fullscreen went on"); LogStateSnapshot(c, "after the first Alt+Enter"); }
	else if (c.phase == 1 && !fs) { c.phase = 2; StepNote("Alt+Enter: fullscreen went off"); }
	c.dyn = { Fmt("Fullscreen on: %s   Fullscreen off again: %s", c.phase >= 1 ? "[x]" : "[ ]", c.phase >= 2 ? "[x]" : "[ ]"),
	          Fmt("Return key-downs that reached the program: %d", returns) };
	if (c.phase >= 2) {
		StepNote("Alt+Enter: %d OnKeyDown(WKEY_RETURN) reached the program", returns);
		c.note = Fmt("returnKeyDownsLeaked=%d", returns);
		return Verdict::Pass;
	}
	return Verdict::Pending;
}
void FinishAltEnter(Ctx& c) { if (c.win->State().fullscreen) ActFullscreen(c, false); }

const char* SetupResize(Ctx& c)
{
	if (c.gamescope) return "gamescope: the window is not resizable under it";
	if (c.win->State().fullscreen) ActFullscreen(c, false);
	c.startW = c.win->ClientWidth();
	c.startH = c.win->ClientHeight();
	StepNote("resize baseline %dx%d", c.startW, c.startH);
	return nullptr;
}
Verdict TickResize(Ctx& c)
{
	const auto& r = c.obs.resizes;
	// Settle first. A size change still in flight from the step before (leaving
	// fullscreen arrives as a later configure on Wayland) is not the user dragging:
	// in the first field run this step "passed" 0.02 s after it began on exactly
	// that. For two seconds the baseline follows the window and nothing counts.
	if (c.phase == 0) {
		c.startW = c.win->ClientWidth();
		c.startH = c.win->ClientHeight();
		c.prog[0] = static_cast<int>(r.size());
		c.dyn = { "Wait a moment: letting the window size settle..." };
		if (c.stepT < c.Scale(2.0))
			return Verdict::Pending;
		c.phase = 1;
		StepNote("resize baseline after settling %dx%d (%d earlier OnResize calls ignored)", c.startW, c.startH, c.prog[0]);
	}
	c.dyn = { Fmt("Window is %dx%d (started at %dx%d). OnResize calls: %d, OnDpiChanged calls: %d", c.win->ClientWidth(),
	              c.win->ClientHeight(), c.startW, c.startH, static_cast<int>(r.size()) - c.prog[0], c.obs.dpiChanges) };
	for (size_t i = static_cast<size_t>(c.prog[0]); i < r.size(); ++i) {
		const auto& s = r[i];
		if (s.first != c.startW || s.second != c.startH) {
			StepNote("OnResize delivered a different size: %dx%d (from %dx%d)", s.first, s.second, c.startW, c.startH);
			return Verdict::Pass;
		}
	}
	return Verdict::Pending;
}

const char* SetupPlacement(Ctx& c)
{
	if (c.gamescope) return "gamescope: windows are placed by the compositor";
	if (c.win->State().fullscreen) ActFullscreen(c, false);
	LogStateSnapshot(c, "placement check");
	return nullptr;
}
const char* SetupSecondMonitor(Ctx& c) { LogStateSnapshot(c, "second-monitor start"); return nullptr; }

const char* SetupClose(Ctx& c)
{
	// Game Mode gives the user no way to ask a window to close (no title bar, no
	// Alt+F4): in the first Game Mode run this step could only be failed by hand.
	// The desktop runs cover the close handshake.
	if (c.gamescope) return "gamescope: Game Mode has no title-bar X or Alt+F4 to close a window with";
	c.refuseNextClose = true;
	FtLog::Get().Line("action", "the next OnCloseRequested will return false (refuse); the one after returns true");
	return nullptr;
}
void FinishClose(Ctx& c) { c.refuseNextClose = false; }
Verdict TickClose(Ctx& c)
{
	if (c.obs.closeRefusals >= 1) {
		if (c.phase == 0) { c.phase = 1; c.phaseT = c.stepT; StepNote("close request refused; checking that the window keeps pumping"); }
		c.dyn = { "The first close was refused and this window is still alive. Do not close it again yet." };
		if (c.stepT - c.phaseT >= c.Scale(1.5)) return Verdict::Pass;
	}
	return Verdict::Pending;
}

const char* SetupCrash(Ctx& c)
{
	if (c.autoMode) return "--auto never crashes on purpose";
	return nullptr;
}
Verdict TickCrash(Ctx& c)
{
	for (const KeyEv& e : c.obs.keys)
		if (e.key == WKEY_K && e.down && !e.repeat) { c.crashRequested = true; break; }
	return Verdict::Pending;
}

} // namespace

// ---------------------------------------------------------------------------------------------------
const std::vector<Step>& AllSteps()
{
	// id, title, lines, mode, timeout, mouseAnswers, letters, setup, tick, finish, skipPasses, hidden
	static const std::vector<Step> steps = {
		{ "auto-environment", "Environment", { "Collecting what this run is made of. The next step starts by itself in 2 seconds.", "DO NOT TOUCH THE MOUSE: the next question depends on it." },
		  Mode::Info, 2.0, false, 0, SetupEnv, nullptr, nullptr, nullptr, false },

		{ "hidden-at-start", "Cursor hidden from the first frame",
		  { "DO NOT TOUCH THE MOUSE.", "Look at the whole screen. Is a mouse pointer visible anywhere?",
		    "Keyboard only: press Y if there is NO pointer, N if you can see one." },
		  Mode::Ask, 30.0, false, kAnsAll, SetupHiddenAtStart, TickHiddenAtStart, nullptr, nullptr, false },

		{ "hidden-after-move", "Cursor stays hidden after moving",
		  { "Now move the mouse over this window. The pointer should stay invisible while it is over the window.",
		    "Y = it stayed invisible." },
		  Mode::Ask, 0, true, kAnsAll, nullptr, nullptr, nullptr, nullptr, false },

		{ "show-cursor", "Show the cursor", { "The program just called SetCursorVisible(true). A pointer should now be visible over the window." },
		  Mode::Ask, 0, true, kAnsAll, SetupShowCursor, nullptr, nullptr, nullptr, false },

		{ "cursor-image", "Custom cursor image",
		  { "The program set a custom pointer image. Move the mouse over this window: the pointer should be a green ring with a red dot in the middle." },
		  Mode::Ask, 0, true, kAnsAll, SetupRing, nullptr, nullptr, nullptr, false },

		{ "cursor-image-hidden", "Custom cursor, hidden",
		  { "The program just hid the pointer with the ring image still set. Is the ring gone (no pointer at all)?" },
		  Mode::Ask, 0, true, kAnsAll, SetupRingHide, nullptr, nullptr, nullptr, false },

		{ "cursor-image-shown", "Custom cursor, shown again",
		  { "The program just showed the pointer again. Is the green ring back (not the normal arrow)?" },
		  Mode::Ask, 0, true, kAnsAll, SetupRingShow, nullptr, nullptr, nullptr, false },

		{ "cursor-image-default", "Default cursor restored",
		  { "The program removed the custom image (SetCursorImage with nullptr). Is the normal arrow back?" },
		  Mode::Ask, 0, true, kAnsAll, SetupRingDefault, nullptr, nullptr, nullptr, false },

		{ "hide-show-cycles", "Hide and show 20 times",
		  { "The program is hiding and showing the pointer 20 times over two seconds. Wait until it says to answer; the pointer must end up visible (move the mouse over the window).",
		    "Is the pointer visible now?" },
		  Mode::Ask, 0, true, kAnsAll, SetupCycles, TickCycles, FinishCycles, nullptr, false },

		{ "keys", "Keyboard keys",
		  { "Press and release these keys one at a time, in any order:", "A, F9, Left Arrow, Right Shift, Numpad 5." },
		  Mode::Auto, 0, false, kAnsN | kAnsS, nullptr, TickKeys, nullptr, SkipPassesKeys, false },

		{ "key-repeat", "Key repeat",
		  { "Hold the SPACE key for two seconds, then release it." },
		  Mode::Auto, 0, false, kAnsN | kAnsS, nullptr, TickKeyRepeat, nullptr, nullptr, false },

		{ "text", "Typed text",
		  { "Type exactly: Hello, World! 123", "Backspace deletes the last character. Y, N and S are typed text here; use F2 to fail or F3 to skip." },
		  Mode::Auto, 0, false, 0, nullptr, TickText, nullptr, nullptr, false },

		{ "text-free", "Typed text, your own",
		  { "Type a few characters of your own, including an accented one if your layout has dead keys or compose, and a shifted one.",
		    "Does the text shown below match what you typed? Click left = yes, right = no, middle = skip, or F1 / F2 / F3." },
		  Mode::Ask, 0, true, 0, nullptr, TickTextFree, nullptr, nullptr, false },

		{ "mouse-buttons", "Mouse buttons",
		  { "Press and release each of the left, right and middle mouse buttons." },
		  Mode::Auto, 0, false, kAnsN | kAnsS, SetupVisible, TickButtons, nullptr, nullptr, false },

		{ "mouse-side-buttons", "Mouse side buttons",
		  { "If your mouse has side buttons (back and forward), press and release each of them. No side buttons: press S." },
		  Mode::Auto, 45.0, false, kAnsN | kAnsS, nullptr, TickSideButtons, nullptr, nullptr, false },

		{ "wheel", "Mouse wheel",
		  { "Roll the wheel away from you 3 notches, then toward you 3 notches." },
		  Mode::Auto, 0, false, kAnsN | kAnsS, nullptr, TickWheel, nullptr, nullptr, false },

		{ "pointer-move", "Pointer position",
		  { "Move the pointer to each of the four corners of the window." },
		  Mode::Auto, 0, false, kAnsN | kAnsS, nullptr, TickPointerMove, nullptr, nullptr, false },

		{ "relative-motion", "Relative motion",
		  { "Move the mouse steadily left and right for three seconds." },
		  Mode::Auto, 0, false, kAnsN | kAnsS, nullptr, TickRelative, nullptr, nullptr, false },

		{ "confine", "Pointer confinement",
		  { "The program turned pointer confinement on. Try to move the pointer out of the window on every side.",
		    "Keyboard answer: Y = it is stuck inside, N = it got out." },
		  Mode::Ask, 0, false, kAnsAll, SetupConfine, nullptr, nullptr, nullptr, false },

		{ "confine-refocus", "Confinement after switching away",
		  { "Alt-Tab (or use the Steam or desktop key) to another window. Look whether a normal pointer is visible and free there.",
		    "Come back and click once inside this window. Is the pointer confined again? Keyboard answer: Y / N." },
		  Mode::Ask, 120.0, false, kAnsAll, SetupConfineRefocus, nullptr, nullptr, nullptr, false },

		{ "confine-off", "Confinement off",
		  { "The program turned confinement off. Can the pointer leave the window again?" },
		  Mode::Ask, 0, true, kAnsAll, SetupConfineOff, nullptr, nullptr, nullptr, false },

		{ "hidden-unfocused", "Hidden pointer while unfocused",
		  { "The pointer is hidden over this window. Now switch to another window: a pointer must be visible there. Switch back.",
		    "Press Y if the desktop always had a pointer while this window was not focused." },
		  Mode::Ask, 120.0, false, kAnsAll, SetupHiddenUnfocused, nullptr, FinishHiddenUnfocused, nullptr, false },

		{ "fullscreen-on", "Fullscreen on",
		  { "The program switched to fullscreen. Is the picture sharp (not blurry or stretched) and covering the whole screen?" },
		  Mode::Ask, 0, true, kAnsAll, SetupFsOn, TickFsWait, nullptr, nullptr, false },

		{ "fullscreen-off", "Fullscreen off",
		  { "The program switched back to a window. Is it back to a window of the earlier size?" },
		  Mode::Ask, 0, true, kAnsAll, SetupFsOff, TickFsWait, nullptr, nullptr, false },

		{ "alt-enter", "Alt+Enter",
		  { "Press Alt+Enter twice: fullscreen should go on, then off." },
		  Mode::Auto, 0, false, kAnsN | kAnsS, SetupAltEnter, TickAltEnter, FinishAltEnter, nullptr, false },

		{ "resize", "Resize the window",
		  { "Drag a window edge to resize the window." },
		  Mode::Auto, 0, false, kAnsN | kAnsS, SetupResize, TickResize, nullptr, nullptr, false },

		{ "placement", "Window placement",
		  { "The window is out of fullscreen. Is the whole window, including its title bar, inside the screen and not under a panel or taskbar?" },
		  Mode::Ask, 0, true, kAnsAll, SetupPlacement, nullptr, nullptr, nullptr, false },

		{ "second-monitor", "Second monitor",
		  { "If you have a second monitor: drag the window to it. Do the size and the text scale stay right? No second monitor: skip." },
		  Mode::Ask, 120.0, true, kAnsAll, SetupSecondMonitor, nullptr, nullptr, nullptr, false },

		{ "close-refused", "Close button refused once",
		  { "Close this window with the title-bar X or Alt+F4. The first attempt must be refused: the window stays open.",
		    "Do NOT close it a second time yet; the program moves on by itself." },
		  Mode::Auto, 0, false, kAnsN | kAnsS, SetupClose, TickClose, FinishClose, nullptr, false },

		{ "crash-restore", "Crash on purpose (last test)",
		  { "Final test: press K to hide the cursor and crash on purpose. The program exits; check that your desktop pointer still works, then run the program once more with --after-crash to record the answer.",
		    "Press S to skip." },
		  Mode::Ask, 120.0, false, kAnsS, SetupCrash, TickCrash, nullptr, nullptr, false },

		{ "after-crash", "After the crash",
		  { "After the crash, did your desktop still have a working, visible pointer?" },
		  Mode::Ask, 120.0, true, kAnsAll, nullptr, nullptr, nullptr, nullptr, true },
	};
	return steps;
}

const char* ResultName(Result r)
{
	switch (r) {
	case Result::Pending: return "PENDING";
	case Result::Pass: return "PASS";
	case Result::Fail: return "FAIL";
	case Result::Skip: return "SKIP";
	case Result::NoAnswer: return "NO_ANSWER";
	case Result::AutoSkip: return "AUTO_SKIP";
	case Result::Crashed: return "CRASHED_ON_PURPOSE";
	case Result::NotRun: return "NOT_RUN";
	}
	return "?";
}

char ResultLetter(Result r)
{
	switch (r) {
	case Result::Pass: return 'P';
	case Result::Fail: return 'F';
	case Result::Skip: return 'S';
	case Result::NoAnswer: return 'n';
	case Result::AutoSkip: return 'a';
	case Result::Crashed: return 'C';
	default: return '.';
	}
}

std::string KeyName(uint32_t k)
{
	const char* name = nullptr;
	switch (k) {
	case WKEY_BACK: name = "Backspace"; break; case WKEY_TAB: name = "Tab"; break; case WKEY_RETURN: name = "Return"; break;
	case WKEY_SHIFT: name = "Shift"; break; case WKEY_CONTROL: name = "Control"; break; case WKEY_MENU: name = "Alt"; break;
	case WKEY_PAUSE: name = "Pause"; break; case WKEY_CAPITAL: name = "CapsLock"; break; case WKEY_ESCAPE: name = "Escape"; break;
	case WKEY_SPACE: name = "Space"; break; case WKEY_PRIOR: name = "PageUp"; break; case WKEY_NEXT: name = "PageDown"; break;
	case WKEY_END: name = "End"; break; case WKEY_HOME: name = "Home"; break; case WKEY_LEFT: name = "Left"; break;
	case WKEY_UP: name = "Up"; break; case WKEY_RIGHT: name = "Right"; break; case WKEY_DOWN: name = "Down"; break;
	case WKEY_SNAPSHOT: name = "PrintScreen"; break; case WKEY_INSERT: name = "Insert"; break; case WKEY_DELETE: name = "Delete"; break;
	case WKEY_LWIN: name = "LeftWin"; break; case WKEY_RWIN: name = "RightWin"; break; case WKEY_APPS: name = "Menu"; break;
	case WKEY_MULTIPLY: name = "Numpad*"; break; case WKEY_ADD: name = "Numpad+"; break; case WKEY_SEPARATOR: name = "NumpadSep"; break;
	case WKEY_SUBTRACT: name = "Numpad-"; break; case WKEY_DECIMAL: name = "Numpad."; break; case WKEY_DIVIDE: name = "Numpad/"; break;
	case WKEY_NUMLOCK: name = "NumLock"; break; case WKEY_SCROLL: name = "ScrollLock"; break;
	case WKEY_LSHIFT: name = "LeftShift"; break; case WKEY_RSHIFT: name = "RightShift"; break;
	case WKEY_LCONTROL: name = "LeftControl"; break; case WKEY_RCONTROL: name = "RightControl"; break;
	case WKEY_LMENU: name = "LeftAlt"; break; case WKEY_RMENU: name = "RightAlt"; break;
	case WKEY_OEM_1: name = "OEM_1(;:)"; break; case WKEY_OEM_PLUS: name = "OEM_PLUS"; break; case WKEY_OEM_COMMA: name = "OEM_COMMA"; break;
	case WKEY_OEM_MINUS: name = "OEM_MINUS"; break; case WKEY_OEM_PERIOD: name = "OEM_PERIOD"; break; case WKEY_OEM_2: name = "OEM_2(/?)"; break;
	case WKEY_OEM_3: name = "OEM_3(`~)"; break; case WKEY_OEM_4: name = "OEM_4([{)"; break; case WKEY_OEM_5: name = "OEM_5(\\|)"; break;
	case WKEY_OEM_6: name = "OEM_6(]})"; break; case WKEY_OEM_7: name = "OEM_7('\")"; break;
	default: break;
	}
	char buf[48];
	if (name) std::snprintf(buf, sizeof buf, "%s (0x%02X)", name, k);
	else if (k >= WKEY_0 && k <= WKEY_9) std::snprintf(buf, sizeof buf, "%c (0x%02X)", static_cast<char>(k), k);
	else if (k >= WKEY_A && k <= WKEY_Z) std::snprintf(buf, sizeof buf, "%c (0x%02X)", static_cast<char>(k), k);
	else if (k >= WKEY_NUMPAD0 && k <= WKEY_NUMPAD9) std::snprintf(buf, sizeof buf, "Numpad%u (0x%02X)", k - WKEY_NUMPAD0, k);
	else if (k >= WKEY_F1 && k <= WKEY_F24) std::snprintf(buf, sizeof buf, "F%u (0x%02X)", k - WKEY_F1 + 1, k);
	else std::snprintf(buf, sizeof buf, "unknown (0x%02X)", k);
	return buf;
}

std::string Utf8(char32_t c)
{
	std::string s;
	if (c < 0x80) s += static_cast<char>(c);
	else if (c < 0x800) { s += static_cast<char>(0xC0 | (c >> 6)); s += static_cast<char>(0x80 | (c & 0x3F)); }
	else if (c < 0x10000) { s += static_cast<char>(0xE0 | (c >> 12)); s += static_cast<char>(0x80 | ((c >> 6) & 0x3F)); s += static_cast<char>(0x80 | (c & 0x3F)); }
	else { s += static_cast<char>(0xF0 | (c >> 18)); s += static_cast<char>(0x80 | ((c >> 12) & 0x3F)); s += static_cast<char>(0x80 | ((c >> 6) & 0x3F)); s += static_cast<char>(0x80 | (c & 0x3F)); }
	return s;
}

std::string PrintableText(const std::u32string& s)
{
	std::string out;
	for (const char32_t c : s) {
		if (c >= 32 && c < 127) out += static_cast<char>(c);
		else { char b[16]; std::snprintf(b, sizeof b, "<U+%04X>", static_cast<unsigned>(c)); out += b; }
	}
	return out;
}
