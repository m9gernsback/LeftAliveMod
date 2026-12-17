#pragma once

namespace hooks {

// Creates a temporary D3D11 SwapChain to locate Present & ResizeBuffers vtable addresses
// and hooks them via MinHook to render the Dear ImGui overlay.
bool InstallDx11Overlay();
void UninstallDx11Overlay();

bool IsOverlayVisible();
void SetOverlayVisible(bool visible);

}  // namespace hooks
