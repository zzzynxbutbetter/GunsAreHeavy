#pragma once

// Zeroes the Cinematic Reloads blur imagespace instance during ADS reloads only.
// See ARCHITECTURE.md#ReloadBlurOverride.
namespace ReloadBlurOverride
{
	// Detects the Cinematic Reloads plugin once data is loaded; Tick() is a no-op without it.
	void Install();

	// Call once per game-thread frame.
	void Tick();
}
