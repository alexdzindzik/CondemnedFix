#pragma once

#include <windows.h>

namespace CondemnedFix::D3D9Fix {

void InstallHooks(HMODULE exeModule);
void InstallEnginePresentHook(HMODULE exeModule);
void Shutdown();

} // namespace CondemnedFix::D3D9Fix
