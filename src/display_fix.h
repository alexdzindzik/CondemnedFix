#pragma once

#include <windows.h>

namespace CondemnedFix::DisplayFix {

void InstallExeHooks(HMODULE exeModule);
void OnGameClientLoaded(HMODULE gameClientModule);

} // namespace CondemnedFix::DisplayFix
