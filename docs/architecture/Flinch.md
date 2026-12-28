# Flinch (`src/Flinch.h`, `src/Flinch.cpp`)

Bullet/beam near-miss, grenade whoosh and explosion flinch: spring-driven rotational/translational
camera kicks fed into `InertiaUpdate`, plus the shared combat-pressure signal and the
flinch-vignette screen effect.

## Two accumulators, two jobs: don't conflate them

- **`s_flinchAccumulation`**: drives bullet/beam "sustained suppression" escalation (`accumMult` in
  `ApplyFlinchImpulseFromDir`'s non-grenade branch via `TriggerFlinch`: soft on the first near-miss,
  ramping to full via `kFlinchAccumCurve`/`kFlinchAccumMinScale`). Also the sole driver of
  flinch-vignette strength. **Grenade whoosh does not participate** (`a_isGrenade` uses flat
  multipliers, `kGrenadeWhooshBonusFrac` + ADS attenuation, always near full strength).
- **`s_combatPressure`**: a separate 0–1 "how hot is combat" signal. Flinch only *writes* it (bullet/
  beam, grenade whoosh, explosion, each with its own rise constant) and exposes `GetCombatPressure()`;
  nothing in `Flinch.cpp` reads it. ~A dozen other systems consume it (ProcRecoil, InertiaUpdate,
  ClipSpeed, FatigueSystem/Oscillator, WetShiver, CQBAiming, CrouchLower, SprintTransition/Modulation,
  LookInertia, JumpImpulse, RelaxedLower, SpeedLower, InstabilityLayer, ViewmodelDoF,
  AdrenalineJitter). Changing one's rise rate does not affect the other.

Explosions feed **both** independently: `kCombatPressureLargeRise` and `kExplosionFlinchAccumRise`
(both one-shot, scaled by blast `intensity`). A nearby explosion therefore also boosts the escalation
curve for subsequent bullet/beam near-misses: an accepted tradeoff, not a bug.

## Vignette strength derives from `s_flinchAccumulation`

Both the per-event IMOD flash and what `VignetteOverlay::UpdateAlpha` receives read directly from
`s_flinchAccumulation` (already `[0,1]`). The IMOD flash is scaled by `kFlinchVignetteStrength *
GetFlinchVignetteMult()` (Perception/power armor) and skipped once accumulation reaches 1.0. Peak
screen alpha is `kVignetteOverdriveAlpha` (formerly `VignetteOverlay::kVignetteOverdriveGain`, applied
*after* normalization; lives in `Flinch.h`; see `VignetteOverlay.md`). Grenade whoosh never touches
the vignette (`!a_isGrenade` gate).

An earlier independent `s_vignetteLevel` accumulator capped and normalized by the same
`kFlinchVignetteMaxLevel` (1.4) made that constant a self-cancelling unit choice with no effect; it
was removed. **Rejected designs for explosion vignette sustain** (all tried the same turn):
(2) apply the IMOD from raw per-event `intensity` with no persistent state: stopped sustaining the
overlay alpha entirely; (3) a separate decaying `s_explosionVignetteLevel` combined by `max()`: an
unnecessary duplicate accumulator. Final: explosions rise the shared accumulator.
`kFlinchVignetteDuration` was removed (Install()-time only, never a live tunable).

**Stacking is intended:** every IMOD trigger starts a new engine instance, and overlapping instances are the
desired look. Don't throttle, dedupe or reuse them.

## Framerate independence

- **Rise constants are per-second rates.** `kFlinchAccumRisePerEvent`, `kCombatPressureRisePerEvent`,
  `kGrenadeCombatPressureRisePerEvent` were added once per `ProcessProjectile` call (per rendered
  frame, from each projectile's `UpdateImpl`) with no `dt`, so rise-per-second scaled with framerate.
  `TriggerFlinch` takes `a_dt`; defaults were rescaled ×90 (the mod's test framerate) to preserve
  feel. Explosion rises are one-shot per detonation (`ExplosionInit_Hook`) and correctly not scaled.
- **Ballistics/grenade impulses are per-second rates** (`rate * intensity * a_dt`; formerly a full
  impulse per call per frame). `a_dt` is the **time actually in detection range this frame**:
  - non-beam: `a_dt * SegmentFractionInSphere(...)` over the frame's travel segment, so a bullet
    crossing in under one frame gets its true transit time;
  - beams are one-shot hitscan: fixed `kOneShotEventDt` (1/90 s, an arbitrary event length, shared
    with the missile wall impact), which also fixes their accumulation/pressure rises;
  - `TickDirFlyby` truncates its last step to the remaining duration (it used to drop the whole tick
    on overshoot, so at ≤ ~65 fps, flyby ≈ 2*400/52500 ≈ 15 ms, a ballistic simulate applied nothing).
- `kSprintSpeedThreshold` was removed: the sprint-interrupt fallback now uses
  `MovementScaling::GetCurrentSpeed() > GetRefSpeed()` so it can't drift from the reference speed.

## Unit conventions

- `kExplosionMaxRot`/`kExplosionMaxTrans` (and Ballistics `kFlinchRotImpulseRate`/
  `kFlinchTransImpulseRate`) are **impulse multipliers**: how hard one event pushes the spring.
  `…MaxRotDegrees`/`…MaxTransOffset` are `SpringParams.maxOffset`, the spring's accumulated
  displacement ceiling (`IntegrateStep`/`ClampLen` in `InertiaUpdate.cpp`). Impulses deliberately dwarf
  the caps (explosion 2000 vs 6.0) so one near-max event can saturate the spring. The old
  `kFlinchMaxRot/Trans` were impulses mislabeled as caps (real ceiling hardcoded at 20/10); new INI
  keys mean stale `FlinchMaxRot`/`FlinchMaxTrans` values are ignored, and `ExplosionMaxRotOffset` was
  renamed `ExplosionMaxRotDegrees` for the same reason.
- **Caps are degrees (rotation) / game units (translation).** `RefreshSpringParams` divides the
  degree caps by `kFlinchRotDegreesPerUnit`/`kExplosionRotDegreesPerUnit`
  (`GetFlinchRotRadiansPerUnit()`/`GetExplosionRotRadiansPerUnit()`, on-demand since a `GAHTunable`
  can't be `constexpr`) to get the spring's `maxOffset`, so the rendered cap stays fixed when "Rotation
  Per Spring Unit" changes (its `onChanged` refreshes too). The unit→radian conversion happens only
  downstream in `InertiaUpdate::ComputeOrbitedRotationNoJitter`. Translation offsets are already game
  units.
- **Spring params are live**: `kFlinchStiffness/Damping`, `kExplosionStiffness/Damping`,
  `kExplosionMaxRot/TransOffset` carry `.onChanged → RefreshSpringParams()` (its own function, shared
  with `Install()`); otherwise the sliders would silently never reach `InertiaUpdate`.

## Obstruction-blocked beams and missiles

"Wall" = any impact short of the player's depth along the projectile's travel (walls, floors, NPCs,
objects). Hits whose `collidee` is the player are excluded: the player's collision surface sits
slightly in front of the eye, so direct beam hits were misclassified and halved. The beam's old `0.5f`
is `kBeamWallBlockedMult`.

A missile stopped by an obstruction never completes its flyby, so it was weaker than one that passes.
`ProcessProjectile` fires one extra `TriggerFlinch` from the impact point (once per projectile,
`ProjectileState::handledImpact`, reset when `impacts` is empty so a recycled FormID re-arms), scaled by
`kMissileWallImpactMult` (6.0) with the usual `(1 - d/max)²` falloff (`max = kFlinchMaxDistance`) and
`kOneShotEventDt`. Grenades are excluded (they bounce; whoosh handles them). Verified via temporary
logging: the hook runs on the impact frame with `impacts[0]` populated and `location == data.location`,
and the projectile is never updated again (so `handledImpact` is only a safety net). **The impact
frame's `measuredSpeed` is truncated** (partial travel / full dt, ~2–6k vs ~40k u/s), which nearly
zeroed `speedScale`, so the impact uses `ProjectileState::lastSpeed` (last full frame). Direct hits on
the player and impacts past the player's depth correctly don't fire it.

## Stiffness and scaling

- **Arm-armor weight and Perception factor into Flinch/Explosion spring stiffness**
  (`kFlinch_ArmArmorWeightPenaltyFrac`/`kExplosion_…`, blended like ADS's weapon+arm via
  `Lerp(1, 1-frac, armLerpEff)`; `kFlinch_PerceptionBonusFrac_Max`/`kExplosion_…`: higher PER → stiffer,
  faster-settling, same additive shape as the power-armor bonus). In `InertiaUpdate.cpp`
  `GetEffectiveKScale` (`kFlinch_Trans`/`kExplosion_Trans`) and `GetFlinchScaleData()`/
  `GetExplosionScaleData()`; Perception rides in the previously-unused `SpringScaleData::statMult`.
- **"Flinch Scaling" is one ground-truth-isolation group across three functions**
  (`GetFlinchImpulseScale/Mult/VignetteMult` plus the direct crouch check in
  `ApplyFlinchImpulseFromDir`/`ApplyExplosionImpulseFromDir`), sharing one `AnyImpulseScalingSim()`
  OR-chain over 6 toggles (weapon, armor, impulse-Perception, vignette-Perception, crouch, power
  armor): any one forces every other term neutral across all three, matching how they compose into one
  `flinchScale` in real use.
- **`kSimMaxVignetteAlpha`** is a real (non-`#ifdef`) simulate toggle forcing `GetVignetteLevel()` to
  1.0; separate from `VignetteOverlay::kDebugForceMaxVisible` (overlay-build-only dev aid).

## Simulate grids and Sprint Interrupt

- **8-direction "simulate maximum impulse" grids** (Ballistics/Explosions/Grenade Whoosh/Flinch
  Accumulation) share one path with real gameplay: `TriggerFlinch`/`ProcessExplosion` call
  `ApplyFlinchImpulseFromDir`/`ApplyExplosionImpulseFromDir`, which take a local-space direction plus
  four bypass flags (`skipAccumulation`, `skipVignette`, `skipCombatPressure`, `skipSprintInterrupt`).
  Real events pass all `false`; the Ballistics/Explosions/Grenade previews pass all `true` (still using
  real weight/Perception/crouch/power-armor scaling); the Flinch Accumulation grid passes only
  `skipVignette = true` because it previews the real escalation build-up.
- Ballistics/Grenade/Accumulation start a flyby (`StartDirFlyby`) re-applying max intensity every tick
  for `2 * maxDist / speed`; Explosions is one instant impulse.
- `kDirectionVectors[8]` (N/NE/E/SE/S/SW/W/NW, only x/z populated), shared by all four. **Forward must
  be the third (z) slot of `NiPoint3`**, not y: with it in y, pitch (driven by `dir.z`) was always 0
  and N/S/NW/SE gave no vertical reaction. Layout is 3 rows (NW,N,NE / W,E / SW,S,SE) via
  `.inlineWithPrevious` only.
- **Sprint Interrupt's two simulate buttons are delayed-fire:** `SimulateSprintInterruptBlock(duration)`
  sets a pending flag/duration/5s countdown; `Tick()` calls `ApplySprintBlock(duration)` at zero. A
  real block (forces `sprintToggled` off, arms `s_sprintBlockTimer`), not a preview.
