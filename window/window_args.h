#pragma once
// ===========================================================================
// window_args.h - generic window command-line flags. No platform headers.
//
//   -fullscreen / -windowed
//   -width N  -height N      client size in physical pixels
//   -nocenter                place at the work area's origin
//   -aspectwindow            largest window of the configured aspect that fits
//   -aspect N:M              same, with this aspect
//   -monitor N               1 = primary; clears any monitor id
//   -monitorid ID            stable device id (see monitor_select)
//   -clip / -noclip          cursor confinement; -noclip is final for the run
//   -disableNC               Windows 11: no non-client rendering
//
// A program's own flags are its own business: parse them separately.
// ===========================================================================
#include "sys_window.h"

// Applies the flags above found in argv[1..argc-1], left to right. Arguments
// it does not know, and flags with a missing or invalid value, are skipped.
// Returns how many flags it applied.
int WindowArgs_Apply(WindowConfig& config, int argc, const char* const* argv);
