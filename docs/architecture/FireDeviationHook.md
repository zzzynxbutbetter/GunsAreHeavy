# FireDeviationHook (`src/FireDeviationHook.cpp`)

MinHook on the engine's projectile launch. Per-shot effects run once per frame, because all pellets
of a shotgun blast launch in the same frame; the first pellet's `origin` (camera world position) is
the shared base, so shotguns that spread each pellet's engine origin (e.g. Munitions Ballistics)
don't diverge into a "candy-cane" muzzle. The fire counter increments before the first-person-only
gate, since that gate guards only the deviation work, not whether a shot happened.

## Launch origin

The origin is set absolutely to `shotCameraPos + CameraHooks::GetMuzzleCamRelRenderPos()`, the rendered
muzzle's offset from the true eye. That offset is scaled by `1 - s_adsOriginBlend` (a ~0.35 s critically
damped spring toward the ADS state), so in ADS the shot starts at the camera: a barrel lower than the eye
no longer fires into the ground or nearby cover.

**"Fire From Muzzle in ADS"** (`Misc::kMuzzleOriginInADS`, Miscellaneous > Ballistics, **off by default**)
forces the scale to 1, so shots keep leaving the muzzle in ADS. It bypasses the blend at the point of use
rather than changing the spring, so toggling mid-aim snaps the origin (nothing visible: only the projectile
origin and `WaterRaise`'s muzzle probe read this offset). Unverified in-game until retested.

## "Physicalized Ballistics: Enabled" (`Misc::kPhysicalizedBallistics`, default on)

Miscellaneous > Ballistics. Off returns right after the per-shot effects (recoil, fire suppression, jitter,
fidgets, DoF pulse) and before the origin override, angle deviation and cone-of-fire removal, so weapon handling
is unchanged and only the projectile is vanilla. The fire counter still increments. "Fire From Muzzle in ADS" is
grayed while off.
