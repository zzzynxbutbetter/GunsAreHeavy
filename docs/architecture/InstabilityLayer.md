# InstabilityLayer (`src/InstabilityLayer.h`, `src/InstabilityLayer.cpp`)

A reactive three-oscillator wobble (faster than `FatigueOscillator`'s breathing sway: roll/pitch/yaw
default 1.4/1.15/1.02 Hz vs. 0.50/0.35/0.35, no breathing-plateau warp, no random drift) that engages
only when other systems are genuinely moving the weapon. It never free-runs.

## Two-source external-motion signal

Two additively combined sources feed the reactive gate; deltas sum before computing external speed.

1. **World-camera swing** (`CameraHooks::GetWeaponNodeCamRelRenderPos`/`GetBarrelPoseDeviation`: weapon
   node vs. the viewmodel skeleton's "Camera" NiNode, the real world-visible camera). Captures
   animation-driven swing at full strength because the systems that smooth the separate viewmodel-only
   camera (`SprintTransition`, ADS follower, `RelaxedLower`, `ReloadADSHold`) never touch it.
   **Gated, not continuous**: it accumulates only while one of five systems is mid-effect (`ClipSpeed`
   draw/sheathe/chamber/reload, `RelaxedLower::IsTransitioning()`, `ReloadADSHold::IsActive() &&
   !IsInBeginTransition()`, `SprintTransition::IsTracking()`, `CameraHooks::IsADSTracking()`), so
   ordinary locomotion/turning never contributes. `ReloadADSHold`'s masking-only windows
   (`IsInBeginTransition()`, `IsLingering()`) are excluded: they're full-negation windows that would leak
   their own masking as motion. Per-frame weight = the largest weight among open gates (one
   undifferentiated delta); `ClipSpeed` has three weights (draw+sheathe, chamber, reload).
2. **Direct-read systems' own contribution**, read from their APIs, never from either camera: CQBAiming,
   WeaponDrift, Flinch, Explosion (own accessor/weight, separate spring channel), SpeedLower, CrouchLower,
   LeanPositioning, LookInertia, PitchLeveling, ProximityLower, JumpImpulse, StrafeRoll, WaterRaise. All
   purely viewmodel, never reach source 1. **Ungated**. Each is scaled by its own `kWeightXxx` first,
   because naturally large motion (CQB's fixed pose) would otherwise dominate the shared amplitude
   threshold over subtle ones (Flinch's near-miss).

Permanently excluded from both: `AdrenalineJitter`, `FatigueOscillator`, `ProcRecoil`, `WetShiver`
(`ProcRecoil`'s animation-driven muzzle climb reaches source 1 only in a gated window, further suppressed
by the fire gate). The ADS follower's steady-state offset is excluded from source 2 (only its transition
gates source 1), like Sprint/`RelaxedLower`/`ReloadADSHold`'s held offsets.

Both seed on their first frame after `Install()`/`Reset()` (source 2 via `s_directReadSeeded`); source 1
also re-seeds every frame its gate is closed. Source 2 used to start from identity, so the first `Tick()`
after a reset read any held direct-read pose (CQB, crouch, lean) as a one-frame external-speed spike.

## Layered suppression

- **Stance/lean:** `stanceProxy` is injected upstream of the "Camera" bone so its motion reaches the real
  camera and shows up in source 1. `CameraHooks::IsStanceTransitionActive()` gates the transition window;
  `GetSmoothedLeanRollRad()` is diffed and subtracted from the delta's roll for continuous leaning.
- **Firing:** fire-animation swing is genuine source-1 motion, but reacting to it stacked disruptively on
  recoil/flinch. Gated via `RaiseSuppression::IsFireSuppressActive()` (re-arms per shot, so closed for a
  whole auto burst), **released early** when `ClipSpeed::IsChamberActive()` sees a live chamber clip;
  otherwise manual-cycling weapons (bolt/lever/single-action) had the chamber clip's world-camera swing
  suppressed for nearly its whole duration.

## Rotation deltas: matrix transpose-multiply, not Euler subtraction

`curEuler - prevEuler` is a valid small-rotation approximation only near identity. A large held rotation
in the shared reference (a big lean, CQB's -35° pose) makes the decomposition nonlinear and can suppress
or distort real small motion. `MatMul(Transpose(prev), cur)` cancels the common orientation and leaves
the genuine delta (same pattern as `CameraHooks`' ADS-follower baseline). Lean's frame-to-frame roll
change stays a scalar subtraction (always small).

## Weights and player-state scaling

Each direct-read system is scaled by its weight (1 unchanged, >1 exaggerates, <1 damps, 0 disables it for
this layer only). `ComputeMagnitudeMult`/`ComputeTauMult` mirror `ClipSpeed::TuningParams`' contributor
set as a **sum** `1 + Σ penalty·x − Σ bonus·x` (not a per-term product), unclamped, applied to oscillator
magnitude and amp-smoothing tau: bonuses (STR/crouch/power armor) can push below base, penalties
(weight/speed/fatigue/limb/combat pressure) above, with no ceiling.

**`kWeightCrouchLower` compensation.** `kMagCrouchBonus` scales the *whole* oscillator, not per
contributor, so it can't be excluded from `CrouchLower`'s held contribution (same crouching span); that
would suppress it twice. `Tick()` applies a runtime-only `1 / max(1 - kMagCrouchBonus, 0.01)` on top of
the configured weight, derived live so it tracks retuning. `kWeightCrouchLower` itself must stay at its
plain value with no compile-time bump baked in, or it double-counts.

## Oscillator shape

Three independent phases/frequencies (`s_phaseRoll/Pitch/Yaw`, `kOscFreqRoll/Pitch/Yaw`, yaw 1.02 Hz), plain
`sin` of each phase. The old roll/yaw shared phase (`cos(phase1)` for yaw) coupled them, same bug as
`FatigueOscillator`. **Deliberately not ported** from `FatigueOscillator`: breathing-phase warp and
per-axis drift jitter (specific to AP-driven "breathing"); reconsider drift jitter if the motion reads
too metronomic. `s_oscTrans` is pinned to `{0,0,0}`: the old local `pivot - R*pivot` translate was
redundant with, and axis-mismatched against, the centralized orbit (see `FatigueOscillator.md`). Not yet
confirmed in-game that removing it changed nothing visible.

## Tunables

- No cached `Params`; every field read live off its `GAHTunable`. Two independent ground-truth-isolation
  pools: Scaling (Magnitude) and Scaling (Tau).
- **`kSimMaxOscillation`** forces the amplitude-smoothing target to 1.0 every frame (bypasses the external
  speed signal) to preview the oscillator's shape/frequencies without triggering other systems.
- **Per-Weighting `kSimWeight<X>` toggles** (transient, `.inlineWithPrevious`): while `kSimMaxOscillation`
  is on they apply that system's configured *weight number* as a multiplier on the max-amplitude preview,
  combined across active toggles via `(std::max)` (same idiom as `animWeight`). They preview the weight
  itself, not that system's real motion, and are a no-op (`weightingSimMult = 1.0f`) unless
  `kSimMaxOscillation` is on.
- **Rejected earlier: suppress each system's real motion while another's simulated motion is previewed.**
  Only 3 of 20 weighted systems (ADS Transitions `kSimHoldAim`, CQB `kSimTogglePose`, CrouchLower
  `kSimCrouchPose*`) expose a persistent "currently simulated" flag; 6 have only one-shot buttons whose
  motion is indistinguishable from real once triggered, and 11 weren't converted. So InstabilityLayer
  reacts the same to real and simulated motion.
- Bounds: see `TunableRegistry.md` (Scaling groups are sums, so each is classified by sign; most bounds
  were later removed after tracing the consumer).
