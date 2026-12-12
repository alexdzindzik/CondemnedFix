#pragma once

#include <windows.h>

namespace CondemnedFix::WindowFix {

void InstallHooks(HMODULE exeModule);
void ApplyEngineFocusPatches(HMODULE exeModule);
void EnableDpiAwareness();
void ApplyBorderlessStyle(HWND hwnd);
void SetGameHwnd(HWND hwnd);
HWND GetGameHwnd();
bool GetMonitorRectForWindow(HWND hwnd, RECT* outRect);

} // namespace CondemnedFix::WindowFix
