# GunsAreHeavy — Architecture & Design Rationale

This document holds the *why* behind non-obvious design decisions in `src/` — rationale,
invariants, sign/unit conventions, and "we tried X and reverted it" history that doesn't
belong in source comments meant for a public modding audience. Source files keep short,
conventional comments describing *what*/*how*; this doc is where *why* lives, organized to
mirror the Source Map in `CLAUDE.md` so a section here corresponds 1:1 to a feature file.

Status: extraction complete for all files identified as needing it.

---

## LookInertia (`src/LookInertia.cpp`, `src/LookInertia.h`)

Viewmodel/world-camera look-lag ("inertia" when turning/looking). Two independent modes,
plus a live blend between them while ADS:

- **Conventional mode** — an illusion-only trick: only the *viewmodel* camera pass lags
  behind the true look direction, via a yaw/pitch rotation spring whose output orbits the
  weapon around the real `Weapon` node (`InertiaUpdate::GetOrbitedRotation` →
  `MathUtils::OrbitAroundPivot`). The world itself is untouched. This mode is rotation-only —
  no translation channel — because the orbit correction already gives the weapon genuine
  pivot displacement (unlike an older camera-pivot-only mechanism that needed a translate to
  sell the illusion; that translate channel was removed once orbiting made it redundant).
- **Bodycam mode** — the opposite architecture: the *world* camera is genuinely delayed,
  simulating a handheld rig holding its orientation from `inputDelay` seconds ago and then
  spring-releasing the resulting hold gap once true motion catches up. The viewmodel gets the
  exact inverse composed onto it so it stays locked to raw mouse input while the world visibly
  lags. Roll ("bank into the turn") is a separate, independent rate-driven spring — it has
  nothing to do with the undershoot-lag mechanism and must not be coupled to its clamp.
- **ADS blend** — `SetBodycamInADS(true)` lets a Conventional base mode smoothly blend toward
  Bodycam's feel while aiming, via `s_bodycamBlendWeight` (a critically-damped 0..1 spring,
  same idiom as the ADS-fade spring below). Both branches tick in parallel whenever the blend
  is armed, even at w=0, specifically so Bodycam's delay buffers/hold envelopes are already
  warm the instant ADS starts rather than ramping up cold. Both blend targets are read from a
  Conventional viewpoint (positive-sign yaw/pitch) and a Bodycam viewpoint (negated-sign) —
  see "Sign conventions" below for why they can't be lerped as raw values but only as the
  *targets* computed from each branch's own state.

### Why the pos/neg hold-envelope split (Bodycam undershoot-lag)

A single signed spring for "hold then decay toward the live position" deadlocks on reversal:
while releasing (decaying toward zero) from an old-direction peak, a same-sign gate is needed
to stop a fast attack from sweeping straight across zero to a large opposite-sign target (a
visible pop) — but that same gate also blocks any new-direction accumulation for as long as
the old release hasn't fully decayed, silently dropping fast reversals mid-hold. Tracking the
positive and negative hold amounts as two independent non-negative envelopes (each with its
own attack/release), then taking `offset = pos - neg`, fixes both at once: a reversal lets the
new-direction envelope start attacking from 0 immediately while the old one keeps releasing on
its own schedule, so the net value moves smoothly through the crossover instead of snapping or
stalling. The attack itself uses a fast one-pole EMA (`kHoldAttackTau = 0.01f`) — the hold gap
must reach the camera almost instantly while growing (that's what sells "the world isn't
moving" during the delay window); only once the gap starts shrinking does the normal spring
K/C decay take over.

### Why the viewmodel gets a separate smoothing spring (`s_bodycamViewYaw/Pitch`)

The same raw hold-gap offset is read by two consumers with very different noise tolerance:
`GetStanceLagContribution` composes it onto the stance proxy as a zero-arm self-rotation
(world camera) — residual per-frame noise there is imperceptible. `GetNodeContribution`
composes it into `InertiaUpdate::GetOrbitedRotation` → `MathUtils::OrbitAroundPivot`, which
pivots the viewmodel around the live weapon-node position — a real, nonzero arm that converts
the same angular noise into visible camera-*position* jitter proportional to that arm length.
Filtering the shared raw offset itself (e.g. raising `velocitySmoothingTau`) would fix the
viewmodel but also delay the world camera's already-fine hold-gap timing, and would dull the
viewmodel's "locked to raw input" responsiveness since that tau is shared with roll's own feel
and the hold-gap's own attack/release timing. So `GetNodeContribution`'s Bodycam-facing
yaw/pitch instead gets an independently-tunable copy through its own critically-damped spring
(`viewmodelSmoothingK`) rather than a one-pole EMA — a 2nd-order filter attenuates
high-frequency noise much more steeply per unit of tracking delay than a 1-pole filter, so it
kills the amplified jitter with far less dulling than raising `velocitySmoothingTau` did. The
world camera / hold-gap timing are completely unaffected by this second spring.

### Why the ADS-fade and ADS-blend-weight are dedicated springs

Both `s_adsFade` (target-magnitude fade toward `adsMult`) and `s_bodycamBlendWeight` use the
same trick: a critically-damped spring toward a binary target, independent of the main lag
spring's own (weight/fatigue-scaled, therefore variable) stiffness. Without this, applying the
target as an instant step meant the ADS transition speed was whatever the main spring happened
to be tuned to for that character/weapon build — inconsistent, and on a soft spring could
visibly lag behind the ADS pose settling in. The dedicated spring guarantees the same ~0.35s
settle every time regardless of build. (`LeanPositioning` uses the identical pattern for its
own ADS fade — same spring constant, `kAdsFadeSpringK = 180.f`.)

### Why Bodycam uses Agility, Conventional uses Strength

Bodycam moves the real world camera on a simulated handheld-rig delay, which reads more as a
dexterity/handling trait than a raw-power one, so its SPECIAL scaling substitutes Agility for
Strength. Conventional's illusion-only viewmodel lag keeps using Strength. Every other driver
(weight/fatigue/arm condition/movement/crouch/power-armor) is identical between modes; only
combat pressure's *shape* also flips (see below).

### Why combat pressure flips sign between modes

Every other scaling driver has the same shape in both modes (penalty in Conventional = penalty
in Bodycam). Combat pressure is the one exception: it's a PENALTY in Conventional (more sway,
softer spring under fire — appropriate for an illusion-only viewmodel-lag effect meant to read
as "shaky under pressure") but a BONUS in Bodycam (less swing, stiffer spring under fire) —
the reasoning is that Bodycam's character-driven camera reads as more focused/agile under fire
rather than shakier, the opposite narrative framing from Conventional's viewmodel illusion.

### Sign conventions (validated against `InertiaUpdate::GetTotalDeviation`)

`MathUtils::GetCameraRotationMatrix(roll, pitch, yaw)` — param order is roll/pitch/yaw, not
alphabetical. In `GetStanceLagContribution`, the Bodycam yaw/pitch args are *negated* relative
to `GetNodeContribution`'s Conventional-mode sign: composed onto the viewmodel-only camera
(weapon untouched), a given sign reads as "the weapon lags" by contrast; composed directly
onto the world camera via the stance proxy with nothing to contrast against, that same sign
instead reads as "the world leads/overshoots" the turn — negating makes the world undershoot
(lag) instead, which is the intended feel. Roll uses its own independent spring and is
unaffected by this yaw/pitch sign flip.

---

## WetShiver (`src/WetShiver.cpp`)

Environmental shivering (cold/wet) that reuses the `AdrenalineJitter` oscillator rather than
running its own — the shiver amplitude is added into `AdrenalineJitter`'s `ampScale`, so it
looks identical to and composes with adrenaline jitter, and still works even when
`AdrenalineRedone.esp` isn't installed. Two independent envelope sources (rain exposure, water
submersion) each drive a `[0,1]` amplitude via the same "grace" integrator model.

### The grace/soak model

Each source (rain, water) tracks a single `soak` value in `[0, maxGrace]` per `State`. `soak`
rises while the source is active (exposed to rain / in water) and falls while inactive. The
accumulate and decay thresholds sit at OPPOSITE ends of that range with a hold zone between
them: accumulation only begins once `soak` reaches `maxGrace` (the top), decay only once
`soak` reaches 0 (the bottom) — so switching behavior always requires traversing a full grace
period from wherever `soak` currently is; there's no near-instant transition at an
intermediate value. This is deliberately exploit-resistant: because a brief opposite-direction
blip only moves `soak` by its own short duration, rapid toggling (stepping in and out of rain)
cannot shortcut the grace — it actually works *against* the player — while a genuinely brief
interruption of an already-settled phase resumes quickly since `soak` barely moved. While
`soak` is between 0 and `maxGrace`, the envelope simply holds.

### Why shelter is detected via acoustic-space trigger volumes, not raycasting

Sky mode stays `kFull` (exterior weather rendering active) even under a "fake interior" —
a `BGSAcousticSpace` reference placed as a trigger volume over an exterior building, which is
how the audio engine switches to interior reverb / attenuates weather. That's why weather mode
alone can't detect cover, and why `IsRainyWeatherActive()` is deliberately NOT gated on the
parent cell's interior flag either (mods like "Real Interiors" render exterior weather through
open ceilings in interior cells — gating on the cell flag would wrongly exclude legitimate
outdoor-under-open-sky cases and wrongly include closed real-interiors). The actual shelter
signal comes from testing whether the player's camera position is inside the acoustic space's
real oriented trigger primitive (box or sphere).

### Why the trigger primitive is read via SEH-guarded raw offsets instead of the engine API

The primitive lives in the reference's `ExtraPrimitive` extra data, which CommonLibF4 doesn't
wrap. An earlier attempt called the virtual `BGSPrimitive::IsInside` on a pointer resolved from
an assumed-correct offset — this crashed, because the offset assumption doesn't hold for every
reference. The current approach resolves the `BGSPrimitive*` by probing a small set of
candidate offsets inside the extra data and reading each candidate through
`SafeRead`/`SafeReadRaw` (SEH `__try`/`__except`-guarded `memcpy`), so a wrong offset can never
fault — it just fails the plausibility check (type in `[1,5]`, finite non-degenerate radii) and
the next candidate is tried. Containment math is then done directly against the reference's own
world transform rather than trusting any engine method on the resolved pointer.

### Why shelter uses a two-timer scan/containment split

Volume *resolution* (cell reference iteration + primitive resolution) is the expensive part
and only needs to track which acoustic spaces are nearby — that doesn't change fast, so it
refreshes on a slow 5s timer. Containment *testing* against the already-cached volume list is
cheap pure math and needs to track the player's actual live position, so it refreshes on its
own faster 0.5s timer. A stale volume *list* (not stale containment) is all a 5s scan risks,
and the player can't physically outrun which acoustic spaces are nearby that fast.

### Havok/game unit conversion for water submersion

`bhkCharacterController` reports `waterHeight`/`actorHeight` in Havok units (meters); reference
position (`data.location.z`) is in game units. `kHavokToGame = 1 / 0.0142875 ≈ 69.99`
(1 game unit = 0.0142875 m). This was confirmed empirically: a logged `waterHeight` of 103.6
converted to ≈7251 game units, right at the player's observed feet Z of ~7500 at the time.

### Why water is exterior-only

Interior "water" is placed water objects, not a cell water plane — the cell's water height
value stays 0 indoors, so submersion can't be determined reliably there. Water shiver is
therefore gated on the parent cell being exterior; rain shiver is unaffected by this since it
keys off `Sky` mode, not the cell.

---

## AnimGraphRE (`src/AnimGraphRE.h`)

Minimal Havok Behavior (hkb) type port for FO4 1.10.163 pre-NG. These types aren't in vendored
CommonLibF4 — only their VTABLE/RTTI IDs are.

### Provenance

The layouts are Havok 2014.1 runtime classes, identical across every 2014-era Havok title,
ported from two published, working FO4 plugins: Deweh/Native-Animation-Framework
(`f4se-plugin/src/RE/hk.h`) and DCCStudios/F4-OpenAnimationReplacer (`src/HavokTypes.h`,
`HavokGraphUtils.cpp`). Nothing in this file came from disassembling `FO4.exe` directly.

### Why the `static_assert`s matter

They're the safety net: if the vendored RE primitives (`hkArray`, `hkRefPtr`,
`hkReferencedObject`, `hkEnum`) ever produce a different layout than assumed here, the build
fails loudly instead of silently corrupting memory at runtime. Treat any `static_assert`
failure in this file as "the port's layout assumption broke," not as a bug to route around.

### Disputed offset warning

The only write lever this file provides is `hkbClipGenerator::playbackSpeed` (offset 0xB0,
asserted). The runtime `localTime` field is deliberately *not* depended on — its offset is
inconsistently reported as 0x128 vs 0x140 across sources, so `GetLocalTimeRaw_0x128`/`_0x140`
exist only as diagnostics, never for control. `ClipSpeed` integrates its own clip clock instead
of trusting either offset.

### `BSAnimationGraphManager`

Reproducing Bethesda's internal `BSTArray`/small-array layouts member-by-member is fragile
since they differ between CommonLibF4 forks, so this is instead treated as an opaque blob with
raw-offset accessors, anchored on F4-OpenAnimationReplacer's confirmed layout (`sizeof == 0xE0`,
`graph @ 0x40`, `activeGraph @ 0xD8`). `graph` is a
`BSTSmallArray<BSTSmartPointer<BShkbAnimationGraph>, 1>` — size at 0x40, inline-or-heap storage
at 0x48; since `BSTSmartPointer<T>` is a single `T*` at offset 0, the storage is effectively an
array of `BShkbAnimationGraph*`, inline when count ≤ 1. `updateLock`'s exact offset is
unconfirmed for this fork — do not lock on it until verified; the read-only diagnostics in this
file run lock-free with per-node sanity checks instead.

## InputBlockHooks (`src/InputBlockHooks.h`, `src/InputBlockHooks.cpp`)

Hooks `PlayerControls::PerformInputProcessing` (MinHook) to track raw ADS-held state and to
block/neutralize/inject input events for other features (`ProximityLower`, `RaiseSuppression`,
`WaterRaise`, `ReloadADSHold`).

### `IsADSButtonHeld` — why it's decoupled from anim-graph events

Reads the raw `SecondaryAttack` input value directly, updated unconditionally every frame
regardless of the blocking logic below. This is deliberately decoupled from the animation
graph's `sightedState` events: those events are unreliable mid-reload, once spent (see
`ReloadADSHold`), and don't fire at all for third-party tap-to-toggle ADS mods that synthesize a
held input rather than a discrete event. A raw per-frame read covers all of these uniformly.

### Release debounce (`kAdsReleaseDebounceFrames`)

Re-engaging the held state (raw input goes nonzero again) is applied immediately — no debounce
needed in that direction. Releasing requires `kAdsReleaseDebounceFrames` (4) consecutive zero
readings before flipping to "not held," because a real release persists for many frames while a
suspected single-frame zeroing glitch (seen during reload animations, possibly from vanilla or
another system momentarily zeroing the control independent of the physical button state) does
not. This filters the glitch without adding perceptible latency to a genuine release.

### `FillSyntheticSecondaryAttackEvent` — the construction rules, and why they're absolute

`RE::ButtonEvent` is `__declspec(novtable)`: the compiler-generated default ctor runs (so
`strUserEvent` etc. construct normally) but deliberately omits vtable-pointer-init code, which
is why the vtable is patched manually in this function. That patch is a raw write into *this
exact object's* memory — it is not a declared data member, so it is never propagated by any
copy/move constructor or assignment operator.

An earlier version of this function built a local temporary, patched it, and returned it **by
value** for the caller to assign into a separate object. That return/assign silently dropped
the patched vtable pointer (leaving whatever garbage was already in the destination object's
vtable slot) and caused a reproducible CTD the instant the game called a virtual function on
it. Every caller must declare its own `RE::ButtonEvent` locally, pass it in by reference, and
use that *same* object directly (e.g. take its address) — never copy or reassign it afterward.
The original build-in-place/patch-in-place/use-immediately technique (`WaterRaise`'s synthetic
release, first implementation) is what proved reliable in-game; the press case mirrors it
exactly.

### Toggle-aim mods: why two synthetic injections exist at all

The existing neutralize-in-place logic (zeroing an event's `value`/`heldDownSecs` in the queue
loop) only works for vanilla hold-to-aim, which streams a fresh nonzero `SecondaryAttack`
`ButtonEvent` every frame the button is physically down — there's always a real one queued to
zero out. A toggle-aim input mod (e.g. fo4ta03-style "press once to hold aim") sends exactly
one discrete press or release event and then goes silent, so most frames there's nothing in the
queue to intercept. Hence the two synthetic injections in `HookedPerformInputProcessing`.

### The two-click-to-exit-ADS bug, and the fix

`ReloadADSHold` calls `RequestSyntheticADSPress()` right as a reload-simulated hold ends, when
the physical ADS button was never actually held (toggle-aim case). This nudges vanilla's own
post-reload "should I resume aiming" check into seeing an active `SecondaryAttack` input — the
same signal a real hold-ADS player's continuously-held button provides for free.

This press *alone* is not sufficient for a toggle-aim mod. At the instant it's sent, `gunState`
still reads "not aiming" (that's *why* the press is needed — vanilla hasn't resumed ADS yet).
But that same "not aiming while a toggle session should still be active" reading is
indistinguishable, from the toggle-aim mod's own side, from "aim got cancelled by something
else" — a condition such mods are commonly built to detect and recover from by resetting their
own internal toggle state back to "off" (confirmed by reading fo4ta03's disassembly — it has
exactly this guard). So the synthetic press has a side effect: it silently resets the
third-party mod's own "currently toggled on" memory, even though the player never asked to
toggle off.

Left alone, this manifested as needing **two** real clicks to exit ADS after a reload instead
of one (confirmed in-game) — the first real click gets misread as a fresh "start toggling on"
gesture (since the mod's own memory now says no toggle session is active), and only the second
click actually cancels.

**Fix:** once vanilla genuinely resumes aiming (`gunState` 6 or 8, confirmed live via DIAG
logging, checked once the press has had a frame or more to take effect), send a follow-up
synthetic *release*. That second event reproduces the exact original "press, then
release-while-still-aiming" gesture a real toggle-on click produces, letting the toggle-aim
mod's own logic convert it back into its "converted to hold" state the normal way — fully
restoring it to the state it would have been in if the reload had never interrupted anything.
`s_awaitingHoldRestoreRelease` tracks this pending follow-up; it's abandoned (not fought) if a
real `SecondaryAttack` event arrives first (the player took a real action), and times out after
`kHoldRestoreTimeoutMaxFrames` (~3s at 60fps) if `gunState` never confirms aiming.

Only one synthetic release can be injected per frame — the `WaterRaise` cancel and the
hold-restore follow-up are mutually exclusive in practice (`WaterRaise` needs
`waterBlockActive`+aiming; hold-restore only follows a just-sent resume press), so `WaterRaise`
is checked first with hold-restore as fallback. The `WaterRaise` cancel itself is sent at most
once per threshold-crossing (`s_waterCancelSent`) — once toggle-aim's own state resyncs off that
single release, there's nothing left to cancel on subsequent frames.

### Why the WaterRaise dominance block doesn't set `disabled=true`

ADS and Sprint are bound to `"SecondaryAttack"`/`"Sprint"` respectively (confirmed against
F4SE's `CustomControlMap.txt` — ADS is *not* `"LeftAttack"`, which doesn't exist as an event at
all; `PrimaryAttack`=left mouse, `SecondaryAttack`=right mouse/ADS, `Sprint`=shift/gamepad
0x0040). Both are HELD states tracked by a `HeldStateHandler` (`AttackBlockHandler` derives from
it) that updates `heldStateActive` from the event's value each time it's processed. Disabling
the event makes the handler skip it entirely, so an already-active hold never actually receives
the "release" it needs and stays stuck. Zeroing `value`/`heldDownSecs` *without* disabling
instead lets the event still reach the handler as a legitimate "not held" signal, clearing the
state through the game's own normal code path rather than poking internal flags directly. (This
is unlike the Fire/Melee/Throw block above it, which *does* set `disabled=true` — those aren't
held-state-tracked the same way.)

## RaycastUtils (`src/RaycastUtils.h`, `src/RaycastUtils.cpp`)

Thin wrapper around the engine's Havok-backed `TESObjectCELL::Pick` raycasting, reverse-engineered
because CommonLibF4 doesn't wrap it.

### `bhkPickData` sourcing

RE'd from the Commonwealth Ballistics PDB, cross-checked against Ryan-rsm-McKenzie/CommonLibF4
(community branch) and Dear-Modding-FO4/CommonLibF4 (main) — all three independently agree on
every offset. `field_0` (0x00, `hknpCollisionFilter*`) **must** be set by the real constructor
(`kPickCtor_ID`, REL::ID 526783) and not left zeroed; skipping the ctor and only calling
`Reset()` leaves it null and crashes the broadphase (observed as
`bhkNPCollisionObject::GetCollisionFilterInfo` dereferencing a near-null candidate body).

### Function offset sourcing

- `bhkPickData::ctor` (REL::ID 526783 / 0x808bf) — confirmed identical in both CommonLibF4
  forks, and via Ghidra on the clean 1.10.163 dump (PDB names offset 0x1f760 as
  `bhkPickData::bhkPickData(void)`, XREF'd from `Update`/`InitRayCasts`/`CalculateLOS`). This is
  the real initializer; `Reset()` is not a substitute for it.
- `bhkPickData::Reset` (REL::ID 0x6b01b) — confirmed via Ghidra: offset 0x1d72be0, PDB-named
  `bhkPickData::Reset(void)`, XREF'd from every `RayCast`/`UnderWaterRayCast`/`PickObject` call
  site in vanilla code. This is the engine's own per-cast entry point.
- `bhkPickData::SetStartEnd` (REL::ID 0xb67ce) — confirmed via Ghidra: offset 0x266c0,
  PDB-named `bhkPickData::SetStartEnd`, XREF'd from `TestLOS`/`CalculateExactLOS`/`UnderWaterRayCast`.
- `TESObjectCELL::Pick(bhkPickData&)` (REL::ID 434717, offset 0x3b4aa0) — confirmed via Ghidra
  on the clean 1.10.163 dump; PDB names this exact address `TESObjectCELL::Pick(bhkPickData&)`,
  with XREFs from `GetMaterialType`, `FindPickTarget`, `CalculateProjectileLOS`, and other
  legitimate raycasting call sites. Replaces a previously-used raw
  `Pick(bhkWorld*, bhkPickData*)` at 0x859b1, which appears in neither CommonLibF4 fork and had
  no independent corroboration.
- Collision filter root (REL::ID 0x729f7) — sourced from the Commonwealth Ballistics PDB.
  Dereference once for the filter table base, then index by layer.

### Why `bhkPickData` is constructed once and reused, never per-cast

The real ctor (`kPickCtor_ID`) is only called by vanilla engine code from setup/update contexts
(`Update`, `InitRayCasts`, ...), never once per cast — `Reset()` is the engine's own per-cast
entry point (its XREFs are every `RayCast`/`UnderWaterRayCast` call site, confirmed via Ghidra
on the clean 1.10.163 dump). Calling the ctor on every raycast (as this file previously did) ran
it tens of thousands of times per session instead of once, which is suspected to have
contributed to intermittent CTDs in `bhkNPCollisionObject::GetCollisionFilterInfo` /
`hkbnpRagdollInterface::updateConstraints` — both crash exactly at a release-before-use race on
Havok's collision body table, and this mod's per-frame `ProximityLower` raycast was the
highest-volume caller of the ctor. All raycasts run on the main thread only, so a single reused
instance is safe (no reentrancy).

### Collision-layer blacklist naming caveat

Bits 47+ are "data defined" per-form layers in FO4's real `COL_LAYER` enum (confirmed via
Dear-Modding-FO4/CommonLibF4's `RE/C/COL_LAYER.h` — layers 47-63 have no fixed semantic meaning;
they're assigned dynamically). The names historically attached to bits 52/54/56
(`LIVING_AND_DEAD_ACTORS`/`TRAP_TRIGGER`/`CHARBUMPER`) do **not** correspond to what these bit
positions actually are, and are kept in the blacklist only because removing them would change
behavior that hasn't been verified either way. Do not trust those three names if retuning the
mask.

### `kLayerWater`/`kLayerTerrain`

Values (bits 11 and 13) obtained directly from FO4Edit and verified sound in-game — see
`WaterRaise`/`ProximityLower`'s ground/water raycast suppression, which relies on them.

## SharedTuning (`src/SharedTuning.h`)

### What belongs here vs. per-feature headers

This header holds two categories only: the scaling providers' own intrinsics (speed/weight
normalization ranges, cache cadence, stat-curve math, safety clamps), and the handful of
response fracs that feed a provider multiplier consumed by *many* features at once — cases
where there is genuinely one shared knob, not a per-feature one. Everything here would map to a
future "Scaling / Advanced" MCM section.

This header is deliberately **not** a dumping ground for every constant that happens to share a
value. Per-feature knobs (damping ratios, fade rates, fast-raise K, fidget thresholds, tracking
guards, response curve exponents) are intentionally *not* collapsed into `SharedTuning` even
when their default values coincide with something already here — each stays in its owning
feature's header so it remains independently configurable in MCM. Only promote a constant here
when a change to it is meant to move multiple features' behavior together as one dial.

All values in this file are the current in-game defaults, preserved byte-for-byte from their
original per-feature locations at the time they were promoted here.

## ProcRecoil (`src/ProcRecoil.h`, `src/ProcRecoil.cpp`)

Per-shot procedural recoil: a spring impulse (`kRecoil_Rot`/`kRecoil_Trans`) kicked on every
shot, composed of a sway component (from `FatigueOscillator`'s current velocity) and an RNG
component, so recoil direction correlates with — but isn't identical to — the character's
current sway.

**Accum-rise scaling vs. Flinch — same shape, not identical.** The per-shot accumulation rise
(automatic weapons only, drives `s_recoilAccumulation` toward `kRecoilAccumRisePerShot`'s
ceiling) uses a deliberately narrower factor set than `controlScale`: penalty fatigue, bonus
one-stat/crouch/power-armor, with no weight/movement/brace/attachment. This mirrors
`Flinch::kFlinchAccum_*`'s structure (fatigue penalty + one stat bonus + crouch + power-armor
bonuses) but is **not** the same formula: ProcRecoil's bonus stat is Strength, Flinch's is
Perception, and two of the four fractions differ numerically — fatigue penalty is 0.40 here vs.
0.30 in Flinch, power-armor bonus is 0.30 here vs. 0.20 in Flinch. (This was previously
miscommented as mirroring Flinch "exactly," which was false and has been corrected.)

**Sway/RNG mix** (`kSwayInfluence`/`kRecoilVariance`, must sum to ≤ 1.0 per axis): each kick
component is `max * (sway_fraction + rng_fraction)`, so recoil direction is partly predictable
(correlated with current sway) and partly random, rather than being either purely deterministic
or purely random.

**Semi-auto flat scale** (`kSemiAutoRecoilScale`): applied as a flat multiplier instead of
being blended against a live driver like every other `_PenaltyFrac`/`_BonusFrac` constant —
semi-auto recoil isn't meant to respond to accumulation state the way automatic fire does, so
it doesn't fit that convention and is documented separately.

Translation (`kRecoil_Trans`) only fires on fully-automatic weapons — semi-auto gets rotation
alone — and uses independent RNG draws from the rotation impulse so the two don't move in
lockstep.

## AdrenalineJitter (`src/AdrenalineJitter.h`, `src/AdrenalineJitter.cpp`)

Two independent oscillator-amplitude contributions are summed into one shared 3-axis jitter
oscillator: an adrenaline-rank-driven contribution (`adrenAmp`, requires
`AdrenalineRedone.esp` and rank > 0) and a `WetShiver`-driven wet/cold contribution
(`shiverAmp`, always independent of adrenaline). Both read the same underlying driver values
once per tick (`weaponLerp`, `armLerp`, `percLerp`, `armCond`, `combatPressure`) but apply them
through **entirely separate, independently-tunable constant sets** — `adrenAmp` uses
`AdrenalineJitter`'s own `kWeaponWeightBonusFrac`/etc., `shiverAmp` uses `WetShiver`'s own
`kShiverWeaponWeightBonusFrac`/etc. Nothing is shared between the two beyond the raw driver
reads; retuning one has no effect on the other.

`adrenAmp`'s gate (`kEnabled && s_espFound && s_adrenalineAV`) is checked inside the adrenaline
branch rather than as an early-return at the top of `Tick()`, specifically so the shiver
contribution keeps running when adrenaline jitter alone is disabled (e.g. no MCM toggle, or the
esp isn't installed) — the two contributions are independent all the way down.

**The `0.91473` magic constant** (`OnFire()` and `GetDebugData()`, feeding
`MathUtils::InverseLerp(0.0f, 0.91473f, percLerp)`): this is the value of
`SpecialScaling::GetPerceptionLerp()`'s own curved output at PER 9, used here as the ceiling
for fire-suppression benefit instead of the raw 1.0 a PER 10 stat would produce. The effect is
that PER 9 already grants the full suppression-depth/duration relief rather than requiring the
true stat cap (PER 10) to be reached — a deliberate design choice to make the last SPECIAL
point non-mandatory for this particular benefit.

### `ComputeAdrenAmp`/`ComputeShiverScale`

Both `adrenAmp` and `shiverAmp` are computed once (`ComputeAdrenAmp` here, `WetShiver::
ComputeShiverScale` there) and called from both `Tick()` (where the contribution is actually
applied) and `GetDebugData()` (which used to re-derive the identical formula independently,
purely for display) — centralizing each avoids the two drifting apart on a future tuning-shape
change. `GetDebugData()` still calls `ComputeAdrenAmp` unconditionally (showing the hypothetical
state even while disabled/no rank), while `Tick()` only uses the result when
`kEnabled && s_espFound && s_adrenalineAV` all hold. `WetShiver::ComputeShiverScale` stays owned
by `WetShiver` (next to the `kShiver*` constants it reads) even though `AdrenalineJitter::Tick()`
is its only non-debug caller.

## AttachmentScaling (`src/AttachmentScaling.h`, `src/AttachmentScaling.cpp`)

Reads the equipped weapon instance's already-patched `BGSAimModel` (post-OMOD `ApplyMods`)
directly, rather than enumerating the weapon's OMODs/Attach-Points and replaying their MUL+ADD
property deltas itself. Confirmed empirically via an F4SE log comparison of a plain vs.
compensated Combat Rifle: every equipped weapon instance already gets its own distinct,
mod-patched `BGSAimModel`, so replaying the OMOD math would just recompute a value the engine
has already computed and attached to the instance.

The accum-scale calculation deliberately avoids a raw base/instance ratio of
`AimModelRecoilShotsForRunaway`. That field is a small raw shot-count (often 1–10), not a
smooth continuous stat like the Max/MinDegPerShot fields — a direct ratio blows up for
lightly-modded weapons (e.g. 1 → 6 shots is a 6x ratio despite being a minor buff). Instead the
accum scale is a saturating function of the *additive* shot-count delta:
`scale = 1 / (1 + kRunawayAccumScaleFrac * (instShots - baseShots))`, so each extra
runaway-free shot buys a diminishing, bounded reduction rather than a raw multiplicative one.

`GetEquippedWeaponData()` centralizes the equipped-items walk + instance-data-with-base-fallback
read `ProcRecoil::Fire()`/`GetDebugData()` each used to reimplement independently to read the
`isAutomatic` flag — the pattern CLAUDE.md already documents as recurring project-wide.

## CQBAiming (`src/CQBAiming.h`, `src/CQBAiming.cpp`)

A toggleable close-quarters aiming pose: a fixed 6DOF offset from the normal ADS pose, blended
in via a critically-damped spring (`s_factor`), plus a separate anchor-swap compensation
mechanism (camComp) that cancels the camera-position jump some weapons (especially scoped ones)
have when entering ADS.

### camComp: freeze after a blend window, in screen space

Mirrors `ReloadADSHold.cpp`'s own camComp architecture: track the camera-bone displacement
(current position vs. a captured hipfire baseline) LIVE only for a short blend window right
after CQB's ADS session begins, then FREEZE it — do not keep recomputing it against the live
position indefinitely. The camera-bone position isn't actually stance-invariant, so continuous
diffing lets crouch/lean/look motion leak in as if it were more anchor-swap. camComp exists to
capture the discrete, one-time ADS-anchor teleport, which fully ramps in during a short window
and then simply stays put for as long as ADS remains engaged — freezing after that window IS
the correct behavior, not an approximation.

Critically, what gets frozen is the SCREEN-SPACE projection (`s_camCompScreen`), not the raw
world-space displacement. An earlier version froze the world vector and re-projected it through
the live render rotation every frame afterward — wrong, because the anchor offset is fixed
relative to the rig (it rotates WITH the view); projecting through the ENGAGE-time rotation
reproduces that constant screen offset and holds it steady under look rotation, but a
world-fixed vector re-projected via an ever-changing rotation instead lets a large,
depth-dominant displacement (a scoped weapon's anchor swap is mostly a forward/depth dolly)
bleed into the lateral/vertical axes as the view rotates away from the capture direction —
confirmed in-game as the viewmodel swinging away from the camera while looking around, worst on
scoped weapons and absent on irons (where camComp's magnitude is near zero).

### Blend-window re-arm is keyed to the ADS session, not CQB's own toggle

`UpdateCamComp` re-arms the live-track/blend window on the not-ADS -> ADS edge of
`a_isADSActive`, deliberately NOT on `CQBAiming::IsActive()` or CQB's own toggle state. An
earlier version keyed the re-arm to CQB's own active edge instead, so toggling CQB off,
changing stance, and toggling it back on — all within the same continuous ADS hold — re-armed
live tracking and resampled the now-different-stance camera-bone position as a "fresh" anchor
swap, confirmed in-game as the viewmodel sliding to the wrong position on the next toggle-on.
Tying the edge to the ADS session instead means camComp tracks/freezes exactly once per hold
regardless of how many times CQB itself is toggled or how the player's stance changes in
between; only a fresh ADS entry re-arms it. Tracking itself is also gated on `a_isADSActive`
rather than `CQBAiming::IsActive()` — it runs in the background for the whole ADS hold
regardless of whether CQB is currently toggled on, so it finishes and freezes correctly even if
CQB is enabled well after ADS (and any stance transition at ADS-entry) has already settled;
`GetNodeContribution` is what gates the frozen value's actual visual effect behind CQB's pose
factor.

### Stance transition mid-tracking: commit immediately, never pause-and-resume

If a stance transition (`CameraHooks::IsStanceTransitionActive()`) is observed while tracking
is still open (unfrozen), the code commits IMMEDIATELY — freezes at whatever
`s_camCompScreen` currently holds (0 if nothing sampled yet) and never resumes tracking for the
rest of that ADS hold.

An earlier version merely PAUSED sampling during the transition and resumed once it closed, on
the theory that the stance-free world position only carries a transient reconstruction error
mid-transition and is trustworthy again once settled. Diagnostic logging proved that theory
wrong: the stance-free camera position is NOT stance-invariant at rest — CameraHooks' own
stance-negation follower fully relaxes to 0 once a transition finishes, so at full settle it
reduces to the raw current-stance camera position. Resuming a diff against the OLD
(pre-transition-stance) hipfire baseline after a crouch closed therefore legitimately included
the entire crouch height delta as if it were anchor-swap. Confirmed via logging: hipfire
captured standing at z=120.48, tracking already ~19 frames in (`camCompScreen.z=1.44`, a small
genuine anchor-swap sample) when the player crouched; pausing correctly held sampling for the
whole open->close window, but resuming immediately on close computed `disp.z=-41.44` (matching
the learned crouch vector, -40) and froze there ~0.13s later — a permanent, wrong ~41-unit
jump, not the earlier ~1-unit anchor-swap value. There is no valid "resume" here: the only
hipfire baseline camComp ever has is captured in one stance (pre-ADS), so once the player's
stance changes mid-hold, diffing against it can never again isolate anchor-swap from stance —
committing whatever was captured before the stance changed (a real, if incomplete, anchor-swap
sample) is the only safe option.

The blend window's initial freeze (not the mid-tracking commit above) is additionally gated on
`CameraHooks::IsStanceTransitionActive()`: crouching at roughly the same time as engaging CQB
left a still-in-flight crouch negation baked permanently into `s_camCompScreen`, confirmed
in-game as a permanent viewmodel slide that only cleared on toggle-off/on (never reproduced
standing, since there's no concurrent stance transient there). A spring-velocity settle check
was considered instead but rejected — the same idea was already tried for the crouch negation
itself and rejected as unreliable (see `CameraHooks.cpp:799-803`), and the stance spring's
params are MCM-tunable, so a velocity epsilon here would silently drift out of correctness
whenever the user retunes it. Gating on the fixed, deterministic crouch-transition window
avoids both problems. This gating only delays the INITIAL freeze within a tracking window — it
must not be used to re-arm tracking for a stance flip after camComp has already frozen for the
current ADS hold (see the re-arm-on-ADS-session-edge rule above).

### Negation sign convention

The measured displacement, once projected to screen space, is stored negated
(`s_camCompScreen = { -dispScreen.x, -dispScreen.y, -dispScreen.z }`) — `GetNodeContribution`'s
translate output represents the offset actually applied to the camera, which must be the
negation of the raw measured drift to cancel it (the same `transDev -> appliedTrans`
relationship `ReloadADSHold::Update()` uses: `appliedTrans = -transDev * negTrans`). Dropping
this negation during a prior refactor left camComp pushing the SAME direction as the drift
instead of cancelling it — confirmed in-game as the viewmodel ending up pushed even further
away, as if camComp were doing nothing (it was doing the opposite of nothing).

### Hipfire baseline settle timer

The hipfire position baseline (`s_hipfireCamPos`) is only (re-)captured once genuinely not-ADS
continuously for `kCamCompHipfireSettleSec` (mirrors `FovSmoothing`'s `s_hipfireFovTarget`
pattern) rather than on the first not-ADS frame. A short frame-count gate isn't enough for a
live position — the camera-bone position is still visibly transitioning throughout the whole
ADS-exit blend, so a short gate kept re-syncing the baseline to the still-moving pose every
frame, confirmed in-game as a jolt on ADS exit before this timer was added.

### Spring stiffness scaling

`ComputeEffectiveSpringK` scales the pose-factor spring's base stiffness by the same contextual
signals `RelaxedLower::GetStiffnessAndDamping` / `ClipSpeed::UpdateRampWindow` already use for
their own springs/ramps (weapon/arm weight, movement speed, fatigue, arm condition, Strength,
crouch, combat pressure, power armor). It's a single shared implementation used by both `Tick()`
and `GetDebugData()` — CQB only has one spring state, unlike `RelaxedLower`'s
lower/raise/fast-raise branches, so there's no need to duplicate the calculation the way
`RelaxedLower.cpp` does.

## MathUtils (`src/MathUtils.h`)

Central math/matrix library. Two conventions here are LOAD-BEARING and are kept as short warning
comments directly in the source (not fully moved here) because misreading them silently produces
wrong-but-plausible camera/rotation code elsewhere in the codebase:

- **World/local matrix convention.** The engine-provided `camRot` (e.g. a node's `world.rotate`)
  maps WORLD -> LOCAL when used directly via `MatVecMul(camRot, v)`. This is the OPPOSITE
  convention from a self-built matrix like `GetCameraRotationMatrix`'s output, which is used as
  local-to-world. Swapping `camRot`/`MatTranspose(camRot)` without checking which kind of matrix
  is in hand is the single most common way to introduce a heading-dependent bug in this codebase.
- **`OrbitAroundPivot`'s asymmetric transpose.** The rotation term uses `rotDelta` untransposed
  (`MatMul(rotDelta, camRot)`) but the position term uses `MatTranspose(rotDelta)`. This is not a
  bug — using `rotDelta` untransposed in both was tried and empirically collapsed the orbit into a
  plain in-place rotation with no visible pivot displacement (the mismatched position term
  canceled the intended displacement instead of producing it). Do not "simplify" these to match
  each other without redoing the derivation below.

### Tuning constant naming convention

`_PenaltyFrac`/`_BonusFrac` classify by GAMEPLAY OUTCOME for the player, not by whether the raw
formula adds or subtracts — ask "does turning this up make the thing better or worse to play
with," not "does the multiplier rise above or fall below 1.0." `_PenaltyFrac` covers both
"increases a bad quantity" (more sway, more AP drain) and "reduces a good quantity" (less
stiffness, less jump height); `_BonusFrac` is the mirror. A driver affecting two opposing outcomes
at once (e.g. a single "crouch AP flow rate" throttling both drain and bonus-regen) is neither —
name it neutrally (`_RateFrac`) and document both effects, since forcing it into Penalty/Bonus
would be misleading either way. `_Seconds` is additive game-seconds (a `_Penalty` variant adds
time, slowing response; `_Bonus` subtracts it). `_CurveExp` is a `std::pow()` exponent reshaping a
`[0,1]` curve (never a multiplier, never Penalty/Bonus). Every `_PenaltyFrac`/`_BonusFrac` constant
must carry a one-line formula comment at its declaration, since the suffix alone no longer implies
the sign.

### `ComposeWorldAimAngles` — why not a naive angle add

Naively adding a camera-relative deviation's decomposed roll/pitch directly onto the base world
aim angles (the previous approach in `InertiaUpdate::GetTotalDeviation` and DebugOverlay's
orange-dot reticle) is only a first-order approximation valid when the camera is looking roughly
level. As `baseXAngle` approaches vertical (±90°), a fixed camera-relative "yaw" (barrel
left/right on screen) increasingly diverges from a matching world-yaw change — the same effect
that makes longitude lines swing wildly near Earth's poles. This function instead rotates the
actual local forward vector using the camera's real basis at the base angle, then re-extracts
world angles from the resulting 3D direction, which stays exactly correct at any pitch. Confirmed:
the reported drift bug this fixed was yaw-only, worsening smoothly with pitch magnitude and
independent of heading — exactly this effect, not a decomposition singularity.

### `LinearPenaltyKMult` — why linear, not hyperbolic

`result = max(floor, 1.0 - frac * x)`. Deliberately linear rather than a hyperbolic divisor curve
so a config value maps directly and intuitively to "how much is lost at the reference point" — a
straight line a tuner can reason about, not an opaque asymptotic curve.

### `OrbitAroundPivot` — full derivation

Orbits a camera around a world-space pivot so that a rotation delta R — expressed in
CAMERA-LOCAL axes (the small-angle "as if the camera were at identity orientation" convention
`GetCameraRotationMatrix`/`InertiaUpdate`'s springs use throughout this codebase) — makes a fixed
world point at `pivot` (e.g. the real, unmoved Weapon node) render as spinning about ITSELF rather
than arcing/translating across the screen. Degenerates to camera-pivot behavior (position
unchanged) when `pivot == camPos`.

R must be CONJUGATED through the camera's current world orientation before it's valid to apply to
world-space quantities (the pivot displacement, the camera's own rotation) — applying R directly
(naive left-multiply) is heading-dependent, since R's axes are only meaningful relative to the
camera's current facing, not fixed world axes.

**Derivation (proven, not empirical):** let Rw be the TRUE world-space rotation such that a rigid
body fixed at `pivot` with real world orientation L (local-to-world) would, if it genuinely
rotated by Rw about its own origin, have world points `P -> pivot + Rw*(P - pivot)`. We want the
OLD camera looking at that fictional rotated body to produce the same image as the NEW camera
looking at the real, unmoved body. Matching the linear (rotation) and constant (translation) parts
of that equality, using engine-convention `camRot` (world->local via `MatVecMul(camRot, v)`) and
`L = camRot^T`, gives:

```
camRot_new = camRot_old * Rw                          (Rw on the RIGHT, local-frame apply)
camPos_new = pivot + Rw^T * (camPos_old - pivot)
```

`rotDelta` (the actual parameter) is Rw expressed in CAMERA-LOCAL axes, so
`Rw = camRot_old^T * rotDelta * camRot_old` (conjugating a local delta into world space).
Substituting into `camRot_new` collapses the conjugation and simplifies to exactly
`camRot_new = MatMul(rotDelta, camRot_old)` — a LEFT-multiply with NO transpose. This matches the
empirically-validated lag direction. Substituting the SAME Rw into `camPos_new` does NOT similarly
cancel — it requires `MatTranspose(rotDelta)`, not `rotDelta`, in the "apply in local frame" step.
These two terms needing DIFFERENT transposition is intentional (see the load-bearing warning
above) — using `rotDelta` untransposed in both was tried and empirically collapsed the orbit into
a plain in-place rotation with no visible pivot displacement.

`camRot` here must be the ENGINE-PROVIDED `world.rotate` field (e.g.
`(*s_ptr_1stPersonCamera)->world.rotate`), which — per this codebase's own established usage
(`CameraHooks::GetRenderRotationFromNode` is applied directly, with NO transpose, to convert a
WORLD vector into LOCAL/screen space: `relScreenGame = VecMatMul(fireRelWorld,
MatTranspose(fireCamRender)) == MatVecMul(fireCamRender, fireRelWorld)`) — maps WORLD -> LOCAL
when used directly via `MatVecMul(camRot, v)`.

### `PenaltyMult`/`BonusMult`/`ConditionalBonusMult`

`SpeedLower`, `CrouchLower`, and `RelaxedLower` each compose their own contextual spring-K
breakdown (`ComputeEffectiveSpringK`/`GetStiffnessAndDamping`) from a different subset of terms,
with their own `baseK` and frac constants — only the three multiplicative shapes those terms are
built from are shared here (pairs with `LinearPenaltyKMult` above for the floored/linear variant a
few terms use instead).

### `ReprojectRelativePose`

The pose-reprojection step `RelaxedLower::Update` and both `ReloadADSHold::Update` branches each
run against their own reference (start) pose — same transpose-multiply-not-Euler-subtraction
reasoning as `InstabilityLayer`'s own rotation deltas (see ARCHITECTURE.md#InstabilityLayer "Why
matrix transpose-multiply").

### `ResolveModFormID`

`VignetteOverlay::Install` needs this plugin's own light/full FormID for a locally-authored form;
it and one other now-removed consumer (the legacy `ViewmodelDoF::Initialize`, see
`## ViewmodelDoFShader`'s "Behavioral parity with legacy ViewmodelDoF") were independently
re-implementing the identical smallFiles/files scan + compile-index shift; centralized here since
it isn't feature-specific.

## FovSmoothing (`src/FovSmoothing.h`, `src/FovSmoothing.cpp`)

Critically-damped spring that drives `RE::PlayerCamera::fovAdjustCurrent`/`fovAdjustTarget`
toward the engine's own target, replacing vanilla's `fovAdjustPerSec` ramp so FOV zoom settles
on the same timeline as the ADS position/rotation spring (`InertiaUpdate::GetADSKScale()`).

### Why the spring reads `fovAdjustTarget` with edge-detection instead of directly

We park `fovAdjustCurrent` **and** `fovAdjustTarget` at our own smoothed value every frame (see
"Why both current and target are parked" below), so most frames `cam->fovAdjustTarget` just
reads back what we wrote last frame. Reading that field unconditionally as "the target" would
make the spring self-referential — the target collapses to whatever we last wrote, so the
spring stalls a hair after starting and never reaches the real target. `s_trueTarget` is only
updated when the raw field differs from `s_lastParkedFov`, which means vanilla reacted to a
real event (ADS/VATS/Pip-Boy/etc.). This includes ReloadADSHold's own forced `sightedStateExit`
during a reload — vanilla's hipfire (1x) write flows straight through here exactly as it would
with the mod disabled, so FOV relaxes to natural during the hold the same way it would on a
genuine ADS release.

### Why the hipfire FOV baseline is captured here instead of read from a raw engine field

CQB Aiming's "1x zoom" override needs a reliable "what does unzoomed look like" value.
`RE::PlayerCamera::firstPersonFOV` was tried first and produced garbage (FOV collapsing toward
0 or blowing out to a huge fisheye value, confirmed in-game) — either a wrong offset/layout for
this build or a field that isn't meaningfully populated for this purpose. `s_trueTarget` is
already proven correct (it's the same value this spring safely chases every frame), so
capturing it while genuinely hipfire is the reliable source of truth instead.

### Why the hipfire capture requires 2 consecutive non-ADS frames

`RaiseSuppression::IsADSActive()` flips false synchronously the instant `sightedStateExit`
fires (`AnimEventHook.cpp`), but vanilla's own `fovAdjustTarget` write hasn't caught up yet and
still reads the just-exited (possibly scoped) value for that one frame. Confirmed via log
capture: capturing on that single transient frame (e.g. during an ADS-reload's forced
`sightedStateExit`) clobbers the hipfire baseline to the wrong, still-scoped value, which then
persists for the rest of the session — CQB Aiming's "force 1x" override was then confidently
forcing the WRONG value (the "FOV doesn't return to 1x after an ADS reload" bug). The
reload-continuation path re-arms `RaiseSuppression::SetADS(true)` one deferred task-frame later
(a few ms), so requiring 2 consecutive false frames reliably rejects that entire blip (it never
gets a 2nd consecutive false frame) while adding only one frame of latency to a genuine hipfire
capture. This mirrors the same "gap-frame" pattern `ReloadADSHold.cpp` uses for its own
aim-speed-ratio capture.

### Why both `fovAdjustCurrent` and `fovAdjustTarget` are parked at our value every frame

Vanilla's own `fovAdjustPerSec` ramp keeps running every frame regardless of what we do to
`fovAdjustCurrent` alone; leaving its target untouched meant vanilla kept independently chasing
the real target and periodically fighting/re-snapping our value (observed as
held-for-a-few-frames-then-jump stepping). With current == target every frame, vanilla's own
ramp has nothing left to do, leaving us as the sole writer. `adjustFOV` is forced true so the
engine keeps re-deriving the render frustum from `fovAdjustCurrent` every frame instead of only
on frames it thinks an adjustment is pending.

## VignetteOverlay (`src/VignetteOverlay.h`, `src/VignetteOverlay.cpp`)

Native re-implementation of `VignetteControl.psc`'s `VignetteVFX.Play()`/`Stop()`, driving a
screen-space vignette shader's alpha directly from Flinch's damage-flinch level rather than
going through Papyrus.

### RFCT form resolution history

`Install()` resolves `GAH_VignetteRfct` as `GunsAreHeavy.esp` local form ID `0x002`, confirmed
by directly parsing the ESP's own RFCT record. The Papyrus script's property-assignment comment
claimed the local ID was `0x803` — that was wrong and silently broke resolution; the ESP's
actual record is the ground truth here, not the script comment.

### Native dispatcher sourcing

`s_instantiateArt`/`s_instantiateShader` are
`ReferenceEffect::InstantiateTransientHitEffect<BGSArtObject/TESEffectShader, ...>` — the two
functions `VisualEffect.Play()` dispatches to depending on whether the RFCT form carries an art
object or an effect shader (`BGSReferenceEffect::Data`, `TESForms.h`). The call args mirror the
decompiled dispatcher exactly: target, art/shader, duration, facingTarget,
`useCameraController` (`data.flags` bit 1), `cameraCtrlFlag` (`data.flags` bit 2), attachNode
(always null here), initFlag (always false here). `Play()`'s own no-op-if-no-3D gate mirrors
the decompiled `mem_VisualEffect_Play` dispatcher's own gate exactly, so there's no guessing
about when it's safe to fire.

### Why the cached shader property is never dropped on alpha-zero

`UpdateAlpha()` deliberately does NOT reset `s_shaderProp` when alpha decays to 0. The
underlying node is a persistent, Play()-once overlay that never leaves the scene tree during
normal play, so dropping the cache here would just force an unnecessary node-tree re-walk on
the next re-trigger — confirmed as the source of a brief vignette dropout around rapid alpha
cycling (e.g. ADS exit). Only `root != s_lastRoot` (a genuine 3D reload) or `Invalidate()`
(save load) should ever re-acquire it.

## WaterRaise (`src/WaterRaise.h`, `src/WaterRaise.cpp`)

Lifts and levels the viewmodel when the muzzle/grip nears the water surface, applied as a
camera-space translate/rotate contribution (never touches a skeleton node directly — collected
by `InertiaUpdate::GetProceduralTransform`/`GetOrbitedRotation` into `CameraHooks.cpp`'s
`s_procTranslate`/`s_procRotate` and applied in `Set1stPersonCameraLocation`, the same path
`SpeedLower`/`CrouchLower`/`ProximityLower` use).

### Why s_raiseZ is gated on the "Weapon" node but s_levelFactor chases the muzzle

The real, live "Weapon" bone (`CameraHooks::GetWeaponNodeCamRelRenderPos()`) is only ever used
elsewhere as a fixed pivot to orbit the camera around — WaterRaise's own Z/rotation never moves
it. That makes it useless as a cumulative "current + deficit" feedback target: an earlier version
tried exactly that, and `s_raiseZ` climbed without bound because the node's measured clearance
never budged in response to the correction being applied. But that same property makes it the
right tool for a direct, non-cumulative gate — since WaterRaise's own correction can't influence
it, the node's live clearance is a clean, bounded read of "does the grip/attachment point already
clear the water, right now, regardless of what we're doing."

The muzzle (`CameraHooks::GetMuzzleCamRelRenderPos()`, the same recipe `FireDeviationHook` uses
for real bullet origin) is the only quantity that *does* respond to both channels (translate lifts
it via the camera, rotation tilts it), so it's what `s_levelFactor`'s closed-loop deficit is
measured against instead.

### One spring, two channels

`s_raiseZ` (Z translate, unbounded) and `s_levelFactor` ([0,1] rotation blend, hard-capped at 1.0)
are stepped by the same `StepSpringChannel()` update rule under the same `kSpringK`/`kDampingRatio`
in the same substep loop, so the viewmodel's rise and its leveling move with identical
timing/character instead of reading as two independently-paced systems. They still need separate
position/velocity state (not one shared scalar) because they track different-unit targets with
different caps — sharing the update *function* is what makes this "one spring," not sharing the
state itself (the same pattern the ADS/Recoil `SpringState`'s x/y/z offset uses: per-axis state
under one K/C).

Splitting the two channels' *targets* between node/muzzle while sharing spring *dynamics*
reproduces three distinct, emergent behaviors with no explicit case branching:

```
node >= target, muzzle <  target  -> zTarget clamps to 0                -> level only
node <  target, muzzle >= target  -> zTarget > 0, muzzle deficit <= 0   -> Z only
node <  target, muzzle <  target  -> both targets > 0                  -> both
```

This also avoids a raise/lower oscillation the very first version of this file had, which derived
rotation directly from `raiseFactor` (a near-instant step function of `s_raiseZ`'s own position) —
with both channels now independent, smoothly-damped closed loops, neither can overshoot and yank
the other around.

### Remaining 5 DOF

Roll/yaw/translate-X/Y are scaled by a `[0,1]` factor *derived* from `raiseZ` itself
(`clamp(raiseZ / kRaiseZFullPoseRange, 0, 1)`), not measured independently — deriving one from the
other makes them impossible to desync. This factor is also what external systems (`RelaxedLower`,
`InputBlockHooks`, `ProximityLower`, `CrouchLower`) read via `GetRaiseFactor()` to decide when
WaterRaise dominates them. `kRaiseZFullPoseRange` no longer needs to track the vanilla
swim-transition depth directly — an empirical ~90-game-unit constant (found via the WetShiver
debug tab) informed an older submersion-based version of this factor but isn't used anymore.

### World-space basis gotcha

Measurements use the true world camera position (`RE::PlayerCamera`'s own `cameraRoot`, same idiom
as `WetShiver::GetTestOrigin`, including its zero-guard fallback), never the first-person
skeleton's "Camera" bone — that bone is camera-relative *render* space (small magnitude,
re-centered each frame for float precision), not a true world coordinate. Node and muzzle offsets
are relative-to-that-render-space vectors and must be added to the true-world position, never
compared against `waterHeightGame` directly. Mixing the two bases previously sent `s_raiseZ` to
several thousand units (the node offset was being treated as if it were already a true world Z).

### Level-correction composition order

The look-down counter-rotation (`levelCorrection`) is composed as the outer (left) factor relative
to the raise pose so it sits as close as possible to the outermost operator among WaterRaise's own
terms in the larger orbited-rotation chain (`InertiaUpdate::GetOrbitedRotation`). That chain is
otherwise all small-angle perturbations, so this composition is visually correct though not exact
at extreme look-down angles.

### kInputBlockThreshold

One threshold gates several dominance behaviors at once (they were already tuned to the same
value): ADS/Sprint input is blocked and an already-active ADS/Sprint is force-ended
(`InputBlockHooks.cpp`), an active Sprint is *also* directly cleared in `Tick()` (Sprint is a
persistent toggle flag on the actor, not per-frame held state, so it needs its own direct clear —
unlike ADS, which `InputBlockHooks` alone is sufficient to end), `RelaxedLower` is forced to
GunUp, and manual GunDown input is refused.

## WeaponDrift (`src/WeaponDrift.h`, `src/WeaponDrift.cpp`)

Continuous idle sway oscillator (six independent trapezoidal-wave axes) layered under the other
procedural systems, blended out while ADS.

### Why the ADS fade is a continuous spring, not a fixed-duration timer

`s_adsFade` is a critically-damped spring toward 0 (ADS active) / 1 (hip-fire), fading this
channel's own amplitude to zero in place — the same way every other orbited channel
(SpeedLower, LeanPositioning, etc.) fades out on ADS — instead of an earlier instant-cut +
`TransferDriftOffset` hand-off design.

That earlier hand-off repositioned this rotation from its sandwiched spot inside
`ComputeOrbitedRotationNoJitter`'s matrix-multiplication chain (`flinchExplosionRot * recoilRot
* swayRot * driftRot * lowerRot * lookInertiaRot`) to the outermost factor of a completely
different composition (the legacy ADS/RelaxedLower path). Since 3D rotation composition
doesn't commute, the same numeric value produced a different net camera rotation in the two
positions — a real single-frame spike, confirmed via geodesic rotation-delta diagnostics
(measuring the angular distance between consecutive frames' composed rotations).

The continuous spring is required, not just a style preference: a fixed-duration progress timer
that gets reset on every ADS transition forces the fade to jump to whatever value the curve
takes at t=1 under the NEW direction, discarding wherever the fade actually was — confirmed
in-game as a second visible snap when ADS is toggled again before the previous fade finished. A
spring has no such reset; reversing its target just continues integrating smoothly from the
current offset/velocity in the opposite direction, so rapid ADS toggling never produces a snap.

## WeightScaling (`src/WeightScaling.h`, `src/WeightScaling.cpp`)

**Power-armor armor-weight freeze/snapshot.** Entering power armor force-unequips normal armor
without leaving any detectable marker on the item — confirmed no PA-related `ExtraDataType`
survives on those stacks, meaning the engine tracks its own restore-on-exit list somewhere
entirely outside what this mod can read. Rather than trying to detect "should this armor still
count," the system snapshots the last computed non-PA armor weight while NOT suited, and
substitutes that frozen snapshot back in while suited — that's what the player will be wearing
again the instant they exit the frame.

**The incapacitated-guard race condition.** The PA enter/exit transition itself is where the
naive version of this breaks: normal armor gets unequipped early in the climb-in sequence, well
before `SpecialScaling::IsInPowerArmor()` actually flips true (that flag only reflects the
engine's own PA state, which doesn't commit until the transition finishes). `ForceRefresh()` —
called from the sheathe events that fire during that exact sequence — can force a recompute in
that window. Without a guard, that recompute would clobber the cached snapshot with 0 before the
correct pre-PA weight was ever captured. `AnimEventHook::IsIncapacitated()` mirrors the same
camera-override flag that gates the transition elsewhere in the mod, so it's reused here to
detect "state is currently in flux, don't trust this reading as the new baseline" and skip
updating the snapshot during that window.

## FatigueSystem (`src/FatigueSystem.h`, `src/FatigueSystem.cpp`)

**AP drain/regen state machine while ADS.** Four states cross standing/crouching ×
stationary/moving:

- **Standing, stationary:** AP is frozen — the system counteracts all vanilla regen each frame
  by latching the AP value on entry and draining back any upward delta.
- **Standing, moving:** drain scales linearly with speed (`kMovementDrainRate` at the reference
  run speed).
- **Crouching (`kCrouchFatigueRateFrac` = 0.50, applied to both drain and regen):** stationary
  actively regenerates AP at 50% of the player's true live vanilla regen rate (read directly
  from the `restoreAPRate` actor value, so it already includes Agility/Action Boy-Girl/perks and
  stays build-accurate); moving drain is halved the same way. The freeze latch advances by the
  applied regen amount each frame so the next frame doesn't see the mod's own regen as a vanilla
  delta to fight against.

**Why regen isn't delta-tracked.** An earlier approach passed through 50% of vanilla's own
per-frame regen delta. This failed in practice because vanilla applies a post-sprint delay and
near-full-AP slowdown, so the delta is often under 0.01 AP/frame — imperceptible. The current
approach instead computes a fixed fraction of the player's *true* rate directly and applies it
unconditionally each frame, independent of whatever vanilla's own delta happened to be that
frame.

Confirmed: vanilla FO4 does not suppress AP regen during ADS on its own — this system's
freeze/counter-drain is the only thing stopping it. `ModActorValue`'s modifier index `2`
(`kTemporary`) is confirmed: positive delta adds to the pool, negative removes.

**`GetTrueBaseJumpHeight`'s GMST sourcing.** Computed the same way the engine itself does,
confirmed via Ghidra: `bhkCharacterController::Jump` writes
`controllerScale * height * kHavokUnitsPerGameUnit` into `jumpHeight`, and `Actor::Jump`'s
normal player path sets `height = fJumpHeightMin` GMST for a non-swimming jump with no
jump-height-modifying actor value set (the vanilla-default case). Reading the GMST directly
means the code never depends on `charController->jumpHeight` itself, which is an uninitialized
placeholder until the engine's own `Jump()` has fired at least once — confirmed by observing
0.4408 pre-jump vs. the correct 1.2859 (= 90 × 1.0 × `kHavokUnitsPerGameUnit`) post-jump. A
one-time cached read would also miss a runtime GMST change (e.g. via a game-settings/MCM mod),
so it's re-read live every tick instead.

## PitchLeveling (`src/PitchLeveling.h`, `src/PitchLeveling.cpp`)

Counter-rotates the viewmodel's pitch back toward level once the player's camera pitch moves
outside a configurable deadzone window (`kPitchWindowDeg`), scaling up progressively as pitch
approaches the game's real look-clamp (`kMaxPitchAngleDeg`) — the same "current + deficit ->
spring" shape as WaterRaise's `s_levelFactor` channel (see WaterRaise section above), but
driven directly off camera pitch instead of a measured world-Z clearance, and symmetric (looking
up levels exactly like looking down).

### kMinFollowFrac

Caps how far leveling can *ever* pull the weapon, not how strong the pull is — the same
"how far can this ever pull, not how strong is the pull" contract
`ReloadADSHold::kReloadHold_SustainFrac` uses for its own rotation-negation floor. Even at full
ramp strength the weapon still tracks `kMinFollowFrac` of the camera's own pitch, never snapped
all the way to 0 deg. `1.0` = the weapon always fully tracks camera pitch (leveling has no effect
at any angle); `0.0` = at full ramp strength the weapon pitch can be pulled all the way to
world-level, matching `WaterRaise::s_levelFactor`'s hard "never past level" cap. Values in between
let some of the extreme pitch through as tactile feel instead of a hard lock.

### Why engagement is fully suppressed (not scaled down) during ADS/movement/fire

- **ADS**: sight alignment must never be touched by an automatic correction.
- **Movement** (`RaiseSuppression::IsMovementSuppressed()`): suppressed during a counter-strafe
  reversal or crouch-just-started.
- **Fire** (`RaiseSuppression::IsFireSuppressActive()`): recoil pushes the camera's pitch around
  exactly the same way a deliberate look would — without this suppression, leveling would fight
  recoil recovery by counter-rotating the viewmodel back toward level mid-string, reading as the
  weapon fighting the player's own kick.

This mirrors how `SpeedLower.cpp` calls `RaiseSuppression::IsFastRaiseTriggered()` to force a fast
response on the same class of trigger.

## ClipSpeed (`src/ClipSpeed.h`, `src/ClipSpeed.cpp`)

Frame-by-frame weapon draw/sheathe/chamber/reload speed control via direct Havok clip
manipulation. Confirmed in-game (1.10.163 pre-NG): player active graph =
`manager->GetGraph(activeGraph)` (index 1); `activeNodes[i]` is `hkbNodeInfo*`, live node =
`m_nodeClone` @ +0x08; draw/sheathe clip = `animationName` contains "Equip"/"Unequip", `mode ==
0`; write lever = `clip->playbackSpeed` (+0xB0). `ReadClipDuration` reads the clip's content
duration via the runtime animation-control chain `clip+0xD0 -> +0x38 -> +0x18 ->
hkaAnimation+0x14`, every hop guarded, returning -1 on anything unexpected.

### Self-start detection — bug history

`OnBeginDraw()`/`OnBeginChamber()` are normally called from `AnimEventHook`'s animation-event
handlers, but `Tick()` also runs its own self-start probe every frame while all four trackers
(draw/sheathe/chamber/reload) are idle, directly detecting a live Equip or chamber clip instead of
waiting for an event. This exists because of two confirmed false-negative/false-positive bugs:

- **Draw self-start.** Some equip paths (confirmed in-game for the pipboy-exit "quick draw") never
  fire `BeginWeaponDraw` at all — only `weaponDraw` (the completion event) fires, sometimes while
  the Equip clip is barely 15% through playing. Since `OnBeginDraw()` was only ever called from the
  `BeginWeaponDraw` handler, `IsDrawActive()` stayed permanently false for that whole
  sequence even though a real Equip clip was actively playing — meaning every OTHER system gating
  on `IsDrawActive()` (e.g. CameraHooks' weapon neutral-pose capture) had no way to know the draw
  was still in motion. Fix: probe for a live Equip clip directly and pick it up immediately,
  regardless of which event (if any) preceded it.
- **Chamber self-start.** The natural candidate event, `initiateBoltStart` ("bolt-cycle event after
  fire"), was confirmed via in-game logging to ALSO fire on plain semi-auto weapons (10mm pistol)
  while ADS'd, with no genuine "Bolt"-named clip ever appearing afterward — so calling
  `OnBeginChamber()` off that event (as this used to do) reported `IsChamberActive()==true` for up
  to 0.5s on every semi-auto ADS shot, a false positive that leaked into every consumer of that
  signal (`InstabilityLayer`'s oscillation gate, `AnimEventHook`'s `s_isReloading` bookkeeping).
  Fix: detect the clip's actual presence directly, same as the draw case — this also naturally
  covers the genuine hip-fire bolt-action case, which previously depended on `reloadStateEnter`
  speculatively starting chamber tracking.

Both probes only run while fully idle (all four trackers off), so neither can re-trigger
mid-draw/mid-chamber, and this costs nothing while sheathe/chamber/reload are active.

### Why reload doesn't use the sigmoid ramp

Draw/sheathe/chamber all scale via a Sigmoid (Hill Equation) ramp with an emergent window (K):
`speed = minSpeed + (1 - minSpeed) * (p^3 / (K^3 + p^3))`, where K accumulates from weight/arm
weight/movement/fatigue/arm-condition/combat-pressure penalties minus Strength/crouch/power-armor
bonuses (`UpdateRampWindow`). Magazine reload is deliberately NOT on this system — it uses a flat
constant penalty instead (`kADSReloadSpeedPenalty`): native (1.0) speed in hip-fire, and
`1 - kADSReloadSpeedPenalty` while genuinely reloading under aim (`ReloadADSHold::IsActive()`),
further stacked with a zoom-scaled extra penalty (`kADSReloadZoomSpeedPenalty`, summed not
multiplied) that ramps linearly from no extra penalty at 1x zoom to the full extra penalty at
`SharedTuning::kMaxZoomMagnification` — a bigger scope makes fumbling a mag change more punishing,
while iron-sight/no-scope reloads are unaffected. No weight/arm/movement/fatigue/arm-condition/
strength/crouch/combat-pressure scaling applies to reload at all; `localTime` there only drives
termination/overlay display, not the ramp itself.

### `TickTrackedClip` — shared driver, per-instance quirks

Draw/sheathe/chamber/reload all drive the same find -> duration-probe -> ramp/apply -> terminate
shape through one generic `TickTrackedClip`, parameterized per call site:

- `a_incrementTimerAlways`/`a_findGraceSec`: chamber/reload self-start off `FindXClip` rather than
  a guaranteed animation event, so they tick their find-grace timer unconditionally and use a much
  looser 0.5s grace; draw/sheathe only accumulate the timer while still waiting on the first-ever
  find, against the tight `kFindGrace`.
- `a_applySpeed(p)`: returns the playbackSpeed multiplier at progress `p`; draw/sheathe/chamber
  call `UpdateRampWindow` first and use the sigmoid ramp, reload returns a flat ADS-conditional
  multiplier instead (see "Why reload doesn't use the sigmoid ramp" above).
- `a_onEnd(graph)`: called on give-up-before-found, lost-past-grace, and progress-reaches-1.0.
  Chamber/reload pass their own `End*Active` (also calls `RestoreAllOriginals` +
  `AnimEventHook::SetReloading(false)`); draw/sheathe pass a bare `RestoreAllOriginals` since they
  never touch that reloading flag.

## AnimEventHook (`src/AnimEventHook.cpp`)

Central animation-event dispatch: a vtable hook on `BSAnimationGraphEvent::ProcessEvent` at
player offset `0x038`, filtered to the player's own sink so nearby NPC/Raider animation events
are ignored. Drives draw/sheathe/ADS/reload/drink/camera-override state flags consumed
throughout the mod, plus one piece of reactive vanilla-lowering recovery.

### gunState transitional-sub-state discovery

`player->gunState` is not a stable "is aiming" boolean — confirmed via `[ADSFOLLOW]`
diagnostic logging, it's a transitional sub-state code that churns through values (observed:
0/4/6/8/etc.) across a single reload/transition sequence. It only reliably reads `{6,8}`
("aiming") at the exact instant `sightedStateExit` fires; by even one task-frame later it has
already moved on to an unrelated value (observed: 4). An earlier implementation polled it live
inside the deferred re-engage task and never worked reliably for exactly this reason. The fix:
capture `gunState` synchronously into `s_wasAimingAtLastExit` right when `sightedStateExit`
fires, and hand the deferred task that captured value instead of re-polling — the same
"capture now, decide later" pattern `ReloadADSHold::CaptureExitPose()` uses for the pose
reference, for the identical reason.

### Deferred-task re-arm bug history

Both the `ReloadEnd`/`reloadStateExit` handler and the `kEventADSExit` handler defer their real
teardown by one task-frame via `F4SE::GetTaskInterface()->AddTask(...)`, rather than tearing
down synchronously, because of two related bugs:

- **Crouch/stand mid-reload restart.** Crouching or standing mid-reload can force the animation
  graph to restart the reload entirely — confirmed in-game: a lone `reloadStateExit` (no
  accompanying `ReloadEnd`, unlike a genuine completion) is immediately followed, same tick, by
  `sneakStateEnter`/`weaponDraw`/`initiateEnd`/`initiateEndCharge`/`reloadStateEnter` — with no
  fresh `sightedStateExit` anywhere in that sequence. Since `ReloadADSHold::Begin()` is only ever
  scheduled from a fresh `sightedStateExit`, tearing the hold down synchronously here left it
  with no way to re-engage for the restarted cycle — it just stayed off for the rest of the
  reload (visible in-game as the hold "exiting" on crouch). Deferring the teardown one
  task-frame, and only tearing down if the reload didn't immediately restart (the reload-start
  handler sets `s_isReloading` back to `true` synchronously before the deferred task runs),
  fixed this.
- **RaiseSuppression stuck-true bug.** `ReloadADSHold::Begin()` silently refuses to engage if
  the player already released ADS once earlier in the same reload cycle (its internal
  `s_suppressedThisReload` guard, checked in `Update()`). An earlier version of the deferred
  re-arm branch set `RaiseSuppression`/`FatigueSystem`/`ProximityBrace`'s ADS flags to `true`
  unconditionally, with no matching check against that guard — so in the suppressed-reload
  scenario, nothing ever actually engaged (not the real animation graph, which isn't sighted;
  not `ReloadADSHold`, which refuses), but `RaiseSuppression::IsADSActive()` was left stuck
  `true` anyway. Since that flag is only ever set via `SetADS(true)`/`SetADS(false)` and never
  re-derived, nothing else corrected it — not even sprinting, which vanilla forbids while
  actually aiming but has no code path wired to clear this flag. Confirmed via `[ADSFOLLOW]`
  diagnostics: this is what left the ADS follower permanently unable to re-engage until a full
  app restart, since its own rising-edge detector requires the flag to have gone `false` at some
  point first. Fixed by gating the re-arm branch on `!ReloadADSHold::IsSuppressedThisReload()`.

### Synthetic-press CTD history

Toggle-aim input mods send a single press/release pair and then keep the player aiming through
their own internal state, with no further held input — so `InputBlockHooks::IsADSButtonHeld()`
reads `false` almost immediately after the toggle-on press even though the player is still
aiming. For a real hold-ADS player, vanilla's own animation graph naturally fires a fresh
`sightedStateEnter` as it settles back into real ADS after a reload — confirmed in-game this
does *not* happen for toggle-aim mods, since the physical button was never actually held and
vanilla's post-reload aim-resume check has nothing to see. The fix nudges the graph with
`InputBlockHooks::RequestSyntheticADSPress()`, but only when `!IsADSButtonHeld()` (a real
hold-ADS player doesn't need it and already gets a real held signal every frame). A prior
refactor of the synthetic-press construction that violated `RequestSyntheticADSPress`'s
required construction rules (return-by-value instead of build-in-place) caused a reproducible
CTD — see that function's own doc comment in `InputBlockHooks.h` for the rules that must be
followed.

### Reload-continuation logic

When `sightedStateExit` fires and a reload immediately follows in the same event batch
(confirmed via in-game testing: `reloadStateEnter` always follows `sightedStateExit` within the
same frame), the mod wants to simulate ADS continuing through the reload via `ReloadADSHold`
rather than letting the viewmodel visibly exit and re-enter ADS. The synchronous exit handler
tears down the plain ADS-state booleans and captures the exit pose immediately (not deferred,
so the pose reference is the true interruption pose, not wherever it's drifted to a frame
later), but deliberately does *not* call `ViewmodelDoFShader::OnADSExit()` — unlike the plain
booleans, `ViewmodelDoFShader::OnADSEnter()` has real visible side effects (a one-shot focus
blur pulse, persistent-ramp timer reset), so toggling Exit-then-Enter across the one-frame gap
would fire a spurious DoF blip and restart the persistent ramp on every reload performed while
ADS-held, even though ADS never actually visually exits. The deferred task one frame later
decides, using `s_isReloading` (widened to be set unconditionally in the reload-start handler —
see below) plus `adsHeld`/`wasAiming`, whether to re-arm the hold (reload-continuation case) or
apply the real `ViewmodelDoFShader::OnADSExit()` (genuine release case).

`s_isReloading` is set unconditionally in the reload-start handler (not gated on
`!s_expectingChamber`) after a bug was confirmed in-game: a stale `s_expectingChamber` left over
from an earlier `WeaponFire` with no intervening `ReloadEnd` was incorrectly suppressing
`s_isReloading` for a genuine later full reload — identical event sequences, differing only in
a stale `expectingChamber=true` carried over from a prior shot. `IsReloading()` has no other
consumers in this codebase, so widening when it goes true is safe.

### Stance-transition continuation (crouch/stand)

The exact same "spurious exit, not a real one" problem the reload-continuation logic above solves
also happens on a plain crouch/stand toggle while ADS'd, with no reload involved at all — the
comment at the top of the synchronous `sightedStateExit` handler (*"Vanilla also fires this on
crouch/stand transitions during an already-active hold — ignored as a duplicate"*) only documents
half the story: that "ignored as a duplicate" protection is scoped to `ReloadADSHold::IsActive()`
already being true (mid-hold). For plain ADS — no reload, no hold — the outer gate does NOT skip,
so the exit handler tears down the plain booleans and the deferred task's disambiguation runs. That
disambiguation was keyed purely on `isReloading`, so a plain crouch/stand toggle always fell through
to the genuine-exit branch, calling `ViewmodelDoFShader::OnADSExit()` — resetting the persistent
DoF ramp — even though the viewmodel never visually left ADS. The next spurious
`sightedStateEnter` then restarted the ramp from zero, producing a visible drop-then-reramp blip
on every crouch/stand while ADS'd.

Fixed by adding a second branch to the deferred task, parallel to the reload-continuation one,
using `CameraHooks::IsStanceTransitionActive()` (an existing, precedented, fixed-duration grace
window opened whenever `player->stance` flips — already relied on by `CQBAiming`/`InstabilityLayer`
to filter this exact class of stance-transition engine noise for unrelated reasons) combined with
the same `adsHeld`/`wasAiming` ground-truth signals the reload branch already reads:

```cpp
const bool stanceTransition = CameraHooks::IsStanceTransitionActive();
...
} else if (!isReloading && stanceTransition && (adsHeld || wasAiming)) {
    // re-arm the plain booleans, same as the reload-continuation branch — but no
    // ReloadADSHold::Begin(), since there's no reload to hold through.
```
`!isReloading` keeps this mutually exclusive with the reload-continuation branch above (a crouch
toggle mid-reload still takes the reload path, unaffected). No `ReloadADSHold` engagement is needed
here — unlike a reload, nothing about the viewmodel's pose or camera anchor actually changes, so
there's no pose/anchor discontinuity to hold through, only the plain ADS booleans and the DoF
systems' own state need protecting from the spurious churn.

This accepts the same small, already-present imprecision the reload branch has: `adsHeld`/
`wasAiming` can't perfectly distinguish "still aiming" from "just released this instant," so a
genuine ADS release landing exactly inside the ~0.25s stance-transition window could be transiently
misclassified as a continuation for a frame or two. Cosmetic at worst (the very next genuine exit
event, once the window closes, tears it down normally) — no worse than the tolerance the reload
branch already accepts for the identical ambiguity, so not worth a more elaborate disambiguation.

As a second, independent layer of protection, `ViewmodelDoFShader::OnADSEnter()` was also made
idempotent — a call while `s_adsActive` is already true is a no-op (doesn't restart the ramp or
re-fire the focus pulse). This isn't strictly required if the branch above always perfectly
suppresses the paired spurious Exit, but makes the Enter side robust to a duplicate/redundant
Enter regardless of exact engine event ordering (whether a fresh `sightedStateEnter` fires before
or after the deferred exit-task resolves), without needing to reason about that ordering at all.

### Other notable findings

- **Chamber tracking is not event-driven.** `IsReloadStartEvent` only recognizes
  `reloadStateEnter` (magazine reload). Chamber/bolt-cycle tracking used to also key off
  `initiateBoltStart`, but that event was confirmed via in-game logging to also fire on plain
  semi-auto weapons (e.g. the 10mm pistol) while ADS'd, with no genuine "Bolt" clip ever
  appearing. `ClipSpeed` now self-starts chamber tracking from its own `Tick()` by detecting the
  chamber clip's actual presence directly (the same self-start pattern `OnBeginDraw()` already
  uses for the Equip clip) — see `ClipSpeed.cpp`'s `Tick()` self-start comment.
- **Water-drinking gate.** Confirmed via `[ANIMEVENT]` log capture: drinking fires `drinkStart`,
  then ~4s later goes straight to `weaponDraw` with no `BeginWeaponDraw` in between (unlike
  every other draw path) — so this window can't be caught by the usual
  `kEventBeginDraw`/`kEventBeginSheathe`/`CameraOverrideStart`/`Stop` events (none of those fire
  either). `s_isDrinking` is gated into `IsIncapacitated()` and cleared at `kEventDraw` (the
  confirmed end of the window) and defensively at `kEventBeginSheathe`/`CameraOverrideStart` in
  case the drink is interrupted before reaching `weaponDraw`.
- **CQBAiming's Remember-mode contract.** `CQBAiming::OnADSEnter()` fires unconditionally on
  every `sightedStateEnter`, including reload-ADS-hold continuations — required by CQBAiming's
  Remember-mode contract ("reengage at sightedStateEnter"). This is the opposite of
  `ViewmodelDoFShader::OnADSEnter()`, which must be skipped during a hold continuation (see above).
- **Power-armor climb-in leak.** The power-armor climb-in sequence fires `CameraOverrideStart`
  but never a matching `CameraOverrideStop`, which would leave `s_cameraOverrideActive` (and
  thus `IsIncapacitated()`/the pipboy fader) stuck `true` for as long as the player stays
  suited up. `PowerFirstPersonInitialized`/`FirstPersonInitialized` reliably mark the point
  camera control actually returns to the player, so the handler force-clears the flag there
  regardless of its prior value.

## InstabilityLayer (`src/InstabilityLayer.h`, `src/InstabilityLayer.cpp`)

A reactive Lissajous wobble (faster than `FatigueOscillator`'s breathing sway — 1.18/0.87 Hz vs.
0.52/0.31 Hz, no breathing-plateau warp, no random drift) that only engages when the weapon is
genuinely being moved around by other systems. It never free-runs.

### The two-source external-motion signal

Two independent, additively-combined sources feed the reactive gate:

1. **World-camera swing** (`CameraHooks::GetWeaponNodeCamRelRenderPos`/`GetBarrelPoseDeviation` —
   weapon node vs. the viewmodel skeleton's "Camera" NiNode, confirmed to track the real,
   world-visible camera — see CameraHooks.cpp's CAMERA IDENTITY block). Captures genuine
   animation-driven weapon swing at full strength because the systems that exist to *smooth* the
   separate viewmodel-only camera (SprintTransition, the ADS follower, RelaxedLower,
   ReloadADSHold) never touch this signal at all. **Gated, not continuous** — only accumulates
   while one of five systems is actively mid-effect: `ClipSpeed::IsDrawActive()/IsSheatheActive()/
   IsChamberActive()/IsReloadActive()` (draw+sheathe, chamber, and reload independently weighted —
   three functionally distinct clips), `RelaxedLower::IsTransitioning()` (not `IsActive()` — that's
   the raw toggle state held for the whole duration, not just the spring transition),
   `ReloadADSHold::IsActive() && !IsInBeginTransition()` (further excludes the exit linger — see
   below), `SprintTransition::IsTracking()`, and `CameraHooks::IsADSTracking()`. Outside these
   windows the baseline freezes and reseeds instead of accumulating, so ordinary locomotion/camera
   turning (which also moves this real-camera signal) can never contribute — that's the entire
   point of gating instead of leaving it persistently live. Stance-transition and fire gating are
   layered on top as an extra guard (harmless if they never overlap the anim-gate window in
   practice, cheap to keep).

   Per-frame weight for this source's delta is the **largest** weight among whichever gate(s) are
   open that frame (not decomposed per-system, since this source is one undifferentiated
   weapon-vs-world-camera delta — unlike source 2, it doesn't know *which* system caused the
   motion, only *that* one is active). `ClipSpeed` alone gets three separate weights because it
   modulates three functionally distinct clips gated by three separate accessors, unlike the other
   four (genuinely single systems) that share one slider each.

   **ReloadADSHold's exclusion detail:** both of its masking-only windows are excluded from this
   gate — `IsInBeginTransition()` (the full-negation plateau masking the engine's own
   ADS→hipfire pose blend as the hold engages) and `IsLingering()` (dropped entirely from the
   gate — previously `IsActive() || IsLingering()` — since the exit linger is also full negation,
   masking the post-reload settle motion). Only the remaining active-hold ramp, where the reload's
   own tactile arm motion is deliberately let through, still gates this open.

2. **Direct-read systems' own contribution**, read directly from their APIs — never from either
   camera: CQBAiming, WeaponDrift, Flinch, Explosion, SpeedLower, CrouchLower, LeanPositioning,
   LookInertia, PitchLeveling, ProximityLower, JumpImpulse, StrafeRoll, WaterRaise. All are
   confirmed purely-viewmodel effects that structurally never reach source 1 at any threshold, so
   reading their own APIs sidesteps the two-camera question entirely. **Ungated** — runs
   continuously, which is safe precisely because it never touches either camera. Each system's
   translation/rotation is scaled by its own `Params::weightXxx` (default 1.0) before combining —
   confirmed in testing that naturally large motions (CQB Aiming's fixed pose) otherwise dominate
   the shared amplitude threshold over naturally subtle ones (Flinch's near-miss impulse,
   LookInertia's lag) even though both are genuinely contributing. Explosion
   (`kExplosion_Trans/Rot`) is a separate spring channel from Flinch (`kFlinch_Trans/Rot`) — they
   share only the same composited matrix inside `InertiaUpdate::ComputeOrbitedRotationNoJitter` —
   read via its own `GetFlinchExplosionContribution` and given its own weight.

**Permanently excluded from both sources:** AdrenalineJitter, FatigueOscillator, ProcRecoil,
WetShiver — none read directly, and ProcRecoil's own animation-driven muzzle-climb only reaches
source 1 during a gated window (and is further suppressed by the fire gate). The ADS follower's
steady-state offset is also excluded from source 2 (its transition is gate #5, but its held
offset isn't separately added) — analogous to how Sprint/RelaxedLower/ReloadADSHold's own held
offsets stay off source 2 too.

Both sources track baseline/delta the same way (seed-on-first-frame, matrix transpose-multiply for
rotation deltas — see "Why matrix transpose-multiply" below) and their deltas are summed before
computing external speed.

### Stance/lean and fire suppression layered on top

- **Crouch/stand stance transitions and continuous leaning:** `stanceProxy` is a skeleton node
  injected upstream of the "Camera" bone specifically so its motion reaches the engine's real
  camera computation, so it shows up in source 1. `CameraHooks::IsStanceTransitionActive()` gates
  the transition window; `GetSmoothedLeanRollRad()` is diffed and subtracted from the delta's roll
  component for continuous leaning.
- **Firing:** weapon-fire animation swing is genuine motion source 1 would otherwise capture
  correctly, but reacting to it was disruptive (every shot kicking the oscillator on top of the
  shot's own recoil/flinch feedback). Gated via `RaiseSuppression::IsFireSuppressActive()`
  (correct for both auto and semi-auto — `FireDeviationHook.cpp` calls `OnFire()` every shot
  regardless of mode; the 1.5s `kFireSuppressDuration` re-arms each shot so the gate stays closed
  for a whole automatic burst). **Prematurely released** the instant
  `ClipSpeed::IsChamberActive()` detects a live chamber clip — without this, manual
  chamber-cycling weapons (bolt/lever/single-action) had their chamber clip's genuine world-camera
  swing suppressed for nearly the clip's entire duration, since it typically starts well within
  the 1.5s post-fire window. This override is local to `fireGated` here and doesn't touch
  `kFireSuppressDuration` itself (shared by `IsSuppressed()`/`IsFastRaiseTriggered()` elsewhere).

### Why matrix transpose-multiply, not Euler-angle subtraction, for rotation deltas

Euler-angle subtraction (`curEuler - prevEuler`) is only a valid small-rotation approximation near
identity orientation. If a large, held rotation is baked into the common reference both frames
share (a big lean angle, or — confirmed during development — CQB Aiming's -35° pose bleeding into
an earlier, wrong signal choice), the decomposition becomes nonlinear and can suppress or distort
genuinely small ongoing motion, up to reading as near-zero. `MatMul(Transpose(prev), cur)` cancels
whatever large orientation is common to both frames and leaves only the genuine small delta — same
pattern CameraHooks' own ADS-follower baseline (`s_oldADSRelRotMatrix`) already uses. Lean's own
frame-to-frame roll change stays a plain scalar subtraction, since it's always genuinely small.

### Per-system weight multipliers and player-state scaling

Each direct-read system's translation/rotation is scaled by its own weight before combining, for
the reason above (naturally large vs. subtle motions). 1.0 = unchanged, >1 exaggerates, <1 damps,
0 disables it for this layer only — the system's own real effect elsewhere is untouched either
way, this only scales how much it drives InstabilityLayer's oscillation specifically.

Player-state scaling (`ScalingTuning`, `ComputeContributorMult`) mirrors `ClipSpeed::TuningParams`'
contributor set and uses the "provider multiplier" pattern from `SharedTuning.h`:
`result = base * (1 + frac * lerp)`, applied unclamped to both the oscillator magnitude
(`maxOscRollDeg`/`PitchDeg`/`YawDeg`) and the amp-smoothing tau as separate multipliers — a bonus
(STR/crouch/power armor) can push felt magnitude/tau below base, a penalty (weight/speed/
fatigue/limb condition/combat pressure) above it, with no ceiling.

### Why kWeightCrouchLower needs a runtime-only compensation multiplier

`crouchBonus` (in `ScalingTuning`) scales the *whole* oscillator's magnitude, not per-contributor,
so it can't be structurally excluded from CrouchLower's own held crouched-state contribution —
both are gated on the exact same `MovementScaling::IsCrouching()` span. Without compensation,
CrouchLower's contribution would be suppressed twice (once by its own weight, once by the global
crouch bonus). `Tick()` applies a runtime-only compensation multiplier
(`1 / max(1 - crouchBonus, 0.01)`) on top of the configured `kWeightCrouchLower`, derived live so
it tracks `crouchBonus` even if retuned via the overlay — `kWeightCrouchLower` itself must stay at
its plain configured value (2.5f) and never have a fixed compile-time bump baked in, or the
compensation double-counts.

## InertiaUpdate (`src/InertiaUpdate.h`, `src/InertiaUpdate.cpp`)

The central spring-physics hub: one independent spring per tunable event category (ADS, Recoil,
Stance, Flinch, Explosion — each with its own K/damping so MCM can expose them separately with no
cross-event interference), plus direct-assignment "follower" channels (Sprint, ReloadADSHold) that
own their own easing curves instead of spring integration.

### The orbit-vs-legacy-camera-local rotation architecture

Two fundamentally different ways a system's rotation can reach the camera:

- **Orbit path** (`GetOrbitedRotation`/`ComputeOrbitedRotationNoJitter`, composed via
  `MathUtils::OrbitAroundPivot`): the camera is rotated *around the real Weapon node* instead of
  around its own eye, so the weapon appears to rotate about itself with genuine pivot displacement
  rather than arcing across the screen. Every system whose rotation orbits: recoil, Flinch,
  Explosion, FatigueOscillator sway, WeaponDrift, SpeedLower, CrouchLower, StrafeRoll (partial —
  see below), ProximityLower, JumpImpulse, LeanPositioning, LookInertia's Conventional-mode
  rotation, PitchLeveling, AdrenalineJitter, InstabilityLayer's oscillation. Translation for all of
  these still flows through `GetProceduralTransform` unaffected — only rotation orbits.
- **Legacy camera-local path** (composed directly in `GetProceduralTransform`'s `a_rotate`): the
  old mechanism, rotating the camera around its own eye. Four systems are deliberately kept here
  instead of the orbit path:
  - **Sprint** — pre-conjugated into the camera world frame separately (`GetSprintRotation`) for
    heading-independence reasons unrelated to the orbit mechanism.
  - **Stance** — drives the stance-proxy skeleton node in CameraHooks.cpp, not the camera, so
    orbiting doesn't apply to it at all.
  - **RelaxedLower** — measures a live pose delta and applies a tightly coupled
    rotation+translation "hold, then release" illusion as one unit. Splitting its rotation onto the
    orbit path while translation stayed on the legacy path broke that coherence — confirmed
    in-game: translation smoothing stopped working once RelaxedLower's rotation moved to the orbit
    path.
  - **The ADS rotation smoother** — same kind of pose-delta follower. Used to live on the orbit
    path, where its correction applied with inverted handedness: instead of holding the weapon
    behind the animation, it pushed it ahead — an overshoot imperceptible on the small ready→ADS
    sweep but visibly swinging the viewmodel past its settled pose on the large GunDown→ADS sweep.

  The ADS offset is accumulated with a `-=` convention in `AccumulateAnimationDelta` (offset =
  -cumulative), while RelaxedLower's known-correct legacy convention is `+cumulative` — so
  `GetProceduralTransform` feeds the *negated* ADS offset into the same matrix builder to match.

- **StrafeRoll — the partial exception:** it splits its roll angle between both paths by an
  ADS-driven blend factor rather than living fully on one side. Rolling around the weapon-node
  pivot displaces the camera laterally (invisible at hip-fire, but drifts iron sights off-center
  in ADS), so the blend eases toward 100% legacy (pure camera-local roll, no drift) while ADS is
  active, and back to the orbit-path look at hip-fire.

- **CQB Aiming is the other exception**, but on neither path here: its rotation lives entirely in
  CameraHooks.cpp's `HookedMove1stPersonToOrigin`, folded into the reference matrix fed to
  `MathUtils::OrbitAroundPivot` (`origRotWithCqp`). Two earlier placements were tried and
  reverted: (1) composed in `GetProceduralTransform` alongside the others — left LookInertia's lag
  (and every other orbited system) computed entirely in the pre-CQB-tilt frame, so it visibly
  didn't track CQB's tilt; (2) conjugating `cqbRot` around the orbited rotation in CameraHooks.cpp
  while *also* leaving it composed in `GetProceduralTransform` — broke ordinary look-tracking and
  double-counted `cqbRot`. Do not re-add it to `GetProceduralTransform` without removing it from
  CameraHooks.cpp, or it double-counts. Similarly, CQB's *translation* is deliberately NOT rotated
  by `cqbRot` in `GetProceduralTransform` — three attempts at that (VecMatMul then MatVecMul, with
  and without an axis-convention permutation) were all confirmed in-game to still be wrong, the
  last producing a visible orbit/arc as roll was adjusted. Root cause: `a_translate` is projected
  into world space by CameraHooks via `s_origCamR` (the camera's real, un-rolled orientation);
  pre-rotating the local vector by `cqbRot` and feeding it through that same unchanged projection
  just compounds an extra rotation instead of fixing it. The real fix is changing what CameraHooks
  projects *through* (augmenting `s_origCamR` itself with `cqbRot`, the same pattern already used
  for Sprint's rotation) — see CameraHooks.cpp's `HookedMove1stPersonToOrigin`.

### Why GetTotalDeviationMatrix composes in this specific order

Matches CameraHooks' own compose order (legacy rotate first, then the orbited rotation
left-composed on top — see `MathUtils::OrbitAroundPivot`'s derivation: it applies
`MatTranspose(rotDelta)` as the effective local-frame rotation, which works out to writing back
`MatMul(rotDelta, camRotAfterLegacy)` onto the engine's `world.rotate`) so the bullet aims where
the visually-composited barrel actually ends up pointing. Uses the jitter-*excluded* rotation
directly (`ComputeOrbitedRotationNoJitter`) rather than calling `GetOrbitedRotation` and
algebraically cancelling jitter back out, because that cancellation only works if jitter is the
rightmost factor of the whole product — not guaranteed.

The barrel-pose fold-in measures the live weapon-node orientation relative to a captured neutral
"ready" pose (`CameraHooks::GetBarrelPoseDeviation`) — a direct pose measurement (no follower
decay) that captures animation-driven barrel pointing `GetProceduralTransform`'s rotate doesn't
know about (sprint pose, relaxed-lower pose, etc). It's transposed because the measured delta is
neutral→current, and the bullet deviation needs the opposite handedness to aim where the barrel
points (validated in-game — the un-transposed form deviated the wrong way). For sprint
specifically, the mod smooths the base game's snappy transition by holding the weapon via the
render camera (`GetSprintRotation`); the bullet must follow that *smoothed* weapon rather than the
raw animation pose, so the sprint hold is left-composed onto the barrel pose (`S · rawPose^T ≈
identity` while holding, easing out to the raw pose as the hold releases). Identity when not
sprinting, so relaxed-lower (already smooth via GunDown) is unaffected.

The final composed matrix is returned directly as a camera-relative (node-frame X=Fwd/Y=Up/Z=Right)
rotation — never decomposed into two scalar angles added onto world xAngle/zAngle, since that
additive shortcut is only a first-order approximation valid near level aim. It diverges (yaw-only,
worsening smoothly, independent of heading) as camera pitch approaches vertical, since
camera-relative yaw and world yaw stop corresponding 1:1 near the poles. Callers must compose via
`MathUtils::ComposeWorldAimAngles` instead.

### SeedADSFollower's handoff purpose

Used by ReloadADSHold to hand off its own exit-residual hold to the ADS-follower spring once the
post-reload settle-motion linger elapses, instead of both independently correcting the same camera
output at once — confirmed source of a janky ADS-exit transition when the player released ADS soon
after a reload finished. The follower's own K/damping then owns settling the seeded offset back to
zero, from a baseline captured fresh off the raw pose.

## CameraHooks (`src/CameraHooks.h`, `src/CameraHooks.cpp`)

The central hook file: owns the viewmodel camera, the world-camera stance proxy, the muzzle/
projectile-origin tracking, and the ADS-follower gate chain that feeds `InertiaUpdate`'s ADS
spring. Densest file in the project — read this section before touching anything here.

### Camera identity

Two entirely separate mechanisms, reaching two different things — every other section below
assumes this distinction:

- **`s_ptr_1stPersonCamera`** (`REL::ID 380177`, hooked via `Set1stPersonCameraLocation`
  598404 / `Move1stPersonToOrigin` 76526 / the muzzle-flash position hook) is **VIEWMODEL-ONLY**.
  Moving it changes how the weapon/hands render and nothing else — it does not affect what the
  player sees of NPCs, buildings, or world geometry. Confirmed against GunMover (a separate,
  unrelated mod whose entire stated purpose is "move the arms and gun on screen only," hooking
  this exact triad/REL::ID while never touching the skeleton). Every system that manipulates it
  (SpeedLower, CrouchLower, RelaxedLower, Sprint, the ADS spring, ReloadADSHold, StrafeRoll,
  ProximityLower, JumpImpulse, LeanPositioning, LookInertia, AdrenalineJitter, WaterRaise, the
  sway/jitter oscillators) is therefore, by construction, confined to the viewmodel.
- **`stanceProxy`** is a skeleton node injected upstream of the "Camera" bone inside
  `firstPerson3D`, mirroring the node-insertion technique in UneducatedShooter (a third,
  separate mod's `CameraInserted1st`/`ChestInserted1st` nodes, used there for lean). Moving a
  node upstream of "Camera" changes what the engine itself derives the real, world-visible
  camera position from (`Set1stPersonCameraLocation`'s `a_loc` is computed by the engine FROM
  that bone) — so `stanceProxy`'s smoothed crouch/lean motion genuinely reaches the real camera,
  and the viewmodel rides along naturally because vanilla renders `firstPerson3D` relative to
  wherever the real camera ends up.

**Raw `NiCamera` axis convention** (confirmed by direct in-game testing, via ViewmodelDoFShader's
now-removed geometric reticle-exclusion prototype — see its own git history for the full
elimination process): a raw `NiCamera` object's `world.rotate` does NOT use the same local-axis
convention as a plain skeletal bone. `CameraHooks.cpp`'s `GetRenderRotationFromNode` remap (bone
convention: local X=right, Y=up, Z=backward) is specifically for the "Camera" BONE — applying it to
`s_ptr_1stPersonCamera`'s own `world.rotate` instead produces a basis not aligned with the camera's
true view direction (confirmed as the cause of a badly wrong world-to-screen projection, at first
misdiagnosed as "this camera can't be used for firstPerson3D content at all"). The correct raw
`NiCamera` convention, extracted directly with no remap (matching `ApplyScreenLock`'s own
established, working use of `world.rotate`): **local X = forward, Z = right, Y = up** — right/up
confirmed via yaw showing up as horizontal disc motion and pitch as vertical once assigned this way
(swapped, i.e. Y=right/Z=up, produced yaw-as-vertical and pitch-as-horizontal instead). Also:
`world.rotate`'s rows are not guaranteed unit length for a camera object the way they are for a
bone — normalize before using them in any dot-product-based projection, or rotation will apply the
correct direction at the wrong magnitude. A `GetViewmodelCameraTransform` helper built on this
(self-consistent with `GetCurrentVerticalFovRad`'s FOV, which reads this same camera) existed and
was deleted along with the feature that needed it — re-derive it from this section rather than
re-discovering the axis convention from scratch.

**Worked example** (confirmed by direct in-game testing): `InstabilityLayer.cpp` reads
`GetWeaponNodeCamRelRenderPos`/`GetBarrelPoseDeviation` (the "Camera" bone / world-camera side)
as its PRIMARY signal, specifically so it reacts to real animation-driven weapon swing (firing
kick, sprint/ADS/reload pose transitions) while staying blind to purely-cosmetic viewmodel-only
oscillators. An earlier version instead read the weapon node relative to
`s_ptr_1stPersonCamera` directly (a since-deleted `GetWeaponRelToViewmodelCamera` helper — do
not re-add it without re-reading this section) and that measurably lost sprint/ADS sensitivity
(SprintTransition/the ADS follower/RelaxedLower actively smooth that camera to hide the very
swing being measured) and gained spurious motion while idle (the always-on cosmetic oscillators
all live on that camera and nowhere else).

Thirteen other systems (CQB Aiming, WeaponDrift, Flinch, Flinch Explosion, SpeedLower,
CrouchLower, LeanPositioning, LookInertia, PitchLeveling, ProximityLower, JumpImpulse,
StrafeRoll, WaterRaise) still need to register but never reach the world-camera signal.
`InstabilityLayer.cpp` resolves this without touching `s_ptr_1stPersonCamera` at all: it reads
each system's own `GetNodeContribution`-style API directly (or a small `InertiaUpdate` accessor
for systems with no such API) and sums the combined delta on top of the separately-gated
world-camera delta — sidestepping the two-camera question instead of re-litigating which camera
to read. See `InstabilityLayer.cpp`'s `Tick()` before adding a similar feature that needs to
pick one of these two cameras.

### Overlay screen-lock correction (persistent)

The vignette quad sits ~30 units in front of the viewmodel camera, so when the mod
rotates/translates it to fake viewmodel motion, that forward point pivots like a barrel tip —
the ring "follows the weapon" (a POSITION swing, not orientation, so `world.rotate` can't fix
it). The fire-node compensation solves the same pivot problem for the muzzle, but the muzzle's
local frame is camera-aligned (its bone) while the overlay's isn't (`ScaleHelper`), so that
local-frame form would invert the overlay's translation. Instead the correction pivots against
the viewmodel camera's ACTUAL transform (no frame assumption): keep each geom at a constant
position in the camera frame —
```
offset = camR_orig^T * (geom.world.translate - camT_orig)
each frame: geom.world.translate = camT_new + camR_new * offset
```
This tracks both camera translation and rotation, killing the swing; it reduces to the
confirmed-good prior approach when the camera only translates, and is facing-independent
because it uses the camera's real rotation. Orientation is left alone (the radial vignette is
roll-symmetric). To support Gas Masks of the Wasteland (GMOTW) and other third-party mods, the
correction recursively traverses the 1st-person skeleton and applies to any geometry named or
ancestored "overlay" or "vignette".

The distance-compensated zoom term (`scaleZoom = activeZoom * localOffset.x/s_lockBaseForwardDist`)
keeps screen-space coverage identical as the node moves forward/back during ADS (the scope
pushes it from ~32 to ~63 units) — required even under CQB, which forces the FOV back to
hipfire but does not undo the ADS weapon-raise pose, so the vignette node stays physically
shifted forward the whole CQB hold. The term is gated to ADS/CQB only; applying it to unrelated
motion (a flinch, a hit reaction) would drag `localOffset.x`/`scaleZoom` toward zero and
collapse the vignette.

### Natural-FOV base tracking

FO4's first-person `PlayerCamera` state stays `kFirstPerson` for the entire ADS hold (no
distinct iron-sights mode like Skyrim's), so camera state alone can't distinguish "resting"
from "steady, fully zoomed." An earlier heuristic (`newFOV >= base*0.85`, a self-referential
ratio against the current base) also failed: it's a one-way ratchet, so raising the viewmodel
FOV via the console `fov` command correctly ratchets the base up, but lowering it back
afterward can never satisfy the ratio against the now-inflated base, leaving the base (and
every derived zoom magnification) stuck permanently high.

The fix keys off `RaiseSuppression::IsADSActive()` (driven by `sightedStateEnter`/
`sightedStateExit`) instead — true only for an actual ADS hold, independent of weapon-drawn
state and the FOV value itself. Any stable, non-ADS reading is by definition the true resting
FOV, so it resyncs the base unconditionally in either direction.

CQB forces the live FOV back to hipfire without ever exiting ADS state, so `IsADSActive()`
alone never lets the base resync during a CQB hold — a stale/wrong base captured before CQB
engaged has no way to correct itself for the rest of the hold (this is what left the vignette's
screen-lock zoom keyed to the scoped framing after toggling CQB on). A settled
CQB-forced-hipfire read is trusted the same way, gated on `FovSmoothing::IsHipfireFovValid()`
so an early/pre-capture CQB toggle can't resync against an unset value.

The sustained-stability requirement is gated on `notAiming` for the accumulation itself, not
just the final check — FOV reads equally "stable" while steadily held at full ADS zoom as it
does genuinely at rest, so an ungated streak free-runs during any steady ADS hold and instantly
satisfies the threshold the moment aiming ends, rebaselining against the still-zoomed value.
The resync is a ONE-SHOT capture (latched until the next active-aiming period re-arms it), not
a continuous re-lock — a continuous re-lock would force the base to match the live FOV every
frame for as long as the streak holds, making `zoomFactor` trivially 1.0 for the rest of the
settle even though the FOV spring's long exponential tail is still genuinely converging.

### Stance component isolation

The stance follower negates the Camera bone's stance motion so the spring can re-apply it
smoothly. It must cancel ONLY stance motion — reload, jump, draw, sheathe, idle sway all have
to pass through untouched. Driving the bone to an absolute rest pose would cancel everything
indiscriminately, so the three stance sources are separated instead:

- **LEAN** — lives entirely in Uneducated Shooter's `CameraInserted1st` node plus
  `s_bodyLeanOffset` on the third-person side. Exactly separable, never gated: recompose the
  chain with that one node forced to rest and the result is "the bone, with the lean removed
  but every animation still present." A reload appears identically in both poses and cancels.
- **CROUCH** — shares the Camera bone's own local translate with every other animation, so it's
  not separable by source. Separated in TIME instead, the way the ADS follower gates on
  `sightedStateEnter`/`Exit`: a window opens when `player->stance` flips and lasts exactly
  `TransitionTuning::Stance::kCrouchTransitionSec` (vanilla's flat 0.25s transition). Inside the
  window the crouch offset accumulates; outside it, it's frozen — which is what lets a reload
  while crouched move the camera freely. At window close the offset snaps to an exact multiple
  of the learned crouch vector, so nothing an animation happened to be doing during the window
  gets baked in permanently. The window advances in animation-time (`dt * animationMult`), not
  wall-clock time — a raw `dt` accumulator closed the window early under a slowed graph (e.g.
  RelaxedLower's GunDown pose), which visibly snapped the camera the remaining distance, and if
  it happened on the very first crouch permanently latched a truncated `s_crouchVec` magnitude
  via the "learn on first completed descent" branch, corrupting every later crouch. A settle
  heuristic (infer "transition done" from the bone going still) was tried first and rejected: it
  has to infer a duration the game already fixes, and can't tell "the bone stopped because the
  crouch finished" from "the bone stopped because nothing is animating" — fragile exactly when
  something else IS animating the camera mid-transition.
- **BODY DISPLACEMENT** — UES's lean doesn't merely rotate the view, it physically moves the
  player: `data.location` slides by exactly `-s_bodyLeanOffset` (confirmed at 10° and 60° in
  both lean styles) and the world camera rides along. That displacement appears nowhere in
  `firstPerson3D`, so it's read straight off UES's third-person `CameraInserted` node — the only
  visibility into it.

**Rest-pose capture** is the basis of the whole negation — get it wrong and the camera is
driven toward the wrong pose indefinitely. Two guards close different failure modes: (1)
TRANSITION COMPLETE — `player->stance` flips to standing on the frame the crouch key is
*released*, while the bone is still ~40 units down and rising; a gate that only checked the
stance flag re-captured that mid-transition pose as "rest," snapping the camera down in one
frame. `s_crouchWindowOpen` (already the authoritative "still mid-transition" signal, tracked in
animation-time) is reused here instead of a separate heuristic, so this gate closes exactly when
the game's own fixed transition finishes, at any playback speed. (2) NEUTRAL STANCE — standing,
un-crouched, un-leaned, body offset at zero; loading in while leaning can't capture in either
lean style. An UPWARD SELF-HEAL covers a save loaded mid-crouch: any settled, standing,
un-leaned reading higher than the stored rest replaces it outright (no minimum-rise threshold —
standing is always higher than crouching, so never a false positive; one-directional, so it can
never absorb a lower pose like sitting/furniture the way an unconditional re-capture would).

The **published `s_camStanceDispWorld`** (smoothed stance displacement in world space, used by
ReloadADSHold's anchor-swap compensation) is measured directly — composing `raw.pos` onto
`stanceProxy`'s parent's world transform and diffing against `cameraNode->world.translate` —
rather than additively reconstructed from `negTransFull`/`smoothTrans`. An earlier version did
the additive reconstruction (hand-pairing two differently-lagged signals) and left a ~1-2 unit
residual even for crouch, tolerable there only because `s_crouchNeg` freezes after
`kCrouchTransitionSec`; lean has no such window and held the residual open for the whole hold,
baking a permanent viewmodel offset into ReloadADSHold's frozen camComp whenever a lean
transition overlapped the reload's opening blend window. The stance block runs BEFORE
ReloadADSHold::Update (moved above the `if (weaponNode)` block) so Update reads THIS frame's
value — the previous ordering left a one-frame stance lag that read as viewmodel jitter when
crouching mid-ADS-reload.

**Bodycam stance-proxy rotation** requires two basis conjugations, not one: (1)
`GetStanceLagContribution`'s pitch/yaw are calibrated in RENDER/camera convention, while
`stanceProxy` lives in skeleton NODE space — a different axis convention (the same one
`GetRenderRotationFromNode` converts elsewhere), requiring the similarity transform
`D_node = P^T * D * P` for a fixed permutation `P`, not a direct copy. (2) Even in node space,
`stanceProxy`'s own local axes aren't `cameraNode`'s local axes — `raw.rot` (cameraNode's
orientation expressed in stanceProxy's local frame) is the basis-change matrix for that second
offset. Skipping either conjugation reads on screen as axis-swapped lag (pitch producing yaw-
or roll-looking motion).

### Engine node composition

Verified against live world data:
```
childWorld.translate = parentWorld.translate + VecMatMul(childLocal.translate, parentWorld.rotate)
childWorld.rotate    = MatMul(childLocal.rotate, parentWorld.rotate)
```
`MathUtils::MatVecMul(R, v)` is the TRANSPOSE of the first line — the INVERSE map, world
direction -> parent frame. Correct for "what local vector produces this world displacement"
(used in the stance negation's world-up projection); wrong for composing a transform — using it
to compose is what made an earlier pivot correction *reinforce* the lever-arm swing instead of
cancelling it.

The VERTICAL part of the stance negation's eased offset must act along WORLD up, not the proxy
frame's own Z — the first-person skeleton root pitches with the camera, so a push along local Z
tilts with it and the crouch slides diagonally (forward when looking down, backward on the way
up, scaling with `sin(pitch)`). The horizontal part needs no such treatment (pitch rotates about
the lateral axis, so local X is the player's right either way).

### Camera-pivot vs. orbit rotation composition (`HookedMove1stPersonToOrigin`)

Rotation sources split into two families:
- **Legacy, camera-pivot**: Sprint, ADS, Stance, RelaxedLower — composed camera-local (about the
  camera's own eye), applied LAST on top of the orbit result. Keeps them out of the
  pivot-coupled math entirely, preserving their correct in-place handedness.
- **Orbited**: everything else (recoil, Flinch, Explosion, FatigueOscillator sway, WeaponDrift,
  SpeedLower, CrouchLower, StrafeRoll, ProximityLower, JumpImpulse, LeanPositioning, LookInertia,
  AdrenalineJitter — see `InertiaUpdate::GetOrbitedRotation`) — composed via
  `MathUtils::OrbitAroundPivot` around the real, live "Weapon" node, so the weapon appears to
  spin about ITSELF rather than arc across the screen (which the legacy camera-pivot path would
  do if used for these). When no weapon node is resolved (sheathed), pivot == camPos and
  `OrbitAroundPivot` degenerates to a plain in-place rotation.

The orbit is computed against `origRot` (the untouched, pre-legacy rotation), NOT a camera that
already has legacy rotation baked in. Every orbited system's pivot-relative lever arm derives
from this input, so baking in ADS's fast-changing legacy rotation first (it swings hardest right
at `sightedStateEnter`/`sightedStateExit`) distorted the orbited systems' geometry and desynced
their blending from the ADS transition — confirmed in-game as a visible snap at those two
events.

**CQB's rotation** is folded into the reference frame fed to `OrbitAroundPivot`
(`origRotWithCqb = MatMul(cqbRot, origRot)`), not conjugated around the orbit result. An earlier
attempt conjugated `orbitedRot` by `cqbRot` (`A*B*A^-1`) while leaving `cqbRot` untouched in
`finalProc` — confirmed in-game still wrong: with `cqbRot` present in both `finalProc` and the
conjugation, the two don't cancel (separated by near-identity strafe/relaxed/ADS terms), so
`cqbRot` ends up applied roughly TWICE, a real bug, not just an ineffective attempt. The current
form follows the same pattern already confirmed correct for the translate fix (below): augment
the projection/reference matrix with `cqbRot` rather than pre/post-multiplying the delta or
output — `rotDelta` (orbitedRot) itself stays untouched and small, so it can't reproduce the
unbounded position-drift bug documented for feeding a LARGE `rotDelta` directly (see
ReloadADSHold's orbit-pivot dead end below) — only the *reference frame* it's expressed against
changes. This DOES touch `origRot`, which the fast-changing-ADS warning above cautions against
for a narrower reason; CQB's rotation is spring-driven and changes smoothly rather than snapping
at an animation event, so that specific failure mode is less likely — but this is a genuine,
not-fully-proven risk. Watch for any snap/distortion at ADS transitions.

Do not move CQB's rotation to be conjugated around `newCamRot` (alongside ADS/Sprint/RelaxedLower
in the legacy-applied-last step) without new information — tried once, to make LookInertia's lag
track CQB's tilted axes, confirmed in-game WORSE: broke ordinary look-tracking, the viewmodel
sliding off-axis from camera movement generally, not just under CQB. The LookInertia-lag-vs-CQB-
tilt mismatch this was meant to fix remains unresolved.

**The translate fix** (`camRotForTrans = MatMul(cqbRot, s_origCamR)`) follows the same
principle: CQB's rotation is folded into the projection matrix, not the local vector — three
earlier attempts at pre-rotating the local vector were all confirmed wrong in-game, the last
producing a visible orbit as roll changed. The camera renders rolled by `cqbRot` (part of
`finalProc`, applied to `world.rotate` further below), but the translate was being projected via
`s_origCamR` alone (the camera's real, un-rolled orientation), so on screen a "straight"
world-space move appeared skewed by the roll amount. `s_origCamR` itself must stay un-rolled —
it's read again for the legacy/orbit composition and needs to remain the true orientation there.

### s_procTranslate timing (`HookedSet1stPersonCameraLocation` vs. `HookedMove1stPersonToOrigin`)

`s_procTranslate` (the combined viewmodel-only translate from every `GetProceduralTransform`
contributor) is deliberately NOT applied in `HookedSet1stPersonCameraLocation` — that function
runs before `HookedMove1stPersonToOrigin` refreshes `s_origCamR` for the frame, so reprojecting
a translation through it there would use a one-hook-call-stale rotation. Confirmed in-game as
the source of a look/lean ADS-reload-hold jitter (up to ~0.86 units/frame error, scaling with
`s_procTranslate`'s magnitude and the camera's angular velocity). It's instead folded into
`HookedMove1stPersonToOrigin`'s `combinedTrans`, which reprojects through a same-call, fresh
`s_origCamR`.

### ReloadADSHold camComp lever-arm compensation

camComp (see `ReloadADSHold.cpp`) bakes a constant translation into the weapon's held offset to
cancel the lateral/vertical component of the engine's ADS<->hipfire anchor-swap teleport —
negligible for irons, up to tens of units for reflex sights. The depth/forward component is
deliberately NOT included (see `ReloadADSHold.cpp`'s `RemoveDepthComponent`/"full depth
cancellation") — that axis is left uncancelled so the camera dollies forward at the true
anchor-swap depth, getting the arms out of the sight picture on scopes, instead of being held
back and needing a synthetic push. Rotating the camera about its own eye sweeps anything offset
from that eye through an arc proportional to the offset — invisible for irons, but visible sway
for reflex sights since `negRot` never fully suppresses rotation. Compensated by pivoting an
extra position correction around a point offset from the camera by camComp's (depth-excluded)
world-space vector — NOT the real Weapon node (that's the general orbit path, which
RelaxedLower/SprintTransition already proved breaks the pose-delta hold-then-release coupling
ReloadADSHold shares with them if their rotation is split onto it). Only an extra
camera-position correction is folded in; the rotation composition (`finalProc`) is untouched.
The depth dolly needs no equivalent pivot correction — it flows through the ordinary
`s_procTranslate` legacy-translate path, reprojected fresh through `s_origCamR` every frame.

### Muzzle / projectile-origin tracking

The projectile origin / muzzle marker is computed look-independently in the camera frame,
mirroring the proven `relPosScreen` path and the deviation convention (pitch moves the barrel
vertically, yaw horizontally, roll barely at all — matching `GetTotalDeviation`): (1) raw barrel
offset from camera in the screen frame via `GetRenderRotationFromNode`; (2) add procedural
translation smoothing; (3) rotate by `finalProc` (orbited rotation * sprint hold * procedural
rotation) in the node frame; (4) convert back to world. The mod's rotation smoothing is a
viewmodel-camera illusion (the weapon's world transform follows the RAW animation), so applying
`finalProc` here is what makes the origin follow the smoothed, rendered barrel.

This is measured relative to `cameraNode` (the raw first-person skeleton bone), NOT
`*s_ptr_1stPersonCamera` (the viewmodel-only camera the mod perturbs — see Camera Identity
above). `FireDeviationHook` adds this offset to `s_shotCameraPos`, which comes from the engine's
own projectile origin (`a_data->origin`), tracking the true player eye/animation position, not
this mod's viewmodel-camera illusion. Using the viewmodel camera here previously broke tracking
(it isn't in the same coordinate reference as `s_shotCameraPos` and doesn't respond correctly to
RelaxedLower/SprintTransition smoothing) — do not "simplify" this without re-validating in-game.

The orbited-rotation source composes via `OrbitAroundPivot` around the live Weapon node —
position AND rotation move together so the weapon appears to spin about itself. A world-fixed
point (the muzzle) as seen from an orbiting camera does NOT simply rotate by the same delta; it
needs the matching pivot-offset correction (`MatVecMul(rotDelta, relNode)` is the naive rotation
term; `+ MatVecMul(rotDelta, pivotRelNode) - pivotRelNode` is the missing position-coupling
correction, derived from `OrbitAroundPivot`'s `camPos`/`camRot` write-back). Naively rotating
instead reproduces the rotation term but drops the position term — confirmed in-game via debug
hotkeys: pure roll caused the muzzle marker to spiral away from the visible barrel instead of
tracking it.

Translation channels (`fireAdsTrans`, `fireRelaxedTrans`, `s_procTranslate`) are fetched early
but added AFTER the rotation step, matching how the viewmodel camera applies them: as a pure
position shift using the CURRENT (pre-rotation-update) orientation, then rotated separately
without re-rotating that shift. Adding them before the rotation step would couple e.g. a
system's own roll into its own vertical translation — confirmed in-game: CrouchLower's -0.2 rad
roll leaked its -3 unit vertical translation into a spurious ~-0.6 unit horizontal drift.

### ADS-follower gate chain

`IsADSTracking()` requires: weapon drawn (not sheathed/sheathing/drawing), not melee, and within
`TransitionTuning::ADS::kEnterTrackWindowSec`/`kExitTrackWindowSec` (0.25s) of starting or
stopping aim — NOT the whole ADS hold, otherwise firing/chambering motion mid-aim gets measured
as ADS delta and accumulates into the follower spring indefinitely. Both enter/exit timers are
EDGE-triggered (armed once, on the frame ADS actually starts/stops), not re-primed every active
frame — the exit timer used to be re-primed on every frame ADS was active, harmless under an
older gate but silently defeating the enter-window gate once added (`exitTimer` was always > 0
throughout the active hold, so `|| exitTimer>0` alone kept tracking on forever regardless of the
enter timer).

At the call site, Sprint owns the frame when actively tracking (ADS dormant); ReloadADSHold
excludes the follower for `IsActive()` AND `IsLingering()` (the initial full-negation portion of
the exit) but NOT the rest of `IsExiting()` (the decay-to-zero portion). Excluding it for the
whole exit was tried and regressed twice: excluding nothing let the follower's own corrective
motion show through during the linger, when the linger's whole purpose is to mask ALL motion;
excluding the entire exit instead delayed the follower coming back far longer than needed, and
separately starved `CameraHooks::IsADSTracking()`'s own `s_adsExitTrackTimer` for a
player-initiated release mid-reload.

**Baseline (re)capture** reuses the LAST frame's pose when available, not the current frame's —
the ADS camera anchor can swap (hip cam <-> ADS/scope cam bone) on the very frame tracking
starts, so baselining one frame early puts that swap itself into the delta computed the same
frame (deliberately not an early-return/else branch, so the first tracked frame still gets a
real delta instead of silently eating the swap jump). This exact form (rather than the
RelaxedLower/SprintTransition current-frame-baseline pattern) was restored after confirming via
a pre-regression snapshot that this gating logic was never the source of a reported snap — the
regression was isolated to WeaponDrift's ADS-entry rotation transfer instead (see
`WeaponDrift.cpp`).

The **quiet "spike" failure mode**: a frame can pass all 9 gates and still silently drop
tracking (teleport/rotation-spike rejection resets the baseline). `DebugData::RejectReason`
exists specifically to diagnose this — `kTeleport`/`kRotSpike`/`kGateClosed`/
`kBaselineRecapture`. Separately, a frame can pass every gate, have `engaged=true` firing every
frame, and STILL produce zero visible camera correction if `InertiaUpdate`'s output kill-switch
(`s_pipboyFader` — see `InertiaUpdate::GetPipboyFader`) zeroes it before it reaches the camera.
That fader is driven by Pipboy AND a third-party "Explosion Reactions" mod integration AND
`AnimEventHook::IsIncapacitated()` — none of which show up in the gate chain, since it's
evaluated entirely downstream in `InertiaUpdate`. `DebugData`'s application-side fields
(`springOffsetTrans/Rot`, `kScale`, `pipboyFader`, `outputSuppressed`) exist to surface this.

The diagnostics block (behind `GUNSAREHEAVY_OVERLAY`) deliberately duplicates `IsADSTracking()`'s
internal sub-checks rather than refactoring it to expose them, so the instrumentation can never
affect the real gating path. The unconditional heartbeat log exists because edge-triggered
logging alone can't distinguish "the block stopped running" from "the block is running but a
gate has been stuck closed the whole time" — both look like silence.

### Weapon-ready timing gotcha

`weaponReady` (the "weaponDraw" event) does not mean the visual draw animation has actually
finished — confirmed by telemetry, the arm keeps moving well after it fires in power armor.
`ClipSpeed` already tracks the real Havok equip clip's own local time/duration independent of
animation events, so the barrel-pose-deviation neutral-capture defers to it: while it reports
the draw clip is still active, hold off capturing.

### Known gaps / not-yet-implemented

`OpenADSDiagWindow(float seconds)` is declared but its body is empty — a no-op placeholder.

## ReloadADSHold (`src/ReloadADSHold.h`, `src/ReloadADSHold.cpp`)

Holds the weapon's ADS sight picture steady when a reload forces the player out of ADS mid-aim
(e.g. a reload that can't play in the ADS pose), then hands off gracefully once the reload ends
or the player releases ADS deliberately.

### Active-hold negation curve

Translation is always negated in FULL (100%) for the entire active hold — any positional drift
directly throws off sight/scope alignment, so there's no acceptable tactile fraction on that
axis (confirmed by in-game feedback). Only rotation uses a curve: `negRot(t)` is a PLATEAU at
~1.0 (full negation) for `kReloadHold_BeginTransitionSec`, starting the instant `Begin()`
engages the hold — this is the engine's actual ADS->hipfire pose blend (`initiateEnd`/
`initiateEndCharge` before `reloadStateEnter`), which must stay fully masked so the sight
picture doesn't move at all during that specific transition — then decays linearly over
`kReloadHold_BlendWindowSec` down to the nonzero floor `kReloadHold_SustainFrac` (letting the
reload's own arm motion read as tactile rotation for the remainder). This is deliberately NOT a
sigmoid that starts decaying immediately from t=0 — a sigmoid lets several units of the (large,
fast) blend motion through during the exact window that most needs full cancellation, hence the
flat plateau instead. The decay itself uses `SmootherStep01` (5th-order, zero 1st AND 2nd
derivative at both ends), not the cubic `SmoothStep01` — the cubic zeroes velocity at the seam
but its curvature still jumps from 0 (flat plateau) to a peak right at the seam, which still
reads as a rounded-but-sharp corner; matching curvature too is what actually removes it.

`kReloadHold_BeginTransitionSec` is named that (not "...Exit...") specifically to avoid
colliding with `kReloadHoldExit_LingerSec` — that name's "Exit" means exiting the HOLD STATE at
the end of the reload (mirrors `IsExiting()`/`s_exiting`), a completely different moment from
this plateau, which runs at the START of the hold (`Begin()`) even though it happens to mask the
engine's own ADS-exit-to-hipfire blend. Two different "exit"s; only one of them is named that.

### Exit residual: linger, then hand off (no second decay curve)

Normal reload-completion handoff (`End()`): hold at full negation for
`kReloadHoldExit_LingerSec` (masks the game's own post-reload hip->ready settle motion —
`jiggleAfterMoveEffectSmall`, `initiateStart`, etc. — which otherwise shows through unnegated
right as the reload ends and reads as the viewmodel "snapping" back toward ADS). Once the
linger elapses, control hands off directly to the ADS-follower spring
(`InertiaUpdate::SeedADSFollower`) rather than decaying via a second curve owned here — an
earlier design kept decaying its own held offset in parallel with the ADS-follower spring
(which re-engages the instant `IsLingering()` clears), and the two independently-timed
corrections fought over the same camera output, confirmed in-game as a janky ADS-exit
transition whenever the player released ADS soon after the reload finished. Instead, the
still-full-strength held offset hands directly to `SeedADSFollower` the instant the linger ends,
and this channel retires — the ADS-follower's own spring (the same one that smooths every other
ADS enter/exit) then owns settling it to zero. `CancelForPlayerRelease()` uses no linger at all,
so its handoff happens on the very next `Update()` tick instead.

### Camera-anchor-swap compensation (viewmodel-slide fix)

The "Camera" bone's world position is captured at the same instants as the pose references
(`s_exitFiredCamPos` mirrors `s_exitFiredRelPos`, `s_refCamPos` mirrors `s_refRelPos`,
`s_exitStartCamPos` mirrors `s_exitStartRelPos`). `relPosScreen` is weapon-minus-this-bone, so
when the engine teleports the bone between the sight/scope anchor and the hipfire anchor on ADS
toggle, that bone motion contaminates `transDev` as phantom weapon motion, and full negation
then dollies the viewmodel-only camera to cancel it — the reported "viewmodel slide" (worst on
scopes/reflex). Subtracting the bone's movement since capture (`camNow - camRef`, projected into
the screen frame via `ProjectCamDispToScreen`) removes it, leaving `transDev` reading pure
weapon motion. Root cause empirically confirmed from F4SE logs: severity tracks per-sight anchor
displacement (scope ~depth, reflex ~lateral/up, iron ~negligible); render-camera basis drift was
ruled out (max skeleton-vs-render rotation delta ~0.0016 rad).

The camera position passed in is STANCE-FREE: CameraHooks subtracts the Camera bone's raw stance
displacement (crouch + lean, from the stance-negation system's `negTransFull`) before handing it
here, so body motion the weapon shares cancels out of `(camNow - camRef)` and the weapon follows
crouch/lean instead of drifting. Only camera-exclusive motion (the anchor swap) remains. An
earlier attempt subtracted a raw center-of-mass bone instead, but COM also moves during the
reload animation and corrupted the hold — `negTransFull` is used precisely because reloads
cancel out of it by construction. Walk is not in `negTransFull` and still leaks, but is minor
under the reload movement clamp.

**Full depth cancellation:** the depth/forward component of this compensation is deliberately
NOT counted (`RemoveDepthComponent`) — only the lateral/vertical components are cancelled. This
lets the real, physically-correct camera-bone depth swap dolly the camera forward on its own
during scoped ADS-reload-holds (arms otherwise intrude on the sight picture), at the true
anchor-swap magnitude, with no separate synthetic push needed (replaces a former
`kReloadHold_MaxDepthPush` constant, since removed).

**Reverted experiments:** this entire mechanism (frozen basis + freeze-after-blend) was
experimentally replaced in one session with several live-rotation-basis variants (removed
entirely; live + fixed-timer fade; live + settle-driven fade) — all confirmed worse in-game
(either reopening the original slide, reversing direction mid-hold, or introducing a NEW
pitched-crouch jitter regression by no longer freezing). Reverted back to the original,
known-good implementation. **Do not retry a live-basis variant without new information.**

**Render-camera rotation freeze:** `s_refCamRenderRot`/`s_exitCamRenderRot` freeze the
render-camera rotation at the same instant as `s_refCamPos`/`s_exitStartCamPos`. camComp projects
the world anchor displacement into the screen frame; projecting it through the LIVE view
rotation makes a large scope offset (~19 units forward, confirmed from logs) sweep across the
screen as the player looks around during the hold — the reported "pivoting" with scoped weapons.
The anchor offset is fixed relative to the rig (it rotates WITH the view), so in screen
coordinates it is constant; projecting through the ENGAGE-time rotation reproduces that constant
screen offset and holds it steady under look rotation, while pure translation (crouch, walk)
still updates it. Identical to the old behavior whenever the view hasn't rotated since the
anchor was captured, so it only changes the rotate-while-holding case. Irons are ~unaffected
(their offset is ~0). Mirrors the same "fixed reference frame" reasoning
`MathUtils::OrbitAroundPivot` uses.

### camComp freeze (pitched-crouch jitter fix)

The anchor swap is a discrete, one-time event that fully ramps in during the ADS->hip blend
(~0.26s, confirmed from logs — inside `kReloadHold_BeginTransitionSec`). Once it has settled the
anchor is fixed, and EVERY other camera-bone motion during the hold (crouch, walk, look) is
SHARED by the weapon and already cancels in the smooth raw `relPosScreen`. So after the blend,
camComp is frozen to its settled screen-space value instead of recomputed: recomputing only let
imperfections in the stance-displacement reconstruction leak in — most visibly the pitched
crouch's transient FORWARD excursion (world-Y), which the pure-world-Z stance-displacement signal
can't cancel, showing as look-up/down crouch jitter. Frozen, the weapon follows the crouch via
raw `relPosScreen` alone while the settled scope correction stays put.

The world-space twin (`s_frozenCamCompWorldVec`, exposed via `GetCamCompWorldOffset()`) mirrors
camComp's own live-then-frozen lifecycle rather than only being captured once at the freeze
instant — it's tracked every frame through the blend/ramp window too, so CameraHooks'
rotation-arc compensation (pivoting via `MathUtils::OrbitAroundPivot` to cancel the arc camComp's
residual lever arm would otherwise sweep the weapon through) is live during the anchor-swap ramp,
not only once settled. Without this the world vector stayed zero (no compensation) for the whole
~0.4s ramp, showing as a slide at the start of scoped ADS reloads even though the sustain phase
(post-freeze) was correctly held.

### Movement-speed clamp: ratio-based, not an absolute snapshot

Real ADS movement slowdown is entirely engine-driven, and it turned out NOT to be implemented via
`ActorValue::speedMult` at all — confirmed empirically in-game that
`player->GetActorValue(*avs->speedMult)` reads identically (100.0) whether genuinely ADS'd or
not, so clamping that AV was a no-op (an earlier version of this feature tried exactly that and
had no effect). The real lever is `RE::MovementData::movementSpeed`, mutated every frame via the
`IMovementPlayerControlsFilter::FilterControllerOutput` vtable slot that `PlayerCharacter` itself
implements (multiply-inherited at offset 0x4C0, confirmed via CommonLibF4's `PlayerCharacter.h`
header comment — slot 0 is the inherited destructor, slot 1 is `FilterControllerOutput`). This is
a CAPTURE-AND-CLAMP, not a scaled formula — movement speed isn't re-derived from weight/
agility/etc., it's a ceiling (never boosts, only prevents exceeding the captured ADS speed) so
the player can still slow down or stop freely.

A frozen absolute `movementSpeed` snapshot has two problems, both confirmed in-game:
1. **"Standing-still cheat":** if the player wasn't moving at the instant of capture, the
   snapshot is ~0, reads as "no genuine capture", and the clamp gets skipped entirely — letting
   the player move at full hip-fire speed for the rest of the reload as long as they wait to
   start moving until after `sightedStateExit` has fired.
2. **Third-party movement-speed mods** (e.g. MAIM Speed's scroll-wheel speed adjustment, which —
   like `SprintSpeedModulation` in this project — works via a temporary `ActorValue::speedMult`
   modifier) get frozen out: a hard absolute ceiling doesn't move when the player's live
   `speedMult` changes mid-reload.

Fix: capture a RATIO (aimed-speed / live-speedMult-derived-base-speed), persisting across ADS
sessions rather than resetting to 0 on a stationary sample. While the hold is active, the ceiling
is recomputed every frame as `(live speedMult now) * (last known ratio)` — this tracks any
external speedMult changes instead of freezing to a stale number.

The ratio is NOT sampled continuously/live gated on `RaiseSuppression::IsADSActive()` — that was
tried and confirmed broken in-game (ratio jumped from ~156 to ~284 right as the hold engaged):
`IsADSActive()` is this mod's own flag, re-armed one deferred task-frame AFTER the real engine
has already reverted to hip-fire speed, so a live/rolling sample gated on it grabs the
already-reverted (wrong, inflated) value right before the hold engages — the exact same
"gap-frame" bug pattern that previously corrupted the pose capture and the original
speedMult-based capture. Fixed the same way: an unconditional one-frame-back cache
(`s_lastFrameStableNaturalMovementSpeed`/`s_lastFrameBaseFrac`), sampled SYNCHRONOUSLY by
`CaptureExitPose()` at the TRUE `sightedStateExit` instant — before any of `AnimEventHook`'s own
ADS-state re-arming runs — so it only ever sees a strictly pre-exit, genuinely-ADS frame.

**Stability-gated capture:** releasing the forward-move key right as `sightedStateExit` fires
means the engine's own `movementSpeed` is already mid-deceleration at that exact instant — it
doesn't cut instantly — so a plain one-frame-back snapshot can capture a real, legitimate
transient low reading and bake it in as the ratio for the whole reload. A decay-envelope fix was
tried and rejected (it still blends partway toward the falling value before a capture can land,
so it reduces but doesn't eliminate the contamination window). Instead,
`s_lastFrameStableNaturalMovementSpeed` only updates while the frame-to-frame rate of change of
the raw `natural` value is below `kAimSpeedStableRateThreshold` — it freezes (not blends) through
any acceleration/deceleration transient, however long it lasts, so a reload triggered
mid-transient still reads whatever was last confirmed steady. `s_prevRawNaturalMovementSpeed` is
the plain every-frame raw value used only to compute that rate.

`kAimSpeedStableRateThreshold = 40.0f` (movementSpeed units/sec) is hardcoded from an in-game
DIAG capture (`adsdiag16.txt`): steady/held-speed frames never exceeded ~15.5, while a genuine
forward-key-release deceleration stayed above ~68 all the way down to the frame immediately
before a reload capture landed (natural dropped 155 -> 1.859 over ~160ms, rate never dropped
below 67.9 during that entire ramp). 40 sits with real margin on both sides of that gap, biased
toward rejecting borderline frames rather than risking acceptance of a real transient — a
rejected update just falls back to the last known-good ratio, whereas an accepted transient
reproduces the exact bug. `s_lastKnownAimSpeedRatio` starts at a reasonable default (160, the
mid-range of the in-game observed ~156-284 ratio) rather than 0, so the clamp is never fully
skipped before the first genuine capture (e.g. right after loading a save). It is deliberately
NOT reset in `Reset()` — it's a general "how much does aiming reduce this player's speed" fact
that should persist across weapon swaps/resets, not just one hold; wiping it there would reopen
the standing-still exploit window right after any reset.

**Floor safeguard:** confirmed in-game that timing the forward-key release against the
reload-input press precisely enough can still occasionally slip a near-zero ceiling past the
stability gate. Rather than chase that exact timing window further,
`kMinValidAimSpeedCeiling = 28.0f` rejects applying any ceiling below this floor outright —
in-game testing found ~32 to be the lowest ceiling a technically-valid (non-bugged) capture could
realistically produce, so 28 gives real margin under that while still being well above the
near-zero values the bug produces (observed as low as ~1). A rejected ceiling falls back to
`s_lastValidAimSpeedCeiling` (the most recent ceiling that DID clear the floor) instead of
skipping the clamp outright — skipping would let movement run fully unclamped for the rest of
the hold, silently disabling the whole feature for that reload rather than just correcting one
bad sample. Persists across holds like `s_lastKnownAimSpeedRatio`, for the same reason.

### Pose-capture timing (Begin/End/CaptureExitPose)

`CaptureExitPose()` is called synchronously (NOT deferred) the instant `sightedStateExit` fires,
using the PREVIOUS frame's pose — confirmed via in-game testing that the engine's ADS/hip
camera-anchor swap happens as an atomic side effect of the `sightedState` flag itself flipping,
so even a synchronous capture at the instant `sightedStateExit` fires already sees the POST-swap
pose; only the prior frame's pose is guaranteed to still be the true, un-swapped ADS position.
`Begin()` then uses this captured pose rather than the live pose at whichever frame the deferred
engage-decision (`s_pendingBegin`) finally lands on (one task-frame later, per `AnimEventHook`,
by which point the hip-fire blend has already started moving — using the live pose there would
bake that drift in as a permanent offset for the whole hold).

`End()` (`s_pendingEnd`) similarly uses the pose from the frame BEFORE the one it fires on, not
the live current-frame pose, mirroring the `CaptureExitPose` mitigation — confirmed via
instrumentation that the reload-end event carries its own real, atomic-ish engine pose
discontinuity (raw `relPosScreen` jumping up to ~10x the smooth per-frame trend rate on the exact
frame `End()` fires, most visibly on the forward axis) — the same class of event as the
begin-side ADS/hip camera-anchor swap, just smaller. Using the live pose here would bake that
jump directly into the exit residual's start reference while `s_exitCapturedOffset` is read from
the PREVIOUS frame's held offset (pre-jump) — a baseline mismatch between the two halves of the
same handoff, independent of the one-frame-stale `GetReloadHoldFollowerState` behavior.

### IsInBeginTransition / IsLingering — masking-window queries

`IsInBeginTransition()` is true while `IsActive()` and still within the initial
`kReloadHold_BeginTransitionSec` plateau (the full-negation window masking the engine's own
ADS->hipfire pose blend right as the hold engages). It distinguishes that plateau from the rest
of the active hold (the `kReloadHold_BlendWindowSec` ramp down to the sustain floor, where the
reload's own tactile arm motion is deliberately let through) — `InstabilityLayer` uses this,
alongside `IsLingering()`, to keep BOTH of ReloadADSHold's masking-only windows from feeding its
oscillation, while still letting the genuine post-plateau reload motion do so.

`IsLingering()` is true while `IsExiting()` and still within the initial full-negation linger
portion of the exit (`kReloadHoldExit_LingerSec` for `End()`; always false for
`CancelForPlayerRelease()`, which has no linger). It distinguishes "still deliberately masking
all motion" from "decaying toward letting real motion/tracking through" — `CameraHooks` uses
this (not the broader `IsExiting()`) to gate the ADS follower, since excluding it for the WHOLE
exit let the follower back in mid-linger (where its own corrective motion showed through despite
the linger's intent to mask everything), while excluding it for nothing let it fight the
still-decaying residual.

### Suppression-flag lifecycle bug fix

`ClearSuppressionForNewReload()` unconditionally clears `IsSuppressedThisReload()` — it must be
called on every `ReloadEnd`/`reloadStateExit`, regardless of whether the hold was active, so a
mid-reload player release only suppresses re-engagement for the REST of that one reload cycle,
not every reload from then on. This was a real bug: the flag was previously only cleared by
`Reset()`, so it stuck permanently once set until the next weapon-sheathe/pipboy/camera-override
reset.

## RelaxedLower (`src/RelaxedLower.h`, `src/RelaxedLower.cpp`)

Matches the spring+steady-state-tracking+teleport-rejection pattern already documented in sibling
files like `SprintTransition`/`ReloadADSHold`.

### `GetStiffnessAndDamping`/`SpringKBreakdown`

Mirrors `SpeedLower`/`CrouchLower`'s own `SpringKBreakdown`/`ComputeEffectiveSpringK` convention —
one implementation, called with whichever spring (Lower/Raise/FastRaise) is active, shared by
`Tick()` and `GetDebugData()` so the two can't drift apart.

### Hotkey VK-code convention

`kHotkeyCode` is compared directly against `ButtonEvent::idCode` (in `InertiaUpdate.cpp`) for
`RE::INPUT_DEVICE::kKeyboard`. FO4's keyboard `idCode` matches the Win32 virtual-key (`VK_*`)
table: letters/digits are plain char literals (`'T'`, `'5'` — the VK code equals the ASCII value
for A-Z/0-9), everything else uses the named `VK_*` constants from `<Windows.h>` (e.g. `VK_F5`,
`VK_SPACE`, `VK_OEM_COMMA`, `VK_TAB`). Changing this one value rebinds to any keyboard key.

### Per-stack tuning rationale

Three independent spring stacks — Lower (GunDown), Raise (GunUp), and Fast Raise — each with their
own base stiffness/damping and scaling fractions:

- **Lower** is stiffer at baseline (`kLower_BaseK = 140`) than Raise (`kRaise_BaseK = 80`) and has
  a combat-pressure PENALTY (`kLower_CombatPressurePenaltyFrac = 0.60`, fraction of K lost at 100%
  combat pressure) — the character is reluctant to relax the weapon down under fire.
- **Raise** has a combat-pressure BONUS instead (`kRaise_CombatPressureBonusFrac = 0.80`, stiffness
  bonus at 100% combat pressure) — a reflexive snap-up when danger is near, the opposite framing
  from Lower's reluctance.
- **Fast Raise** (`kFastRaise_BaseK = 400`, `kFastRaise_DampingRatio = 1.1`) is a separate, much
  stiffer/snappier spring entirely, used for the fast-raise case rather than scaling the normal
  Raise stack up.
- The fidget/sound-settle thresholds (`kLowerFidgetThreshold`/`kRaiseFidgetThreshold`) are
  independent per-feature knobs — `CrouchLower`/`SpeedLower` have their own equivalents, and while
  the default values happen to coincide, each is tunable separately and must not be re-merged into
  a shared constant.
- `kTeleportDistSqThreshold` rejects teleport/anim-swap position spikes per-tracker, preventing a
  single large discontinuity from being read as real spring motion.
- The pose-spring clamps (`kPoseSpring_MaxTransLen`, `kPoseSpring_MaxRotLen`) exist specifically to
  prevent the lowered/raised pose from clipping through the camera.

---

## ViewmodelDoFShader (`src/ViewmodelDoFShader.h`, `src/ViewmodelDoFShader.cpp`)

Near-field viewmodel depth-of-field: a depth-threshold viewmodel/world mask, a real per-frame GPU
min/max depth reduction over the visible viewmodel to find its near/far depth range, and a genuine
hexagonal bokeh blur (Prep → CoC dilation → MRT Vertical+Diagonal → Rhombus composite), composited
at Present time. Replaces the old `ViewmodelDoF.cpp` IMOD-based blur (`kEnabled = false` there, now
removed). Source comments are kept short and point here — this section carries the full rationale
and rejected-approach history for both the *rendering pipeline* (this half) and the *behavioral*
layer built on top of it (ADS ramp, fire/focus pulses — further below).

`OnADSEnter()` is idempotent (a no-op while `s_adsActive` is already true) specifically to harden
against the crouch/stand spurious-Enter engine quirk — see `## AnimEventHook`'s "Stance-transition
continuation" section for the full mechanism and the paired fix on the Exit side.

### Depth-fade range: four rejected approaches before the per-frame min/max reduction

The blur's near/far depth reference (`kFadeWindowCenterFraction`/`kFadeWindowWidthFraction` map
onto this range) is a real GPU min/max reduction of `SceneDepth`, constrained to viewmodel-masked
pixels and recomputed fresh every frame (`EnsureMinMaxChain`/`RenderFrame` in the .cpp,
`ViewmodelDoFMinMaxReduce.hlsl`) — the same category of technique real engines use for HDR
auto-exposure (min/max or histogram luminance reduction across the frame), just applied to depth
and constrained to the mask. This is the fourth approach tried; the first three were each tried and
rejected in turn:

1. **A 2D screen-projected line between the "Weapon" and muzzle nodes.** Couldn't distinguish a
   near sight post from a far one aligned on screen during precise ADS.
2. **Real per-pixel depth compared against those same nodes' depths, sampled at their screen
   projection.** Broken during ADS specifically, since those nodes routinely project outside the
   visible viewport (the entire point of ADS is looking THROUGH the sights, not seeing the whole
   gun on screen), so the sampler read unrelated content at the screen edge.
3. **Hand-tuned "units" constants, and separately the found reticle node as a single focus point.**
   Neither a systemic fix — per-weapon manual recalibration isn't reasonable to expect of an end
   user, and not every weapon has a reticle node (even when one exists, it isn't necessarily the
   nearest-to-camera part of the gun).
4. **A screen-center "autofocus" single depth sample** — the standard technique real engines use
   for gameplay DoF (e.g. Unity's built-in autofocus post-process). Rejected too: unstable as the
   viewmodel sways (LookInertia, animations shift which part of the gun sits at the exact center
   pixel frame to frame), and fundamentally unsound for this case anyway, since ADS exists so the
   screen center shows the TARGET downrange, not the gun.

A real per-frame min/max over the actual viewmodel mask has none of these problems: no node, no
screen position, no manual calibration, stable under all viewmodel motion by construction (it's a
property of the visible geometry itself, not of any single sample point).

**Implementation**: `PSMain_First` (`ViewmodelDoFMinMaxReduce.hlsl`) reads full-resolution
`SceneDepth` once and classifies each sample against the viewmodel/world threshold; a "world"
sample is replaced with sentinel values (`+FLT_MAX` for the min side, `-FLT_MAX` for the max side)
that can never win a `min()`/`max()` comparison against a real depth value, so a 2x2 block that's
entirely world correctly propagates "no data here" rather than fabricating a fake range.
`PSMain_Reduce` then combines 2x2 blocks of the previous level's already-sentinel-safe pairs for
every subsequent halving down to 1x1 — `min(real, +inf)`/`max(real, -inf)` both resolve to the real
value automatically, so sentinels combine correctly with no special case needed past the first
pass. The chain uses ceiling-division halving (not a fixed power-of-two formula) so odd dimensions
like 1920x1080 are handled exactly. `R32G32_FLOAT` (full float precision) is used throughout — the
real depth signal here is numerically narrow, confirmed empirically that a lower-precision format
would lose it.

### Blur radius, not a sharp/blurred blend (`kGlobalBlurStrength`)

An earlier version used `kGlobalBlurStrength` to lerp between the original and blurred color, which
produced a "dry/wet" double-image look (a crisp viewmodel visibly cross-fading with a translucent
blurred layer) that doesn't match how real optics work — a lens doesn't blend two images, its
circle of confusion just grows continuously from zero. Scaling the blur RADIUS instead (always
doing a full, unblended convolution at whatever radius that implies) reproduces the correct
continuous sharp-to-blurred transition. `kGlobalBlurStrength` should stay at `1.0` for the intended
photographic look — it exists as a tuning knob for testing, not something meant to be dialed down
in the final experience.

### Hexagonal bokeh blur: technique selection

The blur itself is a genuine hexagonal bokeh filter (John White / Colin Barre-Brisebois, SIGGRAPH
2011 — shipped in Battlefield 3 and Need For Speed: The Run; see colinbarrebrisebois.com's
"Hexagonal Bokeh Blur Revisited" series), specifically the series' "improved 2-pass version" (Part
2) rather than the basic 3-pass version (Part 1) an earlier revision of this pipeline implemented.
Two earlier, different approaches were tried and rejected before landing on the hex filter at all:

1. **A single-pass Poisson/golden-angle disc kernel**, sampled directly from full-resolution
   SceneColor. Round and smooth in principle, but a fixed tap count spread over a large UV-space
   radius under-samples the area and reads as grainy.
2. **A progressively-downsampled level chain** — first a GPU-autogenerated mip chain (visibly
   blocky/boxy, since a chain of plain box filters doesn't converge to round), then a Dual Kawase
   downsample filter (fixed the boxiness, but converges toward a Gaussian-like smear by
   construction — Kawase/box-blur pyramids are literally designed to approximate a Gaussian, not
   bokeh — and separately read as visibly pixelated, since bilinear-interpolating between two
   coarse, discretely-sized downsample levels can't reproduce a smooth continuous radius).

The hexagonal filter fixes both: it runs at full resolution with a continuous per-pixel radius
(`ViewmodelDoFPrep.hlsl`, `ViewmodelDoFHexBlur.hlsl` — no discrete levels to interpolate between, so
no pixelation), and its three 120-degree-spaced directional averages form an actual hexagonal
aperture shape (genuine bokeh) rather than a radially-symmetric Gaussian-like falloff — the same
category of technique Unreal/Unity's own bokeh DoF implementations use, for the same
graininess/shape reasons.

**Pass breakdown**: `ViewmodelDoFHexBlur.hlsl`'s `VerticalDiagonalPS` is a single MRT pass computing
the vertical (90°) and diagonal (-30°) directional averages independently off the same dilated
source (the reference's Pass 1). `ViewmodelDoF.hlsl`'s `PSMain` is the reference's Pass 2
("Rhomboid Blur"): it re-blurs the vertical output at -30° to form Rhombus1 and the diagonal output
at -150° to form Rhombus2, then averages the two 50/50 into the final hexagon.

**Half-sample-offset fix** (colinbarrebrisebois.com Part 4, "Managing Visual Artifacts: Rhombi
Overlaps," quoting Battlefield 3's own rendering notes): without it, overlapping rhombi produce a
double-brightening artifact in an upside-down Y shape. The reference applies this by starting its
one-sided accumulation half a step off center; this project's kernel is centered/symmetric instead
(kept so `kBlurRadiusUV`/the dilation's search-window sizing keep meaning "the full span this pixel
blurs across," not "step size x sample count"), so the equivalent fix is the same half-a-step nudge
applied on top of that centered span.

**Alpha weighting**: each tap is weighted by its own alpha (`s.a`, that pixel's own blur radius),
matching the reference's `BlurTexture()` exactly — this is the "scatter as gather" trick that keeps
a sharp in-focus texel from visibly bleeding a hard edge into a nearby blurred region. An earlier
revision floor-clamped this to `max(s.a, 0.02)` (a local deviation, not an upstream correction); a
fully-sharp (zero CoC) neighbor now contributes zero weight, matching upstream.

**Deliberately excluded**: sampling isn't filtered by gun-vs-world classification (an earlier
"coverage-weighted reconstruction" version did, deliberately pulling only from nearby
world-classified pixels — read like content-aware fill/inpainting rather than real defocus), and
isn't reweighted by sample brightness (an earlier "highlight-boosted bokeh" version did, read as
oversaturated). A real lens doesn't know or care what it's blurring — it just averages everything
within its circle of confusion, weighted by each sample's own CoC, which is what keeps
sharp/blurred regions from bleeding into each other and reproduces "thin objects vanish, thick
objects stay visible" for free.

### CoC silhouette dilation: distance-attenuated, not a flat max window

The silhouette edge (viewmodel/world boundary) is softened by a real screen-space CoC dilation
(`ViewmodelDoFDilate.hlsl`, between Prep and the hex blur — the standard technique per GPU Gems 3
ch. 28, also used by Unreal/Unity's own DoF) rather than a per-pixel depth-threshold-proximity test.
An earlier version tested how close a pixel's OWN depth was to the classification threshold (a
`kMaskEdgeSoftness` band in raw depth units) — that couldn't actually soften the visible silhouette,
since it tested depth proximity, not screen-space proximity to the gun's outline: an unrelated
background prop sitting near that depth got spuriously blurred while true screen-adjacent
background (often at a very different depth, e.g. open sky) got none.

The dilation itself went through a second revision: the first cut took a flat max of every tap's
CoC within a small fixed window (`kMaskEdgeSoftness` pixels, ~6 by default) — background pixels
inside that window inherited the gun's FULL CoC radius unchanged, and a pixel one step outside got
exactly 0. That's still a hard cliff, just relocated a few pixels away from the true silhouette
(confirmed in-game: a hard edge persisted even with dilation enabled). The fix (GPU Gems 3 ch. 28's
own dilation pseudocode): attenuate each tap's contribution by its distance from the pixel being
written, `contribution = max(tapCoc - distance, 0)`. A source pixel with CoC radius R then dilates a
perfectly linear ramp from R at distance 0 down to exactly 0 at distance R, with no artificial
cutoff. Max (not average) across taps is still the right reduction — averaging would shrink the
blurred region's effective radius at its edges instead of preserving it while ramping down.

The search window is sized to this frame's true worst-case CoC (`blurStrength * blurRadiusUV *
viewport width` — the real upper bound any pixel's radius can reach, since the depth fade factor is
always ≤ 1), not a fixed window — a fixed 6px window couldn't reach far enough once the user-tunable
blur radius exceeded it. `kMaskEdgeSoftness` was removed entirely once this became the window's sole
driver: any tap beyond its own CoC radius always contributes exactly 0 via the formula above
regardless of how much farther the search window extends, so a separate softness knob was
mathematically inert (confirmed in-game — the old slider changed nothing on screen once distance
attenuation landed).

### Composite timing: Present-time writes, and the seven-attempt mid-pipeline investigation

Composites at Present time — the only write mechanism that has, throughout this project's history,
reliably shown up on screen at all. Getting here took a long chain of rejected approaches, all
confirmed via in-game testing:

- **A plain Present hook.** Correct writes, but composited after UI was already baked in, so UI
  blurred too.
- **A vtable hook on HUDMenu's `IMenu::PreDisplay`** to snapshot a pre-UI capture for diffing. The
  capture landed too EARLY — before tonemap/color-grade/bloom — so the diff was dominated by that
  later post-processing rather than actual UI, producing a flicker/smudge.
- **Seven total attempts to write the composite directly into the game's own mid-pipeline render
  targets**, after extensive Ghidra RE identified `DrawWorld::Render_UI`/`Imagespace`'s real tonemap
  chain and render-target indices — various combinations of hook point (`Render_PreUI`'s tail,
  `Render_UI`'s head, `Render_UI`'s tail) and render target index, including one (index 1)
  cross-confirmed correct three independent ways via decompilation, and another (index 0) confirmed
  to be exactly the buffer nothing downstream regenerates before UI draws. Every single one of those
  seven write attempts produced ZERO visible result in-game, confirmed even for a trivial raw-D3D11
  solid-color clear with no shader/masking logic involved at all — meaning the failure was about the
  WRITE mechanism itself mid-pipeline, not about which target or timing was chosen. The exact root
  cause was never isolated despite that thorough an elimination process.

The current version keeps Present-time writing (the one mechanism that has ALWAYS worked, from the
very first working version of this blur onward) but sources its blur from, and diffs against, a
read-only capture taken earlier in the same frame — see "RESOLVED: UI mask replaced with
`UI::ImageSpace_RenderMenus` before/after diff" below for how that capture point itself evolved.

### Reticle exclusion: from geometric CPU projection to GPU draw-call identification

A scope reticle isn't a UI element in FO4 — it's a textured node inside the viewmodel skeleton, so
it goes through the same depth-masked pass as any other viewmodel geometry unless explicitly
excluded. The first exclusion mechanism was geometric: `FindScopeAperture`, ported from MagnaScopes'
`FindSTSAperture`, tried to CPU-project a scope node's world position to a screen-space exclusion
disc. It went through five rounds of in-game-confirmed fixes — wrong anchor node, wrong camera
entirely (world "Camera" bone vs. the genuinely separate viewmodel camera), wrong axis convention
for a raw `NiCamera` vs. a skeletal bone, non-unit basis vectors, wrong depth anchor causing
parallax errors under orbit-based weapon sway — and even after all of those, sizing remained
fundamentally inconsistent across different scope NIFs (no single per-node multiplier generalizes)
and a parallax mismatch persisted under LookInertia/fatigue-oscillator sway. Removed entirely.

The replacement identifies the actual draw call that renders a scope's reticle and excludes exactly
the pixels it touches (`HookedDrawIndexed`/`ResolveReticleNode`/`HookedRenderPreUI` in the .cpp) — no
camera math, no world/screen projection, no per-scope size calibration. This identification method
itself went through two attempts:

1. **Hooking `BSBatchRenderer::Draw`** via a Ghidra/Address-Library-derived REL::ID (found via a live
   RenderDoc capture — `f4se_loader.exe` direct-launched with "Hook into Children" so RenderDoc could
   attach to the real `Fallout4.exe` child process, capturing an ADS frame with a scope reticle
   visible, then walking that draw event's callstack with `Fallout4.pdb` loaded), matching by a raw
   `*(BSRenderPass + 0x18)` geometry pointer. This crashed twice in-game — once from walking `->parent`
   on an unvalidated pointer, once from a call arriving from an entirely unrelated function
   (`DrawWorld::DeferredLightsImpl`) with a bogus argument, meaning the linker's identical-code-folding
   had merged the hooked address with unrelated code — and even after being hardened against both
   failures, the diff mask still came back completely black in-game, meaning it likely never correctly
   identified a genuine reticle draw at all.
2. **Hooking `ID3D11DeviceContext::DrawIndexed` directly** (a standard COM vtable write, no REL::ID or
   undocumented engine offsets involved) and identifying the reticle by matching the currently-bound
   vertex/index buffers' GPU identity against the reticle node's own TriShape descendants — the same
   technique DCCStudios/MagnaScopes uses for its own STS reticle vertex-rescaling feature (a shipping,
   tested mod solving an adjacent problem: it needs to find the reticle's own draw call to rewrite its
   vertex buffer before the game submits it). This is the mechanism still in use.

**GPU buffer identity fields** (`BSGraphicsShim` namespace in the .cpp) are read via raw offsets, not
CommonLibF4's own wrapped accessors (`BSTriShape`/`BSGeometry` are forward-declared only in this
project's vendored fork) — confirmed against DCCStudios/MagnaScopes' own vendored CommonLibF4 fork
(`lib/commonlibf4/include/RE/B/{BSGeometry,BSGraphics,BSTriShape}.h}`), a shipping mod reading this
exact same data, and cross-validated against this project's own vendored `NiAVObject`
(`static_assert(sizeof(NiAVObject) == 0x120)`), which matches MagnaScopes' `BSGeometry` layout
exactly (its own members start at `0x120`) — expected, since both forks describe the same compiled
1.10.163 engine binary.

### RESOLVED SEPARATE BUG: `DrawIndexed` hook silently reverted on some machines

On at least one user's machine, with **neither ENB nor RenderDoc** attached, the `DrawIndexed` hook
never fired at all — zero calls, confirmed via temporary info-level F4SE log counters, even during
heavy 3D rendering and with the reticle node correctly resolving every frame. Attaching either ENB
or RenderDoc made it start working, which pointed away from "wrong vtable slot" (both tools are
themselves D3D11 interceptors, so their mere presence changing the outcome implicated *how* the
hook was installed, not the game's own render sequence).

**Root cause, confirmed via diagnostic logging:** the original implementation used a persistent
vtable-slot overwrite (`VirtualProtect` + direct pointer write into `ctxVtbl[12]`, then leaving that
pointer in place) — the same technique `OMSetRenderTargets`'s hook still uses. Logging showed the
write itself succeeded immediately, but within a few seconds it silently reverted to the exact
original, untouched function pointer, and stayed reverted for the rest of the session — while
`OMSetRenderTargets`'s vtable slot, patched the identical way on the very same context object, was
never touched. This means something in that environment specifically watches/restores the
`DrawIndexed` vtable slot (a very plausible target, since it's one of the most common hook points
for game overlays/cheats — Discord/Steam overlay, GeForce Experience, Windows Game Bar, RTSS, etc.
are the leading suspects, though the exact culprit was never isolated and isn't something an end
user should have to disable anyway).

**Fix:** matched the technique DCCStudios/MagnaScopes itself uses for this exact function
(`D3D::CreateAndEnableHook` in its own `hooking.cpp`) — resolve the real function's address from the
vtable *once*, then install a genuine MinHook inline/trampoline hook on the function body, instead
of leaving a modified pointer sitting in the vtable. A function-body patch is invisible to anything
that only inspects/restores the vtable pointer value, since MinHook rewrites the target function's
own prologue bytes instead. `OMSetRenderTargets` still uses the older vtable-write technique and
happened to work fine in the tested environment, but carries the same latent fragility and could
show the identical symptom on a different machine — worth converting to MinHook too if it's ever
reported broken the same way. (This root-caused failure is also documented as the general D3D11
vtable-hook caveat in the top-level CLAUDE.md's "Hooking Patterns" section.)

### Behavioral parity with legacy ViewmodelDoF

`ViewmodelDoF.cpp`/`.h` was the original `TESImageSpaceModifier`-based viewmodel DoF (`kEnabled =
false` for its whole dormant life, then removed entirely once this shader system had full parity
— see below). This shader system is the only one that has ever actually rendered anything. When
it was first built it only replicated the *rendering* technique (real per-pixel depth masking +
hex bokeh vs. an IMOD blur asset) — it had no behavior of its own, just a flat
`kGlobalBlurStrength` applied whenever `RaiseSuppression::IsADSActive()`. The legacy system's
ADS-entry ramp and fire/focus pulses had been validated in-game and were worth porting over;
`OnFire()`/`OnADSEnter()`/`OnADSExit()` were added to mirror `ViewmodelDoF`'s functions exactly in
shape, driven from the same call sites (`FireDeviationHook.cpp`, `AnimEventHook.cpp`) the
legacy system's own `On*` calls used to sit next to, before those legacy calls and the legacy
source files themselves were deleted as dead code.

### What was deliberately NOT ported

Three legacy behaviors existed specifically to work around IMOD limitations that don't apply to a
shader-driven effect, and were dropped rather than ported:

- **Zoom scaling.** The legacy system scaled blur strength by scope zoom magnification
  (`(mag-1)/(kMaxZoomMagnification-1)`) because an IMOD has no way to know anything about the
  viewmodel's actual on-screen depth range. This shader system's fade window
  (`kFadeWindowCenterFraction`/`kFadeWindowWidthFraction`) is derived from a real per-frame GPU
  min/max depth reduction over the actual masked geometry, so it already reads differently at
  different zoom levels on its own — an explicit zoom multiplier would double up on an effect the
  renderer already produces structurally.
- **Separate hip-fire vs. ADS-fire pulse strengths.** `kHipfireBlurStrength`/`kADSFireStrength`
  were two different constants (and, incidentally, two different IMOD assets) in the legacy
  system, for taste reasons tied to that renderer. There's a single `kFireImpulseStrength` here
  instead — no ADS/hip-fire branch.
- **Suppressive-fire vignette gate.** `ViewmodelDoF::Tick()` zeroed all DoF strength whenever
  `Flinch::GetVignetteLevel() > 0`, specifically to stop the IMOD blur from visually
  stacking/conflicting with the radial-blur vignette IMOD. Two IMODs both distorting the screen at
  once was the actual failure mode being avoided — this shader system composites at Present time
  against whatever the vignette has already drawn, so there's no equivalent conflict to gate
  against, and the gate was dropped entirely.

### Combining persistent/fire/focus strength: additive, not multiplicative (bug history)

The persistent (ADS-hold) blur, the fire pulse, and the focus pulse all contribute to one scalar
`effectiveStrength` fed to a single blur pass — there's no risk of two separate blur *passes*
stacking over the same pixels the way two IMODs could, since this is one shader parameter, one
draw. An earlier version of this code still tried to avoid a *perceived* double-blur by making the
fire/focus pulses **multipliers** on the persistent strength (`1.0 + impulseStrength *
decayFactor`) whenever persistent DoF was active, falling back to flat addition only when it
wasn't. This was wrong in practice: multiplying by `persistentStrength` while persistent DoF is
still early in its own ramp-in (near 0 right at the moment of ADS entry) diluted the focus pulse to
nearly nothing at exactly the moment it should be most visible — the reported symptom was "the ADS
focus impulse seems to reduce blur strength when persistent DoF is enabled," which was really "the
multiplier has almost nothing to multiply yet." Toggling persistent DoF off (which used the
additive fallback) made the same pulse fully visible, confirming the multiplier was the problem,
not the pulse strength itself.

The fix: fire/focus pulses are unconditionally **additive** on top of `persistentStrength` (which
is itself `0` whenever persistent DoF isn't active, so the formula degrades to a pure pulse in that
case with no separate branch needed):
```cpp
const float persistentStrength = persistentActive ? kGlobalBlurStrength * rampFactor : 0.f;
const float effectiveStrength = persistentStrength + kFireImpulseStrength * fireFactor + kADSFocusImpulse * focusFactor;
```
This is immediately visible regardless of how far the persistent ramp has progressed, and still
satisfies the "every transient contribution decays fully to zero" invariant below — as
`fireFactor`/`focusFactor` decay to 0, `effectiveStrength` settles back to exactly
`persistentStrength`.

### Fade-window-center rack-focus push (`kFadeWindowCenterFraction`)

`fireFactor`/`focusFactor` (and combat pressure — see below) all feed one shared `pull` signal that
drives two independent effects — the fade window push described here, and the reticle refocus
reveal described further down — identically:
```cpp
const float combatPull = persistentActive ? combatPressure : 0.f;
const float pull = (std::max)({ fireFactor, focusFactor, combatPull });
const float effectiveFadeWindowCenter = kFadeWindowCenterFraction + (1.f - kFadeWindowCenterFraction) * pull;
```
`pull` pushes the fade window's center toward `1.0` (past the farthest visible viewmodel depth —
i.e. the entire viewmodel reads as blurred, no sharp region at all) on firing, ADS entry, or high
combat pressure, decaying back to the configured `kFadeWindowCenterFraction` as all three ease off,
no separate timer. `std::max` rather than a sum — if more than one is active at once (e.g. firing
right as ADS begins, or a firefight raising combat pressure while also firing) the push should
still land at exactly `1.0`, not overshoot past it. The fire/focus terms apply regardless of
persistent DoF's state (even a pure hip-fire pulse gets the push); `combatPull` is `0` whenever
`persistentActive` is false, matching the blur-radius growth's own persistent-only gate below.

### One shared duration (`kImpulseDecayDuration`) drives both ramps

`rampFactor` (the persistent ADS blur's 0→target ramp-in) and `fireFactor` (the fire pulse's decay)
both derive from the single `kImpulseDecayDuration` constant — `s_adsElapsed`/`kImpulseDecayDuration`
for the former, `1.f - s_fireElapsed/kImpulseDecayDuration` for the latter. An earlier version used
two separately-tuned constants (`kPersistentRampDuration` for the ADS ramp, `kImpulseDecayDuration`
for the fire pulse only); consolidated since there was no actual design reason for the ADS-entry
transition and the fire-pulse decay to run on different cadences — both represent "how long a
transient DoF event takes to settle," and testing didn't surface a case wanting them to diverge.

### `focusFactor` deliberately reuses the ramp timer, not its own

The ADS-entry focus pulse's decay (`focusFactor = 1.f - rampFactor`) is *not* an independent timer
— it's derived directly from `rampFactor` above. This is intentional: the focus pulse is meant to
fade out exactly as the ADS-entry transition completes, in both the persistent-enabled and
persistent-disabled cases, and tying it to a third, separately-tuned decay constant would let the
two drift out of sync (e.g. the focus pulse finishing before or after the ramp visually settles).
The fire pulse has no equivalent shared transition to reuse — shots can land at any point
independent of an ADS transition — so it gets its own `s_fireElapsed` timer, sharing only the
duration constant (see above), not the ramp state itself.

### Every transient contribution decays fully to zero; only the persistent term holds

`fireFactor` and `focusFactor` both decay strictly to `0` and never re-arm on their own, so their
additive terms (`kFireImpulseStrength * fireFactor`, `kADSFocusImpulse * focusFactor`) decay to
exactly `0` — leaving `effectiveStrength` at the bare `persistentStrength` (which is itself `0`
when persistent DoF isn't active). Same for `pull` driving the fade-window-center push and the
reticle refocus reveal: as `fireFactor`/`focusFactor`/`combatPull` all settle, it decays to `0`,
leaving `effectiveFadeWindowCenter` at exactly the configured `kFadeWindowCenterFraction` and
`reticleRevealFraction` at exactly `1.0` (fully protected). The persistent term (`kGlobalBlurStrength
* rampFactor`) is the only
one that holds steady indefinitely, for as long as `s_adsActive && kPersistentDoFEnabled` stay
true — it only drops when that gate goes false (`OnADSExit()` or the toggle), never decaying on
its own the way the transient terms do. This was a deliberate design requirement, not an
incidental property of the formulas — get this wrong (e.g. give the persistent term its own decay)
and the effect either fades out while ADS is still held, or a transient term stops fully
relinquishing control back to the persistent baseline.

### `s_adsElapsed`/`s_fireElapsed` tick unconditionally, before any early-return gate

Both timers are advanced immediately after the frame's mandatory "runs every Present regardless of
gate state" block (right next to the pre-existing `s_uiLayerCapturedThisFrame` reset, which
documents the same failure mode) — specifically *before* the `kEnabled`/device/first-person gates
that can make `RenderFrame()` return early on any given frame. If these timers only advanced on
frames where the full pipeline ran, a gate flickering (e.g. `inFirstPerson` toggling briefly, or
the device not yet attached during startup) would freeze `fireFactor`/`focusFactor` mid-decay at a
stale value instead of continuing to decay them toward 0, violating the invariant above.

### Combat-pressure-driven blur radius growth

While persistent DoF is active, the blur *radius* (`kBlurRadiusUV`, not just strength) grows with
`Flinch::GetCombatPressure()` (existing `[0,1]` combat-heat metric, decays at a fixed rate — see
`Flinch.h`), scaled by `kCombatPressureBlurGrowth` (fraction of radius growth at 100% pressure).
This has no legacy equivalent and wasn't possible under the old IMOD system at all — an IMOD's
blur radius/kernel isn't a runtime-settable scalar the way a shader constant-buffer field is, so
there was no way to drive it from an arbitrary gameplay signal like combat pressure. It's gated on
`persistentActive` the same way the fire/focus multipliers are (no persistent base, no growth to
apply) — it does not affect the additive-fallback path's radius.

Combat pressure also feeds the shared `pull` signal described in "Fade-window-center rack-focus
push" above — `combatPull = persistentActive ? combatPressure : 0.f`, hardcoded to a full 0-1 pull
straight from `combatPressure` with no separate growth-constant tunable, deliberately matching how
`fireFactor`/`focusFactor` themselves aren't scaled by an extra multiplier before feeding the same
signal (giving combat pressure its own multiplier would be an inconsistent third convention). High
combat pressure therefore pulls `pull` toward `1.0` the same way a fresh shot or ADS entry does,
easing back down as `Flinch::GetCombatPressure()` itself decays — no separate timer needed, since
combat pressure is already a live, self-decaying `[0,1]` signal. This applies identically to BOTH
consumers of `pull` (the fade-window push here, and the reticle refocus reveal below) — combat
pressure isn't special-cased out of either.

### `kImpulseDecayDuration` is a new constant, not a direct port

Unlike the ported strength constants (`kADSFocusImpulse` from `kADSFocusStrength`), the ramp/decay
*timing* has no legacy source of truth to inherit even though the legacy system had a
`kRampDuration` — the old system's fire/focus pulses relied on their IMOD assets' own opaque
internal duration/curves, which don't exist in this pipeline, so their timing couldn't be ported at
all. The current value (`1.5f`) and the persistent-ramp/fire-pulse consolidation onto this one
constant (see above) have been tested in-game and should be treated as the settled defaults, not a
placeholder guess.

### Reticle refocus (`kReticleRefocusEnabled`)

On the same shared `pull` signal as the fade-window push above (fire pulse, ADS focus pulse, AND
combat pressure — none special-cased out), the reticle's own exclusion mask can be temporarily
"given back" — its protection withdrawn as `pull` rises, then restored as `pull` decays — so the
reticle itself reads as losing and regaining focus, not just the surrounding gun. This has no
legacy equivalent: an IMOD has no notion of a reticle mask at all, so the concept only exists in
this shader-based pipeline.

`reticleRevealFraction = kReticleRefocusEnabled ? (1.f - pull) : 1.f` (`ViewmodelDoFShader.cpp`,
reusing the exact same `pull` that drives the fade-window-center push) is threaded through as
`g_reticleParams.z` to both `ViewmodelDoFPrep.hlsl` and `ViewmodelDoF.hlsl`, the same shared
constant buffer already carrying `g_reticleParams.x`/`.y` (capture-valid flag, padding radius) to
both passes:

- **`ViewmodelDoFPrep.hlsl`**: instead of hard-zeroing `radiusPixels` for reticle-touched pixels
  (this file's own header comment explains why the radius must be zeroed here, not just excluded at
  composite time — otherwise neighboring blurred pixels sample the reticle's raw color at full
  weight and visibly bleed it into the blur), it now `lerp`s toward zero by `reveal`. At `reveal=0`
  the reticle's true, un-zeroed radius passes through unchanged — it participates in the blur
  pipeline exactly like ordinary viewmodel geometry.
- **`ViewmodelDoF.hlsl`**: the old hard `if (ReticleTouched(uv)) return originalColor;` early return
  is replaced with computing the pixel's blur result unconditionally, then blending it toward
  `originalColor` by `reveal` only for reticle-touched pixels. The explicit blend (not just relying
  on Prep's zeroed radius reaching a `coc <= 0.05` fast path) still matters even at `reveal=1`:
  `ViewmodelDoFDilate.hlsl`'s max-filter dilation can pull a nonzero CoC from a neighboring
  non-reticle pixel back into this exact texel despite Prep zeroing this pixel's own radius, so the
  explicit override is what actually guarantees "always sharp" at full reveal.
- Debug-visualize mode 4 (reticle diff mask) is unaffected — it visualizes the mask's raw geometry,
  not the reveal blend, so it always shows the mask's full configured footprint regardless of
  `reveal`.

`reveal` is `1.f` (today's always-fully-protected behavior) whenever the toggle is off, so leaving
`kReticleRefocusEnabled = false` reproduces the pre-existing behavior exactly.

### KNOWN LIMITATION: reticle mask incompatible with MagnaScopes' "Automatic STS Scopes" (not yet solved)

(A separate MagnaScopes incompatibility, in the general UI mask rather than the reticle mask
specifically, is documented further below and IS resolved — see "RESOLVED: UI mask replaced with
`UI::ImageSpace_RenderMenus` before/after diff".)

The reticle exclusion mask identifies "the reticle draw call" by GPU vertex/index-buffer identity
(`HookedDrawIndexed` matching `s_reticleBufferIdentities`, collected once per frame from the scene's
own `ReticleNode`/`Reticle:0` subtree — see that code's own top-of-section comment for why this
technique replaced an earlier, crash-prone geometric approach), then diffs that draw's own
before/after render-target snapshot to find exactly which pixels it touched. This works correctly for
the ordinary case (with or without a scope mod that doesn't redirect the draw), but is currently
**incompatible with DCCStudios/MagnaScopes' "Automatic STS Scopes" option**: with that feature active,
the reticle goes unprotected from blur (visibly rendering underneath the MagnaScopes-drawn reticle),
confirmed as still broken as of this writing.

**Root cause, confirmed by reading MagnaScopes' own source** (`DCCStudios/MagnaScopes`,
`src/hooking.cpp`) rather than inferred from symptoms: MagnaScopes' own `DrawIndexedHook` intercepts
the reticle's real `DrawIndexed` call BEFORE calling down the hook chain, and on a match calls
`BeginAutomaticSTSReticleLayerCapture`, which **rebinds the render target to a private, isolated
capture texture** (`mAutomaticSTSReticleLayerTexture`, plus a second "white" coverage-mask variant) —
same resolution as the real scene target, but a genuinely different resource — before letting the
draw actually happen. By the time this file's own `HookedDrawIndexed` ever sees the call, the render
target has ALREADY been switched to MagnaScopes' private texture, so every identity-matched capture
this file takes is diffing an off-screen texture that gets composited back onto the real screen
later via an *unrelated* draw call (`CompositeAutomaticSTSReticleLayer`, a generic full-screen
triangle sampling that captured texture — or, in MagnaScopes' newer non-legacy pipeline, the
structurally equivalent `RenderToReticleTextureNew`/`mRTShaderResourceView` step) — a draw that can
never match `s_reticleBufferIdentities` at all, since it doesn't use the reticle's own mesh buffers.
This also explains why disabling Automatic STS Scopes fixes it (MagnaScopes then never redirects the
draw at all) and why iron sights are unaffected (no `ReticleNode` → the mechanism never engages).

**Four attempted fixes, in order, all confirmed wrong by real in-game testing — recorded here so none
of them get tried again without new evidence:**

1. **Prefer the temporally-last identity-matched draw each frame**, on the theory that whichever draw
   is last is the one actually composited on top. Produced a full-white mask: the diff window still
   spanned from the very first identity-matched draw's `pre` (captured long before MagnaScopes' own
   intervening lens-compositing sequence) to the last draw's `post`, reading almost the entire frame
   as "touched."
2. **Track render-target-rebind "generations" with a fixed gap threshold**, restarting the diff window
   only after a large-enough gap. Produced a full-black mask: real captured log data showed MagnaScopes
   issues several closely-spaced identity-matched draws per frame (small gaps, correctly unioned) —
   but the very last of them turned out to be an incidental, visually-inert capture, not the real one,
   so "always prefer last" (even gap-aware) still picked the wrong draw.
3. **Classify each match by comparing its render target against a "confirmed main scene color"
   resource**, tracked via `HookedOMSetRenderTargets`, diffing directly on a match and only tracking a
   "composite candidate" (via a new `PSSetShaderResources` hook watching for that candidate being
   sampled back in later) on a mismatch. Verified structurally sound against MagnaScopes' source (the
   private layer texture only ever gets consumed via a later `PSSetShaderResources` bind, exactly as
   this design expected) — but every way of establishing "confirmed main scene color" broke on real
   hardware: updating it on every dimension-matching depth-buffer bind let MagnaScopes' own redirect
   (which deliberately reuses the same real depth buffer while swapping color) silently corrupt the
   tracked value; only updating it when the depth resource itself changed then broke the plain,
   no-scope-mod case, because the game apparently rotates between more than one legitimate color
   buffer bound against the same long-lived depth buffer across frames; locking to only the first
   dimension-matching bind of each frame (re-learned fresh every frame) *still* didn't restore the
   plain case — meaning the underlying assumption that "the first dimension-matching bind of the frame
   is always the correct one, before any reticle drawing" does not hold for this engine's actual render
   sequence, for reasons not yet isolated.

**Current state: reverted entirely to the plain, single-technique mechanism** (`HookedDrawIndexed`
just diffs whichever identity-matched draw it sees directly — first `pre` this frame, every match
recaptures `post` — no classification, no composite-detection, no extra hooks). This is the same
mechanism proven correct for every case except MagnaScopes' Automatic STS Scopes, and is the safe
baseline: it does not regress the ordinary case the way each attempted fix above did.

**A fifth fix has been implemented, pending in-game confirmation** (not yet declared resolved — three
of the four attempts above each looked sound and still failed real testing, so this section stays
open until confirmed the same way). Unlike the previous four, this one is grounded in two things none
of the earlier attempts had: a live RenderDoc capture of the actual bind sequence (confirmed the
composite draw's own output render target's parent resource IS the swapchain backbuffer, and that its
callstack — `HookedDrawIndexed`'s NOT-a-match branch — proves buffer-identity matching was never going
to catch it, since MagnaScopes rewrites the reticle's vertex/index buffers for this draw), and a direct
read of MagnaScopes' own source (`DCCStudios/MagnaScopes`, `hooking.cpp` + `ScopeEffect_PS.hlsl`)
confirming its actual mechanism: capture into a private texture pair (`mAutomaticSTSReticleLayerTexture`
+ a "white" companion), then read that SAME pair back later as pixel-shader inputs in whichever
composite draw is active for the current pipeline (`CompositeAutomaticSTSReticleLayer` for legacy,
`ScopeEffect_PS`'s `tBACKBUFFER`/`ReticleTex` sampling for the new pipeline) — always together, always
read back, in every path examined.

**The fix**: `s_reticleRedirectResource` (`ViewmodelDoFShader.cpp`) remembers exactly which GPU
resource the identity-matched capture wrote to this frame. A new hook on
`ID3D11DeviceContext::PSSetShaderResources` (`HookedPSSetShaderResources`, vtable slot 8, MinHook —
same technique as `DrawIndexed`'s own hook, on the theory that any hot D3D11 entry point could see the
same overlay-software interference documented below, not because of any confirmed evidence for this
specific one) watches for ANY later draw reading that exact resource back as a shader input, regardless
of slot, name, or which pipeline variant MagnaScopes is running. When found, `HookedDrawIndexed` (a new
branch, checked before the existing identity-match logic) snapshots THAT draw's own render target
before/after into a separate `s_reticleComposePreTex`/`PostTex` pair, and `RenderFrame` prefers that
capture over the identity-matched one whenever it was found. This is narrower than any of the four
failed attempts — it tracks one already-known, concrete resource identity per frame rather than trying
to infer a generic "confirmed main scene color" — and is a no-op in the ordinary, non-MagnaScopes case
(nothing ever reads the real reticle target back that way), so it can't regress the plain case the
earlier attempts each broke in a different way.

**Debug overlay**: a new "MagnaScopes redirect composite draw found" flag (`reticleComposeDrawFound`)
next to the existing reticle-mask flags — should read YES whenever Automatic STS Scopes is active and
the fix engaged.

**First real-world test confirmed the fix works for MagnaScopes, but also surfaced a genuine
regression in the PLAIN (non-MagnaScopes) case** — the reticle mask went all-white, killing the blur
entirely for ordinary scoped/iron-sighted weapons. Root cause: the claim above ("a no-op in the
ordinary, non-redirected case") was wrong. In the plain case, `s_reticleRedirectResource` is just the
frame's genuine main scene color — and other unrelated systems (screen-space reflections, glass/water
refraction, any post-process reading scene color) can very plausibly sample that same resource later
in the same frame, which `HookedPSSetShaderResources` then misidentified as MagnaScopes reading back
its redirect. **Fix**: `HookedDrawIndexed`'s `s_reticleComposePending` branch now additionally requires
the candidate draw's render target to be literally the swapchain's own backbuffer resource (via
`IDXGISwapChain::GetBuffer(0, ...)` pointer-identity comparison) before accepting it as the real
composite — confirmed via RenderDoc that both of MagnaScopes' real composite paths write there, and a
plain mid-frame effects pass reading scene color essentially never does. This is what actually makes
the mechanism a no-op in the plain case, not the resource-tracking by itself. Still pending in-game
re-confirmation of both cases together.

### RESOLVED SEPARATE BUG: `HookedDrawIndexed` never fired at all in some environments

Same bug as "RESOLVED SEPARATE BUG: `DrawIndexed` hook silently reverted on some machines" further
up this section — see there for the full root cause and fix (persistent vtable-slot overwrite
silently reverted by overlay/capture software; fixed by switching to a MinHook function-body patch).
At the time this was diagnosed, the now-removed `BSImagespaceShaderHUDGlassCopy::Render` vtable
hook (see the next section) used the same vtable-write technique and carried the identical latent
fragility, though it was never itself reported broken this way.

### RESOLVED: UI mask replaced with `UI::ImageSpace_RenderMenus` before/after diff

The reticle-mask MagnaScopes incompatibility above is a separate, still-open problem — this section
covers a DIFFERENT MagnaScopes incompatibility that was in the file's general UI-exclusion mechanism
(not the reticle-specific one), now fixed.

**Symptom, as originally reported:** with DCCStudios/MagnaScopes' "Automatic STS Scopes" active, its
scope-disc composite (the magnified view MagnaScopes draws over the scope lens) got masked OUT of the
blur — i.e. treated as "UI touched, don't blur" — when it isn't UI at all. Toggling Automatic STS
Scopes off restored correct behavior, and non-scoped weapons were unaffected.

**Root cause, confirmed via a live RenderDoc capture this session** (`f4se_loader.exe` direct-launched
with "Hook into Children", `GunsAreHeavy.pdb` and a genuine, GUID-verified `Fallout4.pdb` both
resolved for readable callstacks): the file's UI mask used to work by capturing a "pre-UI" snapshot of
render target 0 at `DrawWorld::Render_UI`'s tail, then — at Present time — diffing that snapshot
against the actual, fully-composited backbuffer; anywhere the two differed was assumed to be "UI" and
protected from blur. The capture confirmed MagnaScopes' scope-disc composite draw (`DrawIndexed`,
callstack rooted in `MagnaScope.dll`) writes DIRECTLY to the swapchain backbuffer (`Render Target View
40500`'s parent resource is `Swapchain Image 35`, confirmed via RenderDoc's Resource Inspector) at an
event ID *after* the pre-UI snapshot's own `CopyResource` call in the same frame. The diff mechanism
has no way to distinguish "real UI drew here" from "literally anything drew here after this
timestamp" — MagnaScopes' composite falls in the same timing window real UI is expected to occupy, so
it got misclassified the same way real UI would. This was a genuine architectural weakness of the
pre-UI/Present *timing* diff, not a bug specific to MagnaScopes — any other mod's D3D11 work landing
in that same window would trigger the identical false positive.

**Same capture also caught an unrelated, independent bug**: the file's second UI-detection signal
(`UILayer`, reading whatever `BSImagespaceShaderHUDGlassCopy::Render` bound as its own pixel-shader
input, added specifically because the pre-UI/Present diff missed always-on HUD entirely) was showing
"traced" artifacts — multiple simultaneous compass ticks and quest-marker icons from camera positions
hundreds-to-thousands of frames in the past, all in one single frame's capture. Consistent with reading
whatever ambient content happened to sit in a shared scene-color resource at one sample point, not a
genuine per-frame delta. (Ruled out: GPU frame-generation/upscaler ghosting — that class of artifact
trails by single-digit frames, not hundreds-to-thousands.)

**Fix: replaced BOTH mechanisms with one genuine before/after diff**, mirroring the same
"identify the actual draw, snapshot its own render target before and after" principle the reticle
mask (`HookedDrawIndexed`, above) already used successfully. Ghidra RE this session (`Real_Fallout4`
project, named symbols) found the real engine function that composites gameplay Scaleform UI:
`UI::ImageSpace_RenderMenus` (REL::ID 337550 / offset `0x20438F0`), called from
`Interface3D::Renderer::RenderPrepassesAndMenus`. Confirmed via disassembly of its one real call site
to be a non-static `UI` member taking three real register args (RCX=`RE::UI*`, RDX=`BSFixedString*`
naming the calling `Interface3D::Renderer`, R8B=`bool`) — NOT the no-arg shape `Render_UI`/
`Render_PreUI` use; getting this wrong would have been a crash, not a logic bug.

This single function fires **once per enabled renderer per pass**, not once per frame — confirmed via
real F4SE debug-log output from one full play session (ADS, Pipboy, HUD all exercised): four distinct
renderer names appeared (`FlatScreenModel`, `BackgroundScreenModel`, `HUDScreenModel`, `PipboyMenu`).
Critically, `FlatScreenModel`/`BackgroundScreenModel`/`HUDScreenModel` all shared the exact same render
target (matching the swapchain backbuffer's own 1920x1080 dimensions in that session), while
`PipboyMenu` rendered to its own separate, smaller offscreen target (876x700) — matching the function's
own decompiled body, which does NOT call `UI::ScreenSpace_SetRenderTarget` the way the *other*
menu-stack compositor, `UI::ScreenSpace_RenderMenus` (REL::ID 230711 / offset `0x2043A80`, also found
this session but deliberately NOT hooked — see below), does; it composites into whatever target its
caller already bound for that specific renderer.

`HookedImageSpaceRenderMenus` (`ViewmodelDoFShader.cpp`) therefore filters by comparing the resolved
render target's dimensions against the swapchain's own backbuffer size — no renderer-name string
matching needed at all, which naturally includes Flat/Background/HUDScreenModel and excludes
PipboyMenu, and stays robust to other HUD mods/replacers registering additional same-target renderers
under different names. The first matching call each frame captures "pre" (before any of this frame's
real gameplay UI compositing began); every matching call re-captures "post" (last write wins), so the
pair brackets the union of everything drawn across however many renderers/calls happened that frame.
Only ever reads render-target state via plain, read-only `OMGetRenderTargets` calls, both before and
after letting the original run — never `BSGraphics::RenderTargetManager::SetCurrentRenderTarget` with
an unvalidated index, which is what actually crashed once before (see the "RESOLVED SEPARATE BUG"
section above `BindMainSceneColorTarget`'s own retirement) — so even an imprecise read here degrades
to a slightly-wrong mask, never a crash.

**Deliberately out of scope: `UI::ScreenSpace_RenderMenus`** (the console/Pipboy-adjacent menu-stack
compositor) was found and fully characterized this session but never wired up — this project's owner
explicitly does not want the console protected from blur, and Pipboy in FO4 renders as arm-mounted
Interface3D geometry rather than a screen-space overlay this mechanism could meaningfully protect
anyway. If a future need arises to also bracket that function, its signature and call-site behavior
are already documented in this session's investigation (not repeated here since unused) — the same
before/after-diff pattern above would apply directly.

**Removed entirely as a result**: `BindMainSceneColorTarget`, the `DrawWorld::Render_UI` MinHook +
`CapturePreUISceneColor`, and the `BSImagespaceShaderHUDGlassCopy::Render` vtable hook +
`HookedRenderHUDGlassCopy` — all superseded, all dead code once the replacement was wired in. See
`ViewmodelDoFShader.cpp`'s retired-mechanisms comment (above `ResolveReticleNode`) for what's still
worth remembering from `BindMainSceneColorTarget`'s history even though the function itself is gone
(don't call `SetCurrentRenderTarget` with an unvalidated index — confirmed to crash once).

---

## Known gaps (owner-confirmed, not derivable from code)

- **`LoweringBlock.cpp`** — an earlier reactive correction via `GetGraphVariable` was disabled
  due to unspecified stability issues and is not expected to return. The source comment
  referencing it should be removed rather than preserved/expanded — there's no recoverable
  detail behind it.
- **`FatigueOscillator.cpp`** — the `// RESTORED: Proper blend logic.` comment refers to a
  prior loss of the blend-factor logic that caused visible snaps transitioning between ADS and
  hip-fire (the oscillator's magnitude differs between those states, so losing the blend meant
  jumping directly between magnitudes instead of interpolating). Not confirmed with certainty
  by the project owner, but understood as the likely cause — worth a short inline note plus
  this entry rather than the bare "RESTORED" comment.
- **`RaiseSuppression.cpp`** — the movement-reversal detector's thresholds (0.5 "pure axis"
  magnitude, 0.2 cross-axis tolerance, -0.1 sign-flip product threshold) are genuinely
  arbitrary values arrived at through playtesting, not derived from any formula or spec. They
  happened to produce the desired reversal-detection behavior and were never revisited. The
  effect of retuning them is unknown even to the project owner — treat as empirically-tuned
  magic constants, not as values with a deeper rationale to recover.
