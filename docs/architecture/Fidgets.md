# Fidgets (`src/Fidgets.h`, `src/Fidgets.cpp`)

Post-firing fidget sequences: after a burst ends, plays the weapon's real fidget animation in hipfire and a
procedural "blip" in ADS. Distinct from `FidgetSound`'s settle triggers and Weapon Drift's Fidget group
(ambient, hipfire-only, fired off idle-drift holds); those are untouched. Revives the dropped
`StressFidget` design (grace timer, stress, weighted count cascade, randomized intervals).

## Why ADS needs a simulation

The player's behavior graph (`GunBehavior.hkx`, unpacked via hkxpack) has no fidget in its ADS branch.
`DefaultBehavior` holds `WPNDefaultState` (hip) and `WPNSightedState` (ADS), entered/left by
`rifleSightedStart`/`rifleSightedEnd`. `fidgetStart` has exactly three transitions, all on hip idle stops
(`WPNIdleReady01/03/06`), unconditional with flags 0: there's no gate to patch, the target simply doesn't
exist while sighted or lowered (GunDown states). **Rejected:** authoring a graph node at runtime (building
and registering Havok nodes), and hip fidget clips would yank the weapon out of the sight picture anyway
(authored from the hip pose).

## Hip vs. ADS

`FirePulse()` branches on `RaiseSuppression::IsADSActive()`: ADS starts a blip; otherwise it plays the
animation only if `ClipSpeed::IsIdleFidgetAvailable()` (a "WPNIdleReady02 StateMachine" or "WPNIdleReady
StateMachine" clone is in the active-node list), else skips. A lowered weapon is not "ready": no blip. Each
pulse re-evaluates, so aiming mid-sequence switches to blips.

**Round-robin dead end.** "WPNIdleReady02 StateMachine" cycles idle stops; `WPNIdleReady05` has no
`fidgetStart` transition, so a fidget sent there is silently dropped. `ClipSpeed::ResetIdleRoundRobin()`
calls the engine's `hkbStateMachine::setCurrentStateID(0)` (`REL::ID(656742)`, exe 0x18A0A00;
`currentStateID` @ +0xC0, via Ghidra) before each pulse so state 0 (`WPNIdleReady03`) is current.
`hkbStateMachine` was re-added to `AnimGraphRE.h` for this.

**State 0 guard (real crash).** The setter is only called if `getStateIndex(0)` (`REL::ID(648725)`) succeeds.
Some weapon graphs have no state 0 there (for ID 0 the engine only accepts it as the first state); forcing it
stored index -2 and the next `hkbStateMachine::updateSync` dereferenced a null active child (seen with an HTW
starter pack rifle; the user's crashes stopped with "Hip Animation" off). Without state 0 the reset is
skipped and `fidgetStart` is still sent, so a fidget may be dropped on those weapons. The guard itself is
unverified on an affected weapon until the user retests.

## Sequence logic (from StressFidget, with a fix)

`OnFire()` (from `FireDeviationHook`, once per shot-frame) sums the gap before each shot while under
`kGracePeriod`, giving continuous fire time; a longer gap restarts it. Once armed and the grace elapses,
`RollFidgetCount()` rolls 1..`kMaxFidgets`; the 2nd and later fidgets need a coin flip of
`chance * stress^kStressCurveExp`. Stress = `clamp(combatPressure*w + fireTime/max*w + (1 - APratio)*w, 0, 1)`
(fatigue is new). Everything pauses while chamber/reload/draw/sheathe/sprint is active. **Fix:** the old code
rolled a sequence `kGracePeriod` seconds after load with no shot fired; `s_armed` (set only by
`OnFire`/Simulate Fidget) now gates the roll.

## ADS blip

Own three-sine oscillator (separate phases/tunables from `InstabilityLayer`), rotation only, composed in
`InertiaUpdate`'s orbited chain right after the instability rotation. **Not** added to `InstabilityLayer`'s
direct-read sources, so a blip never feeds instability sway. Each blip resets phases to 0 and holds a drive
for `kBlipHoldTime`, smoothed by `kBlipTau * tauMult` like instability's amplitude (tau governs both
build-up and decay). The drive is normalized to `1 / (1 - exp(-hold/tau))` so the smoothed amplitude peaks
at 1 by the end of the hold regardless of tau (else a short hold with a long tau never reaches the Maximum
angles). `kBlipVariation` randomizes overall strength and per-axis share, and picks a random sign per axis
above 0.

## Scaling

Two independent pools with ground-truth-isolation sims: Amplitude (multiplies max angles) and Tau
(multiplies `kBlipTau`). Sum-of-terms, unclamped, like `InstabilityLayer`: `1 + sum(penalty*x) -
sum(bonus*x)`. Penalties: weapon weight, arm armor weight, fatigue (`1 - AP`), movement speed, arm limb
condition. Bonuses: agility, crouch, power armor. **Combat pressure is deliberately absent** (it feeds
stress; counting it again would double it). Strength is not used (agility replaces instability's strength
bonus). Blip frequencies are fixed tunables, not scaled (like instability).

## Verified in-game

The hip fidget path (including its reliance on `IsIdleFidgetAvailable()` matching live graph node names)
works in-game. The ADS blip's felt strength is a tuning matter, not a correctness one.
