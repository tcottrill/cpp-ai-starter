// SPDX-License-Identifier: MIT
#pragma once
#include <Windows.h>
#include <cstdint>

void UIPlatformWin32_Install(HWND window, HCURSOR gameCursor);
void UIPlatformWin32_Shutdown();
HCURSOR UIPlatformWin32_Cursor(HCURSOR gameCursor);
uint32_t UIPlatformWin32_KeyMods();
