# GunsAreHeavy — Architecture & Design Rationale

This document holds the *why* behind non-obvious design decisions in `src/` — rationale,
invariants, sign/unit conventions, and "we tried X and reverted it" history that doesn't
belong in source comments meant for a public modding audience. Source files keep short,
conventional comments describing *what*/*how*; this doc is where *why* lives, organized to
mirror the Source Map in `CLAUDE.md` so a section here corresponds 1:1 to a feature file.

Rejected approaches are recorded only as: what was tried, the concrete reason it failed, and
why the current approach avoids that failure. Specific numbers are kept only when they're
load-bearing elsewhere (a magic constant still used in code, a sign convention) — not as
proof that testing happened.

---

## LookInertia (`src/LookInertia.cpp`, `src/LookInertia.h`)

Viewmodel/world-camera look-lag ("inertia" when turning/looking), with two independent modes
plus a live blend between them while ADS:

- **Conventional mode** — illusion-only: only the *viewmodel* camera pass lags behind the true
  look direction, via a yaw/pitch rotation spring whose output orbits the weapon around the
  real `Weapon` node (`InertiaUpdate::GetOrbitedRotation` → `MathUtils::OrbitAroundPivot`). The
  world is untouched. Rotation-only — no translation channel, since the orbit correction
  already gives the weapon genuine pivot displacement (an older camera-pivot-only mechanism
  needed a translate to sell the illusion; removed once orbiting made it redundant).
- **Bodycam mode** — the opposite architecture: the *world* camera is genuinely delayed,
  simulating a handheld rig holding its orientation from `inputDelay` seconds ago and
  spring-releasing the resulting hold gap once true motion catches up. The viewmodel gets the
  exact inverse composed onto it so it stays locked to raw mouse input while the world visibly
  lags. Roll ("bank into the turn") is a separate rate-driven spring, uncoupled from the
  undershoot-lag mechanism.
- **ADS blend** — `SetBodycamInADS(true)` blends a Conventional base mode toward Bodycam's feel
  while aiming via `s_bodycamBlendWeight`, a critically-damped 0..1 spring (same idiom as the
  ADS-fade spring below). Both branches tick in parallel whenever the blend is armed, even at
  w=0, so Bodycam's delay buffers are already warm when ADS starts. Blend targets are computed
  from each branch's own state (Conventional positive-sign, Bodycam negated-sign — see "Sign
  conventions") rather than lerped as raw values.

### Why the pos/neg hold-envelope split (Bodycam undershoot-lag)

A single signed spring for "hold then decay toward the live position" deadlocks on reversal:
the same-sign gate needed to stop a fast attack from sweeping across zero to an opposite-sign
target also blocks new-direction accumulation until the old release fully decays. Tracking
positive and negative hold amounts as two independent non-negative envelopes
(`offset = pos - neg`) fixes both — a reversal lets the new envelope attack from 0 immediately
while the old one keeps releasing on its own schedule. The attack uses a fast one-pole EMA
(`kHoldAttackTau = 0.01f`) so the hold gap reaches the camera almost instantly while growing;
only the shrinking side uses the normal spring K/C decay.

### Why the viewmodel gets a separate smoothing spring (`s_bodycamViewYaw/Pitch`)

The same raw hold-gap offset feeds two consumers with different noise tolerance:
`GetStanceLagContribution` composes it onto the stance proxy as a zero-arm self-rotation
(world camera), where per-frame noise is imperceptible; `GetNodeContribution` pivots the
viewmodel around the live weapon-node position, a nonzero arm that turns the same angular
noise into visible position jitter. Filtering the shared raw offset (e.g. raising
`velocitySmoothingTau`) would also delay the world camera's hold-gap timing and dull roll's
feel, since that tau is shared. Instead `GetNodeContribution`'s Bodycam-facing yaw/pitch gets
its own critically-damped spring (`viewmodelSmoothingK`) — a 2nd-order filter attenuates
high-frequency noise more steeply per unit of delay than the shared 1-pole EMA, with no effect
on the world camera.

### Why the ADS-fade and ADS-blend-weight are dedicated springs

Both `s_adsFade` and `s_bodycamBlendWeight` use a critically-damped spring toward a binary
target, independent of the main lag spring's own (weight/fatigue-scaled, variable) stiffness —
an instant step would make the ADS transition speed depend on whatever the main spring
happened to be tuned to. The dedicated spring guarantees the same ~0.35s settle regardless of
build. (`LeanPositioning` uses the identical pattern, `kAdsFadeSpringK = 180.f`.)

### Why Bodycam uses Agility, Conventional uses Strength

Bodycam moves the real world camera on a simulated handheld-rig delay, reading as a dexterity
trait, so its SPECIAL scaling substitutes Agility for Strength; Conventional's illusion-only
lag keeps using Strength. Every other driver is identical between modes except combat
pressure's shape (below).

### Why combat pressure flips sign between modes

Combat pressure is a PENALTY in Conventional (more sway, softer spring — reads as "shaky under
pressure" for an illusion-only effect) but a BONUS in Bodycam (less swing, stiffer spring — a
character-driven camera reading as focused/agile under fire instead).

### Why stiffness gets a velocity-driven driver (Bodycam-only)

Bodycam mode's whole premise is a handheld rig reacting to how it's moved, not just to the
operator's build/loadout — so its spring should settle sluggishly after a slow drift but snap
back quickly after a fast whip-pan, the same way the rig's stiffness already varies with
weight/fatigue/Agility/etc. Unlike every other stiffness driver in this file, this one is
**baseline-at-reference** rather than penalty/bonus-from-1.0: `springK`/`pitchSpringK`/
`rollSpringK` (and the equivalent live-tuned `Params` fields) are defined to already be the
correct stiffness at `velocityStiffnessRefSpeed` look-speed, and slower input is what gets
penalized, not faster input bonused — matching "baseline is a normal turn, and it gets *more*
sluggish as you slow down" rather than "baseline is a slow turn, and it gets snappier as you
speed up" (the two read very differently: the former keeps normal-speed play feeling like the
tuned baseline, the latter would make ordinary play feel undertuned unless the baseline itself
were re-inflated).

Concretely, `GetStiffnessScale` computes `velocityLerp = InverseLerp(0, velocityStiffnessRefSpeed,
s_velMagSmoothed)` (`s_velMagSmoothed` — see "Why the stiffness-velocity signal needs its own,
slower filter" below for why this is a dedicated filtered signal and not a direct read of
`hypot(s_yawVelSmoothed, s_pitchVelSmoothed)`), then reshapes it with `pow(velocityLerp,
stiffVelocityCurveExp)` and lerps between `velocityStiffnessFloor` and `1.0` — **not** the
`LinearPenaltyKMult(x, frac, floor)` shape every other stiffness driver uses (see "Why this
driver uses a pow-curve, not `LinearPenaltyKMult`" below for why). `velocityStiffnessFloor`
defaults much lower for Bodycam (`0.02`) than `LinearPenaltyKMult`'s shared `0.1` default, since a
near-stationary look input is meant to read as noticeably more sluggish than any of the other
stiffness drivers get on their own. It's Bodycam-only by the same convention as `inputDelay`/
`rollGain`/`viewmodelSmoothingK`/`rollSpringK`: no `kConventionalX` constant exists for any of
these fields at all (see `LookInertia.h`'s two labeled constant blocks — SHARED vs. BODYCAM-ONLY)
— the `Params` field just defaults straight to `0.f`, since a "Conventional value" would be
meaningless noise (this driver is never applied to Conventional's `effectiveK`/`effectivePitchK`
regardless, see below).

**Deliberately excluded from `rollSpringK`.** Unlike every other stiffness driver in this file
(which all fold into the single composite `ScaleBreakdown::total` applied uniformly to yaw,
pitch, *and* roll), `velocityMult` is held out of `b.total` and instead multiplied into
`effectiveK`/`effectivePitchK` only, at the two call sites (`Tick()`'s Bodycam branch and
`GetDebugData`) — `effectiveRollK` never sees it. Roll ("bank into the turn") is a rate-driven
spring gated on yaw velocity through its own `rollGain`/`maxRollAngle` terms; gating its
*stiffness* on the same velocity signal would double up on that existing gain relationship
(soft-and-slow-to-bank at low speed, on top of already-small `rollTarget`) rather than adding
anything new, so it stays governed purely by the other drivers.

### Why this driver uses a pow-curve, not `LinearPenaltyKMult` (`stiffVelocityCurveExp`)

First implementation reused `LinearPenaltyKMult(x, frac, floor) = max(floor, 1 - frac*x)`, the
same shape every other stiffness driver in this file uses. That shape has a hard `max()` clamp —
once `1 - frac*x` dips below `floor`, the result pins flat at exactly `floor` no matter how much
further `x` grows. With `frac <= 1` the clamp is rarely reached so this is invisible; but reaching
a genuinely low floor (`0.02`, needed per the "baseline-at-reference" section above) requires
`frac` on the order of `1.0`, and at that point the clamp engages across *most* of the velocity
range — stiffness sits pinned at the floor for any input slower than a narrow band just under
`velocityStiffnessRefSpeed`, then ramps sharply in that narrow band. That reads as an on/off
switch (was it turning "slow" or "fast" a moment ago) rather than a graduated settle-speed feel,
independent of — and in addition to — the raw-signal timing issue the filter above fixes.

The fix: drop the clamp entirely. `velocityMult = Lerp(floor, 1.0, pow(velocityLerp,
stiffVelocityCurveExp))` is continuous and monotonic across the *entire* `[0,1]` range of
`velocityLerp` — there is no `x` value where the derivative discontinuously drops to zero, so
there is no floor "plateau" to switch out of. `stiffVelocityCurveExp` (default `2.0` for Bodycam)
controls how the curve is graded, not whether a big chunk of the range goes flat: `>1` eases in
(stays closer to the floor through slow/mid speed, then ramps into baseline near `refSpeed`);
`<1` eases out (rises quickly off the floor, then flattens approaching baseline); `1.0` is a
straight lerp. Tunable live via the overlay's "Stiff Velocity Curve Exponent" slider.

### Why the stiffness-velocity signal needs its own filter (`s_velMagSmoothed`)

First implementation fed `hypot(s_yawVelSmoothed, s_pitchVelSmoothed)` straight into the
velocity-stiffness driver — the same signal `Tick()` already computes for the rotation-spring
*targets*. In practice this produced an "on-off" snap-to-zero feel on the pos/neg hold envelopes
instead of a smooth settle. Root cause: `velocitySmoothingTau` defaults to `0.001f`, so at a
typical frame `dt` the one-pole filter's `smoothAlpha ≈ 1 − e^(−dt/0.001) ≈ 1` — `s_yawVelSmoothed`/
`s_pitchVelSmoothed` are effectively **unfiltered, near-raw** every frame. That's fine as a spring
*target*: the spring's own integration smooths a jittery target. It is not fine as a *coefficient*
inside that same integration — `IntegrateAxis`'s `accel = k*(target-offset) - c*velocity` assumes
`k`/`c` are quasi-static across a step. A brief uptick in raw look speed while a hold envelope is
mid-release (shrinking side of `ApplyEnvelope`) spiked `K` for a single frame, producing a sudden
large `accel` that snapped the offset toward zero rather than decaying along the tuned curve.

First fix attempt: `s_velMagSmoothed` filters `hypot(s_yawVelSmoothed, s_pitchVelSmoothed)` a
second time, on one shared, symmetric `velocityStiffnessSmoothingTau` (`0.15f` — far slower than
`velocitySmoothingTau`). This traded one problem for another: a single tau slow enough to avoid the
K-spike issue is also slow enough that a short, genuinely fast look flick (most real mouse input —
sub-`3*tau` in duration) never lets the filter climb anywhere near the true peak velocity before
the flick ends, so `effectiveK`/`effectivePitchK` never actually reach the "baseline at ref speed"
they're supposed to reach on a fast turn. Lowering the tau to fix *that* (tested down to `0.05f`)
just reintroduces the original K-spike/on-off problem, because a tau fast enough to track a short
flick is again fast enough to be effectively near-raw relative to frame time. One shared tau cannot
serve both requirements (attack fast enough to register brief real motion; release slow enough that
noise/deceleration can't spike `K`) — they pull in opposite directions.

Fix: split into an asymmetric attack/release filter — the same idiom the pos/neg hold envelopes
above already use (`kHoldAttackTau`'s fast-attack/spring-release split), just applied to this
filter instead of to an offset. `velocityStiffnessAttackTau` (`0.03f`, fast) is used whenever
`velMagRaw >= s_velMagSmoothed` (speed rising — let it climb quickly so a real flick reaches near
its true peak within its own duration); `velocityStiffnessReleaseTau` (`0.15f`, slow) is used
whenever it's falling (speed dropping — keep this slow so noise or genuine deceleration can't yank
`K` down abruptly mid-integration). Updated once per `Tick()` inside the Bodycam branch (using
`bodycamParams`, so the ADS-blend simulation's fixed `kBodycamDefaults` taus are honored too)
before `GetStiffnessScale` reads it — `GetStiffnessScale` itself no longer computes `velMag`, it
only reads the already-filtered `s_velMagSmoothed`. This is the same decoupling idiom as
`viewmodelSmoothingK` above in spirit (a shared near-instant tau is right for one consumer and
wrong for another with different sensitivity), extended with the asymmetry needed because this
consumer has two conflicting sensitivities (attack vs. release) rather than just one.

### Sign conventions

`MathUtils::GetCameraRotationMatrix(roll, pitch, yaw)` takes params in that order, not
alphabetically. In `GetStanceLagContribution`, the Bodycam yaw/pitch args are *negated*
relative to `GetNodeContribution`'s Conventional sign: composed onto the viewmodel-only camera
(weapon untouched), a sign reads as "the weapon lags" by contrast; composed directly onto the
world camera via the stance proxy with nothing to contrast against, the same sign instead
reads as "the world overshoots" — negating makes it undershoot (lag) instead, the intended
feel. Roll is unaffected by this flip.

---

## WetShiver (`src/WetShiver.cpp`)

Environmental shivering (cold/wet) that reuses the `AdrenalineJitter` oscillator rather than
running its own — shiver amplitude adds into `AdrenalineJitter`'s `ampScale`, so it looks
identical to and composes with adrenaline jitter, and still works without
`AdrenalineRedone.esp`. Two independent envelope sources (rain exposure, water submersion)
each drive a `[0,1]` amplitude via the same grace/soak model.

### The grace/soak model

Each source tracks a `soak` value in `[0, maxGrace]`. `soak` rises while active and falls while
inactive; accumulation only begins once `soak` reaches the top, decay only once it reaches 0 —
so switching direction always requires traversing a full grace period. This is deliberately
exploit-resistant: a brief opposite-direction blip only moves `soak` by its own short duration,
so rapid toggling can't shortcut the grace, while a genuinely brief interruption of an
already-settled phase resumes quickly. Between 0 and `maxGrace`, the envelope simply holds.

### Why shelter is detected via acoustic-space trigger volumes, not raycasting

Sky mode stays `kFull` even under a "fake interior" — a `BGSAcousticSpace` trigger volume
placed over an exterior building, which switches audio to interior reverb — so weather mode
alone can't detect cover. `IsRainyWeatherActive()` is also deliberately not gated on the
parent cell's interior flag, since mods rendering exterior weather through open ceilings in
interior cells would be wrongly excluded. The actual shelter signal is whether the camera
position is inside the acoustic space's real oriented trigger primitive (box or sphere).

### Why the trigger primitive is read via SEH-guarded raw offsets instead of the engine API

The primitive lives in the reference's `ExtraPrimitive` data, which CommonLibF4 doesn't wrap.
Calling the virtual `BGSPrimitive::IsInside` on a pointer resolved from an assumed offset
crashed, since the offset doesn't hold for every reference. The current approach probes
candidate offsets and reads each through `SafeRead`/`SafeReadRaw` (SEH-guarded `memcpy`), so a
wrong offset can never fault — it just fails a plausibility check and the next candidate is
tried. Containment is then computed directly against the reference's own world transform.

### Why shelter uses a two-timer scan/containment split

Volume *resolution* (cell reference iteration + primitive resolution) is expensive but changes
slowly, so it refreshes on a 5s timer. Containment *testing* against the cached volume list is
cheap and needs to track the player's live position, so it refreshes on its own faster 0.5s
timer — the player can't physically outrun which acoustic spaces are nearby that fast, so only
the volume *list* risks staleness, never containment.

### Havok/game unit conversion for water submersion

`bhkCharacterController` reports `waterHeight`/`actorHeight` in Havok units (meters); reference
position is in game units. `kHavokToGame = 1 / 0.0142875 ≈ 69.99` (1 game unit = 0.0142875 m),
confirmed empirically against the player's observed feet height.

### Why water is exterior-only

Interior "water" is placed water objects, not a cell water plane — the cell's water height
stays 0 indoors, so submersion can't be determined reliably there. Water shiver is gated on the
parent cell being exterior; rain shiver is unaffected since it keys off `Sky` mode, not the
cell.

---

## AnimGraphRE (`src/AnimGraphRE.h`)

Minimal Havok Behavior (hkb) type port for FO4 1.10.163 pre-NG. These types aren't in vendored
CommonLibF4 — only their VTABLE/RTTI IDs are.

### Provenance

Havok 2014.1 runtime classes, identical across every 2014-era Havok title, ported from two
published FO4 plugins: Deweh/Native-Animation-Framework (`f4se-plugin/src/RE/hk.h`) and
DCCStudios/F4-OpenAnimationReplacer (`src/HavokTypes.h`, `HavokGraphUtils.cpp`). Nothing here
came from disassembling `FO4.exe` directly.

### Why the `static_assert`s matter

They're the safety net: if a vendored RE primitive (`hkArray`, `hkRefPtr`,
`hkReferencedObject`, `hkEnum`) ever produces a different layout, the build fails loudly
instead of silently corrupting memory. Treat any failure here as a broken layout assumption,
not a bug to route around.

### Disputed offset warning

The only write lever this file provides is `hkbClipGenerator::playbackSpeed` (offset 0xB0,
asserted). `localTime`'s offset is inconsistently reported as 0x128 vs 0x140 across sources, so
`GetLocalTimeRaw_0x128`/`_0x140` exist only as diagnostics, never for control — `ClipSpeed`
integrates its own clip clock instead.

### `BSAnimationGraphManager`

Treated as an opaque blob with raw-offset accessors, anchored on F4-OpenAnimationReplacer's
confirmed layout (`sizeof == 0xE0`, `graph @ 0x40`, `activeGraph @ 0xD8`) rather than
reproducing Bethesda's internal array layouts, which differ between CommonLibF4 forks. `graph`
is a `BSTSmallArray<BSTSmartPointer<BShkbAnimationGraph>, 1>` — since `BSTSmartPointer<T>` is a
single `T*` at offset 0, its storage is effectively an array of `BShkbAnimationGraph*`, inline
when count ≤ 1. `updateLock`'s offset is unconfirmed for this fork — don't lock on it; the
read-only diagnostics here run lock-free with per-node sanity checks instead.

---

## InputBlockHooks (`src/InputBlockHooks.h`, `src/InputBlockHooks.cpp`)

Hooks `PlayerControls::PerformInputProcessing` (MinHook) to track raw ADS-held state and to
block/neutralize/inject input events for other features (`ProximityLower`, `RaiseSuppression`,
`WaterRaise`, `ReloadADSHold`).

### `IsADSButtonHeld` — why it's decoupled from anim-graph events

Reads the raw `SecondaryAttack` input value directly every frame, independent of the animation
graph's `sightedState` events — those are unreliable mid-reload (see `ReloadADSHold`) and don't
fire at all for toggle-aim mods that synthesize a held input rather than a discrete event. A
raw per-frame read covers both cases uniformly.

### Release debounce (`kAdsReleaseDebounceFrames`)

Re-engaging (raw input goes nonzero) is applied immediately. Releasing requires 4 consecutive
zero readings before flipping to "not held," filtering a single-frame zeroing glitch seen
during reload animations (possibly vanilla or another system momentarily zeroing the control)
without adding perceptible latency to a genuine release.

### `FillSyntheticSecondaryAttackEvent` — construction rules

`RE::ButtonEvent` is `__declspec(novtable)` — the default ctor omits vtable-pointer-init, so
this function patches the vtable manually into *this exact object's* memory; that patch is not
a declared member and is never propagated by copy/move. An earlier version built a local
temporary, patched it, and returned it **by value** — the copy dropped the patched vtable
pointer and caused a reproducible CTD the instant a virtual call landed on it. Every caller
must declare its own `RE::ButtonEvent` locally, pass it by reference, and use that same object
directly — never copy or reassign it.

### Toggle-aim mods: why two synthetic injections exist at all

Neutralizing an event in the queue (zeroing `value`/`heldDownSecs`) only works for vanilla
hold-to-aim, which streams a fresh event every held frame. A toggle-aim mod sends one discrete
press/release and then goes silent, so there's usually nothing queued to intercept — hence the
synthetic press/release injections in `HookedPerformInputProcessing`.

### The two-click-to-exit-ADS bug, and the fix

`ReloadADSHold` calls `RequestSyntheticADSPress()` as a reload-simulated hold ends, nudging
vanilla's post-reload aim-resume check. For a toggle-aim mod, that press alone leaves
`gunState` reading "not aiming" for a frame — indistinguishable, from the mod's own side, from
"aim got cancelled," which such mods often handle by resetting their own toggle-state to off.
Left alone, the player needed two real clicks to exit ADS after a reload: the first re-armed
the toggle, the second cancelled it.

**Fix:** once vanilla genuinely resumes aiming (`gunState` 6 or 8), send a follow-up synthetic
*release* — reproducing the "press, then release-while-aiming" gesture a real toggle-on click
produces, so the third-party mod's own logic converts it back to its held state correctly.
`s_awaitingHoldRestoreRelease` tracks this pending follow-up; it's abandoned if a real
`SecondaryAttack` event arrives first, and times out after `kHoldRestoreTimeoutMaxFrames`
(~3s) if `gunState` never confirms aiming. Only one synthetic release is injected per frame —
`WaterRaise`'s cancel is checked first, hold-restore is the fallback, since the two conditions
are mutually exclusive in practice.

### Why the WaterRaise dominance block doesn't set `disabled=true`

ADS and Sprint are bound to `"SecondaryAttack"`/`"Sprint"` respectively (`PrimaryAttack` = left
mouse, `SecondaryAttack` = right mouse/ADS, `Sprint` = shift/gamepad). Both are HELD states
tracked by a `HeldStateHandler`, which updates `heldStateActive` from the event's value each
time it's processed. Disabling the event makes the handler skip it entirely, so an active hold
never receives its "release" and gets stuck. Zeroing `value`/`heldDownSecs` without disabling
lets the event still reach the handler as a legitimate "not held" signal, clearing state
through the game's own code path. (Unlike the Fire/Melee/Throw block above it, which isn't
held-state-tracked the same way and does set `disabled=true`.)

---

## RaycastUtils (`src/RaycastUtils.h`, `src/RaycastUtils.cpp`)

Thin wrapper around the engine's Havok-backed `TESObjectCELL::Pick` raycasting,
reverse-engineered because CommonLibF4 doesn't wrap it.

### `bhkPickData` sourcing

RE'd from the Commonwealth Ballistics PDB, cross-checked against both Ryan-rsm-McKenzie and
Dear-Modding-FO4 CommonLibF4 forks — all three agree on every offset. `field_0`
(`hknpCollisionFilter*`) must be set by the real constructor (`kPickCtor_ID`, REL::ID 526783)
and not left zeroed; calling only `Reset()` leaves it null and crashes the broadphase.

### Function offset sourcing

- `bhkPickData::ctor` — REL::ID 526783, the real initializer; `Reset()` is not a substitute.
- `bhkPickData::Reset` — REL::ID 0x6b01b, the engine's own per-cast entry point.
- `bhkPickData::SetStartEnd` — REL::ID 0xb67ce.
- `TESObjectCELL::Pick(bhkPickData&)` — REL::ID 434717. Replaces a previously-used raw
  `Pick(bhkWorld*, bhkPickData*)` at 0x859b1, which appears in neither CommonLibF4 fork and had
  no independent corroboration.
- Collision filter root — REL::ID 0x729f7, sourced from the Commonwealth Ballistics PDB;
  dereference once for the filter table base, then index by layer.

All confirmed via Ghidra against the clean 1.10.163 dump, PDB-named and XREF-consistent with
vanilla call sites.

### Why `bhkPickData` is constructed once and reused, never per-cast

The real ctor is only called by vanilla setup/update code, never once per cast — `Reset()` is
the engine's own per-cast entry point. An earlier version called the ctor on every raycast,
running it tens of thousands of times per session; this is suspected to have contributed to
intermittent CTDs in Havok's collision-body table (`ProximityLower`'s per-frame raycast was the
highest-volume caller). All raycasts run on the main thread only, so a single reused instance
is safe.

### Collision-layer blacklist naming caveat

Bits 47+ are "data defined" per-form layers in FO4's `COL_LAYER` enum with no fixed semantic
meaning. The names historically attached to bits 52/54/56
(`LIVING_AND_DEAD_ACTORS`/`TRAP_TRIGGER`/`CHARBUMPER`) don't correspond to what those bits
actually are, and are kept in the blacklist only because removing them is unverified either
way — don't trust those three names if retuning the mask.

### `kLayerWater`/`kLayerTerrain`

Bits 11 and 13, obtained directly from FO4Edit and verified in-game — used by
`WaterRaise`/`ProximityLower`'s ground/water raycast suppression.

---

## SharedTuning (`src/SharedTuning.h`)

### What belongs here vs. per-feature headers

Two categories only: the scaling providers' own intrinsics (speed/weight normalization ranges,
cache cadence, stat-curve math, safety clamps), and the handful of response fracs that feed a
provider multiplier consumed by *many* features at once. This is not a dumping ground for
every constant that happens to share a value — per-feature knobs (damping ratios, fade rates,
fidget thresholds) stay in their owning feature's header even when a default coincides with
something here, so each remains independently MCM-configurable. Only promote a constant here
when it's meant to move multiple features' behavior together as one dial. All values are
current in-game defaults, preserved byte-for-byte from their original per-feature locations at
the time they were promoted here.

---

## FidgetSound (`src/FidgetSound.h`, `src/FidgetSound.cpp`)

### `PlayLowerSound`/`PlayRaiseSound` native call

`PlaySoundByFormID` calls `REL::ID(376497)` with a 12-byte `SoundHandle` passed by value
(`id=0xFFFFFFFF` requests a new handle, `unk04=0`, `flags=1`) — signature confirmed against the
identical pattern in SimpleImpact-main's `src/main.cpp`.

Every trigger in this file shares the same underlying shape, driven by exactly one threshold per
site — arm (`wasMoving = true`) while a **speed** value is above `a_threshold`, fire once (latched,
no repeat until re-armed) the first tick that speed is at/below that *same* `a_threshold` — and both
entry points end in `TriggerFidget()` (sends the `fidgetStart` anim event). There is deliberately no
separate "moving" threshold distinct from the "settle" one: rising above the threshold never fires
anything by itself, it only arms the latch; only a drop back to/below it fires, and firing always
clears the latch, so the very next frame at the same speed can't re-fire — it has to climb back
above threshold first. An earlier draft used two thresholds (a higher "moving" one to arm, a lower
"settle" one to fire) for extra hysteresis margin; the user pointed out that's unnecessary — the
arm/fire edge itself already prevents re-fire chatter, so a second threshold was just redundant
tuning surface. Every site now has one `kFidgetSettleSpeedThreshold` constant, not a pair.

- `UpdateLowerRaiseFidget`/`FidgetState` — direction-aware: `a_isLowering` selects which of
  `PlayLowerSound()`/`PlayRaiseSound()` accompanies `TriggerFidget()` and which of
  `lowerFired`/`raiseFired` latches the fire, but the fire condition itself is the velocity-settle
  check above. Used by `CrouchLower`, `SpeedLower`, and `RelaxedLower`'s lower/raise cue (each has
  its own independently-tunable `kFidgetSettleSpeedThreshold` — do not re-merge them into
  `SharedTuning`, see that file's own "what belongs here" note). **Which velocity to feed it is not
  the same choice for all three** — see "Which speed drives the lower/raise cue" below;
  `RelaxedLower` is the one exception that does NOT use its own lowering-factor velocity.
- `TryTriggerSettleFidget`/`SettleFidgetState` — the direction-agnostic version, for the five sites
  that don't need a lower/raise-specific sound: `LeanPositioning`, `WeaponDrift`, `Flinch`,
  `LookInertia`, `ProximityLower`.

Originally `UpdateLowerRaiseFidget` crossed a fixed *factor* percentage (e.g. "75% lowered") instead
of a speed-settle, and each of these five newer sites used its own different trigger shape (an
offset-percentage crossing for one, a magnitude-below-threshold for others). The user asked for one
consistent method across all of it: "settling" is more precisely defined as *speed dropping near
zero* than as any one system's offset/magnitude/factor convention, so `UpdateLowerRaiseFidget` was
ported to the same speed-settle condition as `TryTriggerSettleFidget` rather than staying a separate
threshold shape — the direction-awareness (which sound plays, which latch fires) is now the only
thing distinguishing the two entry points from each other.

### Which speed drives the lower/raise cue

`CrouchLower` and `SpeedLower` each have exactly one lowering spring (`s_crouchFactor`/
`s_crouchVelocity`, `s_lowerFactor`/`s_lowerVelocity`), and `GetNodeContribution` applies it as a
direct proportional pose (`factor * maxAngle`, etc.) — that spring's velocity **is** the weapon's
actual on-screen rate of motion, so feeding it straight into `UpdateLowerRaiseFidget` is correct.

`RelaxedLower` is structured differently and does NOT follow that pattern. It has a *second* spring
— `s_transOffset`/`s_rotOffset` (`s_transVelocity`/`s_rotVelocity`) — that `Update()` builds by
reprojecting the weapon's actual rendered screen-space pose against a snapshot taken when the
lower/raise transition started (see `RelaxedLower` section below for the reprojection mechanics).
Because that reprojection captures the real, visible motion of the weapon during the transition —
GunDown/GunUp's own animation movement included — `s_lowerFactor`/`s_lowerVelocity` is redundant as
a fidget trigger for this feature: it's just the internal 0→1 blend ramp, not a second independent
motion. The pose-lock spring settling back to zero after the transition ends is the real "has the
weapon finished visibly coming to rest" signal, so `RelaxedLower`'s `UpdateLowerRaiseFidget` call is
fed `std::sqrt(LenSq(s_transVelocity) + LenSq(s_rotVelocity))` instead of `s_lowerVelocity` — one
settle detector, not two. (An earlier pass wired up a *second*, separate `TryTriggerSettleFidget` on
this same pose spring alongside a `s_lowerVelocity`-driven `UpdateLowerRaiseFidget` — that was
wrong: it fired the fidget/anim event off the wrong signal and double-counted the same underlying
motion. Fixed to the single call described above.)

### Real velocity vs. numeric-diff pseudo-velocity

`TryTriggerSettleFidget` is agnostic to where the speed value comes from — two sites feed it real
integrated spring velocity they already track, three don't have one reachable at the call site and
locally compute `(value - lastValue) / dt` each tick instead (`UpdateLowerRaiseFidget`'s callers are
covered separately above, in "Which speed drives the lower/raise cue"):

| Site | Speed source |
|---|---|
| `LookInertia` | Real spring velocity (`s_turnRot.velocity`/`s_pitchRot.velocity` in Conventional). **Bodycam is the one exception**: its hold-envelope's `.velocity` field is force-zeroed during the fast EMA "attack" phase (see this file's own `ApplyEnvelope`/hold-envelope section above), so reading it directly would misreport "settled" mid-attack — Bodycam instead numeric-diffs the combined yaw/pitch envelope magnitude. |
| `ProximityLower` | Real spring velocity (`s_lowerVelocity`) — already exactly what was asked for ("some velocity threshold... so it can happen when lowering or raising"), since it's magnitude-based and direction-agnostic. |
| `LeanPositioning` | Numeric-diff of `s_factor` — `s_springVelocity` is force-zeroed by design (direct proportional readout of `GetSmoothedLeanRollRad()`, not an integrated spring — see this file's own Tick() comment), so there's no real velocity to read. |
| `Flinch` | Numeric-diff of `InertiaUpdate::GetFlinchContribution`'s rotational magnitude — the `kFlinch_Rot`/`kFlinch_Trans` springs live inside `InertiaUpdate`, which exposes offset but not velocity. |
| `WeaponDrift` | Numeric-diff of each axis's raw `TrapezoidWave` output, **before** the `s_blendFactor`/`s_adsFade` amplitude multiplier — diffing the post-amplitude output would read every ADS-fade/blend-in transition as "movement" on all six axes simultaneously, which isn't a real settle event. |

### Why `WeaponDrift` alone needs a shared cooldown

It's the only one of the six with more than one concurrent oscillator (six independent axes) that
can cross settle-threshold within the same short window and each independently roll a fidget. A
single `s_fidgetCooldownTimer` (`kFidgetCooldown`, `WeaponDrift.h`) gates all six axes' calls: once
any axis is allowed to fire, the timer resets and every other axis's call is skipped (not evaluated,
so its own arm/settle latch doesn't advance) until the cooldown elapses — collapsing a burst into a
single fidget instead of several in quick succession. No other site has this problem since each has
only one settle condition per tick.

### `SharedTuning::kFidgetChance`

`TryTriggerSettleFidget` rolls this (a flat 0-1 probability) internally on every settle edge, across
all five of its sites — the single dial for how often any of these fidgets actually fire, independent
of how easy/hard each site's own `kFidgetSettleSpeedThreshold` is to cross. A failed roll still
consumes the edge (the state disarms either way) so it doesn't re-roll every frame until speed rises
back above the threshold. `UpdateLowerRaiseFidget`'s three sites do not roll this — see that
function's own doc comment for why (a functional transition cue, not a decorative fidget).

---

## ProcRecoil (`src/ProcRecoil.h`, `src/ProcRecoil.cpp`)

Per-shot procedural recoil: a spring impulse (`kRecoil_Rot`/`kRecoil_Trans`) kicked on every
shot, composed of a sway component (from `FatigueOscillator`'s current velocity) and an RNG
component, so recoil direction correlates with — but isn't identical to — current sway.

**Accum-rise scaling vs. Flinch — same shape, not identical.** The per-shot accumulation rise
(automatic weapons only) uses a narrower factor set than `controlScale`: penalty fatigue, bonus
one-stat/crouch/power-armor, mirroring `Flinch::kFlinchAccum_*`'s structure but with different
values (ProcRecoil's bonus stat is Strength, Flinch's is Perception; fatigue penalty 0.40 vs
0.30; power-armor bonus 0.30 vs 0.20) — these two formulas are similar in shape only, not
identical.

**Sway/RNG mix** (`kSwayInfluence`/`kRecoilVariance`, must sum to ≤ 1.0 per axis): each kick
component is `max * (sway_fraction + rng_fraction)`, so recoil direction is partly predictable
and partly random.

**Semi-auto flat scale** (`kSemiAutoRecoilScale`): a flat multiplier rather than blended
against a live driver like every other `_PenaltyFrac`/`_BonusFrac` constant, since semi-auto
recoil isn't meant to respond to accumulation state.

Translation (`kRecoil_Trans`) only fires on fully-automatic weapons — semi-auto gets rotation
alone — using independent RNG draws from the rotation impulse so the two don't move in
lockstep.

---

## AdrenalineJitter (`src/AdrenalineJitter.h`, `src/AdrenalineJitter.cpp`)

Two independent oscillator-amplitude contributions sum into one shared 3-axis jitter
oscillator: an adrenaline-rank-driven contribution (`adrenAmp`, requires
`AdrenalineRedone.esp` and rank > 0) and a `WetShiver`-driven wet/cold contribution
(`shiverAmp`, always independent of adrenaline). Both read the same driver values once per tick
(`weaponLerp`, `armLerp`, `percLerp`, `armCond`, `combatPressure`) but apply them through
entirely separate, independently-tunable constant sets — nothing is shared beyond the raw
driver reads.

`adrenAmp`'s gate (`kEnabled && s_espFound && s_adrenalineAV`) is checked inside the adrenaline
branch rather than as an early-return, so the shiver contribution keeps running even when
adrenaline jitter alone is disabled.

**The `0.91473` magic constant** (`OnFire()` and `GetDebugData()`, feeding
`MathUtils::InverseLerp(0.0f, 0.91473f, percLerp)`): the value of
`SpecialScaling::GetPerceptionLerp()`'s own curved output at PER 9, used as the ceiling for
fire-suppression benefit instead of the raw 1.0 a PER 10 stat would produce — a deliberate
design choice so PER 9 already grants full suppression-depth/duration relief without requiring
the true stat cap.

### `ComputeAdrenAmp`/`ComputeShiverScale`

Both `adrenAmp` and `shiverAmp` are computed once (`ComputeAdrenAmp` here,
`WetShiver::ComputeShiverScale` there) and called from both `Tick()` and `GetDebugData()`, so
the two can't drift apart on a future tuning change. `GetDebugData()` calls `ComputeAdrenAmp`
unconditionally (showing the hypothetical state even while disabled), while `Tick()` only
applies it when `kEnabled && s_espFound && s_adrenalineAV` all hold. `WetShiver::ComputeShiverScale`
stays owned by `WetShiver` even though `AdrenalineJitter::Tick()` is its only non-debug caller.

---

## AttachmentScaling (`src/AttachmentScaling.h`, `src/AttachmentScaling.cpp`)

Reads the equipped weapon instance's already-patched `BGSAimModel` (post-OMOD `ApplyMods`)
directly, rather than enumerating the weapon's OMODs and replaying their MUL+ADD property
deltas — every equipped weapon instance already gets its own distinct, mod-patched
`BGSAimModel`, so replaying the OMOD math would just recompute a value the engine has already
attached to the instance.

The accum-scale calculation avoids a raw base/instance ratio of
`AimModelRecoilShotsForRunaway`, a small raw shot-count (often 1-10) rather than a smooth
continuous stat — a direct ratio blows up for lightly-modded weapons (1→6 shots is a 6x ratio
despite being a minor buff). Instead the accum scale is a saturating function of the additive
shot-count delta: `scale = 1 / (1 + kRunawayAccumScaleFrac * (instShots - baseShots))`, so each
extra runaway-free shot buys a diminishing, bounded reduction.

`GetEquippedWeaponData()` centralizes the equipped-items walk + instance-data-with-base-fallback
pattern (see CLAUDE.md) that `ProcRecoil::Fire()`/`GetDebugData()` each used to reimplement
independently.

---

## CQBAiming (`src/CQBAiming.h`, `src/CQBAiming.cpp`)

A toggleable close-quarters aiming pose: a fixed 6DOF offset from the normal ADS pose, blended
in via a critically-damped spring (`s_factor`), plus a separate anchor-swap compensation
mechanism (camComp) that cancels the camera-position jump some weapons (especially scoped
ones) have when entering ADS.

### camComp: freeze after a blend window, in screen space

Mirrors `ReloadADSHold.cpp`'s own camComp architecture: track the camera-bone displacement
(current position vs. a captured hipfire baseline) live only for a short blend window right
after CQB's ADS session begins, then freeze it rather than recomputing indefinitely — the
camera-bone position isn't stance-invariant, so continuous diffing lets crouch/lean/look
motion leak in as anchor-swap. camComp exists to capture the discrete, one-time ADS-anchor
teleport, which fully ramps in during a short window and then stays put.

What gets frozen is the screen-space projection (`s_camCompScreen`), not the raw world-space
displacement. An earlier version froze the world vector and re-projected it through the live
render rotation every frame — wrong, because the anchor offset is fixed relative to the rig (it
rotates *with* the view); projecting through the engage-time rotation instead reproduces the
correct constant screen offset and holds it steady under look rotation. A world-fixed vector
re-projected via an ever-changing rotation let a large, depth-dominant displacement (a scoped
weapon's anchor swap is mostly forward/depth) bleed into the lateral/vertical axes as the view
rotated — worst on scoped weapons, negligible on irons.

### Blend-window re-arm is keyed to the ADS session, not CQB's own toggle

`UpdateCamComp` re-arms the live-track/blend window on the not-ADS→ADS edge of
`a_isADSActive`, not on CQB's own toggle state. An earlier version keyed the re-arm to CQB's
own active edge, so toggling CQB off/on within the same ADS hold re-armed tracking and
resampled a now-different-stance camera position as a fresh anchor swap. Tying the edge to the
ADS session means camComp tracks/freezes exactly once per hold regardless of how CQB or stance
changes in between. Tracking itself runs on `a_isADSActive` (not `CQBAiming::IsActive()`) so it
finishes and freezes correctly even if CQB is toggled on well after ADS entry;
`GetNodeContribution` gates the frozen value's actual visual effect behind CQB's own pose
factor.

### Stance transition mid-tracking: commit immediately, never pause-and-resume

If a stance transition (`CameraHooks::IsStanceTransitionActive()`) starts while camComp
tracking is still open, it commits immediately — freezing at whatever `s_camCompScreen`
currently holds — and never resumes tracking for that ADS hold.

An earlier version paused sampling during the transition and resumed after, on the assumption
the camera position becomes trustworthy again once the transition settles. It doesn't:
`CameraHooks`' stance-negation follower relaxes to 0 as the transition finishes, so at full
settle the position reflects the *new* stance, not a corrected version of the old one.
Resuming a diff against the pre-transition hipfire baseline then reads the entire stance-height
change as anchor-swap. Since camComp's only hipfire baseline is captured pre-ADS in one stance,
there's no way to validly resume after a mid-hold stance change — committing whatever partial
sample was already captured is the only safe option.

The blend window's *initial* freeze is separately gated on the same flag, to avoid baking a
still-in-flight stance negation into the very first sample when CQB is engaged mid-transition.
(A spring-velocity settle check was considered and rejected for the same reason it was rejected
for the stance negation itself — see CameraHooks — its parameters are user-tunable.) This gate
only delays the initial freeze; it doesn't re-arm tracking after a freeze.

### Negation sign convention

The measured displacement, once projected to screen space, is stored negated
(`s_camCompScreen = { -dispScreen.x, -dispScreen.y, -dispScreen.z }`) — `GetNodeContribution`'s
translate output is the offset actually applied to the camera, which must be the negation of
the raw measured drift to cancel it (same `transDev → appliedTrans` relationship
`ReloadADSHold::Update()` uses). Dropping this negation once pushed the viewmodel further from
center instead of cancelling the drift.

### Hipfire baseline settle timer

The hipfire position baseline (`s_hipfireCamPos`) is only (re-)captured once genuinely not-ADS
continuously for `kCamCompHipfireSettleSec` (mirrors `FovSmoothing`'s `s_hipfireFovTarget`
pattern), not on the first not-ADS frame — the camera-bone position is still visibly
transitioning throughout the ADS-exit blend, and a short gate kept re-syncing the baseline to
the still-moving pose, causing a jolt on ADS exit.

### Spring stiffness scaling

`ComputeEffectiveSpringK` scales the pose-factor spring's base stiffness by the same
contextual signals `RelaxedLower::GetStiffnessAndDamping` / `ClipSpeed::UpdateRampWindow`
already use for their own springs/ramps (weapon/arm weight, movement speed, fatigue, arm
condition, Strength, crouch, combat pressure, power armor) — one shared implementation used by
both `Tick()` and `GetDebugData()`, since CQB only has one spring state, unlike
`RelaxedLower`'s lower/raise/fast-raise branches.

---

## MathUtils (`src/MathUtils.h`)

Central math/matrix library. Two conventions here are load-bearing and kept as short warning
comments directly in the source (not fully moved here) because misreading them silently
produces wrong-but-plausible camera/rotation code elsewhere:

- **World/local matrix convention.** The engine-provided `camRot` (e.g. a node's
  `world.rotate`) maps WORLD → LOCAL when used directly via `MatVecMul(camRot, v)` — the
  opposite convention from a self-built matrix like `GetCameraRotationMatrix`'s output, used as
  local-to-world. Swapping `camRot`/`MatTranspose(camRot)` without checking which kind of
  matrix is in hand is the single most common way to introduce a heading-dependent bug in this
  codebase.
- **`OrbitAroundPivot`'s asymmetric transpose.** The rotation term uses `rotDelta` untransposed
  (`MatMul(rotDelta, camRot)`) but the position term uses `MatTranspose(rotDelta)`. This is not
  a bug — using `rotDelta` untransposed in both collapses the orbit into a plain in-place
  rotation with no pivot displacement. Do not "simplify" these to match without redoing the
  derivation below.

### Tuning constant naming convention

`_PenaltyFrac`/`_BonusFrac` classify by gameplay outcome for the player, not by whether the raw
formula adds or subtracts — ask "does turning this up make the thing better or worse to play
with," not "does the multiplier rise above or fall below 1.0." A driver affecting two opposing
outcomes at once (e.g. a single "crouch AP flow rate" throttling both drain and bonus-regen) is
neither — name it neutrally (`_RateFrac`) and document both effects. `_Seconds` is additive
game-seconds; `_CurveExp` is a `std::pow()` exponent reshaping a `[0,1]` curve. Every
`_PenaltyFrac`/`_BonusFrac` constant must carry a one-line formula comment at its declaration,
since the suffix alone no longer implies the sign.

### `ComposeWorldAimAngles` — why not a naive angle add

Naively adding a camera-relative deviation's decomposed roll/pitch directly onto the base world
aim angles is only a first-order approximation valid when the camera is looking roughly level —
as `baseXAngle` approaches vertical, a fixed camera-relative "yaw" increasingly diverges from a
matching world-yaw change (the same effect that makes longitude lines swing wildly near Earth's
poles). This function instead rotates the actual local forward vector using the camera's real
basis at the base angle, then re-extracts world angles from the resulting 3D direction, which
stays correct at any pitch.

### `LinearPenaltyKMult` — why linear, not hyperbolic

`result = max(floor, 1.0 - frac * x)`. Deliberately linear rather than a hyperbolic divisor
curve so a config value maps directly and intuitively to "how much is lost at the reference
point."

### `OrbitAroundPivot` — full derivation

Orbits a camera around a world-space pivot so that a rotation delta R, expressed in
camera-local axes (the small-angle convention `GetCameraRotationMatrix`/`InertiaUpdate`'s
springs use throughout), makes a fixed world point at `pivot` (e.g. the real, unmoved Weapon
node) render as spinning about itself rather than arcing/translating across the screen.
Degenerates to camera-pivot behavior when `pivot == camPos`.

R must be conjugated through the camera's current world orientation before being applied to
world-space quantities — applying it directly is heading-dependent, since R's axes are only
meaningful relative to the camera's current facing.

**Derivation:** let Rw be the true world-space rotation such that a rigid body fixed at `pivot`
with orientation L (local-to-world), rotating by Rw about its own origin, sends world points
`P → pivot + Rw*(P - pivot)`. Matching the OLD camera looking at that fictional rotated body
against the NEW camera looking at the real, unmoved body, using engine-convention `camRot`
(world→local) and `L = camRot^T`:

```
camRot_new = camRot_old * Rw
camPos_new = pivot + Rw^T * (camPos_old - pivot)
```

`rotDelta` (the actual parameter) is Rw expressed in camera-local axes:
`Rw = camRot_old^T * rotDelta * camRot_old`. Substituting into `camRot_new` collapses to
`camRot_new = MatMul(rotDelta, camRot_old)` — a left-multiply with no transpose. Substituting
the same Rw into `camPos_new` does *not* similarly cancel — it requires `MatTranspose(rotDelta)`,
not `rotDelta`. These two terms needing different transposition is intentional (see the
load-bearing warning above).

`camRot` here must be the engine-provided `world.rotate` field, which — per this codebase's
established usage (`CameraHooks::GetRenderRotationFromNode` applies it directly, no transpose,
to convert world vectors to local/screen space) — maps world → local via
`MatVecMul(camRot, v)`.

### `PenaltyMult`/`BonusMult`/`ConditionalBonusMult`

`SpeedLower`, `CrouchLower`, and `RelaxedLower` each compose their own contextual spring-K
breakdown from a different subset of terms, with their own `baseK` and frac constants — only
the three multiplicative shapes those terms are built from are shared here (pairs with
`LinearPenaltyKMult` above for the floored/linear variant a few terms use instead).

### `ReprojectRelativePose`

The pose-reprojection step `RelaxedLower::Update` and both `ReloadADSHold::Update` branches
each run against their own reference (start) pose — same transpose-multiply-not-Euler-subtraction
reasoning as `InstabilityLayer`'s own rotation deltas (see `ARCHITECTURE.md#InstabilityLayer`,
"Why matrix transpose-multiply").

### `StepSpring`/`SpringVelocityStep`/`SpringPositionStep`

Shared critically-damped spring integration, factored out of near-identical copies that had
independently accumulated in `LookInertia`, `PitchLeveling`, `WaterRaise`, `InertiaUpdate`, and
`RelaxedLower`. `StepSpring` is the scalar form (explicit target). The 3-axis form is split into
`SpringVelocityStep`/`SpringPositionStep` — rather than one combined step — because every
existing call site clamps velocity (`ClampLen`) between accelerating and integrating position,
and collapsing that into one function would either drop the clamp or silently change behavior by
applying it in the wrong place. `dragCoeff` on `SpringVelocityStep` is optional per-axis `v*|v|`
drag (`InertiaUpdate` only) for a thick-fluid feel that limits high-speed snaps.

### `ResolveModFormID`

`VignetteOverlay::Install` needs this plugin's own light/full FormID for a locally-authored
form. Centralized here since it isn't feature-specific; the legacy `ViewmodelDoF::Initialize`
(removed) previously reimplemented the same smallFiles/files scan + compile-index shift
independently.

---

## FovSmoothing (`src/FovSmoothing.h`, `src/FovSmoothing.cpp`)

Critically-damped spring that drives `RE::PlayerCamera::fovAdjustCurrent`/`fovAdjustTarget`
toward the engine's own target, replacing vanilla's `fovAdjustPerSec` ramp so FOV zoom settles
on the same timeline as the ADS position/rotation spring.

### Why the spring reads `fovAdjustTarget` with edge-detection instead of directly

Both `fovAdjustCurrent` and `fovAdjustTarget` are parked at our own smoothed value every frame
(see below), so most frames `cam->fovAdjustTarget` just reads back what was written last
frame. Reading it unconditionally as "the target" would make the spring self-referential and
stall. `s_trueTarget` only updates when the raw field differs from `s_lastParkedFov`, meaning
vanilla reacted to a real event (ADS/VATS/Pip-Boy/etc.) — including `ReloadADSHold`'s own
forced `sightedStateExit` during a reload, so FOV relaxes to natural during the hold the same
way it would with the mod disabled.

### Why the hipfire FOV baseline is captured here instead of read from a raw engine field

CQB Aiming's "1x zoom" override needs a reliable "what does unzoomed look like" value.
`RE::PlayerCamera::firstPersonFOV` produced garbage values in-game (wrong offset/layout, or a
field not meaningfully populated for this purpose). `s_trueTarget` is already proven correct,
so capturing it while genuinely hipfire is the reliable source instead.

### Why the hipfire capture requires 2 consecutive non-ADS frames

`RaiseSuppression::IsADSActive()` flips false synchronously the instant `sightedStateExit`
fires, but vanilla's own `fovAdjustTarget` write hasn't caught up for that one frame and still
reads the just-exited (possibly scoped) value. Capturing on that single transient frame (e.g.
during an ADS-reload's forced `sightedStateExit`) clobbers the hipfire baseline to the wrong
value for the rest of the session. The reload-continuation path re-arms
`RaiseSuppression::SetADS(true)` one deferred task-frame later, so requiring 2 consecutive
false frames reliably rejects that blip while adding one frame of latency to a genuine
capture — the same "gap-frame" pattern `ReloadADSHold.cpp` uses for its own aim-speed-ratio
capture.

### Why both `fovAdjustCurrent` and `fovAdjustTarget` are parked at our value every frame

Vanilla's own `fovAdjustPerSec` ramp keeps running regardless of what we do to
`fovAdjustCurrent` alone; leaving its target untouched let vanilla keep chasing the real target
and periodically re-snap our value. With current == target every frame, vanilla's own ramp has
nothing left to do. `adjustFOV` is forced true so the engine keeps re-deriving the render
frustum from `fovAdjustCurrent` every frame.

---

## VignetteOverlay (`src/VignetteOverlay.h`, `src/VignetteOverlay.cpp`)

Native re-implementation of `VignetteControl.psc`'s `VignetteVFX.Play()`/`Stop()`, driving a
screen-space vignette shader's alpha directly from Flinch's damage-flinch level rather than
going through Papyrus.

### RFCT form resolution history

`Install()` resolves `GAH_VignetteRfct` as `GunsAreHeavy.esp` local form ID `0x002`, confirmed
by directly parsing the ESP's own RFCT record — the Papyrus script's property-assignment
comment claimed local ID `0x803`, which was wrong and silently broke resolution. The ESP's
actual record is ground truth, not the script comment.

### Native dispatcher sourcing

`s_instantiateArt`/`s_instantiateShader` are
`ReferenceEffect::InstantiateTransientHitEffect<BGSArtObject/TESEffectShader, ...>` — the two
functions `VisualEffect.Play()` dispatches to depending on whether the RFCT form carries an art
object or an effect shader. Call args mirror the decompiled dispatcher exactly, including its
own no-op-if-no-3D gate.

### Why the cached shader property is never dropped on alpha-zero

`UpdateAlpha()` deliberately does not reset `s_shaderProp` when alpha decays to 0 — the
underlying node is a persistent, Play()-once overlay that never leaves the scene tree, so
dropping the cache would force an unnecessary node-tree re-walk on the next re-trigger, causing
a brief vignette dropout around rapid alpha cycling (e.g. ADS exit). Only `root != s_lastRoot`
(a genuine 3D reload) or `Invalidate()` (save load) should re-acquire it.

---

## WaterRaise (`src/WaterRaise.h`, `src/WaterRaise.cpp`)

Lifts and levels the viewmodel when the muzzle/grip nears the water surface, applied as a
camera-space translate/rotate contribution (never touches a skeleton node directly — collected
by `InertiaUpdate::GetProceduralTransform`/`GetOrbitedRotation` into `CameraHooks.cpp`'s
`s_procTranslate`/`s_procRotate`, the same path `SpeedLower`/`CrouchLower`/`ProximityLower`
use).

### Why s_raiseZ is gated on the "Weapon" node but s_levelFactor chases the muzzle

The real "Weapon" bone is only ever used elsewhere as a fixed pivot to orbit the camera
around — WaterRaise's own correction never moves it, which makes it useless as a cumulative
feedback target (an earlier version tried that and `s_raiseZ` climbed without bound) but
exactly right as a direct, non-cumulative gate: since the correction can't influence it, the
node's live clearance cleanly reads "does the grip already clear the water, right now." The
muzzle is the only quantity that *does* respond to both channels, so `s_levelFactor`'s
closed-loop deficit is measured against it instead.

### One spring, two channels

`s_raiseZ` (Z translate, unbounded) and `s_levelFactor` ([0,1] rotation blend, capped at 1.0)
are stepped by the same `StepSpringChannel()` update rule under the same K/damping ratio, so
rise and leveling move with identical timing — they still need separate position/velocity
state since they track different-unit targets with different caps (same pattern the
ADS/Recoil `SpringState`'s per-axis offset uses). Splitting the two channels' *targets*
between node/muzzle while sharing spring *dynamics* reproduces three emergent behaviors
(level-only, Z-only, or both) with no explicit branching, and avoids a raise/lower oscillation
the first version had when rotation derived directly from a near-instant step function of
`s_raiseZ`'s own position.

### Remaining 5 DOF

Roll/yaw/translate-X/Y are scaled by a `[0,1]` factor *derived* from `raiseZ` itself
(`clamp(raiseZ / kRaiseZFullPoseRange, 0, 1)`), making them impossible to desync. External
systems (`RelaxedLower`, `InputBlockHooks`, `ProximityLower`, `CrouchLower`) read this same
factor via `GetRaiseFactor()` to decide when WaterRaise dominates them.

### World-space basis gotcha

Measurements use the true world camera position (`RE::PlayerCamera`'s `cameraRoot`), never the
first-person skeleton's "Camera" bone — that bone is camera-relative *render* space
(re-centered each frame for float precision), not a true world coordinate. Mixing the two
bases previously sent `s_raiseZ` to several thousand units.

### Level-correction composition order

The look-down counter-rotation (`levelCorrection`) is composed as the outer (left) factor
relative to the raise pose, sitting as close as possible to the outermost operator among
WaterRaise's own terms in the larger orbited-rotation chain. That chain is otherwise all
small-angle perturbations, so this composition is visually correct though not exact at extreme
look-down angles.

### kInputBlockThreshold

One threshold gates several dominance behaviors at once: ADS/Sprint input is blocked and an
already-active ADS/Sprint is force-ended, an active Sprint is also directly cleared in
`Tick()` (a persistent toggle flag, unlike ADS's per-frame held state), `RelaxedLower` is
forced to GunUp, and manual GunDown input is refused.

### Reconciling with PitchLeveling

`levelCorrection` and `PitchLeveling`'s own counter-rotation are both pitch-leveling corrections
and get matrix-multiplied together at the actual composition site
(`InertiaUpdate::ComputeOrbitedRotationNoJitter`), so left ungated they would compound rather than
either alone accomplishing the leveling. `PitchLeveling` is the side that backs off — see
ARCHITECTURE.md#PitchLeveling's "Reconciling with WaterRaise" — since WaterRaise's correction is
functionally tied to keeping the muzzle clear of the water, not purely cosmetic. `WaterRaise`
exposes `GetLevelCorrectionRad()` (`s_downPitch * s_levelFactor`, isolated from the raise-pose
tilt) for that comparison; `WaterRaise`'s own output is never suppressed in return.

---

## WeaponDrift (`src/WeaponDrift.h`, `src/WeaponDrift.cpp`)

Continuous idle sway oscillator (six independent trapezoidal-wave axes) layered under the
other procedural systems, blended out while ADS.

### Why the ADS fade is a continuous spring, not a fixed-duration timer

`s_adsFade` is a critically-damped spring toward 0 (ADS) / 1 (hip-fire), fading this channel's
amplitude in place — the same way every other orbited channel fades — instead of an earlier
instant-cut + hand-off design that repositioned this rotation from its sandwiched spot inside
the orbited-rotation composition chain to the outermost factor of a different composition.
Since rotation composition doesn't commute, the same numeric value produced a different net
camera rotation in the two positions, causing a single-frame spike. A fixed-duration progress
timer also forces the fade to jump to whatever value the curve takes at t=1 under a new
direction on every ADS toggle, discarding wherever the fade actually was — a spring has no
such reset, so reversing its target just continues integrating smoothly, and rapid ADS
toggling never snaps.

---

## WeightScaling (`src/WeightScaling.h`, `src/WeightScaling.cpp`)

**Power-armor armor-weight freeze/snapshot.** Entering power armor force-unequips normal armor
with no detectable marker on the item — the engine tracks its own restore-on-exit list
somewhere unreadable by this mod. Rather than detecting "should this armor still count," the
system snapshots the last computed non-PA armor weight while not suited, and substitutes that
frozen snapshot back in while suited.

**The incapacitated-guard race condition.** Normal armor gets unequipped early in the PA
climb-in sequence, before `SpecialScaling::IsInPowerArmor()` actually flips true.
`ForceRefresh()`, called from the sheathe events that fire during that exact window, would
otherwise clobber the cached snapshot with 0 before the real pre-PA weight was captured.
`AnimEventHook::IsIncapacitated()` (already gating the same camera-override transition
elsewhere) is reused to detect "state is in flux, don't trust this reading" and skip updating
the snapshot during that window.

---

## FatigueSystem (`src/FatigueSystem.h`, `src/FatigueSystem.cpp`)

**AP drain/regen state machine while ADS.** Four states cross standing/crouching ×
stationary/moving:

- **Standing, stationary:** AP is frozen — the system counteracts all vanilla regen each frame
  by latching the AP value on entry and draining back any upward delta.
- **Standing, moving:** drain scales linearly with speed (`kMovementDrainRate` at reference run
  speed).
- **Crouching (`kCrouchFatigueRateFrac` = 0.50, applied to both drain and regen):** stationary
  regenerates AP at 50% of the player's true live vanilla regen rate (read from the
  `restoreAPRate` actor value, so it already includes Agility/perks); moving drain is halved
  the same way. The freeze latch advances by the applied regen amount each frame so the next
  frame doesn't see the mod's own regen as a vanilla delta to fight.

**Why regen isn't delta-tracked.** An earlier approach passed through a fraction of vanilla's
own per-frame regen delta, but vanilla applies a post-sprint delay and near-full-AP slowdown
that makes the delta often imperceptible. The current approach instead computes a fixed
fraction of the player's true rate directly and applies it unconditionally each frame.

Vanilla FO4 does not suppress AP regen during ADS on its own — this system's freeze/counter-drain
is the only thing stopping it.

**`GetTrueBaseJumpHeight`'s GMST sourcing.** Computed the same way the engine itself does:
`bhkCharacterController::Jump` writes `controllerScale * height * kHavokUnitsPerGameUnit` into
`jumpHeight`, and `Actor::Jump`'s normal player path sets `height = fJumpHeightMin` GMST for a
non-swimming jump with no jump-height actor value set. Reading the GMST directly avoids
depending on `charController->jumpHeight`, which is an uninitialized placeholder until the
engine's own `Jump()` has fired at least once, and stays correct if a game-settings/MCM mod
changes the GMST at runtime.

---

## PitchLeveling (`src/PitchLeveling.h`, `src/PitchLeveling.cpp`)

Counter-rotates the viewmodel's pitch back toward level once the player's camera pitch moves
outside a configurable deadzone (`kPitchWindowDeg`), scaling up progressively as pitch
approaches the game's look-clamp (`kMaxPitchAngleDeg`) — the same "current + deficit → spring"
shape as `WaterRaise`'s `s_levelFactor` channel, but driven by camera pitch and symmetric
(looking up levels exactly like looking down).

### kMinFollowFrac

Caps how far leveling can *ever* pull the weapon, not how strong the pull is — the same
contract `ReloadADSHold::kReloadHold_SustainFrac` uses for its own rotation-negation floor.
`1.0` = leveling has no effect at any angle; `0.0` = at full ramp strength the weapon can be
pulled all the way to world-level.

### Why engagement is fully suppressed (not scaled down) during ADS/movement/fire

- **ADS**: sight alignment must never be touched by an automatic correction.
- **Movement**: suppressed during a counter-strafe reversal or crouch-just-started.
- **Fire**: recoil pushes camera pitch the same way a deliberate look would — without
  suppression, leveling would fight recoil recovery by counter-rotating the viewmodel back
  toward level mid-string.

### Reconciling with WaterRaise

`WaterRaise` runs its own pitch-leveling correction (`levelCorrection`, look-down only) while
near the water surface — see ARCHITECTURE.md#WaterRaise's "Reconciling with PitchLeveling". Left
alone, both corrections would compound at their shared composition site instead of either
achieving its intended leveling amount. `PitchLeveling` resolves this by comparing its own
would-be correction magnitude against `WaterRaise::GetLevelCorrectionRad()` each frame in
`ComputeTarget()`, and fully suppressing itself (same idiom as the ADS/movement/fire gates above,
not a partial scale-down) whenever WaterRaise's is the larger of the two. WaterRaise's own output
is left untouched either way, since its correction is functional (keeping the muzzle clear of the
water) rather than purely cosmetic — the residual double-application in the rarer case where
PitchLeveling's own correction is larger is minor, since WaterRaise's magnitude is small in that
case by construction.

### Steep-pitch ground/water exclusion for ProximityLower

Once the un-sprung pitch ramp (`ComputeRamp()`, the same deadzone/`SmootherStep01` curve that
drives engagement) reaches `kProximityExcludeGroundRampThreshold`, `ProximityLower`'s raycast
drops both the terrain and water layers from its collision mask via
`ShouldExcludeGroundFromProximity()` — the same pair `WaterRaise::IsActive()` already excludes
above, just triggered by look angle instead of water proximity. The ramp is used instead of a raw
pitch-degree threshold so this tracks the same curve (deadzone included) PitchLeveling itself
engages on, rather than a second, independently-tuned angle. It's evaluated unsuppressed — ADS/
movement/fire/water suppression only affects whether the leveling *correction* applies, not
whether the raycast should ignore ground/water. Without it, looking sharply down/up at open
ground or water reads as "close to an obstacle" and triggers a lowering pose that has nothing to
do with an actual nearby wall/object.

---

## ClipSpeed (`src/ClipSpeed.h`, `src/ClipSpeed.cpp`)

Frame-by-frame weapon draw/sheathe/chamber/reload speed control via direct Havok clip
manipulation. Player active graph = `manager->GetGraph(activeGraph)` (index 1);
`activeNodes[i]` is `hkbNodeInfo*`, live node = `m_nodeClone` @ +0x08; draw/sheathe clip =
`animationName` contains "Equip"/"Unequip", `mode == 0`; write lever = `clip->playbackSpeed`
(+0xB0). `ReadClipDuration` reads the clip's content duration via the runtime
animation-control chain `clip+0xD0 → +0x38 → +0x18 → hkaAnimation+0x14`, every hop guarded,
returning -1 on anything unexpected.

### Self-start detection — bug history

`OnBeginDraw()`/`OnBeginChamber()` are normally called from `AnimEventHook`'s handlers, but
`Tick()` also runs its own self-start probe every frame while all four trackers are idle,
directly detecting a live Equip or chamber clip instead of waiting for an event:

- **Draw self-start.** Some equip paths (the pipboy-exit "quick draw") never fire
  `BeginWeaponDraw` at all — only the completion event fires, sometimes with the Equip clip
  already well underway. `IsDrawActive()` stayed permanently false for that sequence, so other
  systems gating on it (e.g. `CameraHooks`' weapon neutral-pose capture) had no way to know a
  draw was in progress. Fixed by probing for a live Equip clip directly.
- **Chamber self-start.** The natural candidate event, `initiateBoltStart`, also fires on
  plain semi-auto weapons while ADS'd with no genuine bolt clip afterward, so keying off it
  reported `IsChamberActive()==true` for up to 0.5s on every semi-auto ADS shot — a false
  positive that leaked into `InstabilityLayer`'s oscillation gate and `AnimEventHook`'s reload
  bookkeeping. Fixed the same way: detect the clip's actual presence directly, which also
  naturally covers genuine hip-fire bolt-action.

Both probes only run while fully idle, so neither can re-trigger mid-draw/mid-chamber.

### Why reload doesn't use the sigmoid ramp

Draw/sheathe/chamber scale via a Hill-equation sigmoid ramp with an emergent window K
accumulated from weight/movement/fatigue/condition/combat-pressure penalties minus
Strength/crouch/power-armor bonuses (`UpdateRampWindow`). Magazine reload instead uses a flat
constant penalty (`kADSReloadSpeedPenalty`): native speed hip-fire, reduced while genuinely
reloading under aim, further stacked with a zoom-scaled extra penalty
(`kADSReloadZoomSpeedPenalty`, summed not multiplied) ramping from none at 1x zoom to full at
`SharedTuning::kMaxZoomMagnification` — a bigger scope makes fumbling a mag change more
punishing. No other scaling applies to reload; `localTime` there only drives
termination/overlay display.

### `TickTrackedClip` — shared driver, per-instance quirks

Draw/sheathe/chamber/reload all drive the same find → duration-probe → ramp/apply → terminate
shape through one generic `TickTrackedClip`, parameterized per call site: chamber/reload
self-start off `FindXClip` rather than a guaranteed event use a looser 0.5s find-grace vs.
draw/sheathe's tight `kFindGrace`; `a_applySpeed` uses the sigmoid ramp for draw/sheathe/chamber
and the flat ADS-conditional multiplier for reload; `a_onEnd` calls each tracker's own
end-state cleanup, with chamber/reload additionally clearing `AnimEventHook::SetReloading(false)`.

### Chamber dips — simulating an animation pool we don't have

FO4 only ships one chamber/bolt-cycle animation per weapon, unlike Bodycam-style games that draw
each action from a pool of several variant clips so no two repeats look identical. Rather than
author multiple chamber animations (not viable for every weapon in the mod's scope), `ClipSpeed`
fakes that variance by injecting short Gaussian "dip" valleys into the chamber clip's own sigmoid
speed curve — the character's hands occasionally fumble the cycle, slow briefly, then recover,
exactly as if a slower take from a pool had been picked for that rep. This is chamber-only:
draw/sheathe/reload keep the plain sigmoid/flat curves, since the "which take fired" framing only
makes sense for a repeated per-shot action.

Dips are rolled once per chamber cycle, in `RollChamberDips()` (called from `OnBeginChamber()` —
the same single choke point both the event-driven and self-start chamber paths pass through, so
a fresh roll happens exactly once per cycle regardless of trigger source) and cleared in
`EndChamberActive()` so a stale roll never bleeds into the next cycle. `ApplyChamberDips()` then
subtracts each active dip's Gaussian falloff from the sigmoid speed at the clip's current
progress `p`.

**Chance, depth, and width all scale linearly with `Flinch::GetCombatPressure()`** between a
baseline (0 pressure) and a worst-case tuning constant (100% pressure) — `kChamberDipBaseChance`/
`kChamberDipMaxChance`, `kChamberDipMinWidth`/`kChamberDipMaxWidth`,
`kChamberDipMinDepth`/`kChamberDipMaxDepth`. This was a deliberate simplicity choice: combat
stress makes chambering both more likely to stumble *and* makes each stumble more pronounced,
but only chance/count is allowed to vary dip-to-dip within one roll — depth/width are shared
across all dips landed in the same cycle, driven purely by that cycle's pressure snapshot,
rather than independently randomized per dip. There's deliberately no baseline-zero-pressure
gate: `kChamberDipBaseChance` is nonzero so a rare dip can still happen at full calm, since the
underlying premise (an inconsistent human, not a combat-only mechanic) should hold even
standing still.

**Dip count uses a geometric half-as-likely chain, not independently tuned per-index chances.**
The first dip rolls against a single pressure-scaled `chance`; each subsequent dip (up to
`kChamberDipMaxCount`) rolls against half the previous dip's chance, and the roll stops at the
first miss. This was chosen over separate `chance1`/`chance2` constants because it generalizes to
any `kChamberDipMaxCount` without adding a new tuning constant per additional dip slot, and
because "the Nth stumble in a row is less likely than the (N-1)th" is the natural shape for this
kind of compounding-mistake randomness.

**Dip placement** uses `kChamberDipEdgeMargin` to keep centers away from `p=0`/`p=1` (a dip right
at the very start or end of the clip reads as a stutter on the cut, not a mid-animation fumble)
and `kChamberDipMinSpacing` with a bounded retry loop to keep two dips from landing on top of
each other and reading as one wider dip instead of two distinct ones.

**No separate floor constant.** Early design considered a `kChamberDipFloor` to keep dips from
crushing speed too low, but `kChamberDipMaxDepth` already caps the worst-case subtraction — the
final clamp in `ApplyChamberDips` only needs a hard `0.0f` safety floor to prevent a negative
playback speed, not a tunable one.

The debug overlay's ClipSpeed sigmoid graph bakes the current cycle's rolled dips directly into
the drawn curve (not just the moving current-position dot) so the actual valley shapes are
visible in-game once determined; because a dip can pull a chamber point below the ramp's own
`minSpeed` floor, that graph's canvas normalizes to `[0,1]` instead of `[minSpeed,1]`, with a
thin reference line marking where `minSpeed` sits.

### Investigated and reverted: confining dips to before the last audio cue via `hkbClipTriggerArray`

A dip placed after the chamber clip's last sound cue (the bolt-closing "chambered" clack, or
whatever foley the animation carries) would look wrong — the audio would fire on schedule while
the visual playback stutters around it. This was investigated as a way to confine dip placement
to before that cue, and reverted — **the mechanism found does not carry sound-cue data**, so
placement is unconditional again (`RollChamberDips()` places centers across the plain
`[kChamberDipEdgeMargin, 1 - kChamberDipEdgeMargin]` range, no cue lookup).

**What was confirmed, via Ghidra against named Havok symbols that survived in the FO4 1.10.163
exe:** `hkbClipGenerator` carries a `triggers` member (`hkRefPtr<hkbClipTriggerArray>` at offset
`0x98`) pointing at an `hkArray`-shaped list of `hkbClipTrigger` entries (stride `0x20`:
`localTime` float at `0x00`, `relativeToEndOfClip`/`acyclic`/`isAnnotation` bools at
`0x18`/`0x19`/`0x1A`), each embedding a `localTime` at which an event fires as the clip plays —
walked every frame by `hkbClipGenerator::processCyclicTriggers`/`processAcyclicTriggers`.
Event-id → name resolution was also confirmed (`hkbBehaviorGraph::data +0x68 → stringData →
eventNames[id]`, via decompiled `hkbEvaluateExpressionModifier::getEventId`).

**Why it doesn't work for this purpose:** logging every trigger's resolved name across three
different bolt-action weapons (Hunting Rifle, Pipe Revolver, Pipe Bolt-Action) showed all three
share one generic clip (`Animations\44Pistol\WPNBoltChargeReady.hkt`) whose `isAnnotation=true`
triggers are named `Idle`, `staggerBackLarge`, and `throwEnd` — animation-graph flow-control/pose
markers, not sound cues (`throwEnd` in particular is a generic "action wrapping up" marker reused
wholesale from an unrelated action). Nothing in the array correlates with the actual chamber
sound. FO4's chamber-sound triggering mechanism is evidently something else entirely (most likely
fired by game code directly, or via a realtime `BSAnimationGraphEvent` payload distinct from
anything Havok's internal trigger array carries) — not investigated further, since the immediate
need (dip confinement) doesn't require finding it. If a future feature needs the real cue timing,
start from `AnimEventHook.cpp`'s realtime event dispatch rather than repeating this RE pass.

At the time, the confirmed `hkbClipTriggerArray`/`hkbClipTrigger`/event-name-lookup layout was
removed from `AnimGraphRE.h` along with the app-side reader/logger in `ClipSpeed.cpp`, since
nothing in the project consumed it. `hkbClipTrigger`/`hkbClipTriggerArray` were later re-added
verbatim (same confirmed offsets) for the chamber-reversal system below, which needed annotation
*positions*, not names — the event-name-lookup half (`hkbBehaviorGraphStringData`/
`hkbBehaviorGraphData`, `ResolveEventName`) was not revived, since nothing needs event names
anymore either.

### Chamber-dip graph resolution — narrow widths need finer sampling

The debug overlay's sigmoid curve (below) originally sampled 50 points across the canvas. That's
fine for the plain sigmoid, but a narrow chamber dip (`kChamberDipMinWidth`/`kChamberDipMaxWidth`
are meant to be configurable well under `0.02`) can be narrower than the ~0.02-wide gap between
samples — the fixed-resolution line plot then either straddles the dip's peak entirely (understating
its depth) or renders it as a jagged spike instead of a smooth valley, independent of whether
`ApplyChamberDips`'s underlying math is correct (it is — the Gaussian formula has no narrow-width
failure mode; it's purely a plotting-resolution artifact). Bumped to 400 samples so dip shapes
render accurately at any configured width. Note this is display-only: the actual applied speed is
still evaluated once per real frame from the clip's continuously-advancing local time, so a very
narrow width (order of one frame's worth of clip-local-time advancement or less) can still look
like an abrupt one-frame speed hitch in real gameplay rather than a smooth dip — an inherent
frame-rate/timestep limit, not something the graph fix or the dip math can resolve.

### Chamber reversal ("fumble-and-redo") — annotation-driven

A further step past the dip system: instead of only slowing the chamber clip down, briefly play
it *backward* — as if the hand had to redo part of the bolt-cycle motion, not just do it slower.
Reuses the exact same lever the dip system already relies on (`a_node->playbackSpeed =
s_originalSpeeds[a_node] * speed`, in `TickTrackedClip`) — a negative `speed` makes the engine's
own local-time integration count down instead of up. **Confirmed working in-game** — this started
as a single hardcoded trigger at a fixed `p = 0.5` purely to validate the mechanism existed at
all, then was promoted to the design below once that held up.

**Reversal points come from the clip's own interior annotations — re-using the same
`hkbClipTriggerArray` RE trail that was investigated and reverted for the audio-cue-confinement
attempt above.** That attempt failed because the triggers didn't correlate with sound; for
*this* purpose the correlation with sound doesn't matter — any animation-authored annotation
marks a real joint in the motion, which is exactly what a fumble point should land on. So the
`hkbClipTrigger`/`hkbClipTriggerArray` structs were re-added to `AnimGraphRE.h` (same confirmed
offsets, no new RE needed) purely to walk `isAnnotation` entries again.
`ReadChamberInteriorAnnotationProgresses()` sorts every `isAnnotation` trigger's effective time
and returns every one **except the first and last** — those two are consistently clip-authored
start/end bookkeeping markers (the earlier trigger-name dump showed things like `Idle` at the
very start and `throwEnd` at the very end), not mid-motion joints worth re-doing. Interior points
are further confined to a fixed `[0.30, 0.70]` progress window (hardcoded in
`ReadChamberInteriorAnnotationProgresses`, deliberately not a tuning constant — see "Fixed,
non-tunable values" below) — too early risks a reversal walking all the way back to the start of
the animation, too late risks reversing in a stretch where chambering has effectively already
finished (the player would see the bolt rewind after the round is already home).

**Shares `kChamberDipEnabled`** — there's no separate reversal toggle; disabling dips disables
reversals too, since both are aspects of the same "the animation isn't perfectly consistent"
system. **Severity is shared per cycle, chance is independent per point** — deliberately mirroring
the dip system's shape: `EnsureChamberReversalsRolled()` rolls one `duration` and one `speedMult`
for the whole cycle from `Flinch::GetCombatPressure()` (`std::lerp` between the `Min`/`Max`
constants, "Min" = value at 0% pressure, "Max" = at 100%, same naming convention as
`kChamberDipMinWidth`/`kChamberDipMaxWidth`), but each interior point independently rolls its own
`armed` flag against one shared `chance` value — no per-point decay chain like the dip system's
"each subsequent dip is half as likely."

**Candidate points aren't capped, but firings are.** `s_chamberReversal.points` is a `std::vector`,
not a fixed array — however many interior annotations a clip has (within the progress window
above) is how many candidate points get their own independent chance roll. Firings themselves are
capped at one per cycle via `s_chamberReversal.hasFired`: once a reversal fires,
`ApplyChamberReversal` disarms every remaining point so none of them can trigger later and the
debug overlay stops showing them as armed. This was deliberately built as "roll every point, then
cap how many actually fire" rather than "only ever roll one point," so raising the cap later (if
ever) wouldn't require touching the rolling logic at all — the array of armed candidates already
exists, only the firing-side cap would change. (Uncapped was tried first, to see how it felt —
multiple mid-cycle reversals in a row read as excessive, hence the cap.) The only other
bound left is the pre-existing sanity cap on the raw `hkbClipTriggerArray` read itself (rejects a
corrupt/absurd `triggersSize`) — a memory-safety guard, not a design choice.

**Fixed, non-tunable values.** Unlike every other reversal/dip parameter, the `[0.30, 0.70]`
progress window and the one-reversal-per-cycle cap are hardcoded directly at their point of use
(`ReadChamberInteriorAnnotationProgresses`, `ApplyChamberReversal`) rather than living as
`kChamber*` constants in `ClipSpeed.h`. This is deliberate — these two are considered settled
design decisions, not values meant to be exposed for further tuning, unlike the chance/duration/
speed-mult ranges which are expected to keep getting adjusted via the debug overlay.

**Rolling is deferred, for the same reason the reverted dip-cue-confinement attempt deferred
placement.** `EnsureChamberReversalsRolled()` needs the clip pointer and its duration, which
`TickTrackedClip`'s shared driver doesn't resolve until the first successful tick after
`OnBeginChamber()` — so it's guarded by `s_chamberReversal.rolled` and called from the chamber
`ApplySpeedFn` lambda in `Tick()`, retrying each tick until the clip/duration are ready.

**Why edge-triggered instead of a progress-range check.** The dip system's `ApplyChamberDips` can
safely check "is `p` within a Gaussian's meaningful range of some center" every frame, because `p`
only ever increases during a dip (dips slow the clip, they don't reverse it). A reversal breaks
that assumption: once active, `p` itself moves backward, so a naive "trigger while `p` is near
some point" check would flip on, cause `p` to drop, immediately flip off again (since `p` is no
longer "near" the trigger), which lets the clip move forward again, re-enter the check, flip back
on — an oscillation with no natural exit. `ApplyChamberReversal` avoids this with an explicit
one-shot state machine instead: each point's `armed` flag disarms the instant `p` crosses its
`triggerProgress`, starting a **real-time** timer (this cycle's rolled `duration`, not a progress
window) during which the multiplier is pinned to this cycle's rolled `speedMult` regardless of
what `p` does. Because a point's `armed` flag can only go true→false once per cycle, no single
point can retrigger even if a later reversal walks `p` back over it.

**Debug overlay** shows each interior point as a tick mark on the sigmoid graph (amber = armed
this cycle, dim gray = not armed), plus a point-found/armed-count text line and the existing red
"Chamber Reversal: ACTIVE" indicator. `GetDebugData()` deliberately never calls
`ApplyChamberReversal` itself for display purposes (that would double-advance the shared timer
outside of `Tick()`'s real update) — it only reads `s_chamberReversal`'s current state.

### Duplicate casing ejection from reversals — `CasingEjectGuard` (`src/CasingEjectGuard.h/.cpp`)

A chamber reversal walking clip-local time backward and then forward again can cross the same
in-clip point twice. Confirmed via Ghidra RE (not guessed): bolt-action weapons have their
fire-time casing eject deliberately disabled by a weapon-instance-data flag bit (set by the
`ModBoltAction` OMOD property, bit `0x400000`) and instead eject via an animation-driven handler,
`EjectShellCasingHandler::executeHandler`, during the bolt-cycle clip itself — exactly the clip
`ClipSpeed` reverses. Both that path and the normal fire-time path converge on one function,
`TESObjectWEAP::EjectShellCasing` (`REL::ID 1578899`, free function — MinHook per the top-level
CLAUDE.md's RIP-relative-prologue rule), which keeps no dedupe state of its own — nothing in the
engine stops a second call from spawning a second `BSTempEffectDebris` casing. Confirmed real via
in-game testing, not just RE analysis.

**The guard is a simple per-cycle latch, not a reversal-window check.** `CasingEjectGuard` hooks
`EjectShellCasing` and calls `ClipSpeed::ShouldSuppressCasingEject()` before letting the player's
call through. That function checks `s_chamberHasEjected`, reset only in `EndChamberActive` (never
in `OnBeginChamber` — the real eject call can arrive before self-start polling has even set
`s_chamber.active`, so resetting there would wipe out a legitimate eject that already happened
moments earlier; see the live-probe note below). It does not gate on whether a reversal is
currently active — the *legitimate* first eject can itself land inside a reversal window, so
gating on "is a reversal active right now" would have suppressed real ejects as often as duplicate
ones. "Has this cycle already ejected" is the correct condition regardless of how the duplicate
call happens to occur. **Confirmed fixed in-game.**

**Live probe, not `s_chamber.active`.** The real animation-driven eject call is dispatched by the
engine and can arrive before `ClipSpeed`'s own once-per-frame self-start polling notices the clip
and sets `s_chamber.active`. `ShouldSuppressCasingEject()` therefore does its own direct
`FindChamberClip` probe at the moment it's called, rather than trusting `s_chamber.active` — this
also correctly returns "not our concern" for non-bolt-action weapons' normal fire-time ejects
(no chamber clip exists for those), so the latch can never wrongly suppress an unrelated weapon.

### Fixed: `OnChamberInterrupt` was ending tracking mid-clip on a false signal

A single physical bolt-throw could occasionally roll and fire a dip or a reversal more than once,
with `EndChamberActive` and the next `OnBeginChamber` only a few milliseconds apart. Two prior
theories — structurally separate Havok clip activations, and a transient `FindChamberClip`
detection miss — were both tested with direct logging (clip pointer/name/local-time identity
across the transition; a full `activeNodes` dump at the moment of any miss) and **both were
disproven**: it's the same clip pointer throughout, still genuinely playing (local time
progressing normally, not parked at 0 or `duration`), and `FindChamberClip` never actually failed
to find it.

**Confirmed root cause:** `AnimEventHook.cpp` calls `ClipSpeed::OnChamberInterrupt()` on the
`"ReloadEnd"`/`"reloadStateExit"` animation events — logging showed these fire **partway through a
normal bolt-action chamber clip** (~82% progress in the reproduction case), not only at a genuine
magazine reload's end. Bolt-action cycling apparently routes through the same reload-state-machine
events a real magazine reload uses. `OnChamberInterrupt` had no way to tell the two apart, so it
unconditionally ended chamber tracking on either — while the chamber clip was still actively
playing. Self-start then immediately picked the same still-live clip back up as a fresh cycle
(correctly, since it genuinely was still progressing — see `IsFreshClipActivation` below), rolling
a second independent dip/reversal/eject chance for the tail end of the same throw.

**The fix:** `OnChamberInterrupt()` now checks whether a chamber clip is still actually present via
`FindChamberClip` before ending tracking. A real magazine reload or weapon switch has no live
`"Bolt"`-matching clip at that moment, so those interrupts still go through untouched; a
`"ReloadEnd"`/`"reloadStateExit"` that fires mid-chamber-clip is now ignored, letting the clip
finish naturally under one continuous tracked cycle. This is a direct fix for the confirmed
mechanism, not a timing heuristic.

**`IsFreshClipActivation` is a separate, complementary fix for a different real bug**, also
confirmed via logging: after a chamber clip *genuinely* finishes (`p >= 1.0`), the same node can
linger in `activeNodes` with local time parked at `duration` rather than being immediately removed
— self-start would otherwise re-detect that stale, already-finished instance every single frame,
instantly computing `p~=1.0` again and re-triggering an `OnBeginChamber`/`EndChamberActive` loop.
`IsFreshClipActivation` rejects a candidate clip whose local time is already at/near its own
duration, so self-start only picks up activations that are genuinely still advancing.

The casing-eject guard's live probe and per-cycle latch needed no changes for this specific bug —
the underlying premature-interrupt issue just happened to not produce an observable duplicate
casing in the logs collected, since the real `EjectShellCasing` call always arrived before the
mid-clip interrupt point.

### `kEnabled` gating gaps

`ShouldSuppressCasingEject()` is hooked independently of `Tick()`, so it kept running its latch
even with `kEnabled` off — and since nothing resets that latch outside `Tick()`'s own cadence, a
disabled mod could get stuck suppressing every eject. It now short-circuits to "never suppress"
and clears the latch while disabled. `Tick()` also now restores original playback speed and clears
all `active` flags the moment `kEnabled` goes false mid-cycle, so `IsChamberActive()`/etc. can't
report a stale "still active" signal to other systems (`InstabilityLayer`, `CameraHooks`) once
disabled.

### Draw/sheathe dips

The same Gaussian dip mechanic now also applies to draw and sheathe, gated by `kDrawDipEnabled`
(separate from `kChamberDipEnabled` — draw/sheathe are a materially different physical action, so
they get their own chance/width/depth tuning, mirroring how `kDrawTuning`/`kChamberTuning` are
already separate). Draw and sheathe share one dip pool (`s_drawDips`) since they're mutually
exclusive, rerolled fresh in both `OnBeginDraw`/`OnBeginSheathe`. No reversals here — that stays
chamber-only, since it depends on the chamber clip's own interior annotations.

`RollChamberDips`/`RollDrawDips` and `ApplyChamberDips`/`ApplyDrawDips` are thin wrappers around
generic `RollDips`/`ApplyDips` templates, added when the second near-identical copy of the roll/
apply logic would otherwise have been ~40 duplicated lines.

### Fixed: dips could compound with the ramp window into a hard freeze

`ApplyDips` originally subtracted a dip's `depth` directly from the sigmoid-ramped speed
(`std::clamp(speed - dipAmount, 0.0f, speed)`). Near a dip's edge margin, if the emergent ramp
window `K` was even moderately large (weight/fatigue/combat-pressure all push it up), the ramped
speed could already be well below 1.0 there — e.g. `K≈0.4` puts the ramped speed at `p=0.20`
around `0.38`. Subtracting a depth of `0.65-0.80` drove that negative, clamped to exactly `0.0f`.
Since that value is written straight to `playbackSpeed`, the Havok clip's local time stopped
advancing completely — `p` stayed pinned at the dip's center, re-evaluating the same zero result
every frame, until combat pressure decayed enough (`0.12/s`) to shrink `K` and lift the ramp back
above the depth. A real freeze, not just a slow patch, and it could last a long time under
sustained combat pressure.

**The fix:** the dip's `depth` now reduces a nominal `1.0` reference instead of the live ramped
speed (`speed * clamp(1 - dipAmount, 0, 1)`), so it can never blow past what the ramp already
allows into a negative value that clamps to a hard zero — the two effects combine
multiplicatively instead of stacking additively.

---

## AnimEventHook (`src/AnimEventHook.cpp`)

Central animation-event dispatch: a vtable hook on `BSAnimationGraphEvent::ProcessEvent` at
player offset `0x038`, filtered to the player's own sink so nearby NPC/Raider events are
ignored. Drives draw/sheathe/ADS/reload/drink/camera-override state flags consumed throughout
the mod, plus one piece of reactive vanilla-lowering recovery.

### gunState transitional-sub-state discovery

`player->gunState` is not a stable "is aiming" boolean — it's a transitional sub-state code
that churns through values across a single reload/transition sequence, and only reliably reads
`{6,8}` ("aiming") at the exact instant `sightedStateExit` fires; even one task-frame later it
has moved on. An earlier implementation polled it live inside the deferred re-engage task and
never worked reliably for this reason. Fixed by capturing `gunState` synchronously into
`s_wasAimingAtLastExit` right when `sightedStateExit` fires, and handing the deferred task that
captured value instead of re-polling — the same "capture now, decide later" pattern
`ReloadADSHold::CaptureExitPose()` uses.

### Deferred-task re-arm bug history

Both the `ReloadEnd`/`reloadStateExit` handler and the `kEventADSExit` handler defer their real
teardown by one task-frame rather than tearing down synchronously, because of two bugs:

- **Crouch/stand mid-reload restart.** Crouching or standing mid-reload can force the
  animation graph to restart the reload entirely — a lone `reloadStateExit` (no accompanying
  `ReloadEnd`) is immediately followed, same tick, by draw/sneak/reload-restart events with no
  fresh `sightedStateExit`. Since `ReloadADSHold::Begin()` is only ever scheduled from a fresh
  `sightedStateExit`, tearing the hold down synchronously left it with no way to re-engage for
  the restarted cycle. Deferring the teardown one task-frame, and only tearing down if the
  reload didn't immediately restart, fixed this.
- **RaiseSuppression stuck-true bug.** `ReloadADSHold::Begin()` refuses to engage if the
  player already released ADS once earlier in the same reload cycle
  (`s_suppressedThisReload`). An earlier re-arm branch set
  `RaiseSuppression`/`FatigueSystem`/`ProximityBrace`'s ADS flags to true unconditionally with
  no matching check — so in the suppressed-reload case nothing actually engaged, but
  `RaiseSuppression::IsADSActive()` was left stuck true, unrecoverable until app restart since
  nothing else re-derives that flag. Fixed by gating the re-arm branch on
  `!ReloadADSHold::IsSuppressedThisReload()`.

### Synthetic-press CTD history

Toggle-aim mods send a single press/release pair and then keep the player aiming internally,
so `InputBlockHooks::IsADSButtonHeld()` reads false almost immediately even though the player
is still aiming, and — unlike a real hold-ADS player — vanilla's animation graph never fires a
fresh `sightedStateEnter` as it settles back into ADS after a reload. The fix nudges the graph
with `InputBlockHooks::RequestSyntheticADSPress()`, only when `!IsADSButtonHeld()`. A prior
refactor of the synthetic-press construction that violated `RequestSyntheticADSPress`'s
required build-in-place construction rules (see `InputBlockHooks.h`) caused a reproducible CTD.

### Reload-continuation logic

When `sightedStateExit` fires and a reload immediately follows in the same event batch, the
mod simulates ADS continuing through the reload via `ReloadADSHold` rather than letting the
viewmodel visibly exit/re-enter ADS. The synchronous exit handler tears down the plain
ADS-state booleans and captures the exit pose immediately (not deferred, so the reference is
the true interruption pose), but deliberately does not call `ViewmodelDoFShader::OnADSExit()` —
unlike the plain booleans, `OnADSEnter()` has real visible side effects (a focus-blur pulse,
ramp-timer reset), so toggling Exit-then-Enter across the one-frame gap would fire a spurious
DoF blip on every reload performed while ADS-held. The deferred task one frame later decides,
using `s_isReloading` plus `adsHeld`/`wasAiming`, whether to re-arm the hold (continuation) or
apply the real `OnADSExit()` (genuine release).

`s_isReloading` is set unconditionally in the reload-start handler (not gated on
`!s_expectingChamber`) — a stale `s_expectingChamber` left over from an earlier `WeaponFire`
with no intervening `ReloadEnd` was incorrectly suppressing `s_isReloading` for a genuine later
full reload.

### Stance-transition continuation (crouch/stand)

The same "spurious exit, not a real one" problem also happens on a plain crouch/stand toggle
while ADS'd, with no reload involved — the outer "ignored as a duplicate" guard on
`sightedStateExit` only covers `ReloadADSHold::IsActive()` already being true (mid-hold). For
plain ADS, the exit handler runs and the deferred task's disambiguation, keyed purely on
`isReloading`, always fell through to the genuine-exit branch — resetting the DoF ramp on
every crouch/stand while ADS'd even though the viewmodel never left ADS visually.

Fixed by adding a second branch to the deferred task, using
`CameraHooks::IsStanceTransitionActive()` (the same fixed-duration grace window
`CQBAiming`/`InstabilityLayer` already use to filter this exact class of engine noise)
combined with `adsHeld`/`wasAiming`: `!isReloading && stanceTransition && (adsHeld ||
wasAiming)` re-arms the plain booleans with no `ReloadADSHold` engagement, since nothing about
the viewmodel's pose or camera anchor actually changes on a stance toggle. As a second,
independent layer of protection, `ViewmodelDoFShader::OnADSEnter()` was also made idempotent (a
no-op while already active), robust to duplicate/redundant Enter regardless of exact event
ordering.

### Other notable findings

- **Chamber tracking is not event-driven.** `initiateBoltStart` also fires on plain semi-auto
  weapons while ADS'd with no bolt clip following; `ClipSpeed` now self-starts chamber tracking
  by detecting the chamber clip's actual presence directly (see `ClipSpeed.cpp`).
- **Water-drinking gate.** Drinking fires `drinkStart`, then ~4s later goes straight to
  `weaponDraw` with no `BeginWeaponDraw` in between (unlike every other draw path), so this
  window can't be caught by the usual draw/sheathe/camera-override events. `s_isDrinking` is
  gated into `IsIncapacitated()` and cleared at `kEventDraw`, and defensively at
  `kEventBeginSheathe`/`CameraOverrideStart` in case the drink is interrupted.
- **CQBAiming's Remember-mode contract.** `CQBAiming::OnADSEnter()` fires unconditionally on
  every `sightedStateEnter`, including reload-ADS-hold continuations — required by its
  Remember-mode contract, the opposite of `ViewmodelDoFShader::OnADSEnter()`, which must be
  skipped during a hold continuation.
- **Power-armor climb-in leak.** The PA climb-in sequence fires `CameraOverrideStart` but
  never a matching `Stop`, which would leave `s_cameraOverrideActive`/`IsIncapacitated()`/the
  pipboy fader stuck true for as long as the player stays suited.
  `PowerFirstPersonInitialized`/`FirstPersonInitialized` reliably mark when camera control
  returns to the player, so the handler force-clears the flag there regardless of prior value.

---

## InstabilityLayer (`src/InstabilityLayer.h`, `src/InstabilityLayer.cpp`)

A reactive Lissajous wobble (faster than `FatigueOscillator`'s breathing sway — 1.18/0.87 Hz
vs. 0.52/0.31 Hz, no breathing-plateau warp, no random drift) that only engages when the weapon
is genuinely being moved around by other systems. It never free-runs.

### The two-source external-motion signal

Two independent, additively-combined sources feed the reactive gate:

1. **World-camera swing** (`CameraHooks::GetWeaponNodeCamRelRenderPos`/`GetBarrelPoseDeviation`,
   weapon node vs. the viewmodel skeleton's "Camera" NiNode — the real, world-visible camera).
   Captures genuine animation-driven weapon swing at full strength, since the systems that
   smooth the separate viewmodel-only camera (`SprintTransition`, the ADS follower,
   `RelaxedLower`, `ReloadADSHold`) never touch this signal. **Gated, not continuous** — only
   accumulates while one of five systems is actively mid-effect (`ClipSpeed`'s
   draw/sheathe/chamber/reload states, `RelaxedLower::IsTransitioning()`,
   `ReloadADSHold::IsActive() && !IsInBeginTransition()`, `SprintTransition::IsTracking()`,
   `CameraHooks::IsADSTracking()`), so ordinary locomotion/camera turning (which also moves
   this signal) never contributes. `ReloadADSHold`'s masking-only windows
   (`IsInBeginTransition()`, `IsLingering()`) are excluded from the gate — both are
   full-negation windows that would otherwise leak their own masking as if it were real
   motion. Per-frame weight is the largest weight among whichever gate(s) are open, since this
   source is one undifferentiated delta rather than per-system. `ClipSpeed` gets three
   separate weights (draw+sheathe, chamber, reload) since it modulates three functionally
   distinct clips.
2. **Direct-read systems' own contribution**, read directly from their APIs, never from
   either camera: CQBAiming, WeaponDrift, Flinch, Explosion, SpeedLower, CrouchLower,
   LeanPositioning, LookInertia, PitchLeveling, ProximityLower, JumpImpulse, StrafeRoll,
   WaterRaise — all confirmed purely-viewmodel effects that never reach source 1. **Ungated**,
   safe since it never touches either camera. Each system's contribution is scaled by its own
   `Params::weightXxx` (default 1.0) before combining, since naturally large motions (CQB's
   fixed pose) otherwise dominate the shared amplitude threshold over naturally subtle ones
   (Flinch's near-miss impulse). Explosion is a separate spring channel from Flinch, sharing
   only the composited matrix, and reads via its own accessor with its own weight.

Permanently excluded from both sources: `AdrenalineJitter`, `FatigueOscillator`, `ProcRecoil`,
`WetShiver` — none read directly, and `ProcRecoil`'s animation-driven muzzle-climb only reaches
source 1 during a gated window (further suppressed by the fire gate). The ADS follower's
steady-state offset is also excluded from source 2 (only its transition gates source 1),
analogous to Sprint/`RelaxedLower`/`ReloadADSHold`'s own held offsets.

Both sources track baseline/delta the same way (seed-on-first-frame, matrix
transpose-multiply for rotation deltas — see below) and their deltas sum before computing
external speed.

### Stance/lean and fire suppression layered on top

- **Crouch/stand transitions and continuous leaning:** `stanceProxy` is a skeleton node
  injected upstream of the "Camera" bone specifically so its motion reaches the engine's real
  camera computation and shows up in source 1. `CameraHooks::IsStanceTransitionActive()` gates
  the transition window; `GetSmoothedLeanRollRad()` is diffed and subtracted from the delta's
  roll component for continuous leaning.
- **Firing:** weapon-fire animation swing is genuine motion source 1 would otherwise capture,
  but reacting to it stacked disruptively on top of the shot's own recoil/flinch feedback.
  Gated via `RaiseSuppression::IsFireSuppressActive()` (re-arms each shot, so the gate stays
  closed for a whole automatic burst), but released early the instant
  `ClipSpeed::IsChamberActive()` detects a live chamber clip — otherwise manual
  chamber-cycling weapons (bolt/lever/single-action) had their chamber clip's genuine
  world-camera swing suppressed for nearly the clip's entire duration.

### Why matrix transpose-multiply, not Euler-angle subtraction, for rotation deltas

Euler-angle subtraction (`curEuler - prevEuler`) is only a valid small-rotation approximation
near identity orientation — if a large, held rotation is baked into the common reference both
frames share (a big lean angle, or CQB Aiming's -35° pose), the decomposition becomes
nonlinear and can suppress or distort genuinely small ongoing motion. `MatMul(Transpose(prev),
cur)` cancels whatever large orientation is common to both frames and leaves only the genuine
small delta — the same pattern `CameraHooks`' own ADS-follower baseline uses. Lean's own
frame-to-frame roll change stays a plain scalar subtraction, since it's always genuinely small.

### Per-system weight multipliers and player-state scaling

Each direct-read system's translation/rotation is scaled by its own weight before combining:
1.0 = unchanged, >1 exaggerates, <1 damps, 0 disables it for this layer only — the system's own
real effect elsewhere is untouched either way. Player-state scaling (`ScalingTuning`,
`ComputeContributorMult`) mirrors `ClipSpeed::TuningParams`' contributor set using the
"provider multiplier" pattern from `SharedTuning.h`: `result = base * (1 + frac * lerp)`,
applied unclamped to both oscillator magnitude and amp-smoothing tau — a bonus (STR/crouch/
power armor) can push felt magnitude/tau below base, a penalty (weight/speed/fatigue/limb
condition/combat pressure) above it, with no ceiling.

### Why kWeightCrouchLower needs a runtime-only compensation multiplier

`crouchBonus` (in `ScalingTuning`) scales the *whole* oscillator's magnitude, not
per-contributor, so it can't be structurally excluded from `CrouchLower`'s own held
crouched-state contribution — both are gated on the same crouching span. Without
compensation, `CrouchLower`'s contribution would be suppressed twice (once by its own weight,
once by the global crouch bonus). `Tick()` applies a runtime-only compensation multiplier
(`1 / max(1 - crouchBonus, 0.01)`) on top of the configured `kWeightCrouchLower`, derived live
so it tracks `crouchBonus` even if retuned — `kWeightCrouchLower` itself must stay at its plain
configured value and never have a compile-time bump baked in, or the compensation
double-counts.

---

## InertiaUpdate (`src/InertiaUpdate.h`, `src/InertiaUpdate.cpp`)

The central spring-physics hub: one independent spring per tunable event category (ADS,
Recoil, Stance, Flinch, Explosion — each with its own K/damping so MCM can expose them
separately), plus direct-assignment "follower" channels (Sprint, ReloadADSHold) that own their
own easing curves instead of spring integration.

### The orbit-vs-legacy-camera-local rotation architecture

Two ways a system's rotation can reach the camera:

- **Orbit path** (`GetOrbitedRotation`/`ComputeOrbitedRotationNoJitter`, via
  `MathUtils::OrbitAroundPivot`): the camera is rotated *around the real Weapon node* instead
  of around its own eye, so the weapon appears to rotate about itself with genuine pivot
  displacement. Used by: recoil, Flinch, Explosion, sway, WeaponDrift, SpeedLower,
  CrouchLower, StrafeRoll (partial), ProximityLower, JumpImpulse, LeanPositioning, LookInertia's
  Conventional rotation, PitchLeveling, AdrenalineJitter, InstabilityLayer's oscillation.
  Translation for all of these still flows through `GetProceduralTransform` unaffected.
- **Legacy camera-local path** (composed directly in `GetProceduralTransform`'s `a_rotate`):
  rotates the camera around its own eye. Four systems stay here: **Sprint** (pre-conjugated
  into the camera world frame separately for heading-independence, unrelated to the orbit
  mechanism); **Stance** (drives the stance-proxy skeleton node, not the camera, so orbiting
  doesn't apply); **RelaxedLower** (its rotation+translation "hold, then release" illusion is
  tightly coupled as one unit — splitting rotation onto the orbit path broke that coupling,
  since translation smoothing stopped working); **the ADS rotation smoother** (used to live on
  the orbit path, where its correction applied with inverted handedness — imperceptible on a
  small ready→ADS sweep but visibly overshooting on the large GunDown→ADS sweep). The ADS
  offset uses a `-=` accumulation convention (`offset = -cumulative`) while RelaxedLower's
  legacy convention is `+cumulative`, so `GetProceduralTransform` negates the ADS offset to
  match.
- **StrafeRoll — partial exception:** splits its roll angle between both paths by an
  ADS-driven blend, since rolling around the weapon-node pivot displaces the camera laterally
  (invisible at hip-fire, but drifts iron sights off-center in ADS) — the blend eases toward
  pure legacy roll while ADS is active, orbit-path look at hip-fire.
- **CQB Aiming — a separate exception**, on neither path here: its rotation lives entirely in
  `CameraHooks.cpp`'s `HookedMove1stPersonToOrigin`, folded into the reference matrix fed to
  `OrbitAroundPivot`. Two earlier placements were tried and reverted (composed directly in
  `GetProceduralTransform`, which left every orbited system computed in the pre-CQB-tilt
  frame; and conjugated around the orbit result while also left composed in
  `GetProceduralTransform`, which double-counted it) — do not re-add it here without removing
  it from `CameraHooks.cpp`. CQB's *translation* is deliberately not rotated by `cqbRot` in
  `GetProceduralTransform` either — three attempted forms all produced a visible orbit/arc as
  roll changed; the real fix lives in what `CameraHooks` projects the translation *through*
  (augmenting `s_origCamR` with `cqbRot`, the same pattern used for Sprint).

### Why GetTotalDeviationMatrix composes in this specific order

Matches `CameraHooks`' own compose order (legacy rotate first, then the orbited rotation
left-composed on top) so the bullet aims where the visually-composited barrel actually ends up
pointing. Uses the jitter-*excluded* rotation directly rather than calling `GetOrbitedRotation`
and algebraically cancelling jitter back out, since that cancellation only works if jitter is
the rightmost factor of the whole product — not guaranteed.

The barrel-pose fold-in measures the live weapon-node orientation relative to a captured
neutral "ready" pose (`CameraHooks::GetBarrelPoseDeviation`) — a direct pose measurement that
captures animation-driven barrel pointing `GetProceduralTransform`'s rotate doesn't know about
(sprint pose, relaxed-lower pose, etc.), transposed because the measured delta is neutral→current
and the bullet deviation needs the opposite handedness. For sprint specifically, the smoothed
weapon hold (`GetSprintRotation`) is left-composed onto the barrel pose so the bullet follows
the smoothed weapon rather than the raw animation pose; identity when not sprinting.

The final composed matrix is returned directly as a camera-relative rotation — never
decomposed into two scalar angles added onto world xAngle/zAngle, since that additive shortcut
is only a first-order approximation valid near level aim and diverges (yaw-only, worsening with
pitch) near vertical. Callers compose via `MathUtils::ComposeWorldAimAngles` instead.

### SeedADSFollower's handoff purpose

Used by `ReloadADSHold` to hand off its own exit-residual hold to the ADS-follower spring once
the post-reload settle-motion linger elapses, instead of both independently correcting the
same camera output at once — avoids a janky ADS-exit transition when the player releases ADS
soon after a reload. The follower's own K/damping then owns settling the seeded offset to
zero, from a baseline captured fresh off the raw pose.

---

## CameraHooks (`src/CameraHooks.h`, `src/CameraHooks.cpp`)

The central hook file: owns the viewmodel camera, the world-camera stance proxy, the
muzzle/projectile-origin tracking, and the ADS-follower gate chain that feeds
`InertiaUpdate`'s ADS spring. Densest file in the project — read this section before touching
anything here.

### Camera identity

Two entirely separate mechanisms — every other section below assumes this distinction:

- **`s_ptr_1stPersonCamera`** (`REL::ID 380177`, hooked via
  `Set1stPersonCameraLocation`/`Move1stPersonToOrigin`/the muzzle-flash position hook) is
  **viewmodel-only**. Moving it changes how the weapon/hands render and nothing else —
  confirmed against GunMover, an unrelated mod hooking this exact triad/REL::ID for the
  identical purpose. Every system that manipulates it (SpeedLower, CrouchLower, RelaxedLower,
  Sprint, the ADS spring, ReloadADSHold, StrafeRoll, ProximityLower, JumpImpulse,
  LeanPositioning, LookInertia, AdrenalineJitter, WaterRaise, the sway/jitter oscillators) is
  therefore confined to the viewmodel by construction.
- **`stanceProxy`** is a skeleton node injected upstream of the "Camera" bone inside
  `firstPerson3D`, mirroring the node-insertion technique in UneducatedShooter's own lean
  nodes. Moving a node upstream of "Camera" changes what the engine derives the real,
  world-visible camera position from, so `stanceProxy`'s smoothed crouch/lean motion genuinely
  reaches the real camera, and the viewmodel rides along naturally.

**Raw `NiCamera` axis convention**: a raw `NiCamera`'s `world.rotate` does not use the same
local-axis convention as a plain skeletal bone. `GetRenderRotationFromNode`'s remap (bone
convention: local X=right, Y=up, Z=backward) is specifically for the "Camera" bone — applying
it to `s_ptr_1stPersonCamera`'s own `world.rotate` produces a basis misaligned with the
camera's true view direction. The correct raw `NiCamera` convention (matching
`ApplyScreenLock`'s established use of `world.rotate`, no remap): local X=forward, Z=right,
Y=up. `world.rotate`'s rows also aren't guaranteed unit length for a camera object the way
they are for a bone — normalize before any dot-product-based projection.

Thirteen systems (CQB Aiming, WeaponDrift, Flinch, Flinch Explosion, SpeedLower, CrouchLower,
LeanPositioning, LookInertia, PitchLeveling, ProximityLower, JumpImpulse, StrafeRoll,
WaterRaise) need to register on the "Camera" bone / world-camera side but never reach it
directly (`s_ptr_1stPersonCamera`'s smoothing systems would hide the very swing being
measured, and its always-on cosmetic oscillators would add spurious motion). `InstabilityLayer.cpp`
resolves this by reading each system's own contribution API directly instead — see
`InstabilityLayer.cpp`'s `Tick()` before adding a similar feature that needs to pick one of
these two cameras.

### Overlay screen-lock correction (persistent)

The vignette quad sits ~30 units in front of the viewmodel camera, so rotating/translating
that camera to fake viewmodel motion pivots it like a barrel tip (a position swing, not
orientation, so `world.rotate` can't fix it). Unlike the muzzle compensation (camera-aligned
local frame), the overlay's frame isn't camera-aligned, so that local-frame form would invert
its translation. Instead the correction pivots against the viewmodel camera's actual
transform directly: keep each geom at a constant position in the camera frame (`offset =
camR_orig^T * (geom.world.translate - camT_orig)`, reapplied each frame as `camT_new +
camR_new * offset`). This tracks both camera translation and rotation and is
facing-independent. To support third-party overlay mods (e.g. GMOTW), the correction
recursively traverses the 1st-person skeleton and applies to any geometry named or ancestored
"overlay" or "vignette".

The distance-compensated zoom term (`scaleZoom = activeZoom * localOffset.x/s_lockBaseForwardDist`)
keeps screen-space coverage identical as the node moves forward/back during ADS (the scope
pushes it forward) — required even under CQB, which forces the FOV back to hipfire but doesn't
undo the ADS weapon-raise pose. Gated to ADS/CQB only, since applying it to unrelated motion (a
flinch, a hit reaction) would drag the term toward zero and collapse the vignette.

### Natural-FOV base tracking

FO4's first-person `PlayerCamera` state stays `kFirstPerson` for the entire ADS hold (no
distinct iron-sights mode), so camera state alone can't distinguish "resting" from "steady,
fully zoomed." An earlier ratio heuristic against the current base was a one-way ratchet —
raising viewmodel FOV via the console correctly ratchets the base up, but lowering it back
afterward can never satisfy the ratio against the now-inflated base, leaving it stuck high.

The fix keys off `RaiseSuppression::IsADSActive()` instead — true only for an actual ADS hold,
independent of weapon-drawn state and the FOV value itself — so any stable, non-ADS reading
resyncs the base unconditionally in either direction. CQB forces the live FOV to hipfire
without exiting ADS state, so `IsADSActive()` alone never lets the base resync during a CQB
hold; a settled CQB-forced-hipfire read is trusted the same way, gated on
`FovSmoothing::IsHipfireFovValid()` so an early CQB toggle can't resync against an unset value.
The sustained-stability requirement is gated on `notAiming` for the accumulation itself, not
just the final check — otherwise the streak free-runs during a steady ADS hold and instantly
satisfies the threshold the moment aiming ends. The resync is a one-shot capture (latched
until the next active-aiming period re-arms it), not a continuous re-lock, so `zoomFactor`
doesn't trivially collapse to 1.0 mid-settle while the FOV spring's tail is still converging.

### Stance component isolation

The stance follower negates the Camera bone's stance motion so the spring can re-apply it
smoothly, cancelling *only* stance motion (reload, jump, draw, sheathe, idle sway must pass
through untouched). Driving the bone to an absolute rest pose would cancel everything
indiscriminately, so the three stance sources are separated instead:

- **Lean** lives entirely in Uneducated Shooter's `CameraInserted1st` node plus
  `s_bodyLeanOffset` on the third-person side — exactly separable, never gated: recompose the
  chain with that node forced to rest.
- **Crouch** shares the Camera bone's own local translate with every other animation, so it's
  separated in time instead, the way the ADS follower gates on `sightedStateEnter`/`Exit`: a
  window opens when `player->stance` flips and lasts `TransitionTuning::Stance::kCrouchTransitionSec`
  (vanilla's fixed transition). Inside the window the crouch offset accumulates; outside it,
  it's frozen. At window close the offset snaps to an exact multiple of the learned crouch
  vector so nothing an animation happened to be doing mid-window gets baked in. The window
  advances in animation-time (`dt * animationMult`), not wall-clock — a raw `dt` accumulator
  closed the window early under a slowed graph, visibly snapping the camera and, on the first
  crouch, permanently corrupting the learned vector's magnitude. A settle heuristic (infer
  "done" from the bone going still) was rejected: it can't distinguish "the crouch finished"
  from "nothing is animating," and fails exactly when something else is animating the camera
  mid-transition.
- **Body displacement**: UES's lean physically moves the player (`data.location` slides by
  `-s_bodyLeanOffset`), and the world camera rides along — invisible in `firstPerson3D`, so
  it's read straight off UES's third-person `CameraInserted` node.

**Rest-pose capture** is the basis of the whole negation. Two guards protect it: (1)
transition-complete — `player->stance` flips to standing on the frame the crouch key is
*released*, while the bone is still mid-rise; the existing `s_crouchWindowOpen` flag (already
the authoritative "still transitioning" signal) gates re-capture instead of trusting the raw
stance flag alone. (2) neutral-stance — an upward self-heal replaces the stored rest pose with
any settled, standing, un-leaned reading that's higher than it, covering a save loaded
mid-crouch (one-directional, since standing is always higher than crouching, so it can never
absorb a lower pose like sitting).

The published `s_camStanceDispWorld` (used by `ReloadADSHold`'s anchor-swap compensation) is
measured directly from the live transform rather than additively reconstructed from the two
differently-lagged crouch/lean signals — an earlier additive reconstruction left a residual
that stayed open for lean's entire hold (lean has no freeze window like crouch does), baking a
permanent viewmodel offset into `ReloadADSHold`'s frozen camComp whenever a lean transition
overlapped a reload's opening blend. The stance block also runs before `ReloadADSHold::Update`
so it reads the current frame's value, not a one-frame-stale one.

**Bodycam stance-proxy rotation** requires two basis conjugations, not one:
`GetStanceLagContribution`'s pitch/yaw are in render/camera convention, while `stanceProxy`
lives in skeleton node space (a similarity transform `P^T * D * P`), and even in node space
`stanceProxy`'s own local axes aren't `cameraNode`'s local axes (`raw.rot` is the second
basis-change). Skipping either conjugation reads on screen as axis-swapped lag.

### Engine node composition

```
childWorld.translate = parentWorld.translate + VecMatMul(childLocal.translate, parentWorld.rotate)
childWorld.rotate    = MatMul(childLocal.rotate, parentWorld.rotate)
```
`MathUtils::MatVecMul(R, v)` is the transpose of the first line — the inverse map, world
direction → parent frame. Correct for "what local vector produces this world displacement"
(used in the stance negation's world-up projection); wrong for composing a transform — using
it to compose reinforced a lever-arm swing instead of cancelling it in an earlier attempt.

The vertical part of the stance negation's eased offset must act along world up, not the
proxy frame's own Z — the first-person skeleton root pitches with the camera, so a push along
local Z tilts with it and the crouch slides diagonally, scaling with `sin(pitch)`. The
horizontal part needs no such treatment, since pitch rotates about the lateral axis.

### Camera-pivot vs. orbit rotation composition (`HookedMove1stPersonToOrigin`)

Rotation sources split into two families: **legacy, camera-pivot** (Sprint, ADS, Stance,
RelaxedLower — composed camera-local, applied last on top of the orbit result, preserving
their correct in-place handedness) and **orbited** (everything else — recoil, Flinch,
Explosion, sway, WeaponDrift, SpeedLower, CrouchLower, StrafeRoll, ProximityLower, JumpImpulse,
LeanPositioning, LookInertia, AdrenalineJitter — composed via `OrbitAroundPivot` around the
real Weapon node, so the weapon spins about itself instead of arcing; degenerates to plain
in-place rotation when sheathed).

The orbit is computed against `origRot`, the untouched pre-legacy rotation, not a camera with
legacy rotation already baked in — baking in ADS's fast-changing legacy rotation first
distorted every orbited system's pivot-relative geometry and desynced their blending, causing
a visible snap at ADS transitions.

**CQB's rotation** is folded into the reference frame fed to `OrbitAroundPivot`
(`origRotWithCqb = MatMul(cqbRot, origRot)`), not conjugated around the orbit result — an
earlier conjugation attempt left `cqbRot` applied roughly twice (present in both the
conjugation and the final composed matrix). This does touch `origRot`, which the
fast-changing-ADS warning above cautions against for a narrower reason; CQB's rotation is
spring-driven and changes smoothly rather than snapping at an animation event, so the risk is
lower but not fully proven — watch for snap/distortion at ADS transitions. Do not move CQB's
rotation to be conjugated around `newCamRot` alongside ADS/Sprint/RelaxedLower without new
information — tried once to fix a LookInertia-lag/CQB-tilt mismatch, and broke ordinary
look-tracking generally; that mismatch remains unresolved.

**The translate fix** (`camRotForTrans = MatMul(cqbRot, s_origCamR)`) follows the same
principle: CQB's rotation is folded into the projection matrix, not the local vector — three
earlier attempts at pre-rotating the local vector all produced a visible orbit as roll
changed. The camera renders rolled by `cqbRot` but the translate was being projected via the
un-rolled `s_origCamR` alone, so a "straight" world-space move appeared skewed on screen by
the roll amount. `s_origCamR` itself must stay un-rolled, since it's read again for the
legacy/orbit composition.

### s_procTranslate timing

`s_procTranslate` (the combined viewmodel-only translate from every `GetProceduralTransform`
contributor) is applied in `HookedMove1stPersonToOrigin`, not `HookedSet1stPersonCameraLocation` —
the latter runs before `s_origCamR` refreshes for the frame, so reprojecting a translation
through it there used a one-hook-call-stale rotation, causing a look/lean ADS-reload-hold
jitter proportional to the camera's angular velocity.

### ReloadADSHold camComp lever-arm compensation

camComp (see `ReloadADSHold.cpp`) bakes a constant translation into the weapon's held offset
to cancel the lateral/vertical component of the engine's ADS↔hipfire anchor-swap teleport —
negligible for irons, up to tens of units for reflex sights. The depth/forward component is
deliberately excluded, letting the camera dolly forward at the true anchor-swap depth to get
the arms out of a scope's sight picture rather than needing a synthetic push. Rotating the
camera about its own eye sweeps anything offset from that eye through an arc proportional to
the offset, so this is compensated by pivoting an extra position correction around a point
offset from the camera by camComp's (depth-excluded) vector — not the real Weapon node, since
that's the general orbit path, which would break the pose-delta hold-then-release coupling
ReloadADSHold shares with RelaxedLower/SprintTransition if its rotation were split onto it.
Only an extra camera-position correction is folded in; the rotation composition is untouched.

### Muzzle / projectile-origin tracking

The projectile origin / muzzle marker is computed look-independently in the camera frame: raw
barrel offset from camera in the screen frame via `GetRenderRotationFromNode`, plus procedural
translation smoothing, rotated by `finalProc` (orbited rotation × sprint hold × procedural
rotation) in the node frame, then converted back to world. Measured relative to `cameraNode`
(the raw first-person skeleton bone), not `*s_ptr_1stPersonCamera` — `FireDeviationHook` adds
this offset to the engine's own projectile origin, which tracks the true player eye/animation
position, not this mod's viewmodel-camera illusion; using the viewmodel camera here previously
broke tracking.

The orbited-rotation source composes via `OrbitAroundPivot` around the live Weapon node —
position and rotation move together, so a world-fixed point (the muzzle) seen from an
orbiting camera needs the matching pivot-offset correction, not a naive rotation alone
(naively rotating dropped the position term and made the muzzle marker spiral away from the
visible barrel under pure roll). Translation channels are fetched early but added *after* the
rotation step, matching how the viewmodel camera applies them — adding them before would
couple a system's own roll into its own vertical translation (confirmed as CrouchLower's roll
leaking into a spurious horizontal drift).

### ADS-follower gate chain

`IsADSTracking()` requires: weapon drawn, not melee, and within
`TransitionTuning::ADS::kEnterTrackWindowSec`/`kExitTrackWindowSec` (0.25s) of starting or
stopping aim — not the whole ADS hold, otherwise firing/chambering motion mid-aim gets
measured as ADS delta and accumulates indefinitely. Both timers are edge-triggered (armed
once, on the frame ADS actually starts/stops), not re-primed every active frame — re-priming
the exit timer every active frame silently defeated the enter-window gate once added.

At the call site, Sprint owns the frame when actively tracking; `ReloadADSHold` excludes the
follower for `IsActive()` and `IsLingering()` but not the rest of `IsExiting()` — excluding
the whole exit let the follower's corrective motion show through during the linger (whose
whole purpose is to mask all motion), while excluding nothing starved a player-initiated
release mid-reload.

**Baseline (re)capture** reuses the last frame's pose, not the current frame's — the ADS
camera anchor can swap on the very frame tracking starts, so baselining one frame early puts
that swap into the delta computed the same frame rather than silently eating it.

A frame can pass all gates and still silently drop tracking (teleport/rotation-spike
rejection resets the baseline) — `DebugData::RejectReason`
(`kTeleport`/`kRotSpike`/`kGateClosed`/`kBaselineRecapture`) exists to diagnose this.
Separately, a frame can pass every gate and still produce zero visible camera correction if
`InertiaUpdate`'s output kill-switch (`s_pipboyFader`, driven by Pipboy, a third-party mod
integration, and `AnimEventHook::IsIncapacitated()`) zeroes it downstream — none of which show
up in the gate chain itself, hence `DebugData`'s application-side fields
(`springOffsetTrans/Rot`, `kScale`, `pipboyFader`, `outputSuppressed`).

### Weapon-ready timing gotcha

`weaponReady` (the "weaponDraw" event) does not mean the visual draw animation has actually
finished — the arm keeps moving well after it fires in power armor. The barrel-pose-deviation
neutral-capture defers instead to `ClipSpeed`'s own tracked equip-clip local time/duration:
while it reports the draw clip still active, capture is held off.

### Known gaps / not-yet-implemented

`OpenADSDiagWindow(float seconds)` is declared but its body is empty — a no-op placeholder.

---

## ReloadADSHold (`src/ReloadADSHold.h`, `src/ReloadADSHold.cpp`)

Holds the weapon's ADS sight picture steady when a reload forces the player out of ADS mid-aim,
then hands off gracefully once the reload ends or the player releases ADS deliberately.

### Active-hold negation curve

Translation is always negated in full (100%) for the entire active hold — any positional drift
throws off sight/scope alignment, so there's no acceptable tactile fraction on that axis.
Rotation uses a curve: `negRot(t)` plateaus at ~1.0 for `kReloadHold_BeginTransitionSec`
(masking the engine's own ADS→hipfire pose blend right as the hold engages), then decays
linearly over `kReloadHold_BlendWindowSec` down to the nonzero floor `kReloadHold_SustainFrac`,
letting the reload's own arm motion read as tactile rotation for the remainder. Deliberately
not a sigmoid starting from t=0 — that would let several units of the large, fast blend motion
through during the window that most needs full cancellation. The decay uses `SmootherStep01`
(5th-order, zero 1st and 2nd derivative at both ends), not the cubic `SmoothStep01` — the cubic
zeroes velocity at the seam but its curvature still jumps, which still reads as a
rounded-but-sharp corner.

`kReloadHold_BeginTransitionSec` is named that (not "...Exit...") to avoid colliding with
`kReloadHoldExit_LingerSec` — that name's "Exit" means exiting the hold state at the *end* of
the reload, a different moment from this plateau, which runs at the *start* of the hold even
though it happens to mask the engine's own exit-to-hipfire blend.

### Exit residual: linger, then hand off (no second decay curve)

Normal reload-completion handoff (`End()`): hold at full negation for `kReloadHoldExit_LingerSec`
(masks the game's own post-reload hip→ready settle motion, which otherwise shows through
unnegated and reads as the viewmodel "snapping" back toward ADS). Once the linger elapses,
control hands off directly to the ADS-follower spring (`InertiaUpdate::SeedADSFollower`)
rather than decaying via a second curve owned here — an earlier design decayed its own held
offset in parallel with the ADS-follower spring (which re-engages the instant the linger
clears), and the two independently-timed corrections fought over the same camera output,
producing a janky ADS-exit transition. `CancelForPlayerRelease()` uses no linger at all, so
its handoff happens on the very next `Update()` tick.

### Camera-anchor-swap compensation (viewmodel-slide fix)

The "Camera" bone's world position is captured at the same instants as the pose references.
`relPosScreen` is weapon-minus-this-bone, so when the engine teleports the bone between the
sight/scope anchor and the hipfire anchor on ADS toggle, that bone motion contaminates
`transDev` as phantom weapon motion, and full negation then dollies the viewmodel-only camera
to cancel it — the "viewmodel slide" bug, worst on scopes/reflex sights. Subtracting the
bone's movement since capture (projected into the screen frame) removes it, leaving `transDev`
reading pure weapon motion. The camera position passed in is stance-free — `CameraHooks`
subtracts the Camera bone's raw stance displacement (crouch + lean) before handing it here, so
body motion the weapon shares cancels out and the weapon follows crouch/lean instead of
drifting. An earlier attempt subtracted a raw center-of-mass bone instead, which also moves
during the reload animation and corrupted the hold.

**Full depth cancellation:** the depth/forward component of this compensation is deliberately
not counted — only lateral/vertical are cancelled — letting the real camera-bone depth swap
dolly the camera forward on its own during scoped ADS-reload-holds (arms otherwise intrude on
the sight picture), replacing a former synthetic-push constant since removed.

**Reverted experiments:** this mechanism (frozen basis + freeze-after-blend) was
experimentally replaced with several live-rotation-basis variants in one session — all
confirmed worse (reopening the slide, reversing direction mid-hold, or introducing a new
pitched-crouch jitter). Reverted back to the known-good implementation; do not retry a
live-basis variant without new information.

**Render-camera rotation freeze:** `s_refCamRenderRot`/`s_exitCamRenderRot` freeze the
render-camera rotation at the same instant as the position references. Projecting the anchor
displacement through the live view rotation instead of the engage-time rotation made a large
scope offset sweep across the screen as the player looked around during the hold
("pivoting"). The anchor offset is fixed relative to the rig (it rotates with the view), so
projecting through the engage-time rotation reproduces the constant screen offset and holds it
steady, while pure translation (crouch, walk) still updates it normally.

### camComp freeze (pitched-crouch jitter fix)

The anchor swap is a discrete, one-time event that fully ramps in during the ADS→hip blend
(~0.26s); once settled, every other camera-bone motion during the hold (crouch, walk, look) is
shared by the weapon and already cancels in the smooth raw `relPosScreen`. So after the blend,
camComp freezes to its settled screen-space value instead of recomputing — recomputing let
imperfections in the stance-displacement reconstruction leak in, most visibly a pitched
crouch's transient forward excursion showing as look-up/down jitter. The world-space twin
(`s_frozenCamCompWorldVec`) mirrors camComp's live-then-frozen lifecycle rather than only
being captured once at the freeze instant, so `CameraHooks`' rotation-arc compensation (which
cancels the arc camComp's residual lever arm would otherwise sweep the weapon through) stays
live during the anchor-swap ramp itself, not only once settled.

### Movement-speed clamp: ratio-based, not an absolute snapshot

Real ADS movement slowdown is entirely engine-driven and is not implemented via
`ActorValue::speedMult` at all — that AV reads identically whether ADS'd or not, so an earlier
version clamping it had no effect. The real lever is `RE::MovementData::movementSpeed`,
mutated every frame via the `IMovementPlayerControlsFilter::FilterControllerOutput` vtable
slot `PlayerCharacter` itself implements. This is a capture-and-clamp, not a scaled formula —
a ceiling that never boosts, only prevents exceeding the captured ADS speed.

A frozen absolute snapshot has two problems: (1) if the player wasn't moving at capture, the
snapshot is ~0 and the clamp is skipped entirely, letting the player move at full hip-fire
speed for the rest of the reload if they wait to start moving; (2) third-party
movement-speed mods that apply a temporary `speedMult` modifier get frozen out, since a hard
absolute ceiling doesn't move with a live speedMult change mid-reload.

Fix: capture a RATIO (aimed-speed / live-speedMult-derived base speed) that persists across
ADS sessions rather than resetting to 0 on a stationary sample; the ceiling is recomputed
every frame as `(live speedMult now) * (last known ratio)`, tracking external speedMult
changes instead of freezing to a stale number. The ratio is sampled via an unconditional
one-frame-back cache, captured synchronously by `CaptureExitPose()` at the true
`sightedStateExit` instant (before `AnimEventHook`'s own ADS-state re-arming runs) rather than
continuously/live-gated on `IsADSActive()` — the latter is this mod's own flag, re-armed one
deferred task-frame *after* the engine has already reverted to hip-fire speed, so a live
sample gated on it grabs the already-reverted value right before the hold engages.

**Stability-gated capture:** releasing the forward-move key right at `sightedStateExit` means
the engine's own movement speed is mid-deceleration at that instant, so a plain one-frame-back
snapshot can bake in a real transient low reading. `s_lastFrameStableNaturalMovementSpeed`
only updates while the frame-to-frame rate of change of the raw value stays below
`kAimSpeedStableRateThreshold = 40.0f` (movementSpeed units/sec, chosen with margin between
observed steady-state noise and genuine deceleration rates) — it freezes through any transient
rather than blending partway toward it. `s_lastKnownAimSpeedRatio` starts at a reasonable
default (160, mid-range of the observed ratio) rather than 0, and is never reset — it's a
general "how much does aiming reduce this player's speed" fact that should persist across
weapon swaps/resets.

**Floor safeguard:** precise timing between the forward-key release and a reload-input press
can still occasionally slip a near-zero ceiling past the stability gate, so
`kMinValidAimSpeedCeiling = 28.0f` rejects any ceiling below this floor outright, falling back
to the last ceiling that did clear it instead of skipping the clamp entirely (which would
silently disable the feature for that reload). Persists across holds like the ratio, for the
same reason.

### Pose-capture timing (Begin/End/CaptureExitPose)

`CaptureExitPose()` is called synchronously (not deferred) the instant `sightedStateExit`
fires, using the *previous* frame's pose — the engine's ADS/hip camera-anchor swap happens as
an atomic side effect of the `sightedState` flag flipping, so even a synchronous capture at
that instant already sees the post-swap pose. `Begin()` then uses this captured pose rather
than the live pose at whichever frame the deferred engage-decision finally lands on, by which
point the hip-fire blend has already started moving.

`End()` similarly uses the pose from the frame *before* the one it fires on — the reload-end
event carries its own atomic-ish engine pose discontinuity (a smaller version of the
begin-side anchor swap), and using the live pose here would bake that jump into the exit
residual's start reference while `s_exitCapturedOffset` reads from the previous frame's held
offset (pre-jump) — a baseline mismatch between the two halves of the same handoff.

### IsInBeginTransition / IsLingering — masking-window queries

`IsInBeginTransition()` is true while `IsActive()` and still within the initial
`kReloadHold_BeginTransitionSec` plateau, distinguishing it from the rest of the active hold
where genuine reload motion is let through — `InstabilityLayer` uses this alongside
`IsLingering()` to exclude both of this system's masking-only windows from its oscillation
gate. `IsLingering()` is true while `IsExiting()` and still within the exit's initial
full-negation linger, distinguishing "still masking everything" from "decaying toward letting
real motion through" — `CameraHooks` uses this (not the broader `IsExiting()`) to gate the ADS
follower, since excluding the whole exit let the follower back in mid-linger where its own
corrective motion undermined the linger's intent.

### Suppression-flag lifecycle bug fix

`ClearSuppressionForNewReload()` unconditionally clears `IsSuppressedThisReload()` on every
`ReloadEnd`/`reloadStateExit`, regardless of whether the hold was active, so a mid-reload
player release only suppresses re-engagement for the rest of *that* reload cycle. Previously
the flag was only cleared by `Reset()`, so it stuck permanently once set until the next
weapon-sheathe/pipboy/camera-override reset.

---

## RelaxedLower (`src/RelaxedLower.h`, `src/RelaxedLower.cpp`)

Matches the spring+steady-state-tracking+teleport-rejection pattern already documented in
sibling files like `SprintTransition`/`ReloadADSHold`.

### `GetStiffnessAndDamping`/`SpringKBreakdown`

Mirrors `SpeedLower`/`CrouchLower`'s own convention — one implementation, called with
whichever spring (Lower/Raise/FastRaise) is active, shared by `Tick()` and `GetDebugData()` so
the two can't drift apart.

### Hotkey VK-code convention

`kHotkeyCode` is compared directly against `ButtonEvent::idCode` for
`RE::INPUT_DEVICE::kKeyboard`. FO4's keyboard `idCode` matches the Win32 virtual-key table:
letters/digits are plain char literals, everything else uses the named `VK_*` constants from
`<Windows.h>`.

### Per-stack tuning rationale

Three independent spring stacks — Lower (GunDown), Raise (GunUp), and Fast Raise:

- **Lower** is stiffer at baseline (`kLower_BaseK = 140` vs Raise's 80) with a combat-pressure
  PENALTY (reluctant to relax the weapon down under fire).
- **Raise** has a combat-pressure BONUS instead (a reflexive snap-up when danger is near — the
  opposite framing from Lower).
- **Fast Raise** (`kFastRaise_BaseK = 400`, damping 1.1) is a separate, much stiffer/snappier
  spring entirely, not a scaled-up Raise.
- Fidget/sound-settle thresholds are independent per-feature knobs — `CrouchLower`/`SpeedLower`
  have their own equivalents that happen to share default values but must stay separately
  tunable.
- `kTeleportDistSqThreshold` rejects teleport/anim-swap position spikes per-tracker.
- The pose-spring clamps (`kPoseSpring_MaxTransLen`/`MaxRotLen`) exist to prevent the
  lowered/raised pose from clipping through the camera.

---

## ViewmodelDoFShader (`src/ViewmodelDoFShader.h`, `src/ViewmodelDoFShader.cpp`)

Near-field viewmodel depth-of-field: a depth-threshold viewmodel/world mask, a per-frame GPU
min/max depth reduction over the visible viewmodel to find its near/far depth range, and a
hexagonal bokeh blur (Prep → CoC dilation → MRT Vertical+Diagonal → Rhombus composite),
composited at Present time. Replaces an earlier `ViewmodelDoF.cpp`, a `TESImageSpaceModifier`
(IMOD)-based blur that never actually rendered in production and has since been deleted.
Source comments point here for rationale on both the *rendering pipeline* (this half) and the
*behavioral layer* (ADS ramp, fire/focus pulses) built on top of it.

`OnADSEnter()` is idempotent (a no-op while `s_adsActive` is already true) to harden against
the crouch/stand spurious-Enter engine quirk — see `## AnimEventHook`'s "Stance-transition
continuation" for the mechanism and its paired Exit-side fix.

### Depth-fade range: GPU min/max reduction, not a node/sample heuristic

The blur's near/far depth reference (`kFadeWindowCenterFraction`/`kFadeWindowWidthFraction`)
comes from a real GPU min/max reduction of `SceneDepth` over viewmodel-masked pixels,
recomputed every frame (`ViewmodelDoFMinMaxReduce.hlsl`) — the same category of technique real
engines use for HDR auto-exposure, applied to depth instead of luminance. Four earlier
approaches failed first: a 2D screen-projected line between weapon nodes (couldn't distinguish
near/far sight posts aligned on screen); per-pixel depth sampled at those nodes' screen
projection (broken during ADS, where the nodes project outside the viewport); hand-tuned
per-weapon constants or a single reticle-node focus point (neither generalizes — no reticle
node on every weapon, and it isn't necessarily the nearest part of the gun); and a
screen-center "autofocus" sample, the standard technique other engines use (unstable under
viewmodel sway, and unsound here anyway since ADS puts the target, not the gun, at screen
center). A real per-frame min/max over the actual mask has none of these problems.

`PSMain_First` classifies each depth sample against the viewmodel/world threshold and
replaces a "world" sample with a sentinel (`+FLT_MAX`/`-FLT_MAX`) that can never win a
`min()`/`max()` against a real value, so an all-world block correctly propagates "no data"
instead of a fake range. `PSMain_Reduce` halves resolution repeatedly (ceiling-division, so
odd dimensions are handled exactly); sentinels combine correctly with real values at every
level. `R32G32_FLOAT` is used throughout — a lower-precision format was confirmed to lose the
(numerically narrow) signal.

### Blur radius, not a sharp/blurred blend (`kGlobalBlurStrength`)

An earlier version lerped between original and blurred color, producing a "dry/wet"
double-image look — not how a lens works, since its circle of confusion grows continuously
from zero rather than blending two images. Scaling the blur RADIUS instead reproduces the
correct continuous transition. `kGlobalBlurStrength` should stay at `1.0` for the intended
look; it's a testing knob only.

### Hexagonal bokeh blur: technique selection

A genuine hexagonal bokeh filter (John White / Colin Barre-Brisebois, SIGGRAPH 2011; shipped
in Battlefield 3), the series' improved 2-pass version. Two other approaches were rejected
first: a single-pass Poisson disc kernel (a fixed tap count over a large radius reads
grainy), and a downsampled level chain — first a GPU mip chain (blocky, since box filters
don't converge to round), then Dual Kawase (fixes the boxiness but converges toward a
Gaussian smear and reads pixelated from interpolating between coarse levels). The hex filter
runs at full resolution with a continuous per-pixel radius and its three 120°-spaced
directional averages form an actual hexagonal aperture rather than a Gaussian falloff.

`VerticalDiagonalPS` computes the vertical/diagonal directional averages off the dilated
source (reference Pass 1); `ViewmodelDoF.hlsl`'s `PSMain` re-blurs those into two rhombi and
averages them into the final hexagon (reference Pass 2). The reference's half-sample-offset
artifact fix (avoiding a double-bright seam where rhombi overlap) is applied as an equivalent
nudge on this kernel's centered/symmetric span. Each tap is weighted by its own alpha (its own
CoC) — the "scatter as gather" trick that stops a sharp texel bleeding into a blurred
neighbor; an earlier floor-clamp on this weight was a local deviation, since removed to match
the reference exactly. Sampling is deliberately not filtered by gun-vs-world classification or
reweighted by brightness (both tried and rejected — they read as content-aware inpainting and
oversaturated bokeh respectively); a real lens just averages everything in its circle of
confusion by CoC weight.

### CoC silhouette dilation: distance-attenuated, not a flat max window

The viewmodel/world silhouette is softened by a screen-space CoC dilation
(`ViewmodelDoFDilate.hlsl`, the standard GPU Gems 3 ch. 28 technique), not a
depth-threshold-proximity test — the latter tests depth proximity, not screen-space proximity
to the gun's outline, so an unrelated background prop near that depth gets spuriously blurred
while true screen-adjacent background at a different depth gets none. A first dilation cut
took a flat max of every tap's CoC within a fixed window, which just relocated the hard edge
a few pixels out. The fix attenuates each tap by its distance from the pixel being written
(`contribution = max(tapCoc - distance, 0)`), giving a linear ramp from full CoC at distance 0
to zero at distance = CoC radius. The search window is sized to the frame's true worst-case
CoC rather than a fixed pixel count, since a fixed window couldn't reach far enough once the
user-tunable blur radius exceeded it.

### Composite timing: Present-time writes only

Composites at Present time — the only mechanism that has reliably shown up on screen. A plain
Present hook composited after UI was already baked in, blurring UI too. A pre-UI snapshot via
`IMenu::PreDisplay` captured too early (before tonemap/color-grade/bloom), so the diff was
dominated by post-processing instead of UI. Seven separate attempts to write the composite
into the game's own mid-pipeline render targets (varying hook point and target index) all
produced zero visible result, even for a trivial solid-color clear — the failure was in the
write mechanism itself, never isolated further. The current version keeps Present-time
writing but sources its blur from a read-only capture taken earlier in the frame — see "UI
mask" below for how that capture evolved.

### Reticle exclusion: GPU draw-call identification, not geometric projection

A scope reticle is a textured node inside the viewmodel skeleton, not a UI element, so it
needs explicit exclusion from the depth mask. A first mechanism (`FindScopeAperture`, ported
from MagnaScopes) CPU-projected a scope node's world position to a screen-space exclusion
disc; after five rounds of fixes (wrong anchor/camera, wrong raw-`NiCamera` axis convention,
non-unit basis vectors, wrong depth anchor) its sizing still stayed inconsistent across scope
NIFs. Removed entirely.

The replacement identifies the actual draw call rendering the reticle and excludes exactly
the pixels it touches. Hooking `BSBatchRenderer::Draw` by a raw geometry-pointer offset
crashed twice (an unvalidated pointer walk; a linker-folded address collision) and even
hardened, its diff mask came back black. The current mechanism hooks
`ID3D11DeviceContext::DrawIndexed` directly (a plain COM vtable write) and identifies the
reticle by matching bound vertex/index-buffer GPU identity against the reticle node's own
mesh — the same technique DCCStudios/MagnaScopes uses for its own reticle vertex-rescaling
feature. The GPU buffer-identity field offsets are cross-confirmed against MagnaScopes' own
vendored CommonLibF4 fork.

Once identified, the draw is replayed TWICE more — into a pair of isolated off-screen render
targets, `s_reticleIsolatedBlackTex` (cleared to solid black) and `s_reticleIsolatedWhiteTex`
(cleared to solid white) — instead of the ORIGINAL "diff the live scene buffer before/after this
draw" approach (still present in old copies of this file/log history) — see the RESOLVED entries
below for why that changed and DCCStudios/MagnaScopes' `hooking.cpp`
(`BeginAutomaticSTSReticleLayerCapture`/`ApplyAutomaticSTSReticleColorSuppression`) for the
technique this was ported from. A single black-background capture is not enough on its own — see
the "crosshair/red-dot" RESOLVED entry below — so both HLSL files' `RawReticleTouchedAny` OR two
signals: non-zero in the black capture (catches additively-blended content, e.g. a bright red-dot
sight), and reconstructed alpha `1 - (white_result - black_result)` from the black/white pair
(catches ordinary alpha-blended content of any color, including black — a common scope-crosshair
color). The real, authored draw is then performed completely unmodified (into whatever render
target was actually bound, saved/restored verbatim around the two redirected replays) so the
reticle still renders normally on screen either way. Multiple reticle sub-meshes in one frame are
unioned for free: only the first matching draw each frame clears the isolated buffers, so later
matches accumulate into them via ordinary blending.

### RESOLVED: reticle mask broke under a DLAA-style temporal upscaler; before/after diffing replaced entirely

The original mechanism (still described in older revisions of this doc) diffed the *live scene
color render target* before and after the reticle's draw call, the same before/after-diff
technique `HookedImageSpaceRenderMenus` uses for UI. That broke specifically under jarari/fo4test's
"Native AA" (its own DLAA-equivalent) — `kDebugVisualizeMode` 4 showed nearly the entire screen as
"touched," with only the reticle's own geometry reading as untouched (visually inverted from a
correct mask, not just imprecise), while every other tested configuration (no upscaler, and
fo4test's DRS-scaled Quality/Balanced/etc. ratios) worked correctly.

Extensive investigation (GPU timestamp queries around the diffed pre/post copies; hooks on every
plausible D3D11 read/write of the resource — `CopyResource`, `CopySubresourceRegion`, a plain
`Draw()`, `CSSetUnorderedAccessViews`, all in both directions; checking the resource's
`D3D11_RESOURCE_MISC_SHARED*` flags; a 5x5 grid diff readback) found **no** D3D11-visible
mechanism touching the buffer between the two snapshots, and RenderDoc — the obvious next step —
turned out to be unusable for this specific bug: loading `renderdoc.dll` in-process (even via the
"in-application API" technique, which avoids the crash-on-attach that external RenderDoc injection
causes under Streamline) makes NVIDIA's NGX runtime silently disable DLSS/DLAA entirely, evidently
via its own separate anti-tamper detection — unrelated to the `AllowUnsupportedVendorExtensions`
capture option, which only prevents the *device* from being torn down once NvAPI calls route
through RenderDoc, and confirmed to happen even with zero captures ever triggered.

A screenshot of the broken mask (mode 4, DLAA active) showed the actual smoking gun: thin black
curves tracing object silhouettes (foliage, terrain edges) against an otherwise white field — the
signature of an *edge-aware temporal reconstruction* diff (edges stay stable between two temporal
samples, reading as unchanged/black; flat regions shift more under AI-driven temporal blending,
reading as changed/white). This points at DLSS's actual neural evaluation running as compute work
on a separate, independently-scheduled D3D12 command queue inside Streamline's D3D11-D3D12 bridge —
invisible to any D3D11 hook, explaining every negative result above, and consistent with the bug's
intermittent character (a race between two asynchronously-scheduled GPU queues, not a deterministic
ordering issue tied to which draw call gets diffed).

**Fix**: stop diffing the live scene buffer at all. See the "GPU draw-call identification" section
above for the isolated-redirect-capture mechanism this was replaced with, ported directly from
DCCStudios/MagnaScopes' own reticle-compositing technique (confirmed by reading MagnaScopes'
actual source). Since the isolated capture textures are never tagged to or touched by Streamline —
DLSS has no idea they exist — there is nothing for its temporal reconstruction pass to race
against, regardless of which upscale mode (or none) is active.

Note this does NOT retire the DRS sub-rect UV remap in `ReticleTouched`/`RawReticleTouchedAny`
(`uv * g_viewParams.zw` in both HLSL files, the same `RenderTargetManagerShim`-sourced ratio used
for `SceneDepth`): the isolated textures are still sized to whatever the reticle draw's bound
target actually was at capture time, which is the DRS-scaled internal resolution under fo4test's
Quality/Balanced/etc. ratios, while the composite shader samples them at full output resolution.
The capture *mechanism* changed; the sub-rect risk on its *size* did not.

### RESOLVED: `DrawIndexed` hook silently reverted on some machines

On at least one machine with neither ENB nor RenderDoc attached, the hook never fired —
attaching either tool made it start working. Root cause: the original persistent vtable-slot
overwrite (the same technique `OMSetRenderTargets`'s hook used at the time) succeeded but
silently reverted within seconds on that machine, while the sibling `OMSetRenderTargets` slot on
the same object was untouched — meaning something in that environment specifically
watches/restores the `DrawIndexed` slot (a common target for overlay/capture software; the
exact culprit was never isolated). Fixed by resolving the real function address from the
vtable once and installing a genuine MinHook function-body patch instead — invisible to
anything that only inspects the vtable pointer. (Documented generally as the D3D11 vtable-hook
caveat in the top-level CLAUDE.md.)

### RESOLVED: `OMSetRenderTargets` hook silently defeated by jarari/fo4test

The predicted "could show the same symptom elsewhere" above materialized: with
jarari/fo4test's D3D11 hooking active (upscaling/frame-gen/Reflex/FPS-limiting), the overlay
showed "Depth buffer captured: NO", "DXGI_FORMAT: 0", "Resolution: 0x0" persistently — even
after the depth-identification heuristic itself was fixed (see the resolution-mismatch section
above) to no longer require DSV size to match the backbuffer. That fix alone didn't help because
`HookedOMSetRenderTargets` was never being called at all — the vtable-slot overwrite installed by
`InstallOMSetRenderTargetsHook` was getting defeated the same way `DrawIndexed`'s was, just by a
different watcher. Fixed the same way: `InstallOMSetRenderTargetsHook` now installs a genuine
MinHook function-body patch instead of writing the vtable slot directly.

### Depth buffer identification: largest resolvable-format DSV, not swapchain-size match

`HookedOMSetRenderTargets` identifies "the game's main scene depth buffer" out of every DSV bound
during a frame — originally by requiring the bound texture's size to exactly match the swap
chain's own buffer size. Confirmed broken alongside jarari/fo4test's upscaling feature (DLSS/FSR-
style): an upscaler renders the 3D pass — color AND depth — at a smaller internal resolution than
the final output, then upscales into the backbuffer before Present. The main-scene DSV then never
matches the swapchain's buffer size, so `s_lastMainDSVTex` stayed permanently null. That alone
cascaded into two more overlay fields reading wrong: "Depth buffer captured" is literally
`s_lastMainDSVTex != nullptr`, and "Shaders ready" reads NO not because `EnsureShaders()` failed,
but because `RenderFrame()`'s `!s_lastMainDSVTex` early-return meant it was never even called.

Fixed by dropping the size-match requirement entirely and picking the largest-area DSV with a
`ResolveDepthCopyFormats`-resolvable format bound during the frame — the same heuristic ReShade's
own depth-buffer detection uses, since the main 3D pass's depth buffer is essentially always
larger than any shadow-map/reflection/other auxiliary depth target. Candidates accumulate in
`s_dsvCandidateTex/Format/Area` across a frame's `OMSetRenderTargets` calls and are promoted to
the sticky `s_lastMainDSVTex/Format` once per frame, at the top of `RenderFrame()` (the Present
hook — the natural frame boundary); a frame with no 3D pass (e.g. a pure menu frame) leaves the
candidate null and keeps the last-known-good DSV rather than clearing it.

This also meant SceneDepth could no longer be assumed to share the backbuffer's resolution, so
depth-side and color-side scratch textures were split: `EnsureColorScratchTextures` (SceneColor +
HUD pre/post, sized off the backbuffer — the composite always writes at output resolution) and
`EnsureDepthScratchTexture` (SceneDepth, sized off `s_lastMainDSVTex`'s own dimensions, queried
fresh via `GetDesc()` each frame). The min/max reduction chain (`EnsureMinMaxChain`,
`ViewmodelDoFMinMaxReduce.hlsl`) needed no other change — `PSMain_First`/`PSMain_Reduce` already
index purely by `SV_Position` against the source level's own passed-in width/height, never by UV
against the backbuffer, so it was already resolution-agnostic once given the depth texture's real
dimensions instead of the backbuffer's. Composite-stage sampling (`ViewmodelDoFPrep.hlsl`'s
`PSMain`) was likewise already fine — it samples SceneColor/SceneDepth by normalized UV, not by
texel, so a resolution mismatch between the two never needed a shader change.

### RESOLVED: composite confined to a screen corner under fo4test's upscaler

After the depth-identification and `OMSetRenderTargets`-hook fixes above, the blur and the
depth-dependent debug-visualize modes (mask/fade-gradient) still rendered correctly-shaped but
confined to a small region in the screen's upper-left corner — sized like the upscaler's internal
render resolution, not the true 1920x1080 output. Overlay diagnostics ruled out a
resolution-tracking bug at the C++ level: both "Depth resolution" and "Backbuffer resolution"
correctly read 1920x1080, and the composite viewport (`vp.Width/Height`) is computed from that
same backbuffer size.

First hypothesis (WRONG, but harmless and kept): this file never explicitly bound its own
`ID3D11RasterizerState` for any draw, relying entirely on whatever the game/another mod last had
bound — including scissor state, which is independent of the viewport in D3D11. Fixed by creating
one `ID3D11RasterizerState` (`ScissorEnable = FALSE`) and binding it via `RSSetState` in both draw
blocks. This did NOT fix the symptom, confirming the confinement wasn't a rasterizer-state issue
on our own draws — it's kept anyway as reasonable defensive practice (the same "never trust
inherited fixed-function state" lesson `EnsureShaders()`'s opaque-blend-state comment already
documents), since binding an explicit rasterizer state costs nothing and rules out a real class of
bug.

Disambiguating diagnostic: the UI diff mask and reticle diff mask debug-visualize modes — which
never touch `SceneDepth`, only render-target snapshots taken mid-frame around UI/reticle draws —
rendered correctly full-screen the whole time. Only the modes and the blur that depend on
`SceneDepth` were confined. That isolates the actual root cause to `SceneDepth`'s content
specifically, not anything about how this file issues its own draws.

CONFIRMED root cause: a DRS-style upscaler evidently allocates its depth buffer at max (output)
resolution — for compatibility/to avoid reallocating on a resolution change — but the 3D pass only
ever WRITES a top-left sub-rectangle of it matching the CURRENT internal render resolution. Color
gets a dedicated late-stage upscale pass that fills the whole backbuffer, but nothing upscales
depth the same way (nothing downstream needs it at output resolution — it's an internal aid for
TAA/reconstruction, discarded after use). So `s_lastMainDSVTex`'s own `GetDesc()` dimensions
(1920x1080) describe the *allocation*, not the *valid content region* — sampling `SceneDepth` via
full-screen UV against that oversized allocation reads mostly stale/cleared depth (classified
"world," e.g. far-plane) outside the small corner where the real 3D pass actually wrote, so the
per-pixel viewmodel/world classification (`ViewmodelDoFPrep.hlsl`) only ever finds "viewmodel"
pixels — and therefore only ever applies blur — within that corner.

Two D3D11-hook-based attempts at fixing this were tried and abandoned before the actual fix, each
worth remembering as a category of mistake to avoid repeating: (1) resizing `s_sceneDepthTex` to a
tracked viewport's size and `CopySubresourceRegion`-ing only that sub-rectangle out of the
oversized DSV — this made EVERY pixel read as near/zero depth (the box copy silently wrote
nothing, leaving the destination at its zero-initialized creation state; `CopySubresourceRegion`
returns `void`, so this kind of failure is invisible without the D3D11 debug layer); (2) tracking
the actual internal-render viewport via a new `RSSetViewports` MinHook correlated against the
best-area DSV candidate, then remapping `SceneDepth` sampling UV by it in both HLSL shaders — this
got form-correct (UV remap is genuinely the right shape of fix for this problem) but the *value*
being tracked was wrong, because the depth resource gets bound with more than one viewport per
frame (the real low-res geometry pass, but also at least one later full-output-resolution pass
touching the same resource) and "last/smallest viewport wins" heuristics over raw D3D11 hook data
kept latching onto the wrong one across two separate attempts.

ACTUAL fix: stop reverse-engineering the ratio from D3D11 state entirely and read it from the
engine directly. FO4 has its own native Dynamic Resolution Scaling mechanism, exposed via
`RE::BSGraphics::RenderTargetManager::GetDynamicWidthRatio()`/`GetDynamicHeightRatio()` — not
covered by this project's vendored (Ryan-rsm-McKenzie) CommonLibF4, so shimmed as a raw offset per
the "Unwrapped-type shims" convention (top-level CLAUDE.md), the same way `SkyShim.h` covers
`RE::Sky`. The singleton `REL::ID` and the pre-NG (`og`) struct offsets (`RenderTargetManagerShim`
in `ViewmodelDoFShader.cpp`: singleton `REL::ID{1508457}`, `widthRatio` at `+0xF88`, `heightRatio`
at `+0xF8C`) were cross-confirmed against `fallout4-community-shaders`' own vendored (Dear-Modding-
FO4) CommonLibF4 fork (`RE/B/BSGraphics.h`), which has full struct coverage including the exact
per-build-variant offset table this project's fork lacks; `1508457` was independently verified to
resolve against this project's own OG Address Library database (`version-1-10-163-0.bin`) before
use. jarari/fo4test's "upscaler" evidently rides this same vanilla engine mechanism rather than a
bespoke one — reading it directly replaces the entire viewport-tracking heuristic (the
`RSSetViewports` MinHook, `s_currentBoundDSVTex`, and all `s_dsvCandidateViewport*`/
`s_lastMainDSVViewport*` state) with two authoritative float reads per frame, and is far more
robust than trying to infer the same ratio from ad-hoc D3D11 call observation. `SceneDepth` is
still copied/reduced at its full (oversized) allocation size exactly as established above — only
the UV remap's scale source changed, now computed directly from this ratio. No offset is needed
(DRS is always top-left-anchored), so the remap reuses `ConstantBufferData::viewParams.zw`
(previously unused) rather than adding a dedicated cbuffer field — an earlier version carried a
separate `depthUVParams` float4 with an always-`(0,0)` offset half, simplified away once the
offset was confirmed to never be anything else.

### RESOLVED: `RenderTargetManagerShim` wild-pointer crash (one indirection level too many)

The shim above initially crashed repeatedly and reproducibly at the very first frame the DoF
pipeline fully engaged (right after `EnsureShaders()`'s one-time "shaders ready" log line — the
first frame `RenderFrame()` ever reached that far). No crash logger was installed, so only a raw
unhandled-exception popup was available; it named a totally unrelated vanilla symbol
(`Fallout4.exe+offset`, `BSFixedString::QString`) nowhere near this code — consistent with a
non-stack-walking popup naively computing "nearest symbol in Fallout4.exe's own table" for a RIP
that was actually inside `GunsAreHeavy.dll`, not genuine evidence the crash was unrelated. Disabling
the plugin entirely made the crash stop, confirming it regardless of the misleading symbol name.

Root cause: `GetDynamicResolutionRatios()` used `REL::Relocation<void**> s_ptr{...}; auto* manager
= *s_ptr;` — the shape documented in the top-level CLAUDE.md for "a global variable that holds a
*pointer*" (`s_ptr_1stPersonCamera`'s pattern). But per this project's own `REL::Relocation<T>::
get()` (`extern/CommonLibF4/CommonLibF4/include/REL/Relocation.h`: `reinterpret_cast<value_type>
(_impl)` — a cast of the resolved address itself, no memory read) and `fallout4-community-shaders`'
matching single-pointer usage (`Relocation<RenderTargetManager*>{ID}.get()`), the
`RenderTargetManager` instance is a static object embedded directly AT the resolved address — one
level of indirection, not two. The extra dereference read the object's own first 8 bytes,
misinterpreted whatever bit pattern happened to be there (ordinary struct field data, not a
pointer) as a pointer, and read `+0xF88`/`+0xF8C` off that wild address — a near-guaranteed
access violation on a non-canonical or unmapped address the very first time the code path ran.

Fixed by matching Community Shaders' exact shape: `REL::Relocation<void*> s_ptr{...}; auto*
manager = s_ptr.get();` (single pointer, `.get()`, no dereference) — the resolved address directly
IS the manager's location; only the later `+0xF88`/`+0xF8C` reads touch real memory. General
lesson: when porting a REL::Relocation-based accessor from another project, match its template's
pointer arity exactly rather than pattern-matching against a different existing convention in this
file that happens to look similar — the two shapes (address-of-a-pointer-variable vs.
address-of-the-object-itself) are both common in this codebase and easy to conflate.

### KNOWN LIMITATION: black rectangle with jarari/fo4test's upscaler + ENB together

With both jarari/fo4test's upscaling/frame-gen and ENB active at once, the composite draws a
solid black rectangle sized to the upscaler's internal render resolution in the screen's
upper-left corner — for the blur AND every debug-visualize mode, including the UI/reticle diff
modes that don't touch depth at all (ruling out anything depth-specific; this is a different,
unrelated failure mode from the depth-buffer sections above). Each combination alone works: fo4test
alone (once the depth-identification and DRS-ratio fixes above landed) and ENB alone both render
correctly; only the three-way combination with GunsAreHeavy breaks.

Root cause (from reading fo4test's actual source, `jarari/fo4test` on GitHub — not guessed):
fo4test does not simply present the DX11 backbuffer. It creates its own **D3D12 proxy swapchain**:
the real 3D scene renders in DX11, then gets captured and pushed through a separate DX12
upscale/frame-generation pipeline for final display. A dedicated `D3D12UIComposite.cpp` composites
DX11-rendered content (the game's own UI, and any third-party DX11 overlay) onto that DX12 output
via a before/after diff of the DX11 buffer taken around the game's UI-drawing window — any pixel
that changed between the two snapshots (`coverage = max(alpha, rgbMax, luma)` on the "after"
capture) gets blended onto the DX12-upscaled 3D scene as if it were a UI element.

This composite draws at Present time via `s_swapChain->GetBuffer(0)` on whatever `IDXGISwapChain`
the exe-internal device-creation hook (`Install()`, non-overlay builds) or `AttachExternalDevice`
(overlay builds, via `DebugOverlay.cpp`) handed it — which, once fo4test is in the chain, is
fo4test's own proxy object. `SceneColor` reads back black at composite time under this exact
combination (confirmed via a since-removed raw-passthrough debug mode), meaning our capture happens
before fo4test has actually populated that DX11-side buffer with the real frame for this cycle —
our subsequent opaque-black full-screen write then gets picked up by fo4test's diff-compositor as
"new content since its pre-UI snapshot" and faithfully blended onto the correctly-upscaled 3D scene
beneath it, at DX11-buffer (internal) resolution — exactly the observed rectangle.

ENB's own `d3d11.dll` proxying most likely shifts *when* fo4test's device-creation/Present hooks get
installed relative to GunsAreHeavy's, flipping which mod's `Present` hook ends up outermost in the
chain and therefore where our draw lands relative to fo4test's own "baseColor" 3D-scene capture —
explaining why adding ENB specifically is what breaks an otherwise-working fo4test-alone setup.

**Not fixed, and not expected to be fixable from this side without fo4test's cooperation or deep,
empirical (RenderDoc-based) investigation of the live hook chain under this exact combination** —
it depends on hook-installation ordering across three independent D3D11/DXGI-hooking codebases
(GunsAreHeavy, ENB, fo4test), not anything this file's own compositing logic controls. A
Present-time-write-that-reads-back-black "guard" (skip compositing that frame if `SceneColor`
reads suspiciously blank) was considered and deliberately NOT added: the visible black rectangle is
actually a more useful failure mode than a silent no-op, since it gives the user an obvious signal
to either change their upscaling setup or disable this shader (`ViewmodelDoFShader::kEnabled`),
rather than an effect that's mysteriously just not there. Mitigation: don't combine ENB with an
upscaler that uses this kind of DX12-interop/diff-compositing architecture while this shader is
enabled, or disable the shader for that combination.

### Behavioral parity with the legacy IMOD-based blur

The legacy `ViewmodelDoF`'s ADS-entry ramp and fire/focus pulse design had been validated
in-game and were worth porting once this system's rendering reached parity.
`OnFire()`/`OnADSEnter()`/`OnADSExit()` mirror the legacy functions' shape and call sites
(`FireDeviationHook.cpp`, `AnimEventHook.cpp`), which is why those call sites read as if a DoF
system has always lived there.

### What was deliberately NOT ported

Three legacy behaviors existed to work around IMOD limitations that don't apply to a
shader-driven effect:

- **Zoom scaling.** The legacy system scaled blur strength by scope zoom, since an IMOD can't
  know the viewmodel's on-screen depth range. This system's fade window already derives from a
  real per-frame depth reduction, so it already varies with zoom on its own — an explicit
  multiplier would double up.
- **Separate hip-fire vs. ADS-fire pulse strengths.** Two constants (and two IMOD assets) for
  taste reasons tied to that renderer; this system uses one `kFireImpulseStrength` for both.
- **Suppressive-fire vignette gate.** The legacy system zeroed all DoF strength during the
  radial-blur vignette to avoid two IMODs visibly stacking. This system composites at Present
  time against whatever the vignette already drew, so there's no equivalent conflict — the
  gate was dropped.

### Combining persistent/fire/focus strength: additive, not multiplicative (bug history)

The persistent (ADS-hold) blur, fire pulse, and focus pulse all feed one scalar
`effectiveStrength` — one shader parameter, one draw, so there's no risk of two blur *passes*
stacking the way two IMODs could. An earlier version still made the pulses **multipliers** on
persistent strength to avoid a *perceived* double-blur, which diluted the focus pulse to
nearly nothing right at ADS entry (when persistent strength is still near 0 from its own
ramp-in). Fixed by making the pulses unconditionally additive on top of persistent strength
(itself 0 when inactive, so the formula degrades to a pure pulse with no branch needed):
```cpp
const float persistentStrength = persistentActive ? kGlobalBlurStrength * rampFactor : 0.f;
const float effectiveStrength = persistentStrength + kFireImpulseStrength * fireFactor + kADSFocusImpulse * focusFactor;
```

### Fade-window-center rack-focus push (`kFadeWindowCenterFraction`)

`fireFactor`/`focusFactor`/combat pressure all feed one shared `pull` signal driving two
effects identically — this push, and the reticle refocus reveal below:
```cpp
const float combatPull = persistentActive ? combatPressure : 0.f;
const float pull = (std::max)({ fireFactor, focusFactor, combatPull });
const float effectiveFadeWindowCenter = kFadeWindowCenterFraction + (1.f - kFadeWindowCenterFraction) * pull;
```
`pull` pushes the fade window's center toward `1.0` (the whole viewmodel reads as blurred) on
firing, ADS entry, or high combat pressure, decaying back as all three ease off with no
separate timer. `std::max` (not a sum) keeps simultaneous triggers from overshooting past 1.0.

### Shared timing, decay, and reuse

`rampFactor` (persistent blur's ramp-in) and `fireFactor` (fire pulse decay) both derive from
one `kImpulseDecayDuration` constant rather than two separately-tuned ones — there was no
design reason for the two transitions to run on different cadences. `focusFactor = 1.f -
rampFactor` deliberately reuses the ramp timer rather than its own, so the ADS-entry focus
pulse always finishes exactly as the ramp settles; the fire pulse has no equivalent transition
to reuse, so it gets its own `s_fireElapsed` timer sharing only the duration constant.
`fireFactor`/`focusFactor` both decay strictly to 0 and never re-arm on their own, so
`effectiveStrength` always settles back to the bare persistent term — the only one that holds
steady indefinitely, since it doesn't decay on its own. Both timers tick unconditionally,
before the `kEnabled`/device/first-person gates that can make `RenderFrame()` return early, so
a flickering gate can't freeze them mid-decay at a stale value.

While persistent DoF is active, the blur *radius* also grows with `Flinch::GetCombatPressure()`,
scaled by `kCombatPressureBlurGrowth` — impossible under the old IMOD system, since an IMOD's
kernel isn't a runtime-settable scalar. Combat pressure feeds the same `pull` signal above
with no separate multiplier, for consistency with how `fireFactor`/`focusFactor` aren't scaled
before feeding it either.

`kImpulseDecayDuration` (1.5s) has no legacy source of truth to inherit — the old system's
pulses relied on their IMOD assets' own opaque timing — and should be treated as a settled,
tested default rather than a placeholder.

### Reticle refocus (`kReticleRefocusEnabled`)

On the same shared `pull` signal, the reticle's own exclusion mask can be temporarily "given
back" as `pull` rises and restored as it decays, so the reticle itself reads as losing and
regaining focus — a concept with no legacy equivalent, since an IMOD has no notion of a
reticle mask. `reticleRevealFraction = kReticleRefocusEnabled ? (1.f - pull) : 1.f` is
threaded to both `ViewmodelDoFPrep.hlsl` (lerps the reticle's radius toward zero by `reveal`
instead of hard-zeroing it) and `ViewmodelDoF.hlsl` (blends the computed blur result toward
the original color by `reveal` for reticle-touched pixels, rather than an early return) — the
explicit blend still matters even at full reveal, since the dilation pass can pull a nonzero
CoC back into a reticle pixel from a neighbor despite Prep zeroing its own radius. `reveal = 1`
(today's always-protected behavior) whenever the toggle is off.

### RESOLVED: reticle mask incompatible with MagnaScopes' "Automatic STS Scopes" — and the crosshair/red-dot bug turned out to be unrelated to MagnaScopes at all

The original before/after live-scene diffing mechanism broke under MagnaScopes' "Automatic STS
Scopes": MagnaScopes' own hook intercepted the reticle draw first and rebound the render target to
a private capture texture before this mod's hook ever saw the call, so the diff compared an
off-screen texture composited to the real screen later via an unrelated draw that never matched
the reticle's own buffers. The original fix was a MinHook on `PSSetShaderResources` watching for a
later draw reading back that redirected resource, gated on the candidate being the swapchain's own
backbuffer — three earlier variants of that watcher (preferring the temporally-last match; tracking
render-target-rebind "generations"; classifying against a tracked "confirmed main scene color"
resource) were tried and rejected first, each breaking a different way.

When the before/after diffing was replaced by the single-black-background isolated-redirect-capture
mechanism (see "GPU draw-call identification" above), a *different*, single-color-background bug
surfaced: on a hunting rifle whose scope reticle is a crosshair plus a separately-drawn red-dot
sub-mesh, only the red dot got masked — the crosshair (drawn as ordinary black-and-alpha-blended
geometry) read back indistinguishable from "nothing drawn" against the black-cleared capture
background, since alpha-blending black onto black is still black. This was initially
misdiagnosed as a MagnaScopes-interception problem (the reasoning: MagnaScopes intercepts specific
reticle sub-meshes it recognizes via its own `hooking.cpp`, redirecting them through its own
black/white-capture-then-color-suppressed-replay sequence to composite them as a separate sharp
overlay; since this mod's own redirect replay re-enters MagnaScopes' hook and can't be told apart
from the original call, the theory was that suppressed sub-meshes were reading back solid black in
our capture too). A `PSSetShaderResources`-watcher hybrid was built to also redirect-capture
MagnaScopes' own composite draw and union the two masks — but this REGRESSED the DLAA case back to
a full-white mask (the watcher's backbuffer-identity gate produced false positives, most likely
another system also reading the shared scene-color resource via `PSSetShaderResources` on that
upscale path) and STILL didn't fix the crosshair: it failed identically with MagnaScopes completely
inactive, disproving the interception theory outright. Removed entirely — see the "GPU draw-call
identification" section above, which describes the mechanism that replaced it.

**Actual root cause**: a single black-background capture cannot distinguish "nothing was drawn
here" from "something dark/black was alpha-blended here" — a property of the capture background
color, with nothing to do with MagnaScopes at all. Confirmed in-game: the crosshair failed to mask
with and without MagnaScopes active; only its own color (black, a common scope-crosshair color for
contrast) made it invisible against a black background.

**Fix**: capture the reticle's draw against BOTH a black and a white background (two isolated
targets, `s_reticleIsolatedBlackTex`/`s_reticleIsolatedWhiteTex`), reconstructing true alpha
coverage independent of the reticle's own drawn color — for standard OVER alpha blending,
`alpha = 1 - (white_result - black_result)` (the background cancels out of the difference exactly
when alpha=1, and the difference is exactly 1 when alpha=0). This alone reads 0 for additively-blended
content (e.g. a bright red-dot sight, where white-black=1 regardless of coverage), so it's ORed with
a plain "non-zero in the black capture" check, which correctly catches additive blending instead
(additive blending leaves an untouched black background pixel exactly black). Both HLSL files'
`RawReticleTouchedAny` implement this OR of the two signals. No MagnaScopes-specific mechanism is
needed at all: the black/white pair is captured for every reticle sub-mesh identically regardless
of whether MagnaScopes intercepts it, and correctly reconstructs coverage either way.

### RESOLVED: UI mask replaced with `UI::ImageSpace_RenderMenus` before/after diff

A separate MagnaScopes incompatibility lived in the general UI-exclusion mechanism: with
"Automatic STS Scopes" active, MagnaScopes' scope-disc composite got masked out of the blur as
if it were UI. The old UI mask captured a "pre-UI" snapshot at `DrawWorld::Render_UI`'s tail
and diffed it against the fully-composited backbuffer at Present, treating any difference as
UI — but MagnaScopes' composite draws directly to the backbuffer in that same timing window,
so the diff couldn't distinguish the two (an architectural weakness of a pure timing diff, not
MagnaScopes-specific). The same investigation also caught an unrelated bug in the secondary
HUD-detection signal (reading `BSImagespaceShaderHUDGlassCopy::Render`'s bound input), which
showed compass/quest-marker "ghosts" hundreds of frames stale.

**Fix**: both mechanisms were replaced with one before/after diff on the real engine function
that composites gameplay Scaleform UI, `UI::ImageSpace_RenderMenus` (REL::ID 337550), which
fires once per enabled renderer per pass. `HookedImageSpaceRenderMenus` filters by comparing
the resolved render target's dimensions against the swapchain backbuffer size (the
gameplay-UI renderers share that size; Pipboy renders to its own smaller offscreen target) —
no renderer-name matching needed, and robust to other HUD mods registering additional
renderers under new names. The first matching call each frame captures "pre," every matching
call re-captures "post." Reads render-target state only via read-only calls, never an
unvalidated render-target-index write (the cause of an earlier, now-removed crash in a
predecessor mechanism).

The sibling menu-stack compositor `UI::ScreenSpace_RenderMenus` (console/Pipboy-adjacent) was
deliberately left unhooked — the console isn't meant to be protected from blur, and Pipboy
renders as arm-mounted 3D geometry rather than a screen-space overlay this mechanism could
protect anyway.

**Removed as a result**: the predecessor `BindMainSceneColorTarget`/`CapturePreUISceneColor`
(`DrawWorld::Render_UI` MinHook) and the `BSImagespaceShaderHUDGlassCopy::Render` vtable hook.
The one thing worth remembering from the removed mechanism: never call
`SetCurrentRenderTarget` with an unvalidated index — that's what crashed it once.

---

## Pistol pose override (`ProximityLower.cpp`, `SpeedLower.cpp`)

Both systems apply a "lowered weapon" pose (roll/pitch/yaw + translate) driven by their own
`lowerFactor` spring. Originally both always used one rifle-shaped pose regardless of what's
equipped; a one-handed pistol held at the same angles as a two-handed rifle looked wrong, so
each system now picks between two independently-tunable pose constant sets — `kMaxXxx*` (rifle/
default) and `kPistolXxx*` — based on the equipped weapon.

### Pistol detection

CommonLibF4 (as vendored here) has no engine `WEAPON_TYPE`/animation-type enum on
`TESObjectWEAP` — confirmed by searching the vendored headers. Detection instead uses the
`AnimsGripPistol` keyword (FormID `0x0001F948` in `Fallout4.esm`, confirmed via FO4Edit — not a
`WeapType*` crafting/perk keyword, which would tag by category rather than by how the weapon is
actually gripped/lowered) via `TESObjectWEAP::HasKeyword`. Each file resolves the keyword through
its own local `GetPistolKeyword()`/`IsPistolEquipped()` pair, deliberately duplicated rather than
factored into a shared helper (owner preference — keeps each system's weapon-inspection logic
self-contained, matching `WeightScaling.cpp`'s existing per-file keyword-lookup convention rather
than introducing a new shared module for a two-caller helper).

### `kUsePistolPose` toggle

Each system also exposes a runtime `kUsePistolPose` bool (debug-overlay checkbox, same pattern as
`kEnabled`) so the end user can disable the pistol-specific posing and fall back to the single
rifle-shaped pose everywhere, without disabling the whole lowering mechanic.

---

## Known gaps (owner-confirmed, not derivable from code)

- **`LoweringBlock.cpp`** — an earlier reactive correction via `GetGraphVariable` was disabled
  due to unspecified stability issues and isn't expected to return. The source comment
  referencing it should be removed rather than preserved — there's no recoverable detail
  behind it.
- **`FatigueOscillator.cpp`** — the `// RESTORED: Proper blend logic.` comment likely refers to
  a prior loss of the blend-factor logic that caused visible snaps transitioning between ADS
  and hip-fire (the oscillator's magnitude differs between those states). Not confirmed with
  certainty, but understood as the likely cause.
- **`RaiseSuppression.cpp`** — the movement-reversal detector's thresholds (0.5 "pure axis"
  magnitude, 0.2 cross-axis tolerance, -0.1 sign-flip product) are arbitrary values arrived at
  through playtesting, not derived from a formula. Treat as empirically-tuned magic constants
  with no deeper rationale to recover.
