// display_refresh_win32.cpp -- Win32 implementation of display_refresh.h.

#include "display_refresh.h"

#include <Windows.h>
#include <cwchar>
#include <vector>

double Display_QueryRefreshHz(void* nativeWindow)
{
    // The window's monitor right now, matched by its current GDI source name
    // (resolved fresh each call, so renumbering after a driver re-enumeration
    // cannot point us at the wrong monitor).
    HMONITOR mon = MonitorFromWindow(static_cast<HWND>(nativeWindow), MONITOR_DEFAULTTONEAREST);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) return 60.0;

    // Exact rational rate of the active path driving that source.
    UINT32 pathCount = 0, modeCount = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) == ERROR_SUCCESS)
    {
        std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
        std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
        if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(),
                               &modeCount, modes.data(), nullptr) == ERROR_SUCCESS)
        {
            for (UINT32 i = 0; i < pathCount; ++i)
            {
                DISPLAYCONFIG_SOURCE_DEVICE_NAME src{};
                src.header.type      = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
                src.header.size      = sizeof(src);
                src.header.adapterId = paths[i].sourceInfo.adapterId;
                src.header.id        = paths[i].sourceInfo.id;
                if (DisplayConfigGetDeviceInfo(&src.header) != ERROR_SUCCESS) continue;
                if (wcscmp(src.viewGdiDeviceName, mi.szDevice) != 0) continue;

                const DISPLAYCONFIG_RATIONAL r = paths[i].targetInfo.refreshRate;
                if (r.Numerator != 0 && r.Denominator != 0)
                    return (double)r.Numerator / (double)r.Denominator;
            }
        }
    }

    // Integer fallback (0/1 mean "hardware default").
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    if (EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1)
        return (double)dm.dmDisplayFrequency;

    return 60.0;
}
