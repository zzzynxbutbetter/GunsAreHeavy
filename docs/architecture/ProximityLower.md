# ProximityLower (`src/ProximityLower.h`, `src/ProximityLower.cpp`)

Forward raycast (plus a friendly/neutral-NPC distance check) drives a spring-smoothed `lowerFactor` that
blends the weapon toward a lowered pose; also drives `LoweringBlock` and input blocking. Groups: Core,
Distances, Spring, Rifle Pose, Pistol Pose, Water Raise Blend. No Scaling group (no weight/fatigue/SPECIAL
scaling). Pistol pose: `PistolPoseOverride.md`. Steep-pitch ground/water/flat-surface exclusion:
`PitchLeveling.md`.

- **Simulate Wall / NPC Proximity** are mutually exclusive and replace the detected factors with a forced 1.0
  on one channel (0 on the other, so the NPC toggle selects the NPC spring). The raycast and NPC lookup are
  bypassed, but the gates that force the weapon up (ADS, sprint, relaxed lowering, fire suppression) still
  zero the target afterward. The overlay's debug path mirrors it.
- **Simulate Fast Raise is an edge latch, not a level condition:** turning the active simulation OFF while it
  is on sets `s_fastRaiseActive` directly (`OnSimProximityChanged`). `Tick()` clears it once `lowerFactor`
  settles; safe here because the latch happens at the START of a raise (`lowerFactor ≈ 1`), unlike an enable
  edge (see the `CrouchLower.md` reset-condition lesson).
- **Simulate Pistol Pose / Simulate Water Raise** force `isPistol` (even with Use Pistol Pose off) and
  `rf = 1`, and start a simulated wall lowering if none is running (a pose is only visible while lowered).
- **Distance pairs self-correct** (`KeepObstacleMaxAboveMin` etc.): genuine ranges (`ProximityFactor` divides
  by their difference); each slider pushes its sibling to keep Min ≤ Max via direct `.value` writes.
- **Runtime derivations:** degree→radian and `kNoHit` (= `kMaxDist`) are computed at use (`NoHit()`,
  `DegToRad` in `GetNodeContribution`).
- **Bounds:** `kMaxDist` and `kFriendlyMaxDist` `hardMin = 1` (`kMaxDist` is also the ray length); spring
  K/damping `hardMin = 0` (feed `CriticalDamping`'s `sqrt`); `kPowerCurveExponent` `hardMin = 0` (a negative
  exponent on a base approaching 0 blows the target up). Pose angles/translations unbounded.

## Button-toggled use of the pose

`RelaxedLower`'s "Use Proximity Lowered Pose" drives this feature's spring to 1, even with `kEnabled` off. See
`RelaxedLower.md`.
