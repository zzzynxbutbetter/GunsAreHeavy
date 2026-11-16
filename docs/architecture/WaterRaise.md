# WaterRaise (`src/WaterRaise.h`, `src/WaterRaise.cpp`)

Lifts and levels the viewmodel when the muzzle/grip nears the water surface, as a camera-space translate/
rotate contribution (never touches a skeleton node; collected by `InertiaUpdate::GetProceduralTransform`/
`GetOrbitedRotation` into `CameraHooks.cpp`'s `s_procTranslate`/`s_procRotate`, like `SpeedLower`/
`CrouchLower`/`ProximityLower`).

## Why `s_raiseZ` gates on the "Weapon" node but `s_levelFactor` chases the muzzle

The real "Weapon" bone is only a fixed orbit pivot elsewhere; WaterRaise's correction never moves it. That
makes it useless as a cumulative feedback target (an earlier version tried it and `s_raiseZ` climbed without
bound) but right as a direct, non-cumulative gate: its live clearance reads "does the grip clear the water
right now". The muzzle is the only quantity that responds to both channels, so `s_levelFactor`'s closed-loop
deficit is measured against it.

## One spring, two channels

`s_raiseZ` (Z translate, unbounded) and `s_levelFactor` ([0,1] rotation blend) step through the same
`MathUtils::StepSpring()` with the same K/damping, so they move with identical timing but keep separate
state (different units, different caps). Splitting the channels' *targets* (node vs. muzzle) while sharing
the *dynamics* yields three emergent behaviors (level-only, Z-only, both) with no branching, and avoids a
raise/lower oscillation the first version had when rotation derived directly from a near-instant step
function of `s_raiseZ`.

**Remaining 5 DOF** (roll/pitch/yaw/translate-X/Y) scale by a factor *derived* from `raiseZ`
(`clamp(raiseZ / kRaiseZFullPoseRange, 0, 1)`), so they can't desync. External systems (`RelaxedLower`,
`InputBlockHooks`, `CQBAiming`, `ProximityLower`'s pose) read it via `GetRaiseFactor()` to decide when
WaterRaise dominates; `CrouchLower` and `ProximityLower`'s raycast ground/water exclusion use `IsActive()`.

**`Tick()` calls `Reset()` while `!kEnabled`** so these getters read zero (it used to return without
resetting, leaving input blocking and PitchLeveling's water suppression engaged at their last values).

## World-space basis

Use the true world camera position (`RE::PlayerCamera`'s `cameraRoot`), never the first-person skeleton's
"Camera" bone: that bone is camera-relative *render* space (re-centered each frame for float precision),
not a world coordinate. Mixing them sent `s_raiseZ` to several thousand units.

## Level-correction composition

`levelCorrection` (look-down counter-rotation) is the outer (left) factor relative to the raise pose, as
close to the outermost operator among WaterRaise's terms in the orbited chain as possible. The chain is
otherwise small-angle perturbations, so this is visually right though not exact at extreme look-down.

**Reconciling with PitchLeveling:** both are pitch-leveling corrections matrix-multiplied at
`InertiaUpdate::ComputeOrbitedRotationNoJitter`, so ungated they'd compound. `PitchLeveling` backs off
(see `PitchLeveling.md`) because WaterRaise's is functional (muzzle clear of water). WaterRaise exposes
`GetLevelCorrectionRad()` (`s_downPitch * s_levelFactor`, isolated from the raise-pose tilt) for that
comparison and is never suppressed in return.

## `kInputBlockThreshold`

One threshold gates several dominance behaviors: ADS/Sprint input is blocked and an active ADS/Sprint
force-ended (Sprint also cleared directly in `Tick()`: a persistent toggle flag, unlike ADS's per-frame held
state), `RelaxedLower` is forced to GunUp, and manual GunDown is refused. `hardMin = 0.001`: zero would block
aiming permanently.

## Menu page "Water Raise"

Groups Core, Raise Pose, Spring.

- Stays hardcoded: the -0.5 unit floor on `s_raiseZ` and the 0.05 thresholds in `IsActive()`.
- Angles are authored in degrees (`kRaise{Roll,Pitch,Yaw}AngleDeg`) and converted with `DegToRad` at use.
- **Simulate Water Raise** (`kSimWaterRaise`) overrides `zTarget` with `kRaiseZFullPoseRange` and
  `levelFactorTarget` with 1 right after `ComputeMeasurements()`, so everything downstream (springs, input
  blocking, sprint cancel, ProximityLower suppression) behaves as if fully submerged (level correction still
  scales with the real look-down pitch). It is hold-style (blocks ADS/sprint), so
  `ReleaseWaterRaiseSimIfActive` releases it on popout close and main-panel close.
  `ProximityLower::kSimWaterRaise` is a separate, unrelated toggle.
- Bounds: `kRaiseZFullPoseRange` `hardMin = 0.01` (`raiseZ / range`); `kSpringK`/`kDampingRatio`
  `hardMin = 0`; clearance target and gain `hardMin = 0`.
