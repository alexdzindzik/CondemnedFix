#pragma once

#include <windows.h>

namespace CondemnedFix::SaveFix {

void Init(HMODULE exeModule);
void OnModuleLoaded(HMODULE module, const char* moduleName);

} // namespace CondemnedFix::SaveFix
