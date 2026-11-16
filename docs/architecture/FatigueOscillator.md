# FatigueOscillator (`src/FatigueOscillator.h`, `src/FatigueOscillator.cpp`)

Idle-sway oscillator: three independent roll/pitch/yaw oscillators, each with its own frequency,
breathing cycle and phase, whose speed and amplitude are driven by AP/stability, movement, stance,
weight/arm condition, combat pressure, power armor and Sniper perk rank.

## Three independent oscillators, not a Lissajous pair

The original was a two-frequency Lissajous: roll = `sin(phase1)`, pitch = `sin(phase2)`, yaw =
`cos(phase1)`. Roll and yaw shared a phase 90° apart (the figure-8 `kPhaseOffset` existed to support),
so raising Roll's amplitude never decoupled its *timing* from Yaw's. Every axis now has its own
frequency/cycle/phase/omega/drift-jitter state (`kFreqRoll/Pitch/Yaw`, `s_rollCycle/…`,
`s_rollPhase/…`, `s_rollOmega/…`), three parallel instances of the same `GetBreathingPhase`/
`UpdateDrift` machinery. `Reset()` seeds all three cycles with independent random phases.
`kPhaseOffset` was deleted. The frequency tunables were renamed per-axis (`kFreqPrimary/Second` →
`kFreqRoll/Pitch`, new `kFreqYaw`) at the cost of resetting INI values for the renamed keys;
`DebugData`/overlay fields and plots were renamed to match (the overlay now plots three waves; roll's
own wave was never plotted before).

## No self-derived pivot-compensation translate

`Tick()` used to output a translate from `pivot(0,25,-8); translate = pivot - R*pivot` to make sway
pivot around a point. This caused roll to visibly bleed into pitch and pitch into yaw (only yaw looked
isolated: its pivot component along its dominant axis, `pivot.x = 0`, is smallest). The rotation matrix
was fine. The trick was redundant: `swayRot` already flows through
`InertiaUpdate::ComputeOrbitedRotationNoJitter` → `GetOrbitedRotation` → `CameraHooks`'
`OrbitAroundPivot`, which pivots every orbited system around the *real* weapon node. The local
linearization is not axis-separable and cross-couples channels. `Tick()` now outputs
`a_outTranslate = {0,0,0}` (like `PitchLeveling`).

**General rule:** for "rotate around a point" effects output pure rotation and register in the orbited
family (`ComputeOrbitedRotationNoJitter`); never derive a translate from the rotation matrix. See
`CameraHooks.md`.

## `kBlendInSpeed` is a draw/switch pop-in, not an ADS snap

`s_blendFactor` ramps 0→1 at `kBlendInSpeed` and multiplies directly into final amplitude. It resets
only in `Install()`/`Reset()`, i.e. `InertiaUpdate::ResetWeaponSprings()` (called from `AnimEventHook`'s
`kEventSheatheEnd`/`kEventPipboyLightOff`/`kEventFastEquipSound` and `"CameraOverrideStart"`/`"Stop"`
handlers, plus one engine-sheathe safety net in `InertiaUpdate.cpp`), **never** from
`kEventADSEnter/Exit`. So the blend-in plays once after a draw/switch/camera-override and stays 1.0
through every ADS↔hipfire transition. Any visible ADS/hipfire amplitude difference comes from the other
multipliers (`GetAPRatio()`-driven `swayFactor`, `speedPenalty`, `stanceMult`, …). Confirmed by tracing
every `Reset()` call site.

## Simulate toggles

- **Calm/Exhausted is a mutually exclusive pair** (`SyncSimApRatio`: turning one on forces the other
  off via direct `.value` assignment, avoiding re-triggering `onChanged`): they are two extremes of one
  continuous value (`apRatio` forced to 1.0/0.0), unlike `CrouchLower`'s mirrored-equal Normal/Fast.
  Reuse the mutual-exclusion shape for any "two extremes of one value" feature.
- **`swayFactor` must read the same simulate-aware `apRatio`** as breathing speed/`GetBreathingPhase()`.
  It once read a separate raw `FatigueSystem::GetAPRatio()`, so "Simulate Exhausted State" switched the
  waveform to panting but sway magnitude stayed near its floor (a real functional gap in the preview).
- **Scaling's 11-member `anySim` pool** includes three mutually exclusive Sniper-rank toggles inside one
  OR'd pool. `sniperMult` is derived from a `switch(rank)`, not a lerp with an obvious neutral, so
  isolating it is an `if/else if` chain: rank1 → rank2 → rank3 → neutral `1.0f` while any other pool
  member is isolated → real `SniperStabilityMult()`.
- **Isolated-variant helper shape:** `GetStrengthSwayMult()` (public, real-only, also used by the
  overlay's SPECIAL table) delegates to private `ComputeStrengthSwayMult(float a_strLerp)` so `Tick()`'s
  isolated `strLerp` shares one formula. Extract a parameterized private helper rather than duplicating
  or exposing an override on the public API.
- **`kPhaseOffset`-style constants** that exist only to support a removed relationship are deleted, not
  left as dead `constexpr`.

## `GAHTunable` vararg gotcha

A `GAHTunable<T>` passed bare to a C `...` call (`ImGui::Text`, `BulletText`) does **not** go through
`operator T()` (user-defined conversions don't apply to variadic arguments; only default promotions do).
Arithmetic expressions and brace-init lists convert fine. After converting a feature, grep
`DebugOverlay.cpp` for every direct `Feature::kXxx` reference and wrap bare vararg uses in
`static_cast<float>(...)`. A `release`-only build won't catch it (`DebugOverlay.cpp` isn't compiled
there): always build `debug` before calling a conversion verified.
