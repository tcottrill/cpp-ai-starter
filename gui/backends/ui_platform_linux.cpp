// SPDX-License-Identifier: MIT
#include "ui_platform_linux.h"
#include "ui_platform.h"

// The portable default of ui_platform.cpp is exactly the Linux behaviour for
// now (in-memory clipboard, no cursor change, 0.5 second double-click), so
// this installs it under the Linux name instead of copying the class.
// UIPlatform_Set(nullptr) restores that default and drops any adapter that was
// installed before.
void UIPlatformLinux_Install()
{
    UIPlatform_Set(nullptr);
}
