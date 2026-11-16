# SharedTuning (`src/SharedTuning.h`)

## What belongs here vs. per-feature headers

Two categories only: the scaling providers' own intrinsics (speed/weight normalization ranges, cache cadence,
stat-curve math, safety clamps), and the handful of response fracs feeding a provider multiplier consumed by
*many* features at once. Not a dumping ground for constants that share a value: per-feature knobs (damping
ratios, fade rates, fidget thresholds) stay in their owning header even if a default coincides, so each stays
independently configurable. Promote a constant here only when it should move multiple features together as
one dial, and only if it has **≥2 real consumers** (audit claimed consumers; see the `ProcRecoil.md`
relocation, where listed consumers turned out not to exist).

## Menu page "Shared Settings"

Movement, Weight, SPECIAL, Zoom and Fidget values are `GAHTunable`s. Hardcoded: cache cadences,
`kMaxStatLevel` (the game's cap) and the safety floors/clamps (`kMinScale`, `kMaxScale`,
`kStatMinMultFloor`). No master toggle or Simulate controls (the page has no behavior of its own; effects
are previewed on consumer pages). Weight min/max pairs drag their partner (`WeightScaling.cpp`); weight and
SPECIAL changes apply at the next cache refresh (up to 60 frames). `kEndCurveBonusFrac_Max` lives in Fatigue
System (its `RefreshScaling` is the only reader). `kMaxZoomMagnification` stays here: its only reader is
ClipSpeed's ADS reload penalty, whose constants aren't exposed.
