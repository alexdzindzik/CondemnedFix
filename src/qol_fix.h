#pragma once

#include <windows.h>

namespace CondemnedFix::QoLFix {

void ApplyExePatches(HMODULE exeModule);
void ApplyGameClientPatches(HMODULE gameClientModule);
void OnSoundDriverLoaded();

} // namespace CondemnedFix::QoLFix
