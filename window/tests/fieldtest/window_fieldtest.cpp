// window_fieldtest.cpp - guided field test for the Linux half of the shared
// window module. Walks a person through the things the automated tests (which
// ran under WSLg) could not check, and writes a log from which someone who was
// not there can tell exactly what happened. See README.md.
//
// Uses only the module's public API (sys_window.h, window_keys.h,
// linux/linux_private.h, display_refresh.h, window_args.h) plus libc/libstdc++.
#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

#include "display_refresh.h"
#include "ft_gl_text.h"
#include "ft_log.h"
#include "ft_steps.h"
#include "ft_vulkan.h"
#include "linux/linux_private.h"
#include "sys_window.h"
#include "window_args.h"
#include "window_keys.h"

namespace {

std::string Fmt(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
std::string Fmt(const char* fmt, ...)
{
	char buf[1024];
	va_list ap;
	va_start(ap, fmt);
	std::vsnprintf(buf, sizeof buf, fmt, ap);
	va_end(ap);
	return buf;
}

std::string EnvStr(const char* name)
{
	const char* v = std::getenv(name);
	return v ? v : "";
}

std::string Lower(std::string s)
{
	for (char& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
	return s;
}

bool IsGamescope()
{
	return !EnvStr("GAMESCOPE_WAYLAND_DISPLAY").empty() || Lower(EnvStr("XDG_CURRENT_DESKTOP")).find("gamescope") != std::string::npos;
}

std::string ModeName()
{
	if (IsGamescope()) return "gamescope";
	std::string d = Lower(EnvStr("XDG_CURRENT_DESKTOP"));
	if (d.empty()) return "unknown";
	for (char& c : d) if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))) c = '-';
	return d;
}

const char* BackendName()
{
	switch (LinuxWindow_ActiveBackend()) {
	case LinuxBackend::X11: return "x11";
	case LinuxBackend::Wayland: return "wayland";
	default: return "auto";
	}
}

double g_primingDoneT = -1;   // set when the X11 backend logs "priming done"

void ModuleLog(int level, const char* message)
{
	static const char* const tags[] = { "module info", "module warn", "module error" };
	if (std::strstr(message, "priming done")) g_primingDoneT = FtLog::Get().Now();
	FtLog::Get().RememberModuleLine(message);
	FtLog::Get().LineStr(tags[level >= 0 && level <= 2 ? level : 0], message);
}

void CrashHandler(int)
{
	Linux_EmergencyRestore();
	FtLog::CrashLine("crash handler ran, EmergencyRestore called");
	_exit(3);
}

std::vector<std::string> Wrap(const std::string& text, int cols)
{
	std::vector<std::string> out;
	if (cols < 8) cols = 8;
	std::string line, word;
	auto flushWord = [&]() {
		if (word.empty()) return;
		while (static_cast<int>(word.size()) > cols) {   // a word longer than the line
			if (!line.empty()) { out.push_back(line); line.clear(); }
			out.push_back(word.substr(0, static_cast<size_t>(cols)));
			word.erase(0, static_cast<size_t>(cols));
		}
		if (!line.empty() && static_cast<int>(line.size() + 1 + word.size()) > cols) { out.push_back(line); line.clear(); }
		line += (line.empty() ? "" : " ") + word;
		word.clear();
	};
	for (const char ch : text) {
		if (ch == ' ') flushWord(); else word += ch;
	}
	flushWord();
	if (!line.empty() || out.empty()) out.push_back(line);
	return out;
}

constexpr uint32_t kWhite = 0xFFFFFFFF, kGrey = 0xA0A8B8FF, kYellow = 0xFFE060FF, kGreen = 0x70FF90FF,
                   kRed = 0xFF7070FF, kCyan = 0x70E4FFFF, kOrange = 0xFFA040FF, kBg = 0x0E1118FF;

struct Options {
	bool autoMode = false, afterCrash = false, help = false, timeoutSet = false;
	double timeout = 90.0;
	std::string logDir, shotPath;
	std::vector<std::string> steps;
};

// "dir/shot.bmp" + 5, "keys"  ->  "dir/shot-05-keys.bmp"
std::string ShotName(const std::string& path, int n, const std::string& id)
{
	const size_t slash = path.find_last_of('/');
	size_t dot = path.find_last_of('.');
	if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) dot = path.size();
	char mid[96];
	std::snprintf(mid, sizeof mid, "-%02d-%s", n, id.c_str());
	return path.substr(0, dot) + mid + path.substr(dot);
}

// Uncompressed 24-bit BMP from bottom-up RGB rows.
bool WriteBmp(const std::string& file, int w, int h, const std::vector<uint8_t>& rgb)
{
	FILE* f = std::fopen(file.c_str(), "wb");
	if (!f) return false;
	const int rowBytes = (w * 3 + 3) & ~3;
	const uint32_t imageSize = static_cast<uint32_t>(rowBytes) * static_cast<uint32_t>(h);
	uint8_t hdr[54] = {};
	auto put32 = [&](int off, uint32_t v) { for (int i = 0; i < 4; ++i) hdr[off + i] = static_cast<uint8_t>(v >> (8 * i)); };
	hdr[0] = 'B'; hdr[1] = 'M';
	put32(2, 54 + imageSize); put32(10, 54); put32(14, 40); put32(18, static_cast<uint32_t>(w)); put32(22, static_cast<uint32_t>(h));
	hdr[26] = 1; hdr[28] = 24; put32(34, imageSize);
	std::fwrite(hdr, 1, sizeof hdr, f);
	std::vector<uint8_t> row(static_cast<size_t>(rowBytes), 0);
	for (int y = 0; y < h; ++y) {
		const uint8_t* src = &rgb[static_cast<size_t>(y) * static_cast<size_t>(w) * 3];
		for (int x = 0; x < w; ++x) { row[static_cast<size_t>(x) * 3] = src[x * 3 + 2]; row[static_cast<size_t>(x) * 3 + 1] = src[x * 3 + 1]; row[static_cast<size_t>(x) * 3 + 2] = src[x * 3]; }
		std::fwrite(row.data(), 1, row.size(), f);
	}
	return std::fclose(f) == 0;
}

void PrintHelp()
{
	std::printf(
		"Window Field Test - guided test of the Linux window module\n\n"
		"usage: window_fieldtest [options]\n"
		"  -x11 | -wayland        force the display backend (default: the module chooses)\n"
		"  -fullscreen -windowed -width N -height N -monitor N -monitorid ID -nocenter -clip -noclip\n"
		"                         generic window flags (window_args.h)\n"
		"  --auto                 smoke run: every question is skipped after 0.3 s, exits 0 by itself\n"
		"  --steps=a,b,c          run only these step ids (in table order)\n"
		"  --timeout=N            seconds each step waits before it is recorded as NO_ANSWER (default 90)\n"
		"  --log-dir=PATH         where the log goes (default $HOME/WindowFieldTest)\n"
		"  --screenshot=PATH      save the screen as 24-bit BMP files, one per step (0.4 s after it begins) and one of the\n"
		"                         end screen: PATH with -NN-<step id> inserted before the extension\n"
		"  --after-crash          one question after the crash step: did the desktop pointer survive?\n"
		"  --help                 this text\n\n"
		"step ids:");
	for (const Step& s : AllSteps()) std::printf(" %s", s.id);
	std::printf("\n\nAnswers: Y or left mouse button = pass, N or right = fail, S or middle = skip.\n");
}

class App : public IWindowEvents {
public:
	int Run(int argc, char** argv);

	// IWindowEvents
	void OnResize(int w, int h) override;
	void OnDpiChanged(float scale) override;
	void OnFocusChanged(bool focused) override;
	bool OnCloseRequested() override;
	void OnTextInput(uint32_t unit) override;
	bool OnKeyDown(uint32_t key, bool repeat) override;
	void OnKeyUp(uint32_t key) override;
	void OnPointerMove(int x, int y) override;
	void OnPointerRelative(double dx, double dy) override;
	void OnPointerButton(PointerButton b, bool pressed, int x, int y) override;
	void OnPointerWheel(double dx, double dy) override;
	void OnPointerHover(bool inside) override;
	void OnModalFrame() override { ++m_modalFrames; }

private:
	bool ParseArgs(int argc, char** argv);
	void WriteHeader(int argc, char** argv);
	void BuildEnvInfo();
	const Step* Cur() const { return m_cur >= 0 && m_cur < static_cast<int>(m_sel.size()) && !m_ended ? m_sel[static_cast<size_t>(m_cur)] : nullptr; }

	// logging and bookkeeping
	void Ev(const std::string& text);
	void FlushSummaries();
	void PollState();
	// Pointer events while the module primes the cursor at start-up (it warps and nudges the
	// pointer itself) are not the user's; they do not count as "mouse moved before answer".
	bool InGrace() const;
	void CountPtr();

	// the runner
	double TimeoutFor(const Step& s) const;
	bool BeginStep();
	void StartNext();
	void EndStep(Result r, const std::string& how);
	void Update(double now);
	void Finish();
	void WriteSummary(const char* why);
	void QueueAnswer(Result r, const std::string& how);
	void DoCrash();

	// drawing
	void Draw(double now);
	void MaybeScreenshot(double now);
	int m_shotStep = -2;   // the step (or -1 = end screen) that already has its shot
	int Para(int x, int y, int scale, int maxW, const std::string& text, uint32_t color);
	std::vector<std::string> HelpLines(const Step& s, int cols) const;

	Options m_opt;
	ISystemWindow* m_win = nullptr;
	FtRenderer m_gfx;
	bool m_glOk = false;
	Ctx m_ctx;
	std::string m_vulkan;

	std::vector<const Step*> m_sel;
	std::vector<Result> m_res;
	std::vector<std::string> m_how, m_noteOf;
	std::vector<double> m_elapsed;
	int m_cur = -1;
	double m_stepStart = 0, m_endT = 0;
	bool m_ended = false, m_summaryDone = false;
	struct Pend { bool has = false; Result r = Result::Pending; std::string how; } m_pend;

	std::vector<std::string> m_recent;   // newest last, at most 8, for the screen
	WindowState m_lastState; bool m_haveState = false;

	// pointer and keyboard picture
	int m_ptrX = 0, m_ptrY = 0, m_totalPtr = 0, m_modalFrames = 0, m_startupPtr = 0;
	double m_createdT = 0; bool m_graceReported = false;
	bool m_btnHeld[5] = {false, false, false, false, false}, m_hover = false;
	double m_wheelDx = 0, m_wheelDy = 0; int m_wheelEvents = 0;
	double m_relSumX = 0, m_relSumY = 0; int m_relEvents = 0;
	int m_relWinCount = 0; double m_relWinStart = 0, m_relRate = 0;
	std::set<uint32_t> m_held;
	std::vector<std::pair<uint32_t, double>> m_recentUps;
	double m_focusGainT = -1; int m_phantoms = 0;
	char32_t m_hi = 0;

	// per 250 ms summaries of pointer motion
	struct { int count = 0; int x = 0, y = 0; double since = 0; } m_mv;
	struct { int count = 0; double sx = 0, sy = 0; double since = 0; } m_rel;
};

// ---------------------------------------------------------------------------- args / header
bool App::ParseArgs(int argc, char** argv)
{
	for (int i = 1; i < argc; ++i) {
		const std::string a = argv[i];
		if (a == "--auto") m_opt.autoMode = true;
		else if (a == "--after-crash") m_opt.afterCrash = true;
		else if (a == "--help" || a == "-h") m_opt.help = true;
		else if (a.rfind("--steps=", 0) == 0) {
			std::string rest = a.substr(8), item;
			for (size_t k = 0; k <= rest.size(); ++k) {
				if (k == rest.size() || rest[k] == ',') { if (!item.empty()) m_opt.steps.push_back(item); item.clear(); }
				else item += rest[k];
			}
		} else if (a.rfind("--timeout=", 0) == 0) {
			const double v = std::atof(a.c_str() + 10);
			if (v > 0) { m_opt.timeout = v; m_opt.timeoutSet = true; }
		} else if (a.rfind("--log-dir=", 0) == 0) m_opt.logDir = a.substr(10);
		else if (a.rfind("--screenshot=", 0) == 0) m_opt.shotPath = a.substr(13);
	}
	return true;
}

void App::WriteHeader(int argc, char** argv)
{
	FtLog& log = FtLog::Get();
	log.Line("header", "Window Field Test, built %s %s", __DATE__, __TIME__);
	std::string args;
	for (int i = 0; i < argc; ++i) args += (i ? " " : "") + std::string(argv[i]);
	log.Line("header", "argv: %s", args.c_str());
	log.Line("header", "clock: [t] is seconds since program start (CLOCK_MONOTONIC); wall clock at start was %s", FtWallStamp().c_str());
	static const char* const vars[] = { "XDG_SESSION_TYPE", "XDG_CURRENT_DESKTOP", "WAYLAND_DISPLAY", "DISPLAY", "GAMESCOPE_WAYLAND_DISPLAY",
	                                    "SteamDeck", "SteamGamepadUI", "FLATPAK_ID", "LANG", "LC_ALL", "LC_CTYPE", "SHARED_WINDOW_BACKEND" };
	for (const char* v : vars) {
		const char* val = std::getenv(v);
		log.Line("header", "env %s=%s", v, val ? val : "(unset)");
	}
	log.Line("header", "gamescope detected: %s; log mode name: %s", IsGamescope() ? "yes" : "no", ModeName().c_str());
	if (FILE* f = std::fopen("/etc/os-release", "r")) {
		char line[256];
		while (std::fgets(line, sizeof line, f)) {
			if (std::strncmp(line, "NAME=", 5) == 0 || std::strncmp(line, "VERSION=", 8) == 0 || std::strncmp(line, "PRETTY_NAME=", 12) == 0) {
				std::string s = line;
				while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
				log.Line("header", "os-release %s", s.c_str());
			}
		}
		std::fclose(f);
	} else log.Line("header", "/etc/os-release not readable");
}

void App::BuildEnvInfo()
{
	std::vector<std::string>& e = m_ctx.envInfo;
	const WindowState& st = m_win->State();
	e.push_back(Fmt("Backend: %s   session %s / %s   gamescope %s", BackendName(), std::getenv("XDG_SESSION_TYPE") ? std::getenv("XDG_SESSION_TYPE") : "(unset)",
	                std::getenv("XDG_CURRENT_DESKTOP") ? std::getenv("XDG_CURRENT_DESKTOP") : "(unset)", IsGamescope() ? "yes" : "no"));
	e.push_back(Fmt("Window: client %dx%d px, dpi scale %.2f, focused %s, fullscreen %s", st.clientWidth, st.clientHeight,
	                static_cast<double>(st.dpiScale), st.focused ? "yes" : "no", st.fullscreen ? "yes" : "no"));
	e.push_back(Fmt("Refresh: Display_QueryRefreshHz %.3f Hz, LinuxWindow_RefreshHz %.3f Hz", Display_QueryRefreshHz(m_win->NativeHandle()),
	                LinuxWindow_RefreshHz()));
	e.push_back(m_glOk ? Fmt("GL: %s | %s | %s | GLSL %s", m_gfx.vendor.c_str(), m_gfx.renderer.c_str(), m_gfx.version.c_str(), m_gfx.glsl.c_str())
	                   : std::string("GL: no context or renderer (instructions go to stderr only)"));
	e.push_back("Vulkan: " + m_vulkan);
	e.push_back("Log: " + FtLog::Get().Path());
}

// ---------------------------------------------------------------------------- events
void App::Ev(const std::string& text)
{
	FlushSummaries();
	FtLog::Get().LineStr("event", text);
	m_recent.push_back(Fmt("%7.2f ", FtLog::Get().Now()) + text);
	if (m_recent.size() > 8) m_recent.erase(m_recent.begin());
}

void App::FlushSummaries()
{
	FtLog& log = FtLog::Get();
	if (m_mv.count > 0) {
		log.Line("event", "pointer-move x%d, last position %d,%d (summary of %.0f ms)", m_mv.count, m_mv.x, m_mv.y, (log.Now() - m_mv.since) * 1000);
		m_mv.count = 0;
	}
	if (m_rel.count > 0) {
		log.Line("event", "pointer-relative x%d, summed dx %.2f dy %.2f (summary of %.0f ms)", m_rel.count, m_rel.sx, m_rel.sy, (log.Now() - m_rel.since) * 1000);
		m_rel.count = 0; m_rel.sx = m_rel.sy = 0;
	}
	if (m_modalFrames > 0) {
		log.Line("event", "OnModalFrame x%d", m_modalFrames);
		m_modalFrames = 0;
	}
}

void App::OnResize(int w, int h)
{
	m_ctx.obs.resizes.push_back({ w, h });
	Ev(Fmt("OnResize %dx%d", w, h));
}
void App::OnDpiChanged(float scale)
{
	++m_ctx.obs.dpiChanges;
	Ev(Fmt("OnDpiChanged %.3f", static_cast<double>(scale)));
}

void App::OnFocusChanged(bool focused)
{
	const double now = FtLog::Get().Now();
	++m_ctx.obs.focusChanges;
	if (!focused) {
		std::string ups;
		for (const auto& u : m_recentUps) if (now - u.second <= 0.1) ups += " " + KeyName(u.first);
		std::string still;
		for (uint32_t k : m_held) still += " " + KeyName(k);
		Ev("focus LOST");
		FtLog::Get().Line("event", "focus loss: key releases delivered just before it:%s; keys still held after it:%s%s",
		                  ups.empty() ? " none" : ups.c_str(), still.empty() ? " none" : still.c_str(), still.empty() ? "" : "  <-- STUCK KEYS");
		for (int i = 0; i < 5; ++i) if (m_btnHeld[i]) FtLog::Get().Line("event", "focus loss: button %d still held <-- STUCK BUTTON", i);
		m_focusGainT = -1;
	} else {
		Ev("focus GAINED");
		m_focusGainT = now;
		std::string held;
		for (uint32_t k : m_held) held += " " + KeyName(k);
		FtLog::Get().Line("event", "focus gain: keys held according to the events:%s", held.empty() ? " none" : held.c_str());
	}
}

bool App::OnCloseRequested()
{
	++m_ctx.obs.closeRefusals;   // adjusted below when it is allowed
	if (m_ctx.refuseNextClose) {
		m_ctx.refuseNextClose = false;
		Ev("OnCloseRequested -> false (REFUSED; the window must stay open)");
		return false;
	}
	--m_ctx.obs.closeRefusals;
	Ev("OnCloseRequested -> true (allowed; the window will close)");
	return true;
}

void App::OnTextInput(uint32_t unit)
{
	char32_t cp = unit;
	if (unit >= 0xD800 && unit <= 0xDBFF) { m_hi = unit; Ev(Fmt("text input high surrogate 0x%04X (waiting for the low half)", unit)); return; }
	if (unit >= 0xDC00 && unit <= 0xDFFF && m_hi) { cp = 0x10000 + ((m_hi - 0xD800) << 10) + (unit - 0xDC00); m_hi = 0; }
	++m_ctx.obs.textEvents;
	if (cp < 0x20 || cp == 0x7F) { Ev(Fmt("text input control character U+%04X (utf16 unit 0x%04X)", static_cast<unsigned>(cp), unit)); return; }
	m_ctx.obs.typed.push_back(cp);
	Ev(Fmt("text input '%s' U+%04X (utf16 unit 0x%04X)", Utf8(cp).c_str(), static_cast<unsigned>(cp), unit));
}

bool App::OnKeyDown(uint32_t key, bool repeat)
{
	const double now = FtLog::Get().Now();
	m_held.insert(key);
	m_ctx.obs.keys.push_back({ key, true, repeat, now });
	Ev(Fmt("key DOWN %s%s", KeyName(key).c_str(), repeat ? " (repeat)" : ""));
	if (m_focusGainT >= 0 && now - m_focusGainT <= 0.3) {
		++m_phantoms;
		FtLog::Get().Line("event", "PHANTOM KEY ON REFOCUS: key %s went down %.0f ms after focus returned", KeyName(key).c_str(), (now - m_focusGainT) * 1000);
		m_ctx.note += Fmt(" phantom key on refocus: %s;", KeyName(key).c_str());
	}
	if (key == WKEY_BACK && !m_ctx.obs.typed.empty()) m_ctx.obs.typed.pop_back();
	if (m_ended) { if (key == WKEY_ESCAPE && !repeat) m_win->RequestQuit(0); return true; }
	if (repeat) return false;

	const Step* s = Cur();
	if (!s || s->mode == Mode::Info) return false;
	Result r = Result::Pending;
	std::string how = "key " + KeyName(key);
	if (key == WKEY_F1 && s->mode == Mode::Ask) r = Result::Pass;
	else if (key == WKEY_F2) r = Result::Fail;
	else if (key == WKEY_F3) r = Result::Skip;
	else if (key == WKEY_Y && (s->letterAnswers & kAnsY) && s->mode == Mode::Ask) r = Result::Pass;
	else if (key == WKEY_N && (s->letterAnswers & kAnsN)) r = Result::Fail;
	else if (key == WKEY_S && (s->letterAnswers & kAnsS)) r = Result::Skip;
	if (r == Result::Pending) return false;
	if (m_ctx.stepT < 0.4 || m_ctx.stepT < m_ctx.lockUntil) {
		FtLog::Get().Line("step", "answer %s ignored (too early or locked: %.2f s into the step, locked until %.2f s)", how.c_str(), m_ctx.stepT, std::max(0.4, m_ctx.lockUntil));
		return true;
	}
	QueueAnswer(r, how);
	return true;
}

void App::OnKeyUp(uint32_t key)
{
	const double now = FtLog::Get().Now();
	const bool wasHeld = m_held.erase(key) > 0;
	m_recentUps.push_back({ key, now });
	m_recentUps.erase(std::remove_if(m_recentUps.begin(), m_recentUps.end(), [now](const std::pair<uint32_t, double>& u) { return now - u.second > 1.0; }), m_recentUps.end());
	m_ctx.obs.keys.push_back({ key, false, false, now });
	Ev(Fmt("key UP   %s%s", KeyName(key).c_str(), wasHeld ? "" : " (no key-down was reported for it)"));
}

void App::OnPointerMove(int x, int y)
{
	Obs& o = m_ctx.obs;
	m_ptrX = x; m_ptrY = y; CountPtr(); ++o.moves;
	o.minX = std::min(o.minX, x); o.maxX = std::max(o.maxX, x); o.minY = std::min(o.minY, y); o.maxY = std::max(o.maxY, y);
	const double w = m_win->ClientWidth(), h = m_win->ClientHeight();
	const bool l = x <= w * 0.1, r = x >= w * 0.9, t = y <= h * 0.1, b = y >= h * 0.9;
	if (l && t) o.corner[0] = true;
	if (r && t) o.corner[1] = true;
	if (l && b) o.corner[2] = true;
	if (r && b) o.corner[3] = true;
	if (m_mv.count == 0) m_mv.since = FtLog::Get().Now();
	++m_mv.count; m_mv.x = x; m_mv.y = y;
}

void App::OnPointerRelative(double dx, double dy)
{
	const double now = FtLog::Get().Now();
	Obs& o = m_ctx.obs;
	CountPtr(); ++o.relCount; o.relSumX += dx; o.relSumY += dy;
	if (dx > 0) ++o.relPos; else if (dx < 0) ++o.relNeg;
	if (o.relFirstT < 0) o.relFirstT = now;
	o.relLastT = now;
	m_relSumX += dx; m_relSumY += dy; ++m_relEvents; ++m_relWinCount;
	if (m_rel.count == 0) m_rel.since = now;
	++m_rel.count; m_rel.sx += dx; m_rel.sy += dy;
}

void App::OnPointerButton(PointerButton b, bool pressed, int x, int y)
{
	static const char* const names[5] = { "Left", "Right", "Middle", "X1", "X2" };
	const int idx = static_cast<int>(b);
	m_ptrX = x; m_ptrY = y; CountPtr();
	if (idx >= 0 && idx < 5) m_btnHeld[idx] = pressed;
	m_ctx.obs.buttons.push_back({ b, pressed, FtLog::Get().Now() });
	Ev(Fmt("button %s %s at %d,%d", names[idx >= 0 && idx < 5 ? idx : 0], pressed ? "DOWN" : "UP", x, y));
	if (!pressed || m_ended) return;
	const Step* s = Cur();
	if (!s || !s->mouseAnswers || s->mode != Mode::Ask) return;
	Result r = b == PointerButton::Left ? Result::Pass : b == PointerButton::Right ? Result::Fail : b == PointerButton::Middle ? Result::Skip : Result::Pending;
	if (r == Result::Pending) return;
	const std::string how = std::string("mouse ") + names[idx];
	if (m_ctx.stepT < 0.4 || m_ctx.stepT < m_ctx.lockUntil) {
		FtLog::Get().Line("step", "answer %s ignored (too early or locked)", how.c_str());
		return;
	}
	QueueAnswer(r, how);
}

void App::OnPointerWheel(double dx, double dy)
{
	Obs& o = m_ctx.obs;
	CountPtr(); ++o.wheelEvents; ++m_wheelEvents;
	o.wheelDx += dx; o.wheelDy += dy; m_wheelDx += dx; m_wheelDy += dy;
	if (dy > 0) o.wheelPos += dy; else if (dy < 0) o.wheelNeg -= dy;
	if (o.wheelFirstSign == 0 && dy != 0) o.wheelFirstSign = dy > 0 ? 1 : -1;
	Ev(Fmt("wheel dx %+.3f dy %+.3f (totals dx %.3f dy %.3f)", dx, dy, m_wheelDx, m_wheelDy));
}

void App::OnPointerHover(bool inside)
{
	m_hover = inside; CountPtr();
	if (inside) ++m_ctx.obs.hoverIn; else ++m_ctx.obs.hoverOut;
	Ev(inside ? "pointer hover IN" : "pointer hover OUT");
}

bool App::InGrace() const
{
	const double now = FtLog::Get().Now();
	const double end = g_primingDoneT >= 0 ? g_primingDoneT + 0.15 : m_createdT + 1.5;
	return now < end;
}

void App::CountPtr()
{
	if (InGrace()) { ++m_startupPtr; return; }
	if (!m_graceReported && m_startupPtr > 0) {
		m_graceReported = true;
		FtLog::Get().Line("step", "%d pointer events arrived during start-up priming; they are not counted as user mouse movement", m_startupPtr);
	}
	++m_totalPtr;
	++m_ctx.obs.pointerEvents;
}

void App::PollState()
{
	const WindowState& s = m_win->State();
	if (m_haveState) {
		std::string d;
		const WindowState& p = m_lastState;
		if (s.clientWidth != p.clientWidth || s.clientHeight != p.clientHeight) d += Fmt(" client %dx%d->%dx%d", p.clientWidth, p.clientHeight, s.clientWidth, s.clientHeight);
		if (s.dpiScale != p.dpiScale) d += Fmt(" dpiScale %.3f->%.3f", static_cast<double>(p.dpiScale), static_cast<double>(s.dpiScale));
		if (s.fullscreen != p.fullscreen) d += Fmt(" fullscreen %d->%d", p.fullscreen, s.fullscreen);
		if (s.minimized != p.minimized) d += Fmt(" minimized %d->%d", p.minimized, s.minimized);
		if (s.focused != p.focused) d += Fmt(" focused %d->%d", p.focused, s.focused);
		if (s.cursorClipped != p.cursorClipped) d += Fmt(" cursorClipped %d->%d", p.cursorClipped, s.cursorClipped);
		const SysRect &a = s.windowedRect, &b = p.windowedRect;
		if (a.left != b.left || a.top != b.top || a.right != b.right || a.bottom != b.bottom)
			d += Fmt(" windowedRect (%d,%d,%d,%d)->(%d,%d,%d,%d)", b.left, b.top, b.right, b.bottom, a.left, a.top, a.right, a.bottom);
		if (d.empty()) return;
		FlushSummaries();
		FtLog::Get().Line("state", "changed:%s", d.c_str());
	} else {
		FtLog::Get().Line("state", "initial: client %dx%d dpiScale %.3f fullscreen %d minimized %d focused %d cursorClipped %d windowedRect (%d,%d,%d,%d)",
		                  s.clientWidth, s.clientHeight, static_cast<double>(s.dpiScale), s.fullscreen, s.minimized, s.focused, s.cursorClipped,
		                  s.windowedRect.left, s.windowedRect.top, s.windowedRect.right, s.windowedRect.bottom);
	}
	m_lastState = s;
	m_haveState = true;
}

// ---------------------------------------------------------------------------- the runner
double App::TimeoutFor(const Step& s) const
{
	if (m_opt.autoMode) return m_opt.shotPath.empty() ? 0.3 : 0.8;   // with screenshots the step waits for its shot (at 0.4 s)
	if (s.mode == Mode::Info) return s.timeout;
	if (m_opt.timeoutSet) return m_opt.timeout;
	return s.timeout > 0 ? s.timeout : m_opt.timeout;
}

bool App::BeginStep()
{
	const Step& s = *m_sel[static_cast<size_t>(m_cur)];
	FtLog& log = FtLog::Get();
	m_stepStart = log.Now();
	m_ctx.Reset();
	m_ctx.obs = Obs();
	m_ctx.stepT = 0;
	m_ctx.stepStart = m_stepStart;
	m_ctx.totalPointerEvents = m_totalPtr;
	if (s.mode == Mode::Info) { m_ctx.envInfo.clear(); BuildEnvInfo(); }   // as it is now, after the first events
	m_ctx.startW = m_win->ClientWidth();
	m_ctx.startH = m_win->ClientHeight();
	std::string text;
	for (const std::string& l : s.lines) text += (text.empty() ? "" : " | ") + l;
	static const char* const modeNames[] = { "info", "ask", "auto" };
	log.Line("step", "BEGIN %d/%d id=%s mode=%s timeout=%.1fs mouseAnswers=%s keys=%s%s%s instruction: %s", m_cur + 1, static_cast<int>(m_sel.size()), s.id,
	         modeNames[static_cast<int>(s.mode)], TimeoutFor(s), s.mouseAnswers ? "yes" : "no", (s.letterAnswers & kAnsY) ? "Y" : "", (s.letterAnswers & kAnsN) ? "N" : "",
	         (s.letterAnswers & kAnsS) ? "S" : "", text.c_str());
	if (s.setup) {
		if (const char* why = s.setup(m_ctx)) {
			EndStep(Result::AutoSkip, std::string("auto: ") + why);
			return false;
		}
	}
	if (!m_glOk) {
		std::fprintf(stderr, "\n=== Step %d/%d: %s ===\n%s\n", m_cur + 1, static_cast<int>(m_sel.size()), s.title, text.c_str());
		for (const std::string& l : HelpLines(s, 100)) std::fprintf(stderr, "%s\n", l.c_str());
	}
	return true;
}

void App::EndStep(Result r, const std::string& how)
{
	const Step& s = *m_sel[static_cast<size_t>(m_cur)];
	const double el = FtLog::Get().Now() - m_stepStart;
	if (s.finish) s.finish(m_ctx);
	std::string note = m_ctx.note;
	while (!note.empty() && note.front() == ' ') note.erase(0, 1);
	m_res[static_cast<size_t>(m_cur)] = r;
	m_how[static_cast<size_t>(m_cur)] = how;
	m_noteOf[static_cast<size_t>(m_cur)] = note;
	m_elapsed[static_cast<size_t>(m_cur)] = el;
	FlushSummaries();
	const WindowState& st = m_win->State();
	FtLog::Get().Line("step", "END id=%s result=%s how=\"%s\" elapsed=%.2fs%s%s | state at the end: client %dx%d focused=%d fullscreen=%d cursorClipped=%d",
	                  s.id, ResultName(r), how.c_str(), el, note.empty() ? "" : " note=", note.c_str(), st.clientWidth, st.clientHeight, st.focused, st.fullscreen, st.cursorClipped);
	if (!m_glOk) std::fprintf(stderr, "--> %s: %s\n", s.id, ResultName(r));
}

void App::StartNext()
{
	for (;;) {
		++m_cur;
		if (m_cur >= static_cast<int>(m_sel.size())) { Finish(); return; }
		if (BeginStep()) return;
	}
}

void App::QueueAnswer(Result r, const std::string& how)
{
	if (!m_pend.has) { m_pend.has = true; m_pend.r = r; m_pend.how = how; }
}

void App::Update(double now)
{
	if (m_ended) {
		if (m_opt.autoMode && now - m_endT > (m_opt.shotPath.empty() ? 0.3 : 0.8)) m_win->RequestQuit(0);
		return;
	}
	if (m_cur < 0) { StartNext(); if (m_ended) return; }
	const Step& s = *m_sel[static_cast<size_t>(m_cur)];
	m_ctx.stepT = now - m_stepStart;
	if (now - m_relWinStart >= 1.0) { m_relRate = m_relWinCount / (now - m_relWinStart); m_relWinCount = 0; m_relWinStart = now; }

	Verdict v = s.tick ? s.tick(m_ctx) : Verdict::Pending;
	if (m_ctx.crashRequested) { DoCrash(); return; }
	if (v == Verdict::Pass) { EndStep(Result::Pass, "auto (detected)"); StartNext(); return; }
	if (v == Verdict::Fail) { EndStep(Result::Fail, "auto (detector)"); StartNext(); return; }
	if (m_pend.has) {
		Pend p = m_pend;
		m_pend = Pend();
		if (p.r == Result::Skip && s.skipPasses && s.skipPasses(m_ctx)) { EndStep(Result::Pass, p.how + " (optional part skipped)"); }
		else EndStep(p.r, p.how);
		StartNext();
		return;
	}
	const double timeout = TimeoutFor(s);
	if (m_ctx.stepT >= timeout) {
		if (s.mode == Mode::Info) EndStep(Result::Pass, "auto (shown, nothing to answer)");
		else if (m_opt.autoMode && s.mode == Mode::Ask) EndStep(Result::Skip, "auto-smoke (--auto answers SKIP)");
		else EndStep(Result::NoAnswer, "timeout");
		StartNext();
	}
}

void App::DoCrash()
{
	FtLog& log = FtLog::Get();
	m_res[static_cast<size_t>(m_cur)] = Result::Crashed;
	m_how[static_cast<size_t>(m_cur)] = "key K";
	m_elapsed[static_cast<size_t>(m_cur)] = log.Now() - m_stepStart;
	log.Line("step", "END id=%s result=%s how=\"key K\" elapsed=%.2fs (the program is about to crash on purpose)", m_sel[static_cast<size_t>(m_cur)]->id,
	         ResultName(Result::Crashed), m_elapsed[static_cast<size_t>(m_cur)]);
	WriteSummary("crash step: summary written before the crash");
	struct sigaction sa;
	std::memset(&sa, 0, sizeof sa);
	sa.sa_handler = CrashHandler;
	sigemptyset(&sa.sa_mask);
	sigaction(SIGSEGV, &sa, nullptr);
	log.Line("action", "SetCursorVisible(false), then a few frames, then raise(SIGSEGV)");
	m_win->SetCursorVisible(false);
	for (int i = 0; i < 6; ++i) {
		m_win->PumpEvents();
		if (m_gfx.Ok()) {
			m_gfx.Begin(m_win->ClientWidth(), m_win->ClientHeight(), kBg);
			m_gfx.Text(40, 40, 4, "Crashing now. The cursor is hidden.", kRed);
			m_gfx.End();
			if (m_win->Presentation()) m_win->Presentation()->SwapBuffers();
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(30));
	}
	log.Line("action", "raise(SIGSEGV) now");
	std::raise(SIGSEGV);
	_exit(4);   // not reached: the handler exits with 3
}

void App::Finish()
{
	// Leave the window as a normal one while the end screen is up.
	FtLog::Get().Line("action", "end of run: SetCursorVisible(true), EnableCursorClip(false), SetFullscreen(false)");
	m_win->SetCursorVisible(true);
	m_win->EnableCursorClip(false);
	m_win->SetFullscreen(false);
	m_ended = true;
	m_endT = FtLog::Get().Now();
	WriteSummary("run complete");
}

void App::WriteSummary(const char* why)
{
	if (m_summaryDone) return;
	m_summaryDone = true;
	FtLog& log = FtLog::Get();
	FlushSummaries();
	log.Line("summary", "---- summary (%s) ----", why);
	int counts[8] = {0, 0, 0, 0, 0, 0, 0, 0};
	for (size_t i = 0; i < m_sel.size(); ++i) {
		Result r = m_res[i];
		if (r == Result::Pending) { r = Result::NotRun; m_res[i] = r; }
		++counts[static_cast<int>(r)];
		log.Line("summary", "%2d/%d %-22s %-18s %-34s %6.2fs%s%s", static_cast<int>(i) + 1, static_cast<int>(m_sel.size()), m_sel[i]->id, ResultName(r),
		         m_how[i].c_str(), m_elapsed[i], m_noteOf[i].empty() ? "" : "  note: ", m_noteOf[i].c_str());
	}
	log.Line("summary", "counts: PASS=%d FAIL=%d SKIP=%d NO_ANSWER=%d AUTO_SKIP=%d CRASHED_ON_PURPOSE=%d NOT_RUN=%d of %d steps; phantom keys on refocus=%d; backend=%s mode=%s",
	         counts[static_cast<int>(Result::Pass)], counts[static_cast<int>(Result::Fail)], counts[static_cast<int>(Result::Skip)], counts[static_cast<int>(Result::NoAnswer)],
	         counts[static_cast<int>(Result::AutoSkip)], counts[static_cast<int>(Result::Crashed)], counts[static_cast<int>(Result::NotRun)], static_cast<int>(m_sel.size()),
	         m_phantoms, BackendName(), ModeName().c_str());
	log.Line("summary", "log file: %s", log.Path().c_str());
}

// ---------------------------------------------------------------------------- drawing
int App::Para(int x, int y, int scale, int maxW, const std::string& text, uint32_t color)
{
	const int cols = std::max(8, maxW / FtRenderer::GlyphW(scale));
	for (const std::string& l : Wrap(text, cols)) {
		m_gfx.Text(x, y, scale, l, color);
		y += FtRenderer::LineH(scale);
	}
	return y;
}

std::vector<std::string> App::HelpLines(const Step& s, int cols) const
{
	std::vector<std::string> items;
	if (s.mode == Mode::Info) return { "The next step starts by itself." };
	const bool ask = s.mode == Mode::Ask;
	struct K { Result r; const char* word; uint8_t bit; const char* letter; const char* fkey; const char* mouse; };
	const K ks[3] = { { Result::Pass, "PASS", kAnsY, "Y", "F1", "left click" }, { Result::Fail, "FAIL", kAnsN, "N", "F2", "right click" },
	                  { Result::Skip, "SKIP", kAnsS, "S", "F3", "middle click" } };
	for (const K& k : ks) {
		if (k.r == Result::Pass && !ask) continue;
		std::string label;
		if (s.letterAnswers & k.bit) label = k.letter;
		else if (s.letterAnswers == 0) label = k.fkey;
		if (ask && s.mouseAnswers) label += (label.empty() ? "" : " / ") + std::string(k.mouse);
		if (!label.empty()) items.push_back(label + " = " + k.word);
	}
	if (!ask) items.insert(items.begin(), "Detected automatically.");
	// Wrap between items, never inside one ("S / middle click = SKIP" stays together).
	std::vector<std::string> lines;
	for (const std::string& it : items) {
		if (!lines.empty() && static_cast<int>(lines.back().size() + 3 + it.size()) <= cols) lines.back() += "   " + it;
		else lines.push_back(it);
	}
	return lines;
}

void App::Draw(double now)
{
	if (!m_gfx.Ok()) return;
	const int W = m_win->ClientWidth(), H = m_win->ClientHeight();
	if (W <= 0 || H <= 0) return;
	// Text scale: 3 (cap height 21 px) at 1280x720, growing with the window height and DPI, and
	// shrinking (never below 2 / 1) when the window is narrower than 1280.
	const double dpi = std::max(1.0, static_cast<double>(m_win->DpiScale()));
	const double u = std::min(std::max(dpi, H / 720.0), std::max(0.6, W / 1280.0 * dpi));
	const int big = std::max(2, static_cast<int>(3.0 * u + 0.5)), small = std::max(1, static_cast<int>(2.0 * u + 0.5));
	const int mx = std::max(8, static_cast<int>(14 * u)), usable = W - 2 * mx;
	const int smallH = FtRenderer::LineH(small), bigH = FtRenderer::LineH(big);
	m_gfx.Begin(W, H, kBg);

	// Header.
	const WindowState& st = m_win->State();
	int y = mx / 2;
	m_gfx.Text(mx, y, small, Fmt("Window Field Test   backend %s   session %s %s", BackendName(), EnvStr("XDG_SESSION_TYPE").c_str(), ModeName().c_str()), kCyan);
	y += smallH;
	m_gfx.Text(mx, y, small, Fmt("size %dx%d px  dpi %.2f  focused %s  fullscreen %s  cursorClipped %s", st.clientWidth, st.clientHeight, static_cast<double>(st.dpiScale),
	                               st.focused ? "yes" : "no", st.fullscreen ? "yes" : "no", st.cursorClipped ? "yes" : "no"), st.focused ? kWhite : kOrange);
	y += smallH + small * 2;
	m_gfx.Rect(mx, y, usable, std::max(1, small / 2), 0x405070FF);
	y += small * 3;

	const Step* s = Cur();
	if (m_ended) {
		m_gfx.Text(mx, y, big, "All steps done.", kGreen); y += bigH;
		y = Para(mx, y, big, usable, "The log file to bring back:", kWhite);
		y = Para(mx, y, big + 1, usable, FtLog::Get().Path().empty() ? "(no log file could be written; see stderr)" : FtLog::Get().Path(), kYellow);
		y += bigH / 2;
		int n[8] = {0, 0, 0, 0, 0, 0, 0, 0};
		std::string bad;
		for (size_t i = 0; i < m_sel.size(); ++i) {
			++n[static_cast<int>(m_res[i])];
			if (m_res[i] == Result::Fail) bad += (bad.empty() ? "" : ", ") + std::string(m_sel[i]->id);
		}
		y = Para(mx, y, big, usable, Fmt("PASS %d  FAIL %d  SKIP %d  NO ANSWER %d  AUTO-SKIP %d", n[static_cast<int>(Result::Pass)], n[static_cast<int>(Result::Fail)],
		                                 n[static_cast<int>(Result::Skip)], n[static_cast<int>(Result::NoAnswer)], n[static_cast<int>(Result::AutoSkip)]), kGreen);
		if (!bad.empty()) y = Para(mx, y, big, usable, "Failed: " + bad, kRed);
		y += bigH / 2;
		y = Para(mx, y, big, usable, "Press Escape or close the window to quit.", kWhite);
	} else if (s) {
		const double left = std::max(0.0, TimeoutFor(*s) - m_ctx.stepT);
		y = Para(mx, y, big, usable, Fmt("Step %d/%d: %s", m_cur + 1, static_cast<int>(m_sel.size()), s->title), kYellow);
		m_gfx.Text(mx, y, small, Fmt("id %s   %.0f s left", s->id, left).substr(0, static_cast<size_t>(std::max(8, usable / FtRenderer::GlyphW(small)))), kGrey);
		y += smallH + small * 2;
		for (const std::string& l : s->lines) { y = Para(mx, y, big, usable, l, kWhite); y += small; }
		y += small * 2;
		for (const std::string& l : m_ctx.dyn)
			y = m_ctx.dynSmall ? Para(mx, y, small, usable, l, kCyan) : Para(mx, y, big, usable, l, kCyan);
		if (!m_ctx.note.empty()) y = Para(mx, y, small, usable, "Note: " + m_ctx.note, kOrange);
		y += small * 2;
		if (m_ctx.stepT < m_ctx.lockUntil) y = Para(mx, y, big, usable, Fmt("(answers are accepted in %.1f s)", m_ctx.lockUntil - m_ctx.stepT), kGrey);
		else for (const std::string& l : HelpLines(*s, std::max(8, usable / FtRenderer::GlyphW(big)))) { m_gfx.Text(mx, y, big, l, kGreen); y += bigH; }
	}

	// Bottom block, anchored to the bottom: answers row, live readout.
	const int cols = std::max(8, usable / FtRenderer::GlyphW(small));
	const int rowLines = 1 + static_cast<int>((m_sel.size() * 2 + cols - 1) / cols);
	int yb = H - mx / 2 - rowLines * smallH;
	m_gfx.Text(mx, yb, small, std::string("P pass  F fail  S skip  n no answer  a auto-skip  C crash  . to do").substr(0, static_cast<size_t>(cols)), kGrey);
	{
		int col = 0, row = 1;
		for (size_t i = 0; i < m_sel.size(); ++i) {
			const Result r = m_res[i];
			const uint32_t color = r == Result::Pass ? kGreen : r == Result::Fail ? kRed : r == Result::Skip ? kYellow : r == Result::Crashed ? kOrange : kGrey;
			if (!m_ended && static_cast<int>(i) == m_cur) m_gfx.Rect(mx + col * FtRenderer::GlyphW(small) - 1, yb + row * smallH - 1, FtRenderer::GlyphW(small) + 2, smallH, 0x506080FF);
			m_gfx.Text(mx + col * FtRenderer::GlyphW(small), yb + row * smallH, small, std::string(1, ResultLetter(r)), color);
			col += 2;
			if (col + 2 > cols) { col = 0; ++row; }
		}
	}
	// The readout takes what is left between the content above and the answers row: header lines, then
	// as many of the last 8 events as fit.
	const int fixedLines = 3;
	int evLines = (yb - y) / smallH - fixedLines - 1;
	evLines = std::max(0, std::min(8, evLines));
	yb -= (fixedLines + evLines + 1) * smallH;
	std::string btn;
	static const char* const bn[5] = { "L", "R", "M", "X1", "X2" };
	for (int i = 0; i < 5; ++i) if (m_btnHeld[i]) btn += std::string(btn.empty() ? "" : "+") + bn[i];
	std::string keys;
	for (uint32_t k : m_held) { std::string n = KeyName(k); keys += (keys.empty() ? "" : " ") + n.substr(0, n.find(' ')); }
	const size_t maxc = static_cast<size_t>(cols);
	m_gfx.Text(mx, yb, small, Fmt("pointer %d,%d  hover %s  buttons: %s  keys: %s", m_ptrX, m_ptrY, m_hover ? "in" : "out", btn.empty() ? "none" : btn.c_str(),
	                               keys.empty() ? "none" : keys.c_str()).substr(0, maxc), kWhite);
	yb += smallH;
	m_gfx.Text(mx, yb, small, Fmt("wheel %.2f,%.2f (%d ev)  relative %.1f,%.1f (%d ev, %.0f/s)", m_wheelDx, m_wheelDy, m_wheelEvents, m_relSumX, m_relSumY, m_relEvents, m_relRate).substr(0, maxc), kWhite);
	yb += smallH;
	m_gfx.Text(mx, yb, small, "last events:", kGrey);
	yb += smallH;
	const size_t first = m_recent.size() > static_cast<size_t>(evLines) ? m_recent.size() - static_cast<size_t>(evLines) : 0;
	for (size_t i = first; i < m_recent.size(); ++i) { m_gfx.Text(mx, yb, small, m_recent[i].substr(0, maxc), kCyan); yb += smallH; }
	(void)now;
	m_gfx.End();
}

// One shot per step, 0.4 s after it began (the instruction is on screen by then), and one of the end screen.
// Read from the back buffer after the frame was drawn, before SwapBuffers.
void App::MaybeScreenshot(double now)
{
	if (m_opt.shotPath.empty() || !m_gfx.Ok()) return;
	int key; std::string id; int number;
	if (m_ended) {
		if (m_shotStep == -1 || now - m_endT < 0.3) return;
		key = -1; id = "summary"; number = static_cast<int>(m_sel.size()) + 1;
	} else {
		if (m_cur < 0 || m_shotStep == m_cur || m_ctx.stepT < 0.4) return;
		key = m_cur; id = m_sel[static_cast<size_t>(m_cur)]->id; number = m_cur + 1;
	}
	m_shotStep = key;
	const int w = m_win->ClientWidth(), h = m_win->ClientHeight();
	std::vector<uint8_t> rgb;
	const std::string file = ShotName(m_opt.shotPath, number, id);
	if (!m_gfx.ReadPixels(w, h, rgb) || !WriteBmp(file, w, h, rgb)) {
		FtLog::Get().Line("action", "screenshot FAILED for %s (%dx%d)", file.c_str(), w, h);
		return;
	}
	FtLog::Get().Line("action", "screenshot %s (%dx%d)", file.c_str(), w, h);
}

// ---------------------------------------------------------------------------- main flow
int App::Run(int argc, char** argv)
{
	FtLog& log = FtLog::Get();
	log.Start();
	Window_SetLogCallback(ModuleLog);
	ParseArgs(argc, argv);
	if (m_opt.help) { PrintHelp(); return 0; }

	// Select the steps.
	for (const Step& s : AllSteps()) {
		const bool wanted = m_opt.afterCrash ? std::strcmp(s.id, "after-crash") == 0
		                                     : (m_opt.steps.empty() ? !s.hidden : std::find(m_opt.steps.begin(), m_opt.steps.end(), s.id) != m_opt.steps.end());
		if (wanted) m_sel.push_back(&s);
	}
	for (const std::string& id : m_opt.steps) {
		bool known = false;
		for (const Step& s : AllSteps()) if (id == s.id) known = true;
		if (!known) { std::fprintf(stderr, "unknown step id \"%s\"; try --help\n", id.c_str()); return 2; }
	}
	if (m_sel.empty()) { std::fprintf(stderr, "no steps selected\n"); return 2; }
	m_res.assign(m_sel.size(), Result::Pending);
	m_how.assign(m_sel.size(), "");
	m_noteOf.assign(m_sel.size(), "");
	m_elapsed.assign(m_sel.size(), 0.0);

	WriteHeader(argc, argv);
	LinuxWindow_ApplyArgs(argc, argv);

	WindowConfig config;
	config.title = "Window Field Test";
	config.nativeClassName = "io.github.tcottrill.WindowFieldTest";
	config.clientWidth = 1280;
	config.clientHeight = 720;
	config.resizable = true;
	config.lockAspect = false;
	config.cursorVisible = m_opt.afterCrash;   // step 1 depends on the hidden start
	config.cursorClip = false;
	config.altEnterTogglesFullscreen = true;
	config.keepAwakeWhileActive = true;
	const int applied = WindowArgs_Apply(config, argc, argv);
	log.Line("header", "WindowArgs_Apply applied %d generic flag(s); config: %dx%d fullscreen=%d monitor=%d cursorClip=%d cursorClipAllowed=%d cursorVisible=%d", applied,
	         config.clientWidth, config.clientHeight, config.fullscreen, config.startingMonitor, config.cursorClip, config.cursorClipAllowed, config.cursorVisible);

	LinuxWindow_RequestGl(LinuxGlRequest());   // GL 3.3 core, before Create
	m_win = &GetSystemWindow();
	log.Line("action", "Create(%s)", config.cursorVisible ? "cursorVisible=true" : "cursorVisible=false");
	if (!m_win->Create(config, this)) {
		log.Line("fatal", "window creation failed");
		log.Open(m_opt.logDir, "none", ModeName());
		return 2;
	}
	m_createdT = log.Now();
	log.Open(m_opt.logDir, BackendName(), m_opt.afterCrash ? ModeName() + "-aftercrash" : ModeName());
	log.Line("header", "active backend after Create: %s", BackendName());
	m_ctx.win = m_win;
	m_ctx.autoMode = m_opt.autoMode;
	m_ctx.gamescope = IsGamescope();
	PollState();

	// The crash handler: also useful for a real crash.
	struct sigaction sa;
	std::memset(&sa, 0, sizeof sa);
	sa.sa_handler = CrashHandler;
	sigemptyset(&sa.sa_mask);
	sigaction(SIGBUS, &sa, nullptr);
	sigaction(SIGFPE, &sa, nullptr);

	// Vulkan first (it needs the bare window), then GL.
	m_vulkan = FtCheckVulkan(*m_win);
	log.Line("env", "Vulkan check: %s", m_vulkan.c_str());
	if (LinuxGl_CreateContext() && LinuxGl_MakeCurrent()) {
		LinuxGl_SetSwapInterval(1);
		m_glOk = m_gfx.Init();
	} else {
		log.Line("gl", "LinuxGl_CreateContext failed: the program runs without drawing; instructions go to stderr");
	}

	const auto framePeriod = std::chrono::microseconds(16667);
	auto next = std::chrono::steady_clock::now() + framePeriod;
	m_relWinStart = log.Now();
	while (m_win->PumpEvents()) {
		const double now = log.Now();
		PollState();
		if (m_mv.count > 0 && now - m_mv.since >= 0.25) FlushSummaries();
		if (m_rel.count > 0 && now - m_rel.since >= 0.25) FlushSummaries();
		Update(now);
		Draw(now);
		MaybeScreenshot(now);
		if (m_glOk && m_win->Presentation()) m_win->Presentation()->SwapBuffers();
		std::this_thread::sleep_until(next);
		next += framePeriod;
		if (next < std::chrono::steady_clock::now()) next = std::chrono::steady_clock::now() + framePeriod;
	}
	if (!m_ended) WriteSummary("the window was closed before the last step");
	log.Line("action", "loop ended (ExitCode %d); LinuxGl_DestroyContext and Destroy", m_win->ExitCode());
	if (m_glOk) LinuxGl_DestroyContext();
	m_win->Destroy();
	log.Line("action", "Destroy returned; exiting 0");
	return 0;
}

} // namespace

int main(int argc, char** argv)
{
	App app;
	return app.Run(argc, argv);
}
