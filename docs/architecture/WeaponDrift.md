# WeaponDrift (`src/WeaponDrift.h`, `src/WeaponDrift.cpp`)

Continuous idle sway oscillator (six independent trapezoidal-wave axes) layered under the other procedural
systems, blended out while ADS. Groups: Core, Timing, ADS Fade, Fidget.

## ADS fade is a continuous spring, not a timer

`s_adsFade` is a damped spring (`kAdsFadeDampingRatio`, critical at 1.0) toward 0 (ADS) / 1 (hip), fading
this channel's amplitude in place like every other orbited channel. It replaced an instant-cut + hand-off
that moved this rotation from its sandwiched spot in the orbited chain to the outermost factor of another
composition; rotations don't commute, so the same value gave a different net rotation: a single-frame spike.
A fixed-duration timer also jumps to whatever the curve takes at t=1 under a new direction on every ADS
toggle, discarding where the fade was; a spring just keeps integrating when its target reverses, so rapid
toggling never snaps.

## Tunables

- **Simulation:** `kSimMaxDriftPositive/Negative` (mutually exclusive via `SyncSimMaxDrift`) make `Wave()`
  return +1/-1 on every axis instead of the trapezoid (real cycles are 20–40 s). Still multiplied by the ADS
  fade and blend-in. Fidget triggering keeps running on the held values, so the toggles can themselves trigger
  a settle fidget on the jump.
- **Min/max pairs can't cross** (cycle time, drift timer): each slider's `onChanged` drags its partner
  (`ClampCycleTimes`/`ClampDriftTimers`, direct `.value`), and the random pickers also order the pair with
  `std::minmax` so a swapped loaded config can't hand `uniform_real_distribution` an inverted range.
- **Bounds:** cycle times `hardMin = 0.1` (`1 / cycle time`); `kBlendInSpeed` `hardMin = 0.01` (zero never
  fades in); `kRampFraction` hard 0..0.5 (ramps past half a cycle overlap in `TrapezoidWave`); spring K/zeta
  `hardMin = 0`; drift timers `hardMin = 0.01`.
- `kFidgetCooldown` is exposed (see `FidgetSound.md` for the shared cooldown rationale).
