# LookInertia (`src/LookInertia.cpp`, `src/LookInertia.h`)

Viewmodel/world-camera look lag with two modes plus a live ADS blend.

- **Conventional:** illusion-only. Only the *viewmodel* camera lags the true look direction, via a
  yaw/pitch rotation spring whose output orbits the weapon around the real `Weapon` node
  (`InertiaUpdate::GetOrbitedRotation` → `MathUtils::OrbitAroundPivot`). World untouched. Rotation-only:
  the orbit already gives genuine pivot displacement (an older camera-pivot mechanism needed a translate;
  removed as redundant).
- **Bodycam:** the opposite architecture: the *world* camera is genuinely delayed (a handheld rig holding
  its orientation from `inputDelay` seconds ago, spring-releasing the hold gap). The viewmodel gets the
  exact inverse composed on so it stays locked to raw mouse input. Roll ("bank into the turn") is a
  separate rate-driven spring, uncoupled from the undershoot lag.
- **ADS blend:** `kBodycamInADS` blends a Conventional base toward Bodycam's feel while aiming via
  `s_bodycamBlendWeight` (critically damped 0..1 spring). Both branches tick in parallel whenever the blend
  is armed, even at w=0, so Bodycam's delay buffers are warm at ADS start. Targets are computed from each
  branch's own state (Conventional positive sign, Bodycam negated), not lerped as raw values. The blend
  reads the **live `kBodycam*` tunables** (the old fixed `kBodycamDefaults` struct is gone), so editing
  Bodycam values changes the blend feel too.

## Bodycam hold envelope: pos/neg split

A single signed spring for "hold then decay toward live" deadlocks on reversal: the same-sign gate that
stops a fast attack sweeping across zero to an opposite-sign target also blocks new-direction accumulation
until the old release decays. Two independent non-negative envelopes (`offset = pos - neg`) fix it: a
reversal lets the new envelope attack from 0 while the old one releases on its own schedule. Attack is a
fast one-pole EMA (`kHoldAttackTau = 0.01f`); only the shrinking side uses spring K/C decay.

## Viewmodel smoothing spring (`s_bodycamViewYaw/Pitch`)

The raw hold-gap offset feeds two consumers with different noise tolerance. `GetStanceLagContribution`
composes it onto the stance proxy as a zero-arm self-rotation (world camera: noise imperceptible);
`GetNodeContribution` pivots the viewmodel around the live weapon node, a nonzero arm that turns the same
angular noise into visible position jitter. The offset is built from unfiltered angle deltas
(`s_unwrappedYaw/Pitch`), not `velocitySmoothingTau`'s smoothed velocity (that only feeds roll and the
stiffness-velocity signal), so smoothing at the source would delay the world camera's hold gap too. So
`GetNodeContribution`'s Bodycam yaw/pitch gets its own critically-damped spring (`viewmodelSmoothingK`): a
2nd-order filter attenuates high-frequency noise more steeply per unit delay than a 1-pole EMA, with no
effect on the world camera.

## ADS fade and blend weight: dedicated springs

`s_adsFade` and `s_bodycamBlendWeight` use their own critically damped spring toward a binary target
(~0.35s settle), independent of the main lag spring's weight/fatigue-scaled stiffness, so ADS transition
speed doesn't depend on how the main spring is tuned. (`LeanPositioning` uses the same pattern with its own
`kAdsFadeSpringK`, default 50.)

`s_adsFade` targets the active mode's ADS multiplier (`kBodycamAdsMult` in native Bodycam,
`kConventionalAdsMult` otherwise). The ADS-blend Bodycam branch skips the fade and applies `kBodycamAdsMult`
directly, since its output only blends in while ADS. Before this was split, `s_adsFade` always targeted the
Conventional multiplier, so in native Bodycam the grayed-out Conventional slider applied and the Bodycam one
didn't.

## Mode-specific scaling

- **Bodycam uses Agility, Conventional uses Strength.** Bodycam moves the real world camera on a simulated
  rig delay, a dexterity trait. Bodycam's armor term reads TOTAL armor weight (`GetTotalArmorWeightLerp`),
  Conventional reads arm-armor weight; Bodycam's `ArmArmorWeightPenaltyFrac` is fed total armor despite the
  name. Other drivers are identical between modes except combat pressure.
- **Combat pressure flips sign.** A PENALTY in Conventional (more sway, softer spring: "shaky under
  pressure" for an illusion), a BONUS in Bodycam (less swing, stiffer: reads focused/agile under fire).
- **Weapon/arm-armor split** (`WeaponWeightPenaltyFrac`/`ArmArmorWeightPenaltyFrac`, each with a Simulate
  toggle) in all four Scaling groups (`ComputeConvMagInputs`/`ComputeConvStiffInputs`/
  `ComputeBodyMagInputs`/`ComputeBodyStiffInputs`).

## Bodycam velocity-driven stiffness

Bodycam's premise is a rig reacting to how it's moved: sluggish settle after a slow drift, snapping back
after a fast whip-pan. Unlike every other stiffness driver (penalty/bonus from 1.0), this one is
**baseline-at-reference**: `springK`/`pitchSpringK`/`rollSpringK` are already correct at
`velocityStiffnessRefSpeed`, and *slower* input is penalized (the reverse would make ordinary play feel
undertuned). Bodycam-only (no `kConventionalX` counterpart, like `inputDelay`/`rollGain`/
`viewmodelSmoothingK`/`rollSpringK`).

- **Pow curve, not `LinearPenaltyKMult`.** `max(floor, 1 - frac*x)` needs `frac` near 1.0 to reach the
  low floor (0.02), so the clamp pins stiffness at the floor across most of the range then ramps sharply
  (reads as a switch). `velocityMult = Lerp(floor, 1.0, pow(velocityLerp, stiffVelocityCurveExp))`
  (`velocityLerp = InverseLerp(0, refSpeed, s_velMagSmoothed)`) is continuous and monotonic.
  `stiffVelocityCurveExp` (2.0): >1 eases in, <1 eases out, 1 is straight.
- **Excluded from `rollSpringK`:** `velocityMult` only multiplies `effectiveK`/`effectivePitchK`. Roll is
  already rate-driven and gated on yaw velocity via `rollGain`/`maxRollAngle`; gating its stiffness on the
  same signal would double up.
- **Own filter for the stiffness signal (`s_velMagSmoothed`).** Feeding `hypot(s_yawVelSmoothed,
  s_pitchVelSmoothed)` (effectively unfiltered since `velocitySmoothingTau` is 0.001) straight into `K`
  produced an on/off snap-to-zero: `IntegrateAxis`'s `accel = k*(target-offset) - c*velocity` assumes
  quasi-static `k`/`c`, so a brief uptick mid-release spiked `K` for one frame, snapping the offset to zero.
  One shared slower tau (0.05–0.15) can't work: slow enough to avoid the spike is too slow for a short
  flick to reach its true peak. So an **asymmetric attack/release filter** (same idiom as `kHoldAttackTau`):
  `velocityStiffnessAttackTau = 0.03` rising, `velocityStiffnessReleaseTau = 0.15` falling, updated once per
  `Tick()` in the Bodycam branch before `GetBodycamStiffnessScale`.

## Sign conventions

`MathUtils::GetCameraRotationMatrix(roll, pitch, yaw)` takes that order, not alphabetical. In
`GetStanceLagContribution` the Bodycam yaw/pitch args are *negated* relative to `GetNodeContribution`'s
Conventional sign: on the viewmodel-only camera a given sign reads as "the weapon lags"; composed onto the
world camera via the stance proxy with nothing to contrast against, the same sign reads as "the world
overshoots", so negating makes it undershoot (lag). Roll is unaffected.

## Menu

- Mode is a `Kind::kSwitch` (`kUseBodycamMode`, two buttons: "Conventional"/"Bodycam-style"), never grayed.
  Conventional groups: `.isEnabled = [] { return !kUseBodycamMode.value; }`; Bodycam groups:
  `return kUseBodycamMode.value || kBodycamInADS.value;`; `kBodycamInADS` itself is gated on
  `!kUseBodycamMode` (native Bodycam always uses its own tunables).
- **Bodycam has no Rotation Gain.** Its target is the hold gap, not gain × look speed, and the gap is
  roughly look speed × `kBodycamInputDelay`, so Input Delay already sets lag size. A `kBodycamRotGainDeg`
  slider existed but was never read, and was removed rather than wired in as a gap multiplier.
- Bounds: `hardMin=0` on spring K/damping and `MaxAngle`/`MaxRollAngle`; `hardMin=0.01` on
  `VelocityStiffnessRefSpeed`; tau fields and `StiffVelocityCurveExp` unbounded (guarded inline:
  `max(tau, 0.001f)`, `max(exp, 0.01f)`); fracs via `LinearPenaltyKMult` unbounded, raw `(1∓frac*x)` get
  `hardMax=1`/`hardMin=-1`. See `TunableRegistry.md`.
