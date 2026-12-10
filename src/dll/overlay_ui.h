#pragma once

#include <atomic>

namespace winegod::ui {

// Configures ImGui dark theme and loads Chinese system font (call once after ImGui::CreateContext).
void SetupStyleAndFonts();

// Renders the in-game floating panel.
void RenderOverlay(const char* backendName);

bool IsOverlayVisible() noexcept;
void ToggleOverlayVisible() noexcept;

} // namespace winegod::ui
