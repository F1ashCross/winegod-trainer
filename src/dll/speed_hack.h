#pragma once

#include <cstdint>

namespace winegod::speedhack {

// Installs MinHook detours on the Win32 timing APIs and scales the values they return.
// MinHook must already be initialized (MH_Initialize) by the caller.
bool Install();
void Shutdown();

// 1.0 = normal speed. Values are clamped to [0.1, 10.0].
void SetSpeed(float speed);
float GetSpeed();

} // namespace winegod::speedhack
