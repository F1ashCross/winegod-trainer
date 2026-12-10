#pragma once

namespace winegod::overlay {

// Installs DXGI Present/ResizeBuffers hooks (and D3D12 ExecuteCommandLists hook if D3D12 is available).
// Assumes MH_Initialize() has already been called.
bool Initialize();

// Disables hooks and releases owned GPU/ImGui resources on process shutdown.
void Shutdown();

} // namespace winegod::overlay
