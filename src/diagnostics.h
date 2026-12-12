#pragma once

#include <windows.h>

namespace CondemnedFix::Diagnostics {

void InstallHooks(HMODULE exeModule);
void InstallExceptionHandler();
void Shutdown();

} // namespace CondemnedFix::Diagnostics
