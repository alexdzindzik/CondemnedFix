#pragma once

namespace CondemnedFix::XInputFix {

void Init();
void Poll();
void Shutdown(bool processTerminating);

} // namespace CondemnedFix::XInputFix
