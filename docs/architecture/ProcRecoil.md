# ProcRecoil (`src/ProcRecoil.h`, `src/ProcRecoil.cpp`)

Per-shot procedural recoil: a spring impulse (`kRecoil_Rot`/`kRecoil_Trans`) on every shot, composed of a
sway component (from `FatigueOscillator`'s current velocity) and an RNG component, so direction correlates
with, but isn't identical to, current sway. Translation (`kRecoil_Trans`) fires only on fully-automatic
weapons (semi-auto gets rotation alone), with RNG draws independent of the rotation impulse so the two
don't move in lockstep.

## Shot formula

- **Sway/RNG mix** (`kSwayInfluence` + `kRecoilVariance` = 1.0): sway and a random draw each contribute a
  unit DIRECTION only; they are weighted, blended and renormalised, so kick magnitude is independent of the
  mix (yaw/pitch then scale by `kMaxKickYaw`/`kMaxKickPitch`, so size still varies with direction). **Sway's
  own amplitude is never used**: an earlier version scaled by raw sway velocity, so higher Sway Influence
  shrank recoil and low AP (large sway) inflated it, double-counting fatigue. Fatigue now affects recoil
  only through its own Procedural Recoil terms. Zero sway velocity or exact cancellation falls back to the
  random direction. Each slider's `onChanged` writes the other to `1 - edited` (direct `.value`, so no
  re-fire).
- **Semi-auto flat scale** (`kSemiAutoRecoilScale`): flat, not blended against a live driver like every
  `_PenaltyFrac`/`_BonusFrac`, since semi-auto recoil shouldn't respond to accumulation state.
- **Accum-rise scaling vs. Flinch: same shape, not identical.** The per-shot accumulation rise (automatic
  only) uses a narrower factor set than `controlScale`: fatigue penalty, one-stat/crouch/power-armor
  bonuses, mirroring `Flinch::kFlinchAccum_*` with different values (ProcRecoil's bonus stat is Strength,
  Flinch's is Perception; fatigue 0.40 vs 0.30; power armor 0.30 vs 0.20).
- **Accumulation is clamped to [0,1] both ways** before `pow(accum, curveExp)`: a bonus frac above 1.0
  would drive the rise negative and `pow` of a negative base is NaN. That's why those fracs have no
  `hardMax`; `kRecoilAccumCurveExp` has `hardMin = 0` (`pow(0, negative)` = Inf).

## Where weight/Strength live

`kWeaponWeightRecoilPenaltyFrac`/`kArmArmorWeightRecoilPenaltyFrac`/`kStrRecoilBonusFrac` were
`SharedTuning` constants fed through `WeightScaling::GetImpulseScale()` and
`SpecialScaling::GetInertiaImpulseMult()`. `SharedTuning.h`'s charter requires ≥2 real consumers; auditing
showed `ApplyShot()` (formerly `Fire()`) was the only one (`AdrenalineJitter`/`FatigueOscillator` never
called it despite being listed, and `InertiaUpdate::ApplyImpulse()`'s auto-scale branch was unreachable: every
real call site was excluded from it). They are now local constants applied directly (raw lerp × local
frac, like every sibling term), the providers and the dead branch were deleted, and
`DebugData::strRecoilMult` keeps the SPECIAL overlay's isolated Strength row (now correctly labeled "Recoil
Impulse Kick Magnitude").

## Menu page "Procedural Recoil"

Groups: Core / Spring / Impulse Scaling / Spring Stiffness Scaling / Recoil Accumulation.

- **One shot path.** `Fire()` (real) and `FireSimulated(bool automatic)` (menu buttons, plus the sustained-
  fire toggle at a fixed 10 shots/s) both call `ApplyShot(bool)`, so a preview uses the production formula.
  The fixed rate is deliberate: `attackDelaySec`'s meaning on automatic weapons wasn't verified.
- **Three independent isolation pools** (Impulse Scaling, Spring Stiffness Scaling, accumulation modifiers):
  any toggle on neutralizes every other term in its pool; brace and attachment scales also read neutral
  during an Impulse/accumulation sim so live gear can't muddy the preview.
- **Stiffness math has one home**: `ProcRecoil::GetStiffnessMults()` serves `InertiaUpdate::
  GetEffectiveKScale` and the overlay breakdown.
- **`kWeaponWeightCurveExp` lives in Spring Stiffness Scaling**: only the stiffness term used it; the impulse
  weight term is linear (applying it would change shipped feel). `kRecoil_ArmArmorWeightPenaltyFrac` replaced
  the hardcoded `Lerp(1.0f, 0.6f, armLerp)` in the stiffness product.
- `kRotRadiansPerUnit` became `GetRotRadiansPerUnit()` (derived from a mutable value). Spring tunables push
  into `kRecoil_Rot`/`kRecoil_Trans` via `ApplyRecoilSpringParams()` from each `onChanged` and `Install()`.
- **Pinned accumulation** (`kSimAccumulation`/`kSimAccumulationLevel`) overrides both the per-shot rise and
  `Tick()`'s decay, and applies to real automatic shots too.
- **`TunableSpec<float>::step`** (shared infra): the adapter snaps slider/typed values to multiples of `step`
  (`SnapToStep`) and drops decimals for whole-number steps. (ImGui sliders have no native step; F4SE Menu
  Framework just re-exports Dear ImGui.) Used by `kRecoilMaxSpeed` (50) and 8 `Flinch.h` tunables (100).
