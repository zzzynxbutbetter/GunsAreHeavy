#pragma once

// Hides the HUD crosshair during ADS reloads only. See ARCHITECTURE.md#CrosshairHide.
namespace CrosshairHide
{
	// Installs a MinHook on HUDCrosshair::UpdateCrosshairAlpha.
	void Install();
}
