# PitchLeveling (`src/PitchLeveling.h`, `src/PitchLeveling.cpp`)

Counter-rotates the viewmodel's pitch back toward level once camera pitch leaves a deadzone
(`kPitchWindowDeg`), ramping as pitch approaches the look clamp (`kMaxPitchAngleDeg`). Open-loop (the spring
chases the pitch ramp directly; unlike `WaterRaise`'s closed-loop `s_levelFactor`, no current + deficit
feedback), driven by camera pitch, symmetric up/down.

- **`kMinFollowFrac`** caps how far leveling can *ever* pull the weapon (not how strong the pull is), the
  same contract as `ReloadADSHold::kReloadHold_SustainFrac`. 1.0 = no effect at any angle; 0.0 = full ramp
  can pull to world level.
- **Fully suppressed (not scaled down) during** ADS (sight alignment must never be auto-corrected),
  movement (counter-strafe reversal, crouch just started) and fire (recoil pushes camera pitch like a
  deliberate look; leveling would fight recoil recovery mid-string).

## Reconciling with WaterRaise

`WaterRaise` has its own look-down-only correction (`levelCorrection`) near water (see `WaterRaise.md`);
both would compound at their shared composition site. `ComputeTarget()` compares its would-be correction
magnitude to `WaterRaise::GetLevelCorrectionRad()` each frame and **fully suppresses itself** (same idiom as
the gates above) when WaterRaise's is `>=`. WaterRaise's output is untouched (its correction is functional:
keeping the muzzle clear of water). The residual double-application when PitchLeveling's is larger is minor
because WaterRaise's is small then by construction.

## Steep-pitch exclusion for ProximityLower

Once the un-sprung pitch ramp (`ComputeRamp()`, the deadzone/`SmootherStep01` curve) reaches
`kProximityExcludeGroundRampThreshold`, `ProximityLower`'s raycast drops terrain and water from its
collision mask (`ShouldExcludeGroundFromProximity()`), the same pair `WaterRaise::IsActive()` excludes. The
ramp is used (not a raw degree threshold) so it tracks the same curve PitchLeveling engages on. It is
evaluated **unsuppressed**: ADS/movement/fire/water suppression only gates the *correction*, not whether the
ray should ignore ground. Without it, looking sharply at open ground/water reads as "near an obstacle".

- **Floor/ceiling hits are dropped too.** Floors, roads, slabs and ceilings are ordinary static objects, so
  the layer mask didn't cover them. While the exclusion is active, `ProximityLower::DoRaycast()` discards
  hits with near-vertical normals (`|normal.z| >= 0.7`, `kFlatSurfaceNormalZ`, from
  `RaycastUtils::GetLastHitNormalZ()` = `hknpCollisionResult::normal`). Only under the *pitch* trigger.
  **Unverified in-game:** whether the engine populates the normal on this pick path; if it reads 0 the rule
  is inert. The overlay's Proximity entry shows "Hit normal Z" and "(flat surface dropped)".
- `ShouldExcludeGroundFromProximity()` doesn't check `kEnabled`; it relies on `PitchLeveling::Tick()`
  calling `Reset()` while disabled (zeroing `s_currentPitchRad`). Without that reset, disabling while
  looking steeply left the exclusion stuck on.

## Simulate Max Upward/Downward Leveling

These override only `s_currentPitchRad` (to `±kMaxPitchAngleDeg`) and leave ADS/movement/fire suppression
and the WaterRaise compare **live** (unlike `CrouchLower`'s per-factor isolation): previewing "maximum
leveling" is only meaningful under the same gates as a real engagement (e.g. no correction while ADS'd).

- **Mutually exclusive** (Up and Down are opposite signs that can't both apply):
  `SyncSimMaxPitch(a_value, a_isUp)` sets `kSimMaxPitchUp.value = a_value && a_isUp` and
  `kSimMaxPitchDown.value = a_value && !a_isUp` directly. Turning either off clears both. No edge-latch is
  needed (unlike `CrouchLower`'s mirrored pair): the two are never equal while one is engaged.
- **Sign convention: name toggles by the applied correction's direction, not the input that causes it.**
  Leveling counter-rotates against camera pitch (`cameraPitchDeg` positive looking down). The first version
  made `kSimMaxPitchUp` simulate a negative (looking-up) `s_currentPitchRad`, which produced a DOWNWARD weapon
  correction (backwards in-game). `kSimMaxPitchUp` now drives `s_currentPitchRad` positive (Down negative).
  Any future "force a preview of correction direction X" toggle should be named and signed by the
  correction's own direction.
