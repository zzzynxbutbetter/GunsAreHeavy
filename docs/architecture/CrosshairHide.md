# CrosshairHide

Hides the HUD crosshair while an ADS reload is in progress. The engine treats the player as hip-firing
during these reloads, so it shows the crosshair again; the mod simulates ADS and wants it gone.

## Mechanism
- `HUDCrosshair::UpdateCrosshairAlpha` (REL::ID 807159) compares the global alpha setting
  (REL::ID 314013, almost certainly `fCrosshairAlphaPercent`) with the widget's cached alpha at `+0x628`,
  clamps it, and calls `SetAlpha` on the display object. It is called from `UpdateDisplayObject`.
- A MinHook on that function sets the global to 0 for the duration of the call while
  `ReloadADSHold::IsActive() || IsLingering()`, then restores the exact value it read. The setting is never
  left modified, so an options-menu change mid-reload is not clobbered.
- The widget re-applies the real alpha on the first update after the hold ends (cache mismatch).

Confirmed in-game: the crosshair is hidden during ADS reloads and returns afterwards.

## Unverified (hypotheses until retested in-game)
- Whether `UpdateDisplayObject` runs every frame; if not, hide/show could lag the hold state.
- Whether the alpha change snaps or fades on screen.
- Interaction with crosshair-replacement / HUD mods that bypass this alpha path.

## Rejected alternatives
- `SetWidgetDisplayEnabled(false)` on the `HUDCrosshair` instance: needs the instance found through
  `HUDMenu`'s component array, offsets not confirmed, more fragile.
- Writing the global from a per-frame tick: breaks if the user changes the option mid-reload.
