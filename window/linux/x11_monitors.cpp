// ===========================================================================
// x11_monitors.cpp - monitors (XRandR through dlopen), the work area, size
// hints, the bypass-compositor property, the window icon and the refresh rate
// of the monitor a window is on. See x11_monitors.h.
//
// New code, not a port. XRandR is reached only through the function pointers in
// x11_libs; no X11/extensions header is included, so the few structs read here
// are declared below with the layouts of Xrandr.h / randr.h.
// ===========================================================================
#include "x11_monitors.h"

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "linux_log.h"
#include "x11_libs.h"

namespace {

// ---- XRandR layouts (Xrandr.h, randr.h), the members this file reads --------
struct RRModeInfoX {
	unsigned long id;
	unsigned int  width, height;
	unsigned long dotClock;
	unsigned int  hSyncStart, hSyncEnd, hTotal, hSkew;
	unsigned int  vSyncStart, vSyncEnd, vTotal;
	char*         name;
	unsigned int  nameLength;
	unsigned long modeFlags;
};

struct RRScreenResourcesX {
	unsigned long timestamp, configTimestamp;
	int            ncrtc;
	unsigned long* crtcs;
	int            noutput;
	unsigned long* outputs;
	int            nmode;
	RRModeInfoX*   modes;
};

struct RROutputInfoX {
	unsigned long  timestamp;
	unsigned long  crtc;
	char*          name;
	int            nameLen;
	unsigned long  mm_width, mm_height;
	unsigned short connection;       // RR_Connected = 0
	unsigned short subpixel_order;
	int            ncrtc;
	unsigned long* crtcs;
	int            nclone;
	unsigned long* clones;
	int            nmode;
	int            npreferred;
	unsigned long* modes;
};

struct RRCrtcInfoX {
	unsigned long  timestamp;
	int            x, y;
	unsigned int   width, height;
	unsigned long  mode;
	unsigned short rotation;
	int            noutput;
	unsigned long* outputs;
	unsigned short rotations;
	int            npossible;
	unsigned long* possible;
};

constexpr unsigned long kRRInterlace  = 0x10;
constexpr unsigned long kRRDoubleScan = 0x20;
constexpr unsigned short kRRConnected = 0;

SysRect Intersect(const SysRect& a, const SysRect& b)
{
	return SysRect{ std::max(a.left, b.left), std::max(a.top, b.top),
	                std::min(a.right, b.right), std::min(a.bottom, b.bottom) };
}

bool NonEmpty(const SysRect& r) { return r.right > r.left && r.bottom > r.top; }

// The work area inside a monitor: the intersection with _NET_WORKAREA, or the
// whole monitor when there is no work area or it does not touch the monitor.
SysRect WorkOf(const SysRect& rect, bool haveWa, const SysRect& wa)
{
	if (!haveWa)
		return rect;
	const SysRect i = Intersect(rect, wa);
	return NonEmpty(i) ? i : rect;
}

// Refresh of the mode the way xrandr computes it: dot clock over the total
// pixels per frame, doubled scan lines counted twice, interlaced halved.
double ModeRefresh(const RRModeInfoX& m)
{
	if (m.hTotal == 0 || m.vTotal == 0 || m.dotClock == 0)
		return 0.0;
	double vTotal = m.vTotal;
	if (m.modeFlags & kRRDoubleScan) vTotal *= 2.0;
	if (m.modeFlags & kRRInterlace)  vTotal /= 2.0;
	return static_cast<double>(m.dotClock) / (static_cast<double>(m.hTotal) * vTotal);
}

// Output name, plus ":" and the EDID serial (bytes 12-15, hex) when the output
// has an EDID property.
std::string OutputId(Display* dpy, const X11Libs& libs, unsigned long output, const char* name)
{
	std::string id = name ? name : "";
	const Atom edid = XInternAtom(dpy, "EDID", True);
	if (edid == None)
		return id;
	Atom type = None;
	int format = 0;
	unsigned long n = 0, after = 0;
	unsigned char* data = nullptr;
	if (libs.XRRGetOutputProperty(dpy, output, edid, 0, 128, False, False, AnyPropertyType,
	                              &type, &format, &n, &after, &data) == Success && data) {
		if (format == 8 && n >= 16) {
			char hex[16];
			std::snprintf(hex, sizeof(hex), "%02x%02x%02x%02x", data[12], data[13], data[14], data[15]);
			id += ":";
			id += hex;
		}
		XFree(data);
	}
	return id;
}

// The whole X screen as one primary monitor.
std::vector<LinuxMonitor> WholeScreen(Display* dpy, bool haveWa, const SysRect& wa)
{
	LinuxMonitor m;
	if (dpy) {
		const int scr = DefaultScreen(dpy);
		m.rect = SysRect{ 0, 0, DisplayWidth(dpy, scr), DisplayHeight(dpy, scr) };
	}
	m.work = WorkOf(m.rect, haveWa, wa);
	m.primary = true;
	return { m };
}

std::vector<LinuxMonitor> Enumerate(Display* dpy, const X11Libs& libs, bool withIds)
{
	SysRect wa;
	const bool haveWa = dpy && X11_ReadWorkArea(dpy, &wa);
	if (!dpy || !libs.xrandr)
		return WholeScreen(dpy, haveWa, wa);

	const Window root = RootWindow(dpy, DefaultScreen(dpy));
	RRScreenResourcesX* res = static_cast<RRScreenResourcesX*>(libs.XRRGetScreenResourcesCurrent(dpy, root));
	if (!res)
		return WholeScreen(dpy, haveWa, wa);

	const unsigned long primaryOutput = libs.XRRGetOutputPrimary(dpy, root);
	std::vector<LinuxMonitor> out;
	std::vector<unsigned long> crtcOf;   // parallel to out: mirrored outputs share a CRTC and one entry
	for (int i = 0; i < res->noutput; ++i) {
		const unsigned long output = res->outputs[i];
		RROutputInfoX* oi = static_cast<RROutputInfoX*>(libs.XRRGetOutputInfo(dpy, res, output));
		if (!oi)
			continue;
		if (oi->connection == kRRConnected && oi->crtc != 0) {
			RRCrtcInfoX* ci = static_cast<RRCrtcInfoX*>(libs.XRRGetCrtcInfo(dpy, res, oi->crtc));
			if (ci) {
				if (ci->width > 0 && ci->height > 0) {
					LinuxMonitor m;
					m.rect = SysRect{ ci->x, ci->y, ci->x + static_cast<int>(ci->width), ci->y + static_cast<int>(ci->height) };
					m.work = WorkOf(m.rect, haveWa, wa);
					m.primary = (output == primaryOutput);
					for (int k = 0; k < res->nmode; ++k)
						if (res->modes[k].id == ci->mode)
							m.refreshHz = ModeRefresh(res->modes[k]);
					m.id = withIds ? OutputId(dpy, libs, output, oi->name) : std::string(oi->name ? oi->name : "");
					size_t same = out.size();
					for (size_t k = 0; k < crtcOf.size(); ++k)
						if (crtcOf[k] == oi->crtc) same = k;
					if (same == out.size()) {
						out.push_back(m);
						crtcOf.push_back(oi->crtc);
					} else if (m.primary) {
						out[same] = m;   // a mirror set is named after its primary output
					}
				}
				libs.XRRFreeCrtcInfo(ci);
			}
		}
		libs.XRRFreeOutputInfo(oi);
	}
	libs.XRRFreeScreenResources(res);

	if (out.empty())
		return WholeScreen(dpy, haveWa, wa);

	// Exactly one primary: where the server names none (or names an output that is
	// off), the monitor at the screen origin, else the leftmost, is it.
	bool anyPrimary = false;
	for (const LinuxMonitor& m : out)
		if (m.primary) anyPrimary = true;
	if (!anyPrimary) {
		size_t best = 0;
		for (size_t k = 0; k < out.size(); ++k) {
			const bool atOrigin = out[k].rect.left == 0 && out[k].rect.top == 0;
			const bool bestAtOrigin = out[best].rect.left == 0 && out[best].rect.top == 0;
			if (atOrigin && !bestAtOrigin) best = k;
			else if (atOrigin == bestAtOrigin && out[k].rect.left < out[best].rect.left) best = k;
		}
		out[best].primary = true;
	}
	SortMonitors(out);
	return out;
}

int Gcd(int a, int b)
{
	while (b != 0) { const int t = a % b; a = b; b = t; }
	return a < 0 ? -a : a;
}

// A ratio as the integer pair XSizeHints wants. From a float: the simplest
// fraction (denominator up to 100) within 0.01 percent, so 4/3.0f is 4:3 and not
// 13333:10000.
void RatioToPair(double ratio, int* x, int* y)
{
	int bestN = static_cast<int>(std::lround(ratio * 100.0)), bestD = 100;
	for (int d = 1; d <= 100; ++d) {
		const int n = static_cast<int>(std::lround(ratio * d));
		if (n > 0 && std::fabs(static_cast<double>(n) / d - ratio) <= ratio * 1e-4) {
			bestN = n;
			bestD = d;
			break;
		}
	}
	const int g = Gcd(bestN, bestD);
	*x = g > 0 ? bestN / g : bestN;
	*y = g > 0 ? bestD / g : bestD;
}

} // namespace

// ===========================================================================
// Pure pieces
// ===========================================================================
void SortMonitors(std::vector<LinuxMonitor>& monitors)
{
	std::stable_sort(monitors.begin(), monitors.end(), [](const LinuxMonitor& a, const LinuxMonitor& b) {
		if (a.primary != b.primary) return a.primary;
		if (a.rect.left != b.rect.left) return a.rect.left < b.rect.left;
		return a.rect.top < b.rect.top;
	});
}

int PickMonitor(const std::vector<LinuxMonitor>& monitors, int number, const std::string& id)
{
	if (!id.empty()) {
		for (size_t i = 0; i < monitors.size(); ++i)
			if (monitors[i].id == id)
				return static_cast<int>(i);
	}
	if (number >= 1 && static_cast<size_t>(number) <= monitors.size())
		return number - 1;
	return 0;
}

int X11_MonitorAt(const std::vector<LinuxMonitor>& monitors, int x, int y)
{
	int best = -1;
	long long bestDist = LLONG_MAX;
	for (size_t i = 0; i < monitors.size(); ++i) {
		const SysRect& r = monitors[i].rect;
		const long long dx = x < r.left ? r.left - x : (x >= r.right ? x - (r.right - 1) : 0);
		const long long dy = y < r.top ? r.top - y : (y >= r.bottom ? y - (r.bottom - 1) : 0);
		const long long d = dx * dx + dy * dy;
		if (d < bestDist) {
			bestDist = d;
			best = static_cast<int>(i);
		}
	}
	return best;
}

// ===========================================================================
// X11
// ===========================================================================
bool X11_ReadWorkArea(Display* dpy, SysRect* out)
{
	if (!dpy)
		return false;
	const Atom workAtom = XInternAtom(dpy, "_NET_WORKAREA", True);
	if (workAtom == None)
		return false;
	Atom type = None;
	int format = 0;
	unsigned long nitems = 0, after = 0;
	unsigned char* data = nullptr;
	bool ok = false;
	if (XGetWindowProperty(dpy, RootWindow(dpy, DefaultScreen(dpy)), workAtom, 0, 4, False, XA_CARDINAL,
	                       &type, &format, &nitems, &after, &data) == Success && data) {
		if (type == XA_CARDINAL && format == 32 && nitems >= 4) {
			const long* wa = reinterpret_cast<const long*>(data);
			if (wa[2] > 0 && wa[3] > 0) {
				*out = SysRect{ static_cast<int>(wa[0]), static_cast<int>(wa[1]),
				                static_cast<int>(wa[0] + wa[2]), static_cast<int>(wa[1] + wa[3]) };
				ok = true;
			}
		}
		XFree(data);
	}
	return ok;
}

std::vector<LinuxMonitor> X11_ListMonitors(Display* dpy, const X11Libs& libs)
{
	return Enumerate(dpy, libs, true);
}

void X11_ApplyNormalHints(Display* dpy, unsigned long window, const WindowConfig& config,
                          int x, int y, int w, int h, bool fullscreen)
{
	XSizeHints* hints = XAllocSizeHints();
	if (!hints)
		return;
	hints->flags = PPosition | PSize | PMinSize;
	hints->x = x;
	hints->y = y;
	hints->width = w;
	hints->height = h;
	hints->min_width = std::max(config.minClientWidth, 1);
	hints->min_height = std::max(config.minClientHeight, 1);

	// A window that cannot be resized is min == max. While fullscreen the maximum
	// is lifted: some window managers refuse to fullscreen a fixed-size window.
	if (!config.resizable && !fullscreen) {
		hints->flags |= PMaxSize;
		hints->min_width = hints->max_width = w;
		hints->min_height = hints->max_height = h;
	}

	// The aspect is not asked of a fullscreen window: the monitor's shape wins there.
	if (config.lockAspect && !fullscreen && w > 0 && h > 0) {
		int ax = 0, ay = 0;
		if (config.aspectRatio > 0.0f) {
			RatioToPair(config.aspectRatio, &ax, &ay);
		} else {
			const int g = Gcd(w, h);
			ax = w / g;
			ay = h / g;
		}
		hints->flags |= PAspect;
		hints->min_aspect.x = hints->max_aspect.x = ax;
		hints->min_aspect.y = hints->max_aspect.y = ay;
	}
	XSetWMNormalHints(dpy, window, hints);
	XFree(hints);
}

void X11_SetBypassCompositor(Display* dpy, unsigned long window, bool bypass)
{
	const Atom prop = XInternAtom(dpy, "_NET_WM_BYPASS_COMPOSITOR", False);
	const long value = bypass ? 1 : 0;
	XChangeProperty(dpy, window, prop, XA_CARDINAL, 32, PropModeReplace,
	                reinterpret_cast<const unsigned char*>(&value), 1);
}

void X11_SetWindowIcon(Display* dpy, unsigned long window, const uint32_t* argb, int w, int h)
{
	if (!dpy || !window)
		return;
	const Atom prop = XInternAtom(dpy, "_NET_WM_ICON", False);
	if (!argb || w <= 0 || h <= 0 || static_cast<long long>(w) * h > (1 << 24)) {
		XDeleteProperty(dpy, window, prop);
		XFlush(dpy);
		return;
	}
	// Format 32 data is an array of C long on the client side.
	std::vector<long> data;
	data.reserve(2 + static_cast<size_t>(w) * static_cast<size_t>(h));
	data.push_back(w);
	data.push_back(h);
	for (size_t i = 0, n = static_cast<size_t>(w) * static_cast<size_t>(h); i < n; ++i)
		data.push_back(static_cast<long>(argb[i]));
	XChangeProperty(dpy, window, prop, XA_CARDINAL, 32, PropModeReplace,
	                reinterpret_cast<const unsigned char*>(data.data()), static_cast<int>(data.size()));
	XFlush(dpy);
}

double X11_WindowRefreshHz(Display* dpy, unsigned long window)
{
	if (!dpy || !window)
		return 0.0;
	XWindowAttributes wa{};
	int rx = 0, ry = 0;
	Window child = None;
	if (!XGetWindowAttributes(dpy, window, &wa) ||
	    !XTranslateCoordinates(dpy, window, RootWindow(dpy, DefaultScreen(dpy)), 0, 0, &rx, &ry, &child))
		return 0.0;
	const std::vector<LinuxMonitor> mons = Enumerate(dpy, X11Libs_Get(dpy), false);
	const int i = X11_MonitorAt(mons, rx + wa.width / 2, ry + wa.height / 2);
	return i >= 0 ? mons[static_cast<size_t>(i)].refreshHz : 0.0;
}
