#pragma once

#ifdef GUNSAREHEAVY_OVERLAY
namespace DebugOverlay
{
	// Install the D3D11 present hook and ImGui context.
	// Must be called from F4SEPlugin_Query (before the game creates its D3D device).
	void Install();
}
#endif
