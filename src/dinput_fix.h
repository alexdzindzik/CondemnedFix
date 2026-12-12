#pragma once

#include <dinput.h>

namespace CondemnedFix::DInputFix {

HRESULT HandleDirectInput8Create(
    HRESULT realResult,
    REFIID riidltf,
    LPVOID* ppvOut
);

void Shutdown();

} // namespace CondemnedFix::DInputFix
