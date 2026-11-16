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

## LeanPositioning (`src/LeanPositioning.h`, `src/LeanPositioning.cpp`)

Weapon pose repositioning for Uneducated Shooter's lean feature — reads that mod's own smoothed
lean roll (`CameraHooks::GetSmoothedLeanRollRad()`) and applies a configurable roll/pitch/yaw +
translate offset scaled by lean factor, faded out during ADS via a damped spring so it doesn't
snap when transitioning into/out of sights. The "Right"-named maxima apply at positive `s_factor`
(the visual LEFT lean), the "Left"-named maxima at negative `s_factor` (visual right lean) — see
round 2 below. Right values are the exact
negative of their Left counterpart wherever an axis is actually used (Roll, TransX); Pitch/Yaw/
TransY/TransZ default to 0 on both sides.

### TunableRegistry conversion (2026-09-26)

All tuning constants converted: `kEnabled`, a mutually-exclusive `Simulate Lean Left`/`Simulate
Lean Right` toggle pair (`SyncSimLean`, same forward-decl idiom as `FatigueOscillator::
SyncSimApRatio`) forcing the PRE-FADE lean input to ±1.0 directly in `Tick()` — ADS fade/proximity
fade/relaxed fade all still apply naturally on top, so the preview behaves exactly like a real
lean under whatever other state happens to be active, rather than bypassing those fades entirely
— the 4 non-paired Core sliders, and the 6 Left/Right lean-maxima pairs (MaxRoll/Pitch/Yaw,
TransX/Y/Z). See `ARCHITECTURE.md#TunableRegistry`'s "Left/Right float pair rendering" entry for
the new `Entry::pairedFloatKey` mechanism this last group needed — a genuinely new widget shape
(two-column Left/Right `SliderFloat` pair sharing one label/description, each with its own
independent Reset button), not just a converted constant. No page-close release safety net
needed — the simulate toggles force a value directly in `Tick()` rather than injecting any real
synthetic input, same reasoning as `CrouchLower`/`FatigueOscillator`'s own simulate toggles. Both
builds clean; not yet committed or in-game tested.

### Post-ship fixes, round 1 (2026-09-26)

1. **Simulate Lean Left/Right were backwards in-game.** `GetNodeContribution`'s `s_factor >= 0`
   branch is NAMED for the "Right" constants, so the simulate toggles were originally wired to
   match that naming (`kSimLeanRight` → `leanInput = +1`, `kSimLeanLeft` → `-1`) — but the user
   confirmed in-game that driving `leanInput` positive from "Simulate Lean Right" produced a
   visual LEFT lean. Swapped which toggle drives which sign in `Tick()` (`kSimLeanLeft` → `+1`,
   `kSimLeanRight` → `-1`) so the two now match what's actually seen, without touching
   `GetNodeContribution`'s own branch or renaming any constant — the "Right"-named constants
   apparently already produce the visually-left pose, an existing naming/sign mismatch that
   predates this conversion and was only directly testable for the first time once these simulate
   toggles existed.
2. **Added a "Lock Left/Right Values" toggle** (`kLockLeftRight`, Core group, persisted — not a
   simulate/debug toggle — default on, since every shipped default already assumes a mirrored
   pair). When on, editing either side of any of the 6 Left/Right pairs pushes the exact negative
   onto the other side (`SyncLeanPair`, a new `LeanAxis`-keyed forward-declared function — same
   forward-decl-before-both-objects-exist idiom as `SyncSimLean`, needed because a Left entry's
   own `onChanged` can't name its Right sibling directly, declared later in the same header; both
   sides instead call through this shared function, defined in `LeanPositioning.cpp` where the
   whole header is already fully visible regardless of declaration order). Direct `.value`
   assignment, not `setNumeric`, so the sibling's own `onChanged` doesn't re-fire back through
   `SyncLeanPair`. Safe against clamping: every pair uses a symmetric min/max range, so negating a
   valid value can never push the sibling out of its own bounds.

### Post-ship fixes, round 2 (2026-09-26)

1. **Lock toggle moved.** `kLockLeftRight` originally sat with the other Core toggles near
   `Enabled` — moved to declare directly above the Left/Right pairs it governs instead (display
   order follows declaration order), so its effect on the sliders immediately below is visually
   obvious rather than needing to scroll back up to find it.
2. **A vector-drawn lock glyph was tried, then reverted the same day.** A custom padlock icon
   (`Entry::lockIcon`/`TunableSpec<bool>::lockIcon`, `F4SEMenuFrameworkIntegration.cpp::
   DrawLockIcon`) was built and shipped, then the user decided it wasn't worth the added
   complexity for a single checkbox and asked for it back out. Fully removed — the `lockIcon`
   field, `DrawLockIcon`, and its call site in `RenderEntry`'s `kBool` case are all gone; `Lock
   Left/Right Values` renders as a plain checkbox. If a future toggle wants this treatment again,
   it would need to be rebuilt from scratch (not left as unused dead code).
3. **The Left/Right UI columns were wired to the wrong physical constants — a mismatch that
   predates this whole conversion, only now directly testable.** The user found, testing the new
   sliders, that the column labeled "Left" actually controlled the pose that looks like leaning
   RIGHT, and vice versa. Root cause: `GetNodeContribution`'s `s_factor >= 0` branch — which reads
   the "Right"-named constants — is the branch that produces the visual LEAN LEFT pose (and the
   `else`/"Left"-named branch produces visual lean right). This is independent of, and predates,
   the round-1 Simulate-toggle sign fix above; fixing `GetNodeContribution`'s branch bodies (or
   the toggle mapping) directly would have re-risked breaking that already-confirmed-correct
   Simulate-toggle behavior, since both together determine what's visually correct and neither
   alone tracks which UI column a value is edited from. **Fix applied purely at the pairing
   level, touching neither `GetNodeContribution` nor `Tick()`**: for all 6 pairs, moved
   `.pairedFloatKey` (and the real, shared `.description`) from the `kLeftMaxXxx`/`kLeftTransX/Y/Z`
   declaration onto the `kRightMaxXxx`/`kRightTransX/Y/Z` one instead — making the "Right"-named
   variable the primary/LEFT-UI-column entry (since it's the one that actually feeds the Lean-Left
   branch) and the "Left"-named variable the hidden sibling/RIGHT-UI-column entry. No default
   value, `GetNodeContribution` branch, or `Tick()` sign changed — only which declaration owns the
   pairing metadata, so the LEFT UI column now edits whatever value actually produces a visual
   left lean, matching user expectation, while every other already-correct behavior (real
   gameplay lean, both Simulate toggles) is provably untouched.

Both builds clean; not yet committed or in-game tested.

---

## LimbPainOverride (`src/LimbPainOverride.h`, `src/LimbPainOverride.cpp`)

Masks arm/leg condition scaling while MAIM Redux's `Effect_Painkillers` is active (also applied
by the POTOWAMP MAIM patch — same effect, one check covers both). `Install()` resolves the effect
form by scanning the data handler's small/standard file collections for a loaded `MAIM.esp`;
`Tick()`/`IsActive()` are already safe no-ops whenever that resolution fails (`s_painkillerEffect`
stays null), independent of the menu toggle below.

### TunableRegistry conversion (2026-09-27)

`kEnabled` converted to a single `GAHTunable<bool>` living on the shared "Miscellaneous" page
(alongside `Misc.h`'s own button) rather than getting its own page — this is one toggle, not a
whole feature. Deliberately NOT keyed `"Enabled"`: `F4SEMenuFrameworkIntegration.cpp`'s
`RenderPage` auto-detects a page's OWN key-`"Enabled"` entry as that PAGE's master switch and
grays out every other entry on it — naming this one `"Enabled"` would have made it Miscellaneous'
page-wide master, incorrectly graying out `Misc.h`'s "Disable All Simulation Toggles" button too.
Keyed `LimbPainOverrideEnabled` instead.

Grayed out automatically (`.isEnabled`) whenever MAIM isn't in the load order, via a new
`IsMaimPresent()` accessor (`s_painkillerEffect != nullptr`), with a `Severity::kWarning` Notice
("MAIM is not in your load order") set once from `Install()` right after form resolution — MAIM's
presence can't change mid-session, so there's no need to re-check per-frame or wire an `onChanged`
for it, unlike most `Notice` usage elsewhere which reacts to a live value changing.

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
- **ADS blend** — `kBodycamInADS` ("Use Bodycam-style in ADS") blends a Conventional base mode
  toward Bodycam's feel while aiming via `s_bodycamBlendWeight`, a critically-damped 0..1 spring
  (same idiom as the ADS-fade spring below). Both branches tick in parallel whenever the blend is
  armed, even at w=0, so Bodycam's delay buffers are already warm when ADS starts. Blend targets are
  computed from each branch's own state (Conventional positive-sign, Bodycam negated-sign — see
  "Sign conventions") rather than lerped as raw values.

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
noise into visible position jitter. The raw offset is built from unfiltered angle deltas
(`s_unwrappedYaw/Pitch`), not from `velocitySmoothingTau`'s smoothed velocity (which only feeds
roll and the stiffness-velocity signal), so smoothing it at the source would also delay the world
camera's hold gap. Instead `GetNodeContribution`'s Bodycam-facing yaw/pitch gets
its own critically-damped spring (`viewmodelSmoothingK`) — a 2nd-order filter attenuates
high-frequency noise more steeply per unit of delay than the shared 1-pole EMA, with no effect
on the world camera.

### Why the ADS-fade and ADS-blend-weight are dedicated springs

Both `s_adsFade` and `s_bodycamBlendWeight` use a critically-damped spring toward a binary
target, independent of the main lag spring's own (weight/fatigue-scaled, variable) stiffness —
an instant step would make the ADS transition speed depend on whatever the main spring
happened to be tuned to. The dedicated spring guarantees the same ~0.35s settle regardless of
build. (`LeanPositioning` uses the identical pattern with its own `kAdsFadeSpringK`, default 50.)

### Why Bodycam uses Agility, Conventional uses Strength

Bodycam moves the real world camera on a simulated handheld-rig delay, reading as a dexterity
trait, so its SPECIAL scaling substitutes Agility for Strength; Conventional's illusion-only
lag keeps using Strength. Bodycam's armor term also reads TOTAL armor weight
(`GetTotalArmorWeightLerp`) where Conventional reads arm-armor weight. Every other driver is
identical between modes except combat pressure's shape (below).

### Why combat pressure flips sign between modes

Combat pressure is a PENALTY in Conventional (more sway, softer spring — reads as "shaky under
pressure" for an illusion-only effect) but a BONUS in Bodycam (less swing, stiffer spring — a
character-driven camera reading as focused/agile under fire instead).

### Why stiffness gets a velocity-driven driver (Bodycam-only)

Bodycam's premise is a handheld rig reacting to how it's moved, not just to build/loadout — so
its spring should settle sluggishly after a slow drift but snap back quickly after a fast
whip-pan. Unlike every other stiffness driver in this file, this one is **baseline-at-reference**
rather than penalty/bonus-from-1.0: `springK`/`pitchSpringK`/`rollSpringK` are defined to already
be the correct stiffness at `velocityStiffnessRefSpeed`, and slower input is what gets penalized —
"baseline is a normal turn, sluggish below it" rather than "baseline is a slow turn, snappier
above it" (the latter would make ordinary play feel undertuned).

`GetBodycamStiffnessScale` computes `velocityLerp = InverseLerp(0, velocityStiffnessRefSpeed,
s_velMagSmoothed)` (a dedicated filtered signal — see below), reshapes it with
`pow(velocityLerp, stiffVelocityCurveExp)`, and lerps between `velocityStiffnessFloor` and `1.0` —
not the `LinearPenaltyKMult` shape every other stiffness driver uses, since that shape's hard
`max()` clamp reads as an on/off switch at the very low floor (`0.02`) this driver needs (see
below). It's Bodycam-only by the same convention as `inputDelay`/`rollGain`/`viewmodelSmoothingK`/
`rollSpringK` — no `kConventionalX` constant exists for these fields at all.

**Deliberately excluded from `rollSpringK`.** Unlike every other stiffness driver (which folds
into the composite `ScaleBreakdown::total` applied uniformly to yaw/pitch/roll), `velocityMult`
only multiplies into `effectiveK`/`effectivePitchK`. Roll is a rate-driven spring gated on yaw
velocity through its own `rollGain`/`maxRollAngle`; gating its stiffness on the same velocity
signal would double up on that existing gain relationship rather than adding anything new.

### Why this driver uses a pow-curve, not `LinearPenaltyKMult` (`stiffVelocityCurveExp`)

`LinearPenaltyKMult(x, frac, floor) = max(floor, 1 - frac*x)` has a hard clamp: reaching a
genuinely low floor (`0.02`) requires `frac` near `1.0`, at which point the clamp engages across
most of the velocity range — stiffness sits pinned at the floor until a narrow band near
`velocityStiffnessRefSpeed`, then ramps sharply. That reads as an on/off switch, not a graduated
settle-speed feel.

The fix: `velocityMult = Lerp(floor, 1.0, pow(velocityLerp, stiffVelocityCurveExp))` is continuous
and monotonic across the whole `[0,1]` range — no floor plateau to switch out of.
`stiffVelocityCurveExp` (default `2.0`) grades the curve: `>1` eases in (stays near the floor
through slow/mid speed, ramps near `refSpeed`); `<1` eases out; `1.0` is a straight lerp. Tunable
live via the overlay's "Stiff Velocity Curve Exponent" slider.

### Why the stiffness-velocity signal needs its own filter (`s_velMagSmoothed`)

Feeding `hypot(s_yawVelSmoothed, s_pitchVelSmoothed)` — the same signal `Tick()` computes for the
rotation-spring *targets* — straight into the velocity-stiffness driver produced an "on-off"
snap-to-zero feel instead of a smooth settle. Root cause: `velocitySmoothingTau` defaults to
`0.001f`, so that signal is effectively unfiltered every frame. That's fine as a spring *target*
(the spring's own integration smooths it) but not as a *coefficient* inside that same integration
— `IntegrateAxis`'s `accel = k*(target-offset) - c*velocity` assumes `k`/`c` are quasi-static
across a step, so a brief uptick in raw look speed mid-release spiked `K` for a single frame,
snapping the offset toward zero instead of decaying along the tuned curve.

A single shared, slower tau (tested from `0.05f` to `0.15f`) couldn't resolve this: slow enough to
avoid the K-spike also means too slow for a short, fast look flick to ever reach its true peak
before it ends, so `effectiveK` never reaches the "baseline at ref speed" a fast turn is supposed
to produce; fast enough to track the flick reintroduces the spike. Attack and release pull in
opposite directions and can't share one tau.

**Fix:** an asymmetric attack/release filter — the same idiom the pos/neg hold envelopes use
(`kHoldAttackTau`). `velocityStiffnessAttackTau` (`0.03f`, fast) applies while speed is rising;
`velocityStiffnessReleaseTau` (`0.15f`, slow) while it's falling, so noise/deceleration can't yank
`K` down abruptly mid-integration. Updated once per `Tick()` in the Bodycam branch before
`GetBodycamStiffnessScale` reads it.

### Sign conventions

`MathUtils::GetCameraRotationMatrix(roll, pitch, yaw)` takes params in that order, not
alphabetically. In `GetStanceLagContribution`, the Bodycam yaw/pitch args are *negated*
relative to `GetNodeContribution`'s Conventional sign: composed onto the viewmodel-only camera
(weapon untouched), a sign reads as "the weapon lags" by contrast; composed directly onto the
world camera via the stance proxy with nothing to contrast against, the same sign instead
reads as "the world overshoots" — negating makes it undershoot (lag) instead, the intended
feel. Roll is unaffected by this flip.

### TunableRegistry conversion (2026-09-29)

All constants converted to `TunableRegistry::GAHTunable<T>` (see `## TunableRegistry`). Notes
specific to this conversion, beyond the standard pattern:

- **Mode is now a `Kind::kSwitch` widget** (`kUseBodycamMode`, two side-by-side buttons —
  "Conventional"/"Bodycam-style" — rather than a bool checkbox), and `kBodycamInADS` is a
  regular toggle grayed out BY `kUseBodycamMode` (the switch itself is never grayed, so it stays
  meaningful even with ADS-blend armed). Conventional-group entries use
  `.isEnabled = [] { return !kUseBodycamMode.value; }`; Bodycam-group entries use
  `.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; }`; `kBodycamInADS`
  itself is gated `.isEnabled = [] { return !kUseBodycamMode.value; }` (native Bodycam mode
  always uses Bodycam's own tunables, so the ADS-blend toggle is meaningless there).
- **Behavior change: the ADS blend now reads live Bodycam tunables, not fixed defaults.**
  Previously the blend simulation always used a hardcoded `kBodycamDefaults` struct regardless
  of whether the user was tuning Bodycam values live (`Params`/`s_params`/`kBodycamDefaults`
  are retired entirely). Since Bodycam's tunables are independently persistent and editable
  even while base mode is Conventional (per the gray-out rule above), the blend simulation now
  reads the exact same `kBodycam*` tunables used in native Bodycam mode — editing them changes
  the blend feel too, which is the expected behavior once they're user-facing sliders instead
  of an internal default struct.
- **Weapon/arm-armor split introduced for both Magnitude and Stiffness, both modes.** The old
  single `WeaponArmorWeightPenaltyFrac`-style driver is split into independent
  `WeaponWeightPenaltyFrac` / `ArmArmorWeightPenaltyFrac` tunables (each with its own Simulate
  toggle) in all four Scaling groups (Conventional Magnitude/Stiffness, Bodycam
  Magnitude/Stiffness), matching the isolation-pool pattern used elsewhere in this project
  (`ComputeConvMagInputs`/`ComputeConvStiffInputs`/`ComputeBodyMagInputs`/`ComputeBodyStiffInputs`
  in `LookInertia.cpp`). Despite the shared name, Bodycam's `ArmArmorWeightPenaltyFrac` is fed
  total armor weight (`GetTotalArmorWeightLerp`), not arm-armor weight.
- **`kBodycamRotGainDeg` is dead code, left in deliberately.** Bodycam derives its rotation
  target from the input-delay hold-gap (see "Why the pos/neg hold-envelope split" above), not
  from rotGain×velocity — this tunable (ported from the old `Params::rotGain` field, itself
  unused in the Bodycam `Tick()` branch) is carried through as a declared-but-unread tunable
  rather than silently dropped or silently wired in without confirming intent first.
- Safety-clamp `hardMin`/`hardMax` applied per the audit methodology in `## TunableRegistry`'s
  "Slider range vs. safety clamp" entry: `hardMin=0` on all spring K/ damping fields and on
  `MaxAngle`/`MaxRollAngle` clamp-bound fields; `hardMin=0.01` on the `VelocityStiffnessRefSpeed`
  denominator. The tau fields and `StiffVelocityCurveExp` carry no `hardMin` — `Tick()` guards them
  inline (`max(tau, 0.001f)`, `max(exp, 0.01f)`); fracs consumed through `LinearPenaltyKMult` left
  unbounded, fracs consumed through the raw unguarded `(1 - frac*x)`/`(1 + frac*x)` shapes get
  `hardMax=1`/`hardMin=-1` respectively (checked per tunable against the actual `.cpp` formula, not
  by name).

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

### Menu tunables, simulate toggles and the Shared Oscillator group

Page "Wet Shiver", groups Core / Shared Oscillator / Rain / Water / Scaling; the template this came
from is the source of truth for ranges and defaults.

- **No oscillator of its own.** Shiver amplitude adds into `AdrenalineJitter`'s `ampScale`, so the
  waveform (frequencies, modulation, max angles) and the post-fire suppression are Adrenaline
  Jitter's. The Shared Oscillator group shows those settings as `GAHTunableMirror` rows (see
  TunableRegistry): one value, saved once under "Adrenaline Jitter", editable from either page.
  `WetShiver.h` includes `AdrenalineJitter.h` so the sources register first. Both pages show a
  group note ("shake both together", `GAHGroupNote`) under the "Shared Oscillator" header. On
  Adrenaline Jitter that group holds the waveform rows plus the fire-suppression sims and
  min/max, so those were moved out of "Core" (which keeps the adrenaline-only rank/curve entries).
- **Simulate Maximum Shiver** makes `GetShiverAmp01()` return 1, bypassing the enable switch,
  wetness, power armor and Aquaboy/Aquagirl (same precedent as Adrenaline's sims). Every Scaling
  sim toggle turns it on.
- **Scaling sims use the isolation pool**: while any is on, the other factors read neutral
  (apRatio and armCond neutral = 1, the rest 0); Brace stays live. Inputs are overridden inside
  `ComputeShiverScale`, so the overlay and `AdrenalineJitter::Tick()` agree.
- **Rain/Water sims drive the real envelopes** (`IsExposedToRain()` returns true; `frac` = 1) so the
  grace, ramp and cooldown can be tuned. Power armor still blocks accumulation. The envelopes are
  in the co-save, so a simulated build-up cools down for real after the toggle is switched off —
  **Dry Off** (`WetShiver::DryOff()`) zeroes the state to re-test from dry.
- **Safety clamps by consumer.** Ramp and cooldown divide (`hardMin 0.01`). Graces are compared,
  not divided (`hardMin 0`); `TickGrace` clamps the soak to the live grace each tick so lowering
  the slider mid-soak can't strand it above the new top. Bonus fractions are `1 - frac*x`, so
  reductions are `0..1` (no negative amplitude); penalties are `1 + frac*x`, `hardMin 0` only.
  Endurance Relief is `0..1` for the same reason (`endScale >= 0`).
- **Left hardcoded:** the 5 s shelter-scan rebuild and 0.5 s containment recheck, and the
  Havok-to-game unit factor.

---

## FatigueOscillator (`src/FatigueOscillator.h`, `src/FatigueOscillator.cpp`)

Idle-sway oscillator: three independent roll/pitch/yaw oscillators, each with its own frequency,
breathing cycle and phase (see "Third independent oscillator" below), whose speed and amplitude are
driven by AP/stability, movement, stance, weight/arm condition, combat pressure, power armor, and
Sniper perk rank.

### `kBlendInSpeed` resolves a draw/switch pop-in, NOT an ADS↔hipfire snap

`s_blendFactor` ramps 0→1 at `kBlendInSpeed` units/sec and multiplies directly into the final sway
amplitude (`Tick()`). It's reset to `0.f` only in `Install()`/`Reset()` —
`InertiaUpdate::ResetWeaponSprings()` (which calls `FatigueOscillator::Reset()`) is invoked from
`AnimEventHook.cpp`'s `kEventSheatheEnd`/`kEventPipboyLightOff`/`kEventFastEquipSound`
(weapon-draw) handlers and the `"CameraOverrideStart"`/`"CameraOverrideStop"` handlers, plus one
engine-sheathe safety net in `InertiaUpdate.cpp` — **never** from the `kEventADSEnter`/
`kEventADSExit` handlers, which touch `FatigueSystem::SetADS`/`RaiseSuppression::SetADS`/
`ViewmodelDoFShader::OnADSEnter`/`OnADSExit` but never call `ResetWeaponSprings()`.

So the blend-in only ever plays out once, right after a weapon is drawn/switched (or a camera
override starts/stops) — it prevents the idle sway from popping to full amplitude the instant the
weapon comes up, not anything to do with entering or leaving ADS. `s_blendFactor` stays pinned at
`1.0f` through every subsequent ADS↔hipfire transition for the rest of that weapon's draw session;
whatever amplitude difference IS visible between ADS and hipfire comes from the OTHER multipliers
in `Tick()`'s amplitude formula (`FatigueSystem::GetAPRatio()`-driven `swayFactor`, `speedPenalty`,
`stanceMult`, etc. — several of these do respond to ADS-driven state changes elsewhere), not from
`s_blendFactor`/`kBlendInSpeed` at all. Confirmed 2026-09-19 by tracing every call site of
`FatigueOscillator::Reset()` — resolves the speculative "Known gaps" entry this file used to carry
(the inline comment claiming an ADS-related purpose was simply wrong, not a deliberately-vague
historical note worth preserving as a gap).

### TunableRegistry conversion (2026-09-19)

Converted onto `TunableRegistry::GAHTunable<T>` per [[project_tunable_registry_conversion]] — Core
(oscillator shape/speed: `kFreqRoll`/`kFreqPitch`/`kFreqYaw` (originally
`kFreqPrimary`/`kFreqSecond`)/`kBreathSpeedCalm`/
`kBreathSpeedExhausted`/`kMaxSwayRollDeg`/`PitchDeg`/`YawDeg`/`kSwayFloor`/`kBlendInSpeed`) and
Scaling (8 bonus/penalty fractions plus 3 mutually-exclusive Sniper perk rank fractions, each with
its own simulate toggle). `kPhaseOffset` (pi/2, the fixed roll/yaw phase gap of the original
two-frequency Lissajous) was deliberately left a plain `inline constexpr float` at the time, per
explicit user instruction; it was deleted entirely in the 2026-09-19 three-oscillator fix below.

**Core's simulate toggles are a mutually-EXCLUSIVE pair, not a mirrored-equal pair like
CrouchLower's Normal/Fast.** `kSimCalmState`/`kSimExhaustedState` force `apRatio` (which drives
breathing speed AND the box-vs-panting waveform warp via `GetBreathingPhase`) to `1.0f`/`0.0f`
respectively. Since Calm and Exhausted are opposite ends of the SAME value (not two independent
on/off states with a spring-selection side channel), the correct sync behavior is "turning one ON
forces the other OFF" (`SyncSimApRatio`, direct `.value` assignment on the sibling, same
avoid-re-triggering-onChanged idiom every other synced pair in this codebase uses) — not
mirrored-equal. Don't reuse `CrouchLower`'s exact sync shape unmodified for a future feature with
this "two extremes of one continuous value" shape; reuse the mutual-exclusion shape instead.

### Bug (2026-09-20): Simulate Exhausted State didn't affect sway magnitude, only breathing

The Calm/Exhausted simulate pair's `apRatio` only ever fed `speedMult`/`GetBreathingPhase()`
(breathing speed and box-vs-panting waveform). The sway-onset/magnitude term (`swayFactor`, in the
"Scaling" part of `Tick()`) read a SEPARATE, un-simulated call straight to `FatigueSystem::
GetAPRatio()` (formerly `GetStabilityFactor()`, before that got consolidated into `GetAPRatio()`
directly — see `ARCHITECTURE.md#FatigueSystem`). Result: turning on "Simulate Exhausted State" at
full real AP correctly slowed/changed the breathing waveform to panting-style, but `swayFactor`
still computed off the real (near-1.0) AP ratio, so the preview's sway MAGNITUDE stayed near its
floor — visibly smaller than real in-game exhaustion, where the AP ratio actually is near-empty and
both terms move together. This was a genuine, user-reported functional gap in the simulate
preview's coverage, not a stylistic choice (the "not part of that simulate pool" framing in an
earlier session's note was describing the bug, not defending it). Fixed by having `swayFactor` read
the SAME simulate-aware `apRatio` local already computed for breathing, instead of a second raw
call — "Simulate Exhausted State" now drives magnitude and breathing together, matching what real
0-AP gameplay actually looks like.

**Scaling's 11-member "anySim" ground-truth isolation pool is the largest so far**, and includes
THREE mutually-exclusive Sniper-rank toggles inside one larger OR'd pool — when isolating
`sniperMult` specifically, the logic is a small `if/else if` chain (rank1 → rank2 → rank3 → neutral
`1.0f` while any OTHER pool member is isolated → real `SniperStabilityMult()`), since `sniperMult`
is a single derived value from a `switch(rank)`, not a `lerp`-style raw signal that has an obvious
single "neutral" constant the way `weaponLerp`/`armCond`/etc. do.

**`GetStrengthSwayMult()` was refactored to delegate to a private `ComputeStrengthSwayMult(float
a_strLerp)`, so the public real-only API (also used by `DebugOverlay.cpp`'s SPECIAL summary table)
and `Tick()`'s own ground-truth-isolated `strLerp` share one formula instead of two copies that
could drift.** This is the general shape to reach for whenever a feature's public single-purpose
helper function (taking no override parameter) also needs a ground-truth-isolated variant inside
its own `Tick()` — extract the formula body into a parameterized private helper rather than
duplicating it or exposing the override parameter on the public API.

**New gotcha, first hit on this conversion: a `GAHTunable<T>` passed DIRECTLY (no surrounding
arithmetic) as a vararg to an ImGui `...`-style call (`ImGui::Text`, `ImGui::BulletText`, etc.)
does not implicitly convert via `operator T()`.** User-defined conversions are not applied to
arguments bound to a C-style `...` parameter — only default argument promotions are (per the
C++ standard's variadic-argument rules) — unlike a normal arithmetic expression (`1.f -
someTunable`) or aggregate-initializer-list context (both already perform the implicit conversion
correctly, since those are ordinary copy-initialization contexts, not `...` binding). Found in
`DebugOverlay.cpp`'s Fatigue Oscillator panel: `FatigueOscillator::kSwaySpeedPenaltyFrac` and
`FatigueOscillator::kSwayFloor` were passed straight into `ImGui::Text(fmt, ...)` calls that
predated conversion (when they were genuine `float`s) — fixed with an explicit
`static_cast<float>(...)` at each such call site. **How to apply to any future conversion**: after
converting a feature's constants, grep `DebugOverlay.cpp` (and any other `...`-style call site) for
every direct `FeatureName::kXxx` reference — any one passed as a bare vararg (not already inside
an arithmetic expression or brace-init list) needs an explicit `static_cast<float>`/`<int>`/etc.
wrapper. A release-only build won't catch this if the reference is inside a `GUNSAREHEAVY_OVERLAY`
block (`DebugOverlay.cpp` isn't compiled at all for the `release` preset) — always build `debug`
too before considering a conversion's build verification complete, not just for deploy-order
reasons.

### Redundant self-derived pivot-compensation translate removed (2026-09-19)

Testing the newly-exposed Max Roll/Pitch/Yaw sliders surfaced a genuinely confusing symptom: roll
oscillation visibly bled into pitch, pitch bled into yaw, and only yaw looked cleanly isolated on
its own axis. The rotation matrix itself (`GetCameraRotationMatrix(roll, pitch, yaw)`) checked out
under isolated-axis analysis — each parameter alone rotates about exactly the axis its name
implies, matching the "X=Fwd/Y=Up/Z=Right" convention `MathUtils.h` documents, and the call site
matched `CrouchLower`/`LeanPositioning`/`PitchLeveling`'s own usage exactly. The actual bug was in
`Tick()`'s TRANSLATE output, not the rotation: an old
`pivot(0,25,-8); translate = pivot - R*pivot` trick, computing a translate FROM the rotation
matrix so the sway would visually pivot around a point instead of spinning about the origin.

This was redundant — `swayRot` (this function's own rotation output) already flows into
`InertiaUpdate`'s `ComputeOrbitedRotationNoJitter` → `GetOrbitedRotation` →
`CameraHooks.cpp`'s `OrbitAroundPivot`, the SAME centralized mechanism `CrouchLower`'s,
`LeanPositioning`'s, and every other "orbited" system's rotation already gets pivoted around the
*real* weapon node through. None of those systems compute a translate from their own rotation —
they output pure rotation (translate zero, or an independently-configured offset unrelated to the
rotation matrix) and let the centralized orbit handle the "pivot instead of spin" effect. So
`FatigueOscillator`'s hand-rolled pivot was a SECOND, crude approximation stacked on top of the
correct one — a fixed LOCAL linearization against an arbitrary point, unrelated to the real
weapon-node geometry `OrbitAroundPivot` uses. Rotation composition isn't axis-separable that way,
so this local approximation doesn't decompose cleanly along roll/pitch/yaw — it cross-couples them
(roll's rotation, applied to a fixed local pivot, produces a translate with components that then
get misread visually as pitch motion, and so on). Yaw's pivot component along its own dominant
axis (`pivot.x = 0`, the Forward component) happens to be smallest, which is why yaw looked
"correctly isolated" while roll/pitch visibly weren't.

**Fix**: deleted the pivot-compensation block entirely; `Tick()` now outputs `a_outTranslate =
{0,0,0}`, matching `PitchLeveling`'s pure-rotation convention. Confirms the general lesson for any
future system needing a "rotate around a point, not the origin" visual effect in this codebase:
reach for the existing `OrbitAroundPivot`/orbited-rotation-family mechanism (see
`ARCHITECTURE.md#CameraHooks`'s "Camera-pivot vs. orbit rotation composition" entry) rather than
deriving a translate locally from the rotation matrix — a feature only needs to output pure
rotation and register in the orbited family (`ComputeOrbitedRotationNoJitter` in
`InertiaUpdate.cpp`) to get correct pivot behavior for free.

### Third independent oscillator — roll/pitch/yaw are three oscillators, not a Lissajous pair (2026-09-19)

With the pivot-translate bug fixed (above), the user could finally see each axis's motion cleanly
and confirmed roll/pitch/yaw are conceptually meant to be THREE independent oscillators, not the
two-frequency Lissajous figure the original implementation actually was. The original formula:

```cpp
s_currentRoll = amplitude * maxSwayRoll * std::sin(s_effectivePhase1);
s_currentPitch = amplitude * maxSwayPitch * std::sin(s_effectivePhase2);
s_currentYaw  = amplitude * maxSwayYaw * std::cos(s_effectivePhase1);
```

Roll and Yaw shared `s_effectivePhase1` (sin/cos of the SAME cycle, 90° apart — the actual
Lissajous figure-8 device `kPhaseOffset` existed to support), locking them into a fixed, correlated
elliptical relationship — turning up Roll's own amplitude didn't decouple its TIMING from Yaw's.
Pitch alone had its own independent `s_effectivePhase2`. The user's diagnosis matched exactly:
"one of the frequencies is used on two axes."

**Fix**: gave every axis its own fully independent frequency/cycle/phase/omega/drift-jitter state
(`kFreqRoll`/`kFreqPitch`/`kFreqYaw`, `s_rollCycle`/`s_pitchCycle`/`s_yawCycle`,
`s_rollPhase`/`s_pitchPhase`/`s_yawPhase`, `s_rollOmega`/`s_pitchOmega`/`s_yawOmega`) — same
`GetBreathingPhase`/`UpdateDrift` machinery, just three parallel instances instead of two. `Reset()`
now seeds all three cycles with independent random starting phases (mirroring the pre-existing
two-phase random seeding). `kPhaseOffset` — whose entire purpose was maintaining the roll/yaw
figure-8 relationship — became dead code once yaw moved to its own phase, and was deleted from
`FatigueOscillator.h` entirely (it had also been applied, inconsequentially, to pitch's phase
input — pitch was already fully independent via its own random-seeded cycle, so removing it changes
nothing observable there).

**Renamed the frequency tunables to per-axis names** (`kFreqPrimary`/`kFreqSecond` →
`kFreqRoll`/`kFreqPitch`, defaults unchanged at 0.52/0.31 at the time; new `kFreqYaw` defaulted to
0.40, range 0.01–2.00 matching the other two; shipped defaults are now 0.50/0.35/0.35 after the
in-game retune) per explicit user choice over keeping `kFreqPrimary`/ `kFreqSecond`/adding a
`kFreqTertiary` — clearer long-term, at the cost of resetting any already-tuned INI values for the
renamed keys (acceptable this early in the feature's testing). `DebugData`'s
`breathingCycle1/2`/`effectivePhase1/2`/`freq1/2` fields were renamed to
`rollCycle`/`pitchCycle`/`yawCycle`, `rollPhase`/`pitchPhase`/`yawPhase`,
`freqRoll`/`freqPitch`/`freqYaw` to match, and `DebugOverlay.cpp`'s two-wave "Horiz/Vert Wave" plot
+ "Freq 1/2"/"Cycle 1/2" readouts became three: "Roll/Pitch/Yaw Wave" plus matching readouts — the
debug overlay now visualizes what was previously invisible (roll's own independent waveform was
never plotted at all before).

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

### `localTime` offset (0x140)

The only write lever this file provides is `hkbClipGenerator::playbackSpeed` (offset 0xB0,
asserted). `localTime`'s offset was inconsistently reported as 0x128 vs 0x140 across sources and
can't be `static_assert`ed (no field declared). `ClipSpeed` reads 0x140 for control: tracked-clip
progress (`localTime / duration`) drives the `playbackSpeed` curve and end-of-clip detection, and
`IsFreshClipActivation` gates on it. 0x140 is confirmed by in-game behavior — draw/sheathe speed
curves and chamber dips track the animation correctly, which a wrong offset would break. The unused
0x128 reader was removed.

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

Reads the raw `SecondaryAttack` event value from each frame's input queue (keeping the last
reading on frames with no such event), independent of the animation
graph's `sightedState` events — those are unreliable mid-reload (see `ReloadADSHold`) and don't
fire at all for toggle-aim mods that synthesize a held input rather than a discrete event. A
raw per-frame read covers both cases uniformly. While Hold Aim is engaged the debounce input is
`raw || holdAimEngaged`, but Hold Aim is never written into the raw reading itself: its synthetic
release frames are spliced after this read, so a raw value forced to held used to stay stuck after
Hold Aim ended until a real `SecondaryAttack` event arrived.

### Release debounce (`kAdsReleaseDebounceFrames`)

Re-engaging (raw input goes nonzero) is applied immediately. Releasing requires the raw reading to
stay zero for 4 consecutive frames before flipping to "not held," filtering a single-frame zeroing glitch seen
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

### `RequestSyntheticADSHoldPress`/`Release` — why they're a separate pair from `RequestSyntheticADSPress`, and why they're level-triggered not one-shot

Added for `TransitionTuning::ADS`'s "Hold Aim (Test Motion)" menu toggle — a sustained, menu-driven
ADS hold, not a one-shot nudge. `RequestSyntheticADSPress()` cannot be reused for this: its
consumer sets `s_awaitingHoldRestoreRelease = true`, and the very next time `gunState` reads
aiming (6/8), the hook auto-injects a release (see "the two-click-to-exit-ADS bug" above) — that
state machine exists specifically for the reload-resume tap gesture and would self-cancel a held
toggle within about a frame if reused as-is. The new pair is fully independent — never touches
`s_awaitingHoldRestoreRelease`/`s_holdRestoreTimeoutFrames`.

**Confirmed real bug, first implementation**: `RequestSyntheticADSHoldPress`/`Release` originally
injected a single **one-shot** press event, then a single one-shot release event — mirroring
`RequestSyntheticADSPress()`'s own shape. In-game this behaved like a *toggle* button instead of a
hold: turning the menu checkbox on while not aiming entered ADS and then **stayed there
permanently**; turning it off did nothing; turning it on again *while already aiming* **exited**
ADS. A real physical hold generates a continuous stream of button-down `InputEvent`s for as long
as the button stays down, not one discrete event — whatever vanilla logic actually governs
`gunState` apparently reacts to each qualifying press as an edge (toggle-like), and/or requires
more than a single zero-value frame to accept a release the way this file's own
`kAdsReleaseDebounceFrames` requires 4 consecutive zero reads for `IsADSButtonHeld()`. A one-shot
pair satisfies neither.

**Fix**: `s_holdAimEngaged` (`std::atomic<bool>`, written from the menu render thread) is now
*level-triggered*, re-read every frame in `HookedPerformInputProcessing` — while `true`, a fresh
synthetic press is injected **every single frame**, exactly mirroring a real hold's continuous
event stream; the moment it goes `false`, release frames continue firing for
`kAdsReleaseDebounceFrames + 2` frames (`s_holdAimReleaseFramesRemaining`, game-thread only) before
stopping, giving any debounce logic on the receiving end more than enough consecutive zero reads.
This is the general lesson for future synthetic-input work in this file: **a sustained hold must
be simulated as a sustained stream of events, not a press/release pair** — a discrete pair only
works for `RequestSyntheticADSPress()`'s narrower reload-resume case because real continued player
input is already sustaining the hold afterward; there the synthetic event is just nudging past a
momentary glitch, not manufacturing an entire hold from nothing.

### `RequestSyntheticJumpPress` — Ghidra-confirmed Jump handler (2026-09-21)

Added for `FatigueSystem`'s "Trigger Jump" simulate button — no CommonLibF4 coverage existed for a
Jump input handler, so this required fresh Ghidra RE rather than porting an existing pattern.
`JumpHandler::OnButtonEvent` (0x140f49670 in the pre-NG exe) listens for `strUserEvent == "Jump"`
and calls `Actor::Jump()` only on a FRESH press — `value != 0.0 && heldDownSecs == 0.0` — with no
held-state or release tracked at all. This is the same stateless-single-edge shape as
`RequestSyntheticSneakToggle` (one event, no follow-up), just the opposite fixed edge: Jump fires
on PRESS (`value=1.0`), Sneak on RELEASE (`value=0.0`). `FillSyntheticJumpEvent` mirrors
`FillSyntheticSneakReleaseEvent`'s in-place-fill convention exactly, spliced into
`HookedPerformInputProcessing` the same one-atomic-flag-consumed-per-frame way. See
`ARCHITECTURE.md#FatigueSystem` for the calling button's own design.

### Synthetic event ordering (one release slot per frame)

Only the synthetic *release* slot is single per frame (WaterRaise cancel or hold-restore). Every
other injection prepends onto the current queue head, so several synthetic events can chain in one
frame: the reload-resume press links to that release, then Hold Aim, Sneak, Jump, Fire and
ReadyWeapon each stack on top, in that order. No priority logic exists beyond this ordering.

---

## FireDeviationHook (`src/FireDeviationHook.cpp`)

MinHook on the engine's projectile launch. Per-shot effects run once per frame, because all pellets
of a shotgun blast launch in the same frame; the first pellet's `origin` (camera world position) is
the shared base, so shotguns that spread each pellet's engine origin (e.g. Munitions Ballistics)
don't diverge into a "candy-cane" muzzle. The fire counter increments before the first-person-only
gate, since that gate guards only the deviation work, not whether a shot happened.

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
`ProximityLower`'s ground/water raycast suppression (`WaterRaise` reads water height from
`WetShiver` instead of raycasting).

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

### TunableRegistry conversion (menu page "Shared Settings")

Movement, Weight, SPECIAL, Zoom and Fidget values are `GAHTunable`s; the cache cadences, `kMaxStatLevel` (the game's cap)
and the safety floors/clamps (`kMinScale`, `kMaxScale`, `kStatMinMultFloor`) stay hardcoded. There is no master toggle or
Simulate controls since the page has no behavior of its own; effects are previewed on the consumer pages. Weight min/max
pairs drag their partner along (`WeightScaling.cpp`), and weight and SPECIAL changes apply at the next cache refresh
(up to 60 frames). `kEndCurveBonusFrac_Max` moved to Fatigue System, whose `RefreshScaling` is the only reader of the resulting modifier.
`kMaxZoomMagnification` stays here: its only reader is ClipSpeed's ADS reload penalty, whose own constants are not exposed.

---

## TunableRegistry (`src/TunableRegistry.h`, `src/TunableRegistry.cpp`)

### Why a self-registering object instead of a registration call site

`GAHTunable<T>` registers itself into `TunableRegistry::Registry` from its own constructor, so
declaring one is a single line with no matching call elsewhere — the same ergonomics as today's
`inline constexpr` tuning constants. Every `GAHTunable<T>` is an `inline` namespace-scope
singleton (same lifetime as `SharedTuning::kX`), so the registry never needs to support removal;
`Registry::Add` only ever grows the vector during static initialization, before any exported
plugin function runs, so by the time anything reads `Registry::All()` the set of entries is
already final and stable in memory (elements are never invalidated by a later `push_back`,
because there isn't one).

### Why closures instead of a `void*` + type-tag pair

Addictol's own `SettingEntry` (the design this was modeled on) uses a `void*` plus a pair of free
function pointers to stay TOML-serialization-friendly. GunsAreHeavy's `Entry` instead stores
`std::function<float()>`/`std::function<void(float)>` closures capturing `this` — simpler to read
in a small header-only file, and the extra indirection is irrelevant since these are called only
while a settings menu is open and visible, not per-frame gameplay code.

### `TunableSpec<T>` — construction via a designated-initializer aggregate

`GAHTunable<T>`'s constructor takes one `TunableSpec<T>` instead of ~10 positional parameters.
This became necessary once `AdrenalineJitter` (the first real feature converted) needed `group`
(in-page header), `onChanged`, `isEnabled`, and `transient` alongside the original
`section`/`key`/`label`/`description`/`defaultValue`/`min`/`max` — a positional constructor at
that arity is unreadable and error-prone (silently passing the wrong bool to the wrong slot).
`TunableSpec<T>`'s field order must still be respected for designated-initializer syntax
(`{.section=..., .transient=..., .onChanged=...}` — MSVC enforces declaration order), so
`transient` is declared *before* `onChanged`/`isEnabled` in the struct on purpose, matching how
most real declarations set `.transient = true` without an `.onChanged`/`.isEnabled` in between.

`Kind::kAction` + `GAHActionButton`/`ActionSpec` is the same self-registering pattern for a plain
button (e.g. "Simulate Fire Suppression") — always `transient` (nothing to persist), interleaved
with tunables in its group via `Entry::invoke`/`isEnabled` so it renders at its declared position.

`Kind::kKey` (added with `CQBAiming::kHotkeyCode`, see `ARCHITECTURE.md#CQBAiming`) is a plain
`GAHTunable<int>` under the hood, distinguished from `Kind::kInt` by `TunableSpec<int>::isKey` —
`GAHTunable<T>::KindOf` takes that flag as a runtime bool (it can't be decided purely from `T`
the way bool/int/float can) and only branches on it when `T=int`. The stored value is a raw VK
code (`-1` = "None"/unbound); `F4SEMenuFrameworkIntegration.cpp` renders it as a
click-then-capture-next-keypress button (a `GetAsyncKeyState`-polling capture, not an `ImGui::Combo`
— see `ARCHITECTURE.md#CQBAiming`'s "Hotkey exposed as..." entry for the full mechanism and the
correction from an earlier Combo-based version) instead of an int slider.

### `setNumeric` clamps to `[min, max]` — a real incident, not defensive paranoia

`GAHTunable<T>`'s `setNumeric` closure clamps `v` to the tunable's own `hardMin`/`hardMax` (stored
as `m_hardMin`/`m_hardMax`; originally the slider `min`/`max` — see "Slider range vs. safety
clamp" below) before assigning `value`, for float/int kinds.
**Confirmed real incident**, not a hypothetical: ImGui's `SliderFloat`/`SliderInt` let a
Ctrl+Click/typed value go outside the declared `[min, max]` by default —
`ImGuiSliderFlags_AlwaysClamp` exists specifically because that's opt-in, not the default. An
out-of-range value silently sitting in a tunable is invisible until something actually computes
with it — a user got an out-of-range value into an ADS Transitions Scaling fraction this way, then
toggling its simulate toggle fed that value into a *live* spring K-scale computation, producing a
persistent, restart-only rendering corruption (the corrupted value never on its own; nothing else
in the pipeline re-validates it once it's in the registry). `ImGuiSliderFlags_AlwaysClamp` was
also added (since removed — see "Slider range vs. safety clamp" below) to
`F4SEMenuFrameworkIntegration.cpp`'s slider calls so the widget's own displayed
value can't visually go out of range either — but the clamp belongs in `GAHTunable::setNumeric`
as the actual safety net, since it protects every caller (the adapter, `Registry::Load()` parsing
a hand-edited or corrupted INI value, and any future adapter) with one fix, regardless of whether
that particular widget implementation clamps on its own.

### The `operator T()` seam

`GAHTunable<T>` implicitly converts to `T`, reading `.value`. This is the entire reason a future
per-feature-header migration is low-friction: turning `inline constexpr float kFoo = 1.0f;` into
`inline TunableRegistry::GAHTunable<float> kFoo{{.section = "Feature", .key = "Foo", ...,
.defaultValue = 1.0f}};` requires no other change anywhere that already reads `kFoo` as a plain
`float` — every call site in that feature's `.cpp` keeps compiling unchanged. Do not remove this
operator even though every feature page relies on it.

### Page-level status — `Registry::SetPageStatus`/`GetPageStatus`

Confirmed with `AdrenalineJitter`: a `Notice` (same severity+text shape as the per-`Entry` one,
just keyed by `section`/page instead of by one specific tunable) shown once at the top of a whole
page — e.g. "AdrenalineRedone.esp not found, this feature cannot be active" — independent of any
single setting. `Registry::m_pageStatus` is a flat `vector<PageStatusEntry>` (not a map — same
"only a handful of pages, linear scan is fine" reasoning as `m_entries`), so `SetPageStatus`
overwrites in place if that section already has one. Intended call pattern: once from a feature's
own `Install()`, covering every exit path (not per-frame) — the adapter reads it once per page
render, at the top, before any entries.

### Persistence

Backed by SimpleIni (`vcpkg.json`'s `simpleini`, header-only, no CMake config target — wired via
an explicit `find_path`/`target_include_directories` in `CMakeLists.txt` rather than
`find_package`). One INI file, `GunsAreHeavy.ini`, written next to the DLL (mirrors MagnaScopes'
own "config beside the plugin" convention — resolved via `GetModuleHandleExA` against a local
static's address, the same same-DLL trick F4SE Menu Framework's own header uses to find its
consumer's module name). INI section = `Entry::section` (the tunable's category), key =
`Entry::key` (a stable id, deliberately kept separate from the display `label` so relabeling a
setting in the UI later can't silently orphan a saved value). A `kSwitch` (Look Inertia's Mode) is
persisted as `"1"`/`"0"`, the same as a `kBool`; before that case was added it was skipped on load
and saved as an empty value, so it reset every session.

`Registry::Load()` runs once, at the end of `F4SEPlugin_Load` — safe there, since every
`GAHTunable` has already self-registered via static initialization by the time any exported
plugin function is called. Load goes through `setNumeric`, so every `onChanged` fires here, before
any feature's `Install()`. `Registry::Save()` is **not** called every frame or on every widget
edit; it's wired to F4SE Menu Framework's own menu-close lifecycle event instead — matching
`fo4test`'s own "save on menu close" convention.

`Entry::transient` (set via `TunableSpec<T>::transient`) opts a
tunable out of `Load()`/`Save()` entirely — for simulate/debug toggles ("simulate max flinch
angle"), which are testing aids, not real preferences: they always start at their `GAHTunable`
default every session, on purpose, so one left on can't silently carry into a later play session.

### Mirror rows: one value on two pages (`GAHTunableMirror`)

A tunable has one `section`, and pages render by section, so a setting two features share
(Adrenaline Jitter's waveform, also driving Wet Shiver) can't just be declared twice. A
`GAHTunableMirror` copies the source's registry `Entry` (same `getNumeric`/`setNumeric`
closures over the source's storage, same label/description/range/default and `onChanged`
path) under a different section/group/key. Both rows read and write one value, so there is no
sync code and no feedback loop. The mirror is `transient`, so only the source is persisted — no
double-save, no load-order conflict. Constraints: the source must be registered first (include its
header before declaring the mirror — inline variables are initialized in order within each TU),
and the mirror needs its own unique `key` (it seeds the ImGui id). Because it copies the source's
`isEnabled`, a gate on the source applies to the mirror too. A per-row notice would sit under its row, so
"shared with ..." messages use a **group note** instead: `GAHGroupNote` registers text on
`Registry` keyed by (section, group), and `RenderPage` draws it once under the group's header. If the source isn't found the mirror
silently doesn't register, so a missing row means a missing include.

### INI path resolution

`IniPath()` resolves the module from the address of a local static inside this translation unit, so
it always yields GunsAreHeavy's own image regardless of load order or the process working directory
(MO2 launches with a CWD other than the game root). `Registry::Load()` runs at the end of
`F4SEPlugin_Load`; every tunable is an `inline` static, and static initialization finishes before any
exported function runs, so every entry is registered to receive its saved value.

### Slider range vs. safety clamp (2026-09-29)

Originally `TunableSpec<T>::min`/`max` served two purposes at once: the slider's own displayed
drag range, AND the hard clamp applied to a manually-typed value (`RenderEntry` set
`ImGuiSliderFlags_AlwaysClamp`, and `GAHTunable::setNumeric` clamped to the same `min`/`max`). The
user asked for this to be loosened — a too-tight slider range shouldn't be a hard wall for
someone who wants to type a value past it — but only in the SAFE direction: typing a value that
produces NaN/Inf/undefined behavior downstream must still be forbidden.

Split into two independent bounds:
- `min`/`max` (unchanged): the slider's own displayed drag range — cosmetic/UX only now.
- `hardMin`/`hardMax` (new, `TunableSpec<T>`/`Entry`): the REAL clamp `GAHTunable::setNumeric`
  applies, regardless of how the value arrived (drag, Ctrl+Click typed entry, INI load). Defaults
  to `T`'s own full range (effectively unbounded) — a tunable pays no cost for this unless
  explicitly tightened. `RenderEntry`'s `SliderFloat`/`SliderInt` calls dropped
  `ImGuiSliderFlags_AlwaysClamp`, so dragging still stays within `min`/`max` but a typed value can
  go past it, up to `hardMin`/`hardMax`.

**Audited categories, across every already-converted tunable at the time of this pass** (not
necessarily every file — see the note at the end):
1. **Spring stiffness (K) / damping ratio (zeta) values** — every one gets `hardMin = 0.0f`.
   `effectiveC = 2*zeta*sqrt(K)` is computed directly, unguarded, everywhere in this codebase; a
   negative K makes `sqrt()` return NaN, and a negative zeta injects energy into the spring every
   step instead of removing it (unbounded divergence, effectively Inf). No `hardMax` needed — an
   very large K is just very stiff, not undefined.
2. **A spring's own `MaxOffset`/`MaxSpeed`/`MaxRot*` "safety cap" tunables** — every one gets
   `hardMin = 0.0f`. These aren't just tuning values, they're the lo/hi bound of that spring's own
   `std::clamp(offset, -kMaxX.value, kMaxX.value)` (or `0.f, kMaxX.value`) call in `Tick()`; a
   negative value makes lo > hi, which is undefined behavior per `std::clamp`'s own precondition,
   not just a bad tuning choice.
3. **A "rotation spring max offset denominator" tunable** (`maxOffset = PI / this`) — gets
   `hardMin` set to a small positive epsilon (0.01), since 0 or negative is a divide-by-zero/Inf,
   not just backwards.
4. **Scaling-group Penalty/Bonus fractions that multiplicatively scale a spring K** (every
   `*PenaltyFrac`/`*BonusFrac` in a page's Core/Scaling group whose formula directly feeds an
   `effectiveK` that then gets `sqrt()`'d) — audited PER TUNABLE by checking its actual consumer
   formula in the owning `.cpp`, not by naming convention alone (naming lies: e.g. `MoveXPenaltyFrac`
   is sometimes routed through `MathUtils::LinearPenaltyKMult`'s own internal `max(0.10, ...)`
   floor, which already makes it safe at any input — those got NO additional bound, since
   tightening them would just be redundant). For the UNGUARDED ones:
   - `(1 - frac*x)`-shaped (penalty): `hardMax = 1.0` (matches the value that keeps the factor
     non-negative when the driver `x` — always normalized to `[0,1]` — is at its own max);
     `hardMin` left unbounded (a negative "penalty" just becomes a bonus — harmless, and exactly
     the freedom this change is meant to grant).
   - `(1 + frac*x)`-shaped (bonus): `hardMin = -1.0` (same reasoning, mirrored); `hardMax`
     unbounded.
   Since `effectiveK` is a PRODUCT of several such factors, keeping each one individually
   non-negative is what guarantees the whole product stays non-negative regardless of the
   others' current values — a per-tunable-local rule that doesn't need to know its siblings'
   state. Confirmed via direct reading of `InertiaUpdate::GetEffectiveKScale` (ADS/Stance),
   `CQBAiming::ComputeEffectiveSpringK`, `CrouchLower::ComputeEffectiveSpringK`, and
   `JumpImpulse.cpp`'s own Stiffness-group formula.
5. **A curve exponent used as `pow(base, exponent)` where `base` can legitimately be exactly
   0** (e.g. a weight-lerp curve exponent) — `hardMin = 0.0f` on the exponent. `pow(0, negative)`
   is Inf, and a non-integer exponent with a negative base is NaN — an unrestricted exponent risks
   either the moment its driving lerp bottoms out at 0.
6. **An int used directly as a fixed-array loop bound** (`ClipSpeed`'s `ChamberDipMaxCount`/
   `DrawDipMaxCount`) — `hardMax` MUST stay at the array's actual compile-time capacity constant
   (`kChamberDipCapacity`/`kDrawDipCapacity`); anything higher is a genuine buffer overflow, not
   just a bad tuning choice. Found by reading `ClipSpeed.cpp`'s own `RollDips`, not by naming.
7. **An int used as a rank in a hardcoded `pow()`-based falloff curve, capped at a hardcoded
   `kMaxRank`** (`AdrenalineJitter`'s `SimRankValue`/`PeakRank`) — `hardMax` stays at that same
   cap (10); `PeakRank` additionally needs `hardMin = 1` since `BellCurve` divides by it directly.

**Follow-up pass (2026-09-30): the flagged files above are now audited.** Also fixed a real gap in
the mechanism itself, found while doing this pass: `GAHTunable::setNumeric`'s `std::clamp(v,
hardMin, hardMax)` does not rectify a literal `NaN` — every comparison against a NaN operand is
false, so `std::clamp` returns the NaN unchanged no matter how tightly `hardMin`/`hardMax` are set.
ImGui's Ctrl+Click text entry parses via `strtof`, which accepts `"nan"`/`"inf"` literally, so a
typed `"nan"` would have slipped straight through every tunable's safety clamp regardless of this
whole audit. Fixed once, centrally: `setNumeric` now checks `std::isnan(v)` first and falls back to
`hardMin` instead of assigning the NaN into `value`. (A typed `"inf"`/`"-inf"` was never actually a
problem on its own — `T`'s default `hardMin`/`hardMax` are `numeric_limits<T>::lowest()`/`max()`,
both finite, and `std::clamp` compares Inf against a finite bound correctly, so it was always
clamped to a finite value even before this fix or any per-tunable override.)

Per-file results:
- `Flinch.h`: all 4 Scaling groups (Ballistics/Explosion/Flinch Accumulation/Flinch Scaling, ~30
  fracs) audited against the actual consumer formula in `InertiaUpdate::GetEffectiveKScale`'s
  `kFlinch_*`/`kExplosion_*` cases and `GetFlinchImpulseScale/Mult/VignetteMult` — unguarded
  `(1-frac*x)` shapes got `hardMax=1`, unguarded `(1+frac*x)` shapes got `hardMin=-1`,
  `(std::max)(floor, ...)`-guarded ones (floor as the FIRST arg, same NaN-safe shape as
  `LinearPenaltyKMult`) left unbounded. Also found and fixed several genuine division-by-zero and
  `pow(0, negative)=Inf` risks unrelated to the frac audit: `kMissileSpeedRef`/
  `kGrenadeWhooshRefSpeed` (denominators in a speed ratio), `kExplosionForceReference`/
  `kExplosionFlinchMinRadius`/`kOcclusionThicknessScale` (denominators in `ProcessExplosion`),
  `kWeaponWeightCurveExp`/`kFlinchAccumCurve` (pow exponents over a `[0,1]` base).
- `AttachmentScaling.h`: `kAttachmentScaleMin`/`kAttachmentScaleMax` (the self-correcting pair)
  get `hardMin=0` — they bound a `std::clamp` lo/hi directly, so a negative value skews rather than
  just inverts (the pair's own `onChanged` already keeps them from crossing, this is a second,
  independent floor).
- `InstabilityLayer.h`: Scaling (Magnitude)/(Tau) groups are a SUM of terms (`1.0 + Σ added_term -
  Σ subtracted_term`), not a per-tunable `(1∓frac*x)` product — each of the 18 fracs was classified
  by its own sign in `ComputeMagnitudeMult`/`ComputeTauMult` (`hardMin=-1` for an added term,
  `hardMax=1` for a subtracted one) so a single extreme slider can't drag the whole multiplier
  negative on its own. Also: `kOscFreqRoll`/`Pitch`/`Yaw` get a generous `±1000` bound since
  `std::fmod`'s second argument being finite is what keeps it well-defined (not actually reachable
  via typed `"inf"` per the note above, but cheap, harmless insurance); `kExternalRefSpeedTrans`/
  `kExternalRefSpeedRotDeg` get `hardMin=0.01` (division denominators); `kAmpSmoothingTau` gets
  `hardMin=0`.
- `FatigueOscillator.h`: `kFreqRoll`/`Pitch`/`Yaw` and `kBreathSpeedCalm`/`Exhausted` get the same
  `±1000` insurance bound (feed `std::fmod` the same way as InstabilityLayer's oscillator). Scaling
  group fracs classified the same one-sided way (`kSwaySpeedPenaltyFrac` bonus→`hardMin=-1`, the
  three Sniper-rank/Crouch/PowerArmor/CombatPressure penalty fracs→`hardMax=1`); the 3 sway-floor
  additive-bump fracs (`kFloorWeaponWeightPenaltyFrac`/`kFloorArmArmorWeightPenaltyFrac`/
  `kFloorArmConditionPenaltyFrac`) aren't a `(1∓frac*x)` shape at all (added directly to a floor,
  not multiplied into a K) — got `hardMin=-1` on the same "don't let one term swing the sum very
  negative" reasoning.
- `FatigueSystem.h`: ADS group's weapon/armor drain-penalty fracs (bonus shape)→`hardMin=-1`;
  `kCrouchFatigueRateFrac` is used directly as a multiplier (not a `(1∓frac*x)` shape) so it just
  gets `hardMin=0`. Jumping group's penalty fracs→`hardMax=1`, bonus fracs→`hardMin=-1`,
  `kJumpHeightFatigueCurveExp`/`kJumpHeightSpeedCurveExp` (pow exponents over `[0,1]` bases)→
  `hardMin=0`.

Both `release` and `debug` builds confirmed clean after this pass.

**Correction, same day, prompted by a direct question ("couldn't combat pressure bonus in
FatigueOscillator.h have a value higher than 1.00 without breaking?")**: yes — checked, and it was
more than "could." `FatigueOscillator.cpp`'s whole Scaling-group formula chain (`amplitude = ... *
combatPressureMult * ...`) only ever feeds `std::sin`/`std::cos` (there is zero `sqrt`/`pow` in the
entire file) — unlike the Flinch/InstabilityLayer/JumpImpulse spring-K groups, where these same-
shaped penalty/bonus fracs multiply into a `K` that a spring's damping formula then feeds to
`sqrt()` (THAT's the actual reason those need a one-sided cap). A `>1.00` value here just makes
`combatPressureMult` negative, flipping `amplitude`'s sign — the sway swings out of phase, not a
crash. Re-checked every group bounded in this pass against its REAL consumer (not assumed from the
shape alone) and removed the bound anywhere the shape doesn't actually reach a `sqrt`/`pow`/
division-by-zero-prone site:
- `FatigueOscillator.h`'s whole Scaling group (`kSwaySpeedPenaltyFrac`, `kCrouchSwayBonusFrac`,
  `kPowerArmorSwayBonusFrac`, `kCombatPressureSuppressionFrac_Max`, the 3 Sniper-rank fracs, the 3
  floor-bump fracs) — `effectiveSwayFloor` is already `std::clamp`'d to `[0,1]` regardless of input,
  and `amplitude` never touches `sqrt`/`pow`. All bounds removed.
- `Flinch.h`'s "Flinch Scaling" group (impulse-magnitude fracs: `kFlinchWeaponBonusFrac_Heavy`/
  `kFlinchArmorBonusFrac_Heavy`/`kFlinchCrouchBonusFrac`/`kPowerArmorFlinchBonusFrac`) — these scale
  an impulse fed to `InertiaUpdate::ApplyImpulse`, whose only `sqrt` (`ClampLen`'s
  `sqrt(LenSq(v))`) takes a sum-of-squares argument that's always ≥ 0 regardless of the impulse's
  sign. Bounds removed.
- `Flinch.h`'s "Flinch Accumulation" group — the rise/decay is `std::min`/`std::max`-clamped to
  `[0,1]` before `pow()` ever sees it, regardless of the frac's sign. Bounds removed.
- `InstabilityLayer.h`'s Scaling (Magnitude)/(Tau) groups — confirms the doubt already on record
  above: `magnitudeMult` only scales a degree value into `sin()`, and `tauMult` feeds a
  `(std::max)(tau*tauMult, 1e-3f)` floor that's genuinely safe for any finite input (the whole
  `smoothAlpha` result gets `std::clamp`'d to `[0,1]` right after anyway). All 18 bounds removed.

**Left bounded, on a different rationale — not proven necessary by the same "no sqrt/pow in this
codebase" test, but not proven safe either**: `FatigueSystem.h`'s ADS drain fracs
(`kDrainWeaponPenaltyFrac_Heavy`/`kDrainArmorPenaltyFrac_Heavy`) and Jumping-group fracs feed
`charController->jumpHeight` (an engine physics field) and `ModActorValue` (AP) directly — our own
code never `sqrt`/`pow`'s them, but an extreme *finite* value (e.g. a slider frac set to `1e30` via
Ctrl+Click) reaching the ENGINE's own physics/AV internals is outside what this codebase can verify
as safe, unlike a value that only ever feeds our own `std::sin`/`std::clamp`. Kept as a defensive
margin rather than removed.

**Lesson for any future round of this audit**: shape alone (`(1∓frac*x)`) is not sufficient
justification for a bound — always trace the ACTUAL downstream consumer of the specific tunable
before adding `hardMin`/`hardMax`, the same way this file's own methodology already says to (see
the audited-categories list above). A convention proven correct for one system's spring-K group
does not transfer to a different system just because the frac's algebraic shape looks the same;
check whether THIS system's product actually reaches a `sqrt()`/`pow()`/division site, not just
whether some OTHER system's does.

### Known race assumption

If a user has both frameworks installed and both menus open at once, editing the same
`GAHTunable<T>::value` from each is a narrow same-thread race (both frameworks render their
settings UI on the render thread, so it's not a cross-thread race, just an ordering one). Left
undocumented-but-unguarded deliberately for a single demo bool — revisit with a mutex per entry
only if this becomes a real problem once real per-feature tunables exist.

### Left/Right float pair rendering (2026-09-26)

`Entry::pairedFloatKey` — new plumbing added for `LeanPositioning`'s Left/Right lean maxima
(6 pairs: MaxRoll/Pitch/Yaw, TransX/Y/Z), first genuinely new `Kind::kFloat` rendering shape since
the registry shipped. Set on the "Left" `GAHTunable<float>` (via `TunableSpec<float>::pairedFloatKey`),
naming its "Right" sibling's `.key` — mirrors the existing `pairedModifierKey` idiom exactly
(`RenderPage` hides the named sibling from its own row the same way it hides a `kModifier` folded
into a `kKey`'s capture button). Unlike `pairedModifierKey`, this is meaningful for a plain
`kFloat`↔`kFloat` pairing, not a `kKey`↔`kModifier` one, so it's a genuinely separate field rather
than reuse — see `F4SEMenuFrameworkIntegration.cpp`'s `RenderFloatPairEntry`.

Went through two rounds of correction with the user before landing on the right shape — worth
recording so a future similar request doesn't re-derive this by trial and error:
1. First guess: two ordinary horizontal sliders stacked as separate full-width rows (Left row,
   then Right row) under one shared label. Wrong — too close to just declaring two independent
   entries.
2. Second guess (after "Left renders on the left, right on the right"): `ImGuiMCP::VSliderFloat`
   vertical bars side by side. Wrong — the user explicitly did not want vertical bars, just
   "horizontal sliders separated vertically indicating the direction of lean it represents."
3. **Correct shape**: one shared label/description line, then a single row split into TWO COLUMNS
   (`ImGui::Columns(2, nullptr, false)`) — an ordinary horizontal `SliderFloat` in each column
   (Left in the left column, Right in the right column), each with its OWN independent Reset
   button (not one shared Reset for the pair — confirmed explicitly, unlike the shared-label
   framing which might have suggested otherwise).

---

## MenuFrameworkIntegration (`src/F4SEMenuFrameworkIntegration.cpp`)

F4SE Menu Framework (DCCStudios, vendored as a single flat `src/F4SEMenuFramework.h`) is mature
(v3.x, a port of Skyrim's SKSE Menu Framework/MCM) and confirmed against two live shipping mods
(`fo4test`, `MagnaScopes`). It's optional, GetProcAddress/host-discovery based, and requires no
linking — a user without it installed still runs correctly, gated by
`F4SEMenuFramework::IsInstalled()`.

An earlier revision of this mod also supported DearModdingUI as a second, parallel menu adapter.
It was removed once several "simulate" features (Hold Aim, Hold Crouch, Chambering fire,
Drawing/Sheathing) turned out to depend on `InputBlockHooks`' synthetic-input injection, which
DearModdingUI's closed-source host silently swallows or interferes with — a confirmed,
unfixable-from-this-repo limitation. See `#ADSTransitions` and `#ClipSpeed` for the historical
record of what that looked like.

### Why `kPostPostLoad`

F4SE Menu Framework requires its host DLL to already be loaded before a consumer plugin registers
with it; the framework documents `kPostLoad` or `kPostPostLoad` for this.

### `TunableRegistry` as the shared mechanism

The adapter is thin and generic — it walks `TunableRegistry::Registry::Get().All()` and
renders/binds each `Entry` by `Kind`, with zero per-setting code. Adding a real feature's tunable
later (see `TunableRegistry` above) requires no change to the adapter file.

### One page per `Entry::section`, one group header per `Entry::group`

Confirmed with `AdrenalineJitter` (the first real feature): each distinct `Entry::section` value
becomes its own top-level menu page, and within a page, consecutive entries
sharing an `Entry::group` value get one header. The adapter relies on **declaration order** in the
feature's own header to determine both grouping (a group's entries must be declared contiguously)
and interleaving (an action button's position relative to the sliders around it) — this is the
same "inline global initialization order within one translation unit is well-defined" assumption
`SharedTuning` already relied on, just leaned on more heavily now.

F4SE Menu Framework's `AddSectionItem` takes a plain `void(__stdcall*)()` function pointer with no
captured state, so it's fundamentally impossible to register an arbitrary/dynamic number of pages
there — `F4SEMenuFrameworkIntegration` needs one hand-written one-line wrapper
(`void __stdcall RenderXPage() { RenderPage("X"); }`) plus one `AddSectionItem` call per page,
added when that page is added. This is a real, permanent limitation of that framework's API, not
something to try to engineer around.

A `kBool` whose `key` is `"Enabled"` is its page's master switch: while it's off, `RenderPage` grays
out every other entry on that page (composing with each entry's own `isEnabled`). Every widget's
ImGui ID is its translated label plus `"##"+key`, since identical labels across groups would
otherwise collide and the second widget would stop responding.

### Localization

Every user-facing string in `F4SEMenuFrameworkIntegration.cpp` is routed through a local `Tr()`
helper wrapping `F4SEMenuFramework::Translate()`, using the English text itself as the
lookup key — the framework's own documented convention for a plugin that ships zero
`Languages/<lang>.json` files (confirmed in the vendored header's own Localization comment block:
"you may simply use your English text as the key... and ship no files at all; translators can
later add es.json etc. mapping those English strings"). `GunsAreHeavy` deliberately ships no
translation files itself — the plumbing exists purely so a future community member can add a
`Data/F4SE/Plugins/GunsAreHeavy/Languages/<lang>.json` without touching any code. The
`[info] PluginLocalization: no language files for 'GunsAreHeavy'...` line in
`F4SEMenuFramework.log` is expected and harmless (the framework's own docs call this "fine for
the English-text-as-key convention") — it was already appearing before `Tr()` existed (the
framework auto-scans for a plugin's Languages folder independent of whether `Translate()` is
actually called), so its presence isn't itself a sign of misconfiguration; not calling
`Translate()` at all would have been an equally valid "English only" choice, but would leave
nothing for a translator to hook into. The mod's own brand name (`Plugin::DisplayName`, passed to
`SetSection`) is deliberately **not** translated — brand/mod names conventionally stay fixed
across languages.

### Popout window

Confirmed via MagnaScopes' own `RenderPopout`/`ImGuiImpl.cpp`: `AddWindow`'s callback draws its
own `ImGui::Begin`/`End` — the framework does not wrap it — and the window is shown/hidden by
writing to the `WindowInterface*` it returns (`window->IsOpen`), not by any framework-side open
call. All pages share ONE `WindowInterface*` (`s_popoutWindow`, one `AddWindow` call — see the
freeze investigation below for why per-page windows were dropped). `s_popoutActiveSection` names the
page it currently shows, and `RenderSharedPopout` just calls `RenderPage(section)` again, reused
verbatim. A checkbox ("Open in popout window", `RenderOpenPopoutToggle`) at the top of each page's
normal in-menu content hands the shared window to that page.

**Closing the main panel + taking over mouse input** (confirmed against MagnaScopes'
`ApplyPopoutInputCapture`/`OnFrameworkEvent`/`RenderMenu`, not guessed; here
`ApplyPopoutInputCaptureAll`): no custom WndProc or cursor-clip code is needed —
`WindowInterface::BlockUserInput` is the *same* flag the framework itself checks to decide whether a
window owns game input, so toggling it at runtime is enough. The sequence:
1. Opening a popout calls `F4SEMenuFramework::CloseMenu()` (closes the main panel) but leaves
   `BlockUserInput = false` for the moment — the framework's own "close every blocking window"
   sweep, which runs as part of that close, would otherwise treat a `BlockUserInput = true` popout
   as something it must *also* close.
2. `OnMenuEvent`'s `kOpenMenu`/`kCloseMenu` branches track `s_frameworkMenuOpen` and call
   `ApplyPopoutInputCaptureAll()` on every transition, which sets the shared popout's
   `BlockUserInput = IsOpen && s_captureMouseOutsidePanel && !s_frameworkMenuOpen` — so capture
   only actually arms once the main panel has genuinely finished closing.
3. `s_captureMouseOutsidePanel` is a shared, unpersisted opt-in (mirrors MagnaScopes exactly, not
   saved to `GunsAreHeavy.ini` either) surfaced as a checkbox inside the popout, for a user who
   wants a passive/click-through popout instead of one that takes over the mouse.

### Intermittent popout freeze — investigation history (2026-09-18 through 2026-09-21)

`Open in popout window` produced a genuine, recurring, hard-to-pin-down freeze across most of this
project's history with popouts. **Correction (2026-09-21): earlier revisions of this doc described
three of the four attempts below as independently "confirmed real bugs" — that framing overstated
what was actually verified at the time.** Each of the four rounds below was a hypothesis, chosen by
diffing against `DCCStudios/MagnaScopes`'s own popout (`src/ImGuiImpl.cpp`), applied, and then
found to NOT resolve the freeze on the user's next test — all four were attempts at the SAME
recurring issue, not four separately-confirmed distinct bugs. Only the last is still standing.

1. **`CloseMenu()` reentrancy (attempted, then reverted).** Calling `F4SEMenuFramework::CloseMenu()`
   synchronously from inside `RenderOpenPopoutToggle` was hypothesized to reenter the framework's
   own close/teardown path mid-render. Deferred it to a new `kAfterRender` event branch
   (`s_closeMainPanelRequested` flag) so the call would happen only once a frame's rendering had
   fully finished. The freeze persisted after this change. **Reverted 2026-09-21**: back to a
   direct synchronous `F4SEMenuFramework::CloseMenu()` call inside the checkbox handler, matching
   MagnaScopes' own `RenderMenu()` exactly — no deferral machinery.
2. **Double-render (attempted, then reverted).** Every `RenderXPage()` wrapper rendered its page's
   widgets twice in one frame (main panel + popout) once the popout opened, unlike MagnaScopes'
   `RenderMenu()`, which branches `if(popoutOpen){status}else{RenderImgui()}`. Added a
   `RenderPageOrPopoutStatus` helper reproducing that branch. The freeze persisted after this
   change too. **Reverted 2026-09-21**: every `RenderXPage()` now calls `RenderOpenPopoutToggle`
   then `RenderPage(...)` unconditionally again — the double-render (both panels show the same
   widgets when both are open) is back, since suppressing it never fixed anything and the
   suppression code itself was overhead with no demonstrated benefit.
3. **Event registration priority (attempted, then reverted).** MagnaScopes registers via
   `Events::RegisterPriority(OnFrameworkEvent, -100.0F)`; this project used plain
   `Events::Register(OnMenuEvent)`. Switched to match. The freeze persisted after this change too.
   **Reverted 2026-09-21**: back to plain `Events::Register(OnMenuEvent)`.
4. **Missing `std::atomic` on shared flags (current, not yet confirmed).** After attempt 3 also
   failed, the user's exact repro was gathered directly: *"strikes at random, all pages can cause
   it, sometimes first press, sometimes later, nothing unusual about how I open it."* No
   correlation to page, sequence, or timing on identical repeated actions is the signature of a
   **data race**, not a logic/sequencing bug — attempts 1-3 were all logic-level fixes, which is
   exactly the category a real race wouldn't respond to. Checking MagnaScopes' variable
   *declarations* (not just its logic, which is what attempts 1-3 had each compared) found
   `s_frameworkMenuOpen`, `s_captureMouseOutsidePanel`, and `s_closeMainPanelRequested` were plain
   `bool` here, while MagnaScopes' own equivalents (`frameworkMenuOpen`, `captureMouseOutsidePanel`)
   are `std::atomic_bool`. All three are written from one call context (an ImGui widget callback)
   and read from another (`OnMenuEvent`) — the same render-callback/framework-event-callback
   boundary `InputBlockHooks.cpp` already treats as cross-thread for every synthetic-input flag it
   owns (`s_holdAimEngaged`, `s_pendingSneakToggle`, `s_pendingFirePress`, etc., all
   `std::atomic<bool>`). `F4SEMenuFrameworkIntegration.cpp` was the one file that didn't follow that
   convention. Converted `s_frameworkMenuOpen`/`s_captureMouseOutsidePanel` to `std::atomic<bool>`
   with `.load()`/`.store()` at every site (`s_captureMouseOutsidePanel`'s `ImGui::Checkbox` binding
   needed a local `bool` mirror, load-before/store-after, since `ImGui::Checkbox` requires a real
   `bool*` — the same shape MagnaScopes' own identical checkbox uses).
   `s_closeMainPanelRequested` no longer exists (removed along with attempt 1's deferral machinery).
   **This also did not resolve it** — the user reported the freeze STILL happens, "the instant I
   hit the open in popout window button," not later during popout interaction. That precise timing
   (synchronous with the click, not a delayed/later hang) narrowed things sharply: whatever's wrong
   fires inside the SAME call chain that click triggers, not some later race with unrelated timing.
5. **Consolidated to ONE shared popout window (current, not yet confirmed).** With the freeze
   confirmed synchronous with the click, and no mutex/critical-section anywhere in
   `InputBlockHooks.cpp`/this file to explain a true engine deadlock, the investigation went to the
   actual F4SE Menu Framework source (`github.com/DCCStudios/F4SEMenuFramework` — public; previous
   rounds had only diffed against MagnaScopes' own *usage* of the framework, never the framework's
   own internals). Two concrete findings:
   - `Event::AddEventListener` never stores its `priority` parameter — `RegisterEventPriority` has
     always been a no-op in this framework build. Confirms attempt 3 could never have mattered, for
     a real reason rather than just "didn't help."
   - `WindowManager::Close()`'s own exclusion check (`window->Interface != MainInterface &&
     != ConfigInterface`) only makes sense if `MainInterface`/`ConfigInterface` are themselves
     entries in the SAME `WindowManager::Windows` vector every plugin's `AddWindow`'d window lives
     in — confirmed by `Renderer::RenderWindows()`, which iterates that one vector to render EVERY
     open window, framework main panel included. Our "Open in popout window" checkbox calls
     `CloseMenu()` synchronously (matching MagnaScopes) from deep inside that very loop's current
     iteration (rendering the main panel's own section content) — and `WindowManager::Close()`
     itself both re-iterates `Windows` AND synchronously dispatches `kCloseMenu` to every OTHER
     plugin sharing the framework (confirmed: only MagnaScopes and Jarari/FO4Test also use it in
     this load order). Reading the same vector nested is safe by itself, but if anything mutates
     its SIZE during that reentrant window, the OUTER loop's iterators go stale — exactly the shape
     of bug that manifests as a genuine infinite loop (a stale `end()` that a corrupted iterator
     never reaches) rather than a clean crash, matching "hangs forever, rendering and audio both
     stop" precisely. With 11 independently-`AddWindow`'d popouts (vs. MagnaScopes' exactly one),
     GunsAreHeavy had 11x the surface area for this to coincide with anything else touching that
     shared vector during the reentrant window — random, any page, matching the repro exactly.

   **Fix**: consolidated all 11 pages down to ONE shared `AddWindow` registration
   (`s_popoutWindow`), matching MagnaScopes' own proven-stable single-window design exactly instead
   of approximately. `s_popoutActiveSection` (empty = no page shown) tracks which page's content the
   one window currently displays; `RenderOpenPopoutToggle(a_page, a_onClose)` now takes a page name
   instead of a window pointer, and switching the shared window to a different page fires the
   previous page's own `a_onClose` safety net first (so ADS Transitions' Hold Aim, say, can't be
   silently orphaned if Stance Transitions' popout takes over the shared window). Every
   `RenderXPage()` wrapper and `Install()`'s registration block updated accordingly; the 11 separate
   `RenderXPopout()` wrapper functions and window-pointer globals are gone. **Not yet confirmed
   fixed in-game.**

**General lesson**: when a bug's repro shows NO correlation to page/sequence/timing on identical
repeated actions, that absence of pattern is itself diagnostic — check for missing synchronization
on shared state, not another logic/sequencing fix. But when a fix is synchronous with the exact
trigger action (not delayed), that's equally diagnostic in the OTHER direction — look at what THAT
click's own call chain does, not just "state must be racing somewhere." And don't let a fix
attempt's own doc comment claim "confirmed" just because the reasoning sounded solid at the time —
only the user's own retest confirms or refutes a fix for an intermittent bug; write the doc entry
as a hypothesis until that retest actually happens, and correct it plainly (not silently) once it's
known to be wrong. Finally: when a closed-source-seeming dependency turns out to have its source
published, READ IT before continuing to diff against a downstream consumer's usage patterns —
MagnaScopes could only ever reveal how ONE plugin uses the framework, never what the framework
does internally with that usage; the actual root cause here was only findable in the framework's
own source.

### Reset-to-default

`RenderEntry` draws a small `"Reset##<key>"` button (`ImGui::SmallButton`, unique per-entry ID via
the entry's stable `key`) immediately after the entry's own widget, calling
`entry.setNumeric(entry.defaultNumeric)`. Both the widget and its reset button share one
`BeginDisabled`/`EndDisabled` scope, so a grayed-out entry's reset button grays out with it.
`ImGui::IsItemHovered()` for the tooltip is captured right after the entry's own widget and before
the reset button is drawn — otherwise "last item" would become the reset button and the tooltip
would attach to the wrong control.

### Inline layout — `Entry::inlineWithPrevious`

Lets a tunable render on the same line as the entry immediately before it instead of starting a
new row — used for each Scaling simulate toggle + its slider (`kSimWeaponWeightBonus` +
`kWeaponWeightBonusFrac`, etc.), so the pairing reads as one compact row instead of two stacked
ones. Plain `ImGui::SameLine()` before the widget in `RenderEntry`, since F4SE Menu Framework's
raw immediate-mode API makes this trivial.

### Width-aware layout

`ImGui::SliderFloat`/`SliderInt` default to claiming the *entire* rest of the current row unless
told otherwise — fine for one widget alone on a line, but a real problem once a Scaling row packs
a sim-toggle checkbox, its slider, and a reset button onto one line via `inlineWithPrevious`: the
slider would claim all remaining space and push the reset button (and, a first fix pass missed
this, the slider's *own label* too) past the panel's right edge. Unlike most ImGui widgets,
`SliderFloat`/`SliderInt` draw their label **after** the slider box, outside whatever
`SetNextItemWidth` reserves for the box itself — so the label's width has to be subtracted
separately, it isn't included in the item-width the slider box consumes. Fixed by reserving, in
order, before calling `SetNextItemWidth`: the slider's own translated label
(`CalcTextSize(label) + ItemInnerSpacing.x`), then the trailing reset button
(`CalcTextSize("Reset") + FramePadding*2 + ItemSpacing.x`, matching ImGui's own button-sizing
formula since there's no direct "measure this button" call) — and giving the slider box whatever's
left of `GetContentRegionAvail()`. Calling `GetContentRegionAvail()` at that exact point — after
any preceding `SameLine()` widget on the row has already advanced the cursor — is what makes one
code path correctly handle both a normal full-width row and an inline pair's second widget, with
no separate branching between the two cases. (Checkbox doesn't get this treatment: its box has a
fixed size ImGui never shrinks via item-width, so there's nothing to reserve space for beyond the
box itself — not the reported problem, and out of scope here.)

Reset buttons are also now skipped entirely for `transient` entries (simulate/debug toggles and
every `kAction`) — there's rarely a meaningful non-default state worth reverting on a toggle you
just click back off directly, and removing that widget was itself a real part of the fix: a
Scaling row previously crammed *four* widgets onto one line (toggle, the toggle's own reset
button, slider, the slider's own reset button) before this — down to three (toggle, slider,
slider's reset) now.

### Per-entry notices

`Notice` (severity + text) is tied to one specific tunable, not a page-wide banner — the intent is
"tell the user something relevant to the setting they just touched" (e.g. "takes effect after
restarting"), shown directly under that setting's own widget. First attempt at this used a
page-global `Registry::ReportStatus`/`CurrentStatus`, rendered as a top-of-page banner — wrong: it
didn't appear near the triggering control. Replaced with a per-`Entry` `getNotice` closure:
`GAHTunable<T>` carries its own `std::optional<Notice>` plus `SetNotice`/`ClearNotice`, and an
optional `onChanged` constructor callback (invoked with a reference to the tunable itself right
after its value changes) is the intended way to post one.

F4SE Menu Framework has **no** native per-row feedback API at all (confirmed by grepping the
vendored header for `Notification`/`Toast`/`Status`/`Diagnostic`/`Feedback` — zero matches), so its
adapter rolls one by hand: a colored `ImGui::TextColored` line drawn immediately after the entry's
own widget inside the same `RenderEntry` call, reusing the same severity→color convention
`DebugOverlay.cpp` already uses elsewhere (green/orange/red for success/warning/error), with all
four tiers (Info/Warning/Error/Success).


### Tooltip wrapping (2026-11-07)

Every tooltip (entry descriptions, disabled-state descriptions, the popout checkbox) goes through
`ShowWrappedTooltip`: `BeginTooltip` + `PushTextWrapPos(fontSize * 35)` + `TextUnformatted`, because
ImGui's `SetTooltip` never wraps and long text (e.g. the Raise Suppression Simulate buttons'
requirement tooltips) ran off the screen. Use it for any new tooltip instead of `SetTooltip`.
---

## Misc (`src/Misc.h`)

Third page in the menu system, and the first that isn't tied to a gameplay feature — home for
menu-system functionality that doesn't belong to any one feature's own tab. Header-only (like
`SharedTuning.h`): a single `GAHActionButton`, no `.cpp`, `#include`d directly from `main.cpp` so
its self-registration actually links in.

### "Disable All Simulation Toggles" — a generic registry sweep, not feature-specific code

Added so a player can't accidentally carry a simulate/test toggle (Adrenaline Jitter's Sim Max
Jitter/Sim Rank/Scaling toggles, ADS Transitions' Hold Aim/Scaling toggles, and any future
feature's) into normal play. Deliberately implemented as a **generic sweep** —
`for (entry : Registry::Get().All()) if (entry.transient && entry.kind == kBool && entry.getNumeric() != 0) entry.setNumeric(0);`
— rather than hardcoding a list of known toggles to clear. This means a future feature's simulate
toggles are covered automatically the moment they're declared, with zero changes needed here.
Goes through each entry's own `setNumeric()`, not a raw `.value` write, specifically so
feature-specific `onChanged` side effects still fire — e.g. ADS Transitions' `kSimHoldAim` being
reset this way correctly calls `EngageHoldAim(false)` too, actually releasing the synthetic input
hold, not just flipping the checkbox back to unchecked while leaving the player still aimed.
Transient non-bool entries (e.g. `kSimRankValue`, an int) are left alone — inert once their paired
bool toggle is off, nothing to reset.

**It also calls `WetShiver::DryOff()`** after the sweep. Wet Shiver's rain/water simulations drive
the *real* build-up envelopes (which persist in the co-save), so switching the toggles off still
leaves the player shivering until the cooldown runs out. The button is meant to leave the mod
ready for gameplay, so it zeroes that build-up too — unlike the toggles, the envelopes aren't a
transient registry entry the sweep can reach, hence the explicit call.

---

## FidgetSound (`src/FidgetSound.h`, `src/FidgetSound.cpp`)

### `PlayLowerSound`/`PlayRaiseSound` native call

`PlaySoundByFormID` calls `REL::ID(376497)` with a 12-byte `SoundHandle` passed by value
(`id=0xFFFFFFFF` requests a new handle, `unk04=0`, `flags=1`) — signature confirmed against the
identical pattern in SimpleImpact-main's `src/main.cpp`.

Every trigger in this file shares the same shape, driven by exactly one threshold per site — arm
(`wasMoving = true`) while **speed** is above `a_threshold`, fire once (latched, no repeat until
re-armed) the first tick speed is at/below that *same* threshold — and both entry points end in
`TriggerFidget()` (sends the `fidgetStart` anim event). There's deliberately no separate "moving"
threshold distinct from the "settle" one: rising above it only arms the latch, and firing always
clears it, so the arm/fire edge itself prevents re-fire chatter. An earlier draft used two
thresholds (higher to arm, lower to fire) for extra hysteresis margin — rejected as redundant
tuning surface once the single-threshold edge was shown to already prevent chatter. Every site now
has one `kFidgetSettleSpeedThreshold` constant, not a pair.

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

Originally `UpdateLowerRaiseFidget` crossed a fixed *factor* percentage (e.g. "75% lowered")
instead of a speed-settle, and the five newer sites each used their own different trigger shape.
Unified to one consistent method: "settling" is more precisely *speed dropping near zero* than any
one system's offset/magnitude/factor convention, so `UpdateLowerRaiseFidget` was ported to the
same speed-settle condition as `TryTriggerSettleFidget` — direction-awareness (which sound plays,
which latch fires) is now the only thing distinguishing the two entry points.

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
function's own role: a functional transition cue, not a decorative fidget.

---

## Fidgets (`src/Fidgets.h`, `src/Fidgets.cpp`)

Post-firing fidget sequences: after a burst ends, plays the weapon's real fidget animation in
hipfire and a procedural "blip" in ADS. Distinct from `FidgetSound`'s settle triggers and Weapon
Drift's Fidget group (ambient, hipfire-only, fired off idle-drift holds) — those are untouched.
Revives the dropped `StressFidget` design (a pre-TunableRegistry snapshot, never documented here):
grace timer, stress, weighted count cascade, randomized intervals.

### Why ADS needs a simulation at all

The player's behavior graph (`GunBehavior.hkx`, unpacked via hkxpack) has no fidget in its ADS
branch. `DefaultBehavior` holds `WPNDefaultState` (hip) and `WPNSightedState` (ADS), entered/left by
`rifleSightedStart`/`rifleSightedEnd`. `fidgetStart` has exactly three transitions, all on hip idle
stops (`WPNIdleReady01/03/06`), with no condition and flags 0 — so there is no gate to patch; the
transition target simply doesn't exist while sighted (or while lowered, in the GunDown states).
Authoring a graph node at runtime was rejected: it means building and registering Havok nodes, and
the hip fidget clips are authored from the hip pose and would yank the weapon out of the sight picture.

### Hipfire vs ADS decision

`FirePulse()` branches on `RaiseSuppression::IsADSActive()`: ADS starts a blip; otherwise it plays the
animation only if `ClipSpeed::IsIdleFidgetAvailable()` (a "WPNIdleReady02 StateMachine" or
"WPNIdleReady StateMachine" clone is in the active-node list), else it skips. A lowered weapon is not
"ready", so no blip there. Each pulse re-evaluates, so aiming mid-sequence switches to blips.

### Round-robin dead end

"WPNIdleReady02 StateMachine" cycles idle stops; `WPNIdleReady05` has no `fidgetStart` transition, so
a fidget sent while it sits there is silently dropped. `ClipSpeed::ResetIdleRoundRobin()` calls the
engine's own `hkbStateMachine::setCurrentStateID(0)` (`REL::ID(656742)`, exe 0x18A0A00;
`currentStateID` @ +0xC0, confirmed via Ghidra) before each pulse, so state 0 (`WPNIdleReady03`) is
current and the event goes through the normal transition pipeline. `hkbStateMachine` was re-added to
`AnimGraphRE.h` for this.

### Sequence logic (from StressFidget, with fixes)

`OnFire()` (called from `FireDeviationHook`, once per shot-frame) sums the gap before each shot while
it is under `kGracePeriod`, giving continuous fire time; a longer gap restarts it. Once a sequence is
armed and the grace period elapses, `RollFidgetCount()` rolls 1..`kMaxFidgets`; the 2nd and each
further fidget needs a coin flip of `chance * stress^kStressCurveExp`. Stress =
`clamp(combatPressure*w + fireTime/max*w + (1 - APratio)*w, 0, 1)` (fatigue is new). Everything
pauses while chamber/reload/draw/sheathe/sprint is active. **Fix over the old version:** the old code
rolled a sequence `kGracePeriod` seconds after load with no shot fired; `s_armed` (set only by
`OnFire`/Simulate Fidget) now gates the roll.

### ADS blip

Own three-sine oscillator (separate phases and tunables from `InstabilityLayer`, which it shares only
the shape idea with), rotation only, composed in `InertiaUpdate`'s orbited chain right after the
instability rotation. Not added to `InstabilityLayer`'s direct-read sources, so a blip never feeds
instability sway. Each blip resets the phases to 0 and holds a drive for `kBlipHoldTime`, smoothed by
`kBlipTau * tauMult` exactly like instability's amplitude (so tau governs both build-up and decay).
The drive level is normalized to `1 / (1 - exp(-hold/tau))` so the smoothed amplitude peaks at 1 by
the end of the hold regardless of tau — otherwise a short hold with a long tau would never reach the
configured Maximum angles. `kBlipVariation` randomizes overall strength and per-axis share, and picks a
random sign per axis when above 0.

### Scaling

Two independent pools, each with its own Simulate toggles in the ground-truth isolation pattern:
Amplitude (multiplies the max angles) and Tau (multiplies `kBlipTau`). Same sum-of-terms,
unclamped form as `InstabilityLayer`: `1 + sum(penalty*x) - sum(bonus*x)`. Penalties: weapon weight,
arm armor weight, fatigue (`1 - AP`), movement speed, arm limb condition. Bonuses: agility, crouch,
power armor. Combat pressure is deliberately absent — it already feeds stress, so counting it again
would double it. Strength is not used (the instability layer's strength bonus is replaced by agility).
Blip frequencies are fixed tunables, not scaled, matching instability.

### Not yet verified

Built clean (`release` then `debug`); not yet tested in-game. In particular the hip path's reliance on
`IsIdleFidgetAvailable()` matching live graph node names, and the blip's felt strength, are untested.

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

**Sway/RNG mix** (`kSwayInfluence`/`kRecoilVariance`, always sum to 1.0): sway and a random draw
each contribute a unit DIRECTION only; the two are weighted, blended and renormalised, so the kick
magnitude is independent of the mix (the blended direction is unit length; yaw/pitch then scale by
`kMaxKickYaw`/`kMaxKickPitch`, so size still varies with direction). Sway's own amplitude is never
used — an earlier version scaled the kick by the raw sway velocity, so higher Sway Influence shrank
the recoil and low AP (large sway) inflated it, double-counting fatigue. Fatigue now affects recoil
only through its own Procedural Recoil terms. No sway (zero velocity) or exact cancellation falls
back to the random direction. Note the per-axis average is lower than the old formula's `max *
U[-1,1]` peaks.

**Semi-auto flat scale** (`kSemiAutoRecoilScale`): a flat multiplier rather than blended
against a live driver like every other `_PenaltyFrac`/`_BonusFrac` constant, since semi-auto
recoil isn't meant to respond to accumulation state.

### Weapon/arm-armor weight + Strength relocated from SharedTuning (2026-09-19)

`kWeaponWeightRecoilPenaltyFrac`/`kArmArmorWeightRecoilPenaltyFrac`/`kStrRecoilBonusFrac` used to be
`SharedTuning::kImpulseWeaponPenaltyFrac_Heavy`/`kImpulseArmorPenaltyFrac_Heavy`/
`kStrImpulseBonusFrac_Max`, consumed indirectly through two "provider" functions —
`WeightScaling::GetImpulseScale()` (which itself called `SpecialScaling::GetInertiaImpulseMult()`
for the Strength component). `SharedTuning.h`'s own charter requires a constant there to be
genuinely shared by ≥2 features; auditing every claimed consumer found `Fire()` here was the ONLY
real one — `AdrenalineJitter`/`FatigueOscillator` never actually called `GetImpulseScale()` despite
being listed in `SharedTuning.h`'s comment, and `InertiaUpdate::ApplyImpulse()`'s own auto-scale
branch (which would have called it) was unreachable dead code: every real call site
(`kRecoil_*`/`kFlinch_*`/`kExplosion_*`) was explicitly excluded from that branch, and no other
`SpringType` is ever passed to `ApplyImpulse`. Relocated the three constants here as ProcRecoil's
own local constants, computed directly in `Fire()` (now the shared `ApplyShot()`) the same way every
sibling term in this section already is (a local frac applied to a raw lerp read at the point of use
— no shared provider), and deleted `WeightScaling::GetImpulseScale()`/`ComputeImpulseScale()` and
`SpecialScaling::GetInertiaImpulseMult()` entirely (zero remaining callers) along with the now-dead
`ApplyImpulse` auto-scale branch. `DebugData::strRecoilMult` was added (the Strength-only
sub-component) so the SPECIAL overlay's curve-grid row — previously mislabeled "Impulse Kick
Magnitude (Recoil/Explosion/Jitter)" despite Explosion/Jitter never actually being consumers — could
keep showing an isolated Strength breakdown; it's now correctly labeled "Recoil Impulse Kick
Magnitude" only.

Translation (`kRecoil_Trans`) only fires on fully-automatic weapons — semi-auto gets rotation
alone — using independent RNG draws from the rotation impulse so the two don't move in
lockstep.

### TunableRegistry conversion (menu page "Procedural Recoil")

Every former `inline constexpr` is now a `GAHTunable`, grouped Core / Spring / Impulse Scaling /
Spring Stiffness Scaling / Recoil Accumulation. Notable decisions:

- **One shot path.** `Fire()` (real shot) and `FireSimulated(bool automatic)` (menu buttons, plus the
  sustained-fire toggle at a fixed 10 shots/s) both call `ApplyShot(bool)`, so a preview exercises the
  exact production formula. The fixed rate is deliberate: `attackDelaySec`'s meaning on automatic
  weapons wasn't verified, and a wrong rate would make the preview misleading.
- **Three independent isolation pools** (Impulse Scaling, Spring Stiffness Scaling, accumulation
  modifiers): while any toggle in a pool is on, every other term in that pool reads neutral. Brace and
  attachment scales also read neutral during an Impulse / accumulation sim so live gear can't muddy
  the preview.
- **Stiffness math has one home.** `ProcRecoil::GetStiffnessMults()` is consumed by both
  `InertiaUpdate::GetEffectiveKScale` and the overlay breakdown (previously duplicated).
- **`kWeaponWeightCurveExp` lives in Spring Stiffness Scaling**, not Impulse Scaling: only the
  stiffness term ever used it; the impulse weight term is linear. Applying it to the impulse too
  would change shipped feel.
- **New `kRecoil_ArmArmorWeightPenaltyFrac`** (default 0.40 when added, retuned to 0.10) replaces the hardcoded
  `Lerp(1.0f, 0.6f, armLerp)` in the stiffness product — same behavior at the default.
- **Accumulation is clamped to [0,1] both ways** before `pow(accum, curveExp)`: a bonus frac above
  1.0 would otherwise drive the rise negative and `pow` of a negative base is NaN. This is why those
  fracs carry no `hardMax`. `kRecoilAccumCurveExp` has `hardMin = 0` (`pow(0, negative)` = Inf).
- **`kRotRadiansPerUnit` became `GetRotRadiansPerUnit()`** since it derives from a now-mutable value.
  Spring tunables push into `kRecoil_Rot`/`kRecoil_Trans` via `ApplyRecoilSpringParams()` from each
  `onChanged` (and `Install()`), the same push pattern as `TransitionTuning`.
- **Sway Influence / Randomness** always sum to exactly 1.0: each one's `onChanged` writes the other
  to `1 - edited` (direct `.value`, so the sibling's own `onChanged` doesn't re-fire). Originally a
  `≤ 1.0` limit on the edited slider; changed to tandem movement at the user's request.
- **Pinned accumulation** (`kSimAccumulation`/`kSimAccumulationLevel`) overrides both the per-shot rise
  and `Tick()`'s decay, and applies to real automatic shots too.

- **`TunableSpec<float>::step`** (new, shared infra): the template's "[increments by N]" notes were
  never implemented — ImGui sliders have no native step and the registry had no concept of one (the
  F4SE Menu Framework just re-exports plain Dear ImGui, so this was not a framework limitation).
  The adapter now snaps slider/typed values to multiples of `step` (`SnapToStep`) and drops the
  decimals for whole-number steps. Applied to `kRecoilMaxSpeed` (50) and 8 `Flinch.h` tunables (100).

Built clean (`release` then `debug`); not yet tested in-game.

---

## ProximityBrace (`src/ProximityBrace.h`, `src/ProximityBrace.cpp`)

ADS-only wall/corner/ledge detection (8 raycast phases, one per tick) that classifies the current
brace and blends a per-system stability buff (recoil, sway, jitter, flinch, shiver), each applied by
its consumer as `(1 - buff)`.

### TunableRegistry conversion (menu page "Proximity Brace")

Groups: Core, Detection Ranges, and one buff group per brace type (Ledge / Corner / Side Wall / Rear
Wall). Notable decisions:

- **Simulate Brace toggles** (Ledge/Corner/Side Wall/Rear Wall) are mutually exclusive
  (`SelectSimulatedBrace` writes the siblings' `.value` directly so their `onChanged` doesn't
  re-fire) and force `s_currentBrace`, bypassing the ADS gate, the raycasts and the warm-up. The
  buffs then flow through every consumer's own simulation.
- **Per-buff Simulate toggles** (5 per group, 20 total, beside each slider) force that group's brace
  type AND make the buffed system visibly active, so the reduction can be tuned live. Each
  consuming system asks `ProximityBrace::IsSystemSimulated(system)` itself rather than the brace
  poking its state: Recoil → `ProcRecoil::Tick` fires sustained automatic shots; Sway →
  `FatigueOscillator` forces `apRatio = 0` (same as Exhausted); Jitter → `AdrenalineJitter` treats it as
  `kSimMaxJitter`; Flinch → `Flinch::Tick` fires a max ballistic flinch every 2 s, cycling the 8
  directions; Shiver → `WetShiver::GetShiverAmp01` returns 1.0 (bypassing wetness, enable switch and
  Aquaboy/Aquagirl) — the only Shiver preview until Wet Shiver gets its own page (since changed: it
  has one, with `kSimMaxShiver`). Only one brace type
  can be simulated at a time: turning any toggle on (Core or channel) clears every sim of a different
  type, via a table of all toggles (`SimGroups`) and direct `.value` writes.
- **`kEnabled` off now zeros the buffs.** `Tick()` used to return early and freeze whatever buff was
  last blended in, despite the header claiming every channel read back 0.
- **The slots' reset distance is runtime.** `NoHitDist()` (the largest probe range) seeds each slot's
  `dist` on `Reset()`/`SetADS()`; it can no longer be a `constexpr` once the ranges are sliders.
  Hit/miss tests still compare against the constant `RaycastUtils::kNoHit`.
- **Safety clamps by consumer trace.** The four ray lengths and `kLedgeHeightOffset` (also the down
  ray's length) have `hardMin = 1` — a zero-length raycast is degenerate. `kBuffBlendSpeed` has
  `hardMin = 0` (a negative rate makes the first-order blend diverge). The buffs have no `hardMax`:
  every consumer only multiplies an amplitude/impulse by `(1 - buff)` and never feeds it to
  `sqrt`/`pow`, so a value above 1.0 just flips a sign.

Built clean (`release` then `debug`); not yet tested in-game.

---

## ProximityLower (`src/ProximityLower.h`, `src/ProximityLower.cpp`)

Forward raycast (plus a friendly/neutral-NPC distance check) drives a spring-smoothed `lowerFactor`
that blends the weapon toward a lowered pose; also drives `LoweringBlock` and input blocking.

### TunableRegistry conversion (menu page "Proximity-based Lowering")

Groups: Core, Distances, Spring, Rifle Pose, Pistol Pose, Water Raise Blend. No Scaling group (the
feature has no weight/fatigue/SPECIAL scaling). Notable decisions:

- **Simulate Wall / NPC Proximity** are mutually exclusive and replace the detected factors with a
  forced 1.0 on one channel (0 on the other, so the NPC toggle selects the NPC spring) — the raycast
  and NPC lookup are bypassed, but the gates that force the weapon up (ADS, sprint, relaxed
  lowering, fire suppression) still zero the target afterwards. The overlay's debug path mirrors it.
- **Simulate Fast Raise** is an edge latch, not a level condition: turning the active simulation OFF
  while it is on sets `s_fastRaiseActive` directly (`OnSimProximityChanged`). `Tick()` already clears
  that flag once `lowerFactor` settles, which is safe here because the latch happens at the START of
  a raise (lowerFactor ≈ 1), unlike an enable edge — see the CrouchLower round-2 note.
- **Simulate Pistol Pose / Simulate Water Raise** force `isPistol` (even with Use Pistol Pose off) and
  `rf = 1` respectively, and start a simulated wall lowering if none is running (a pose is only
  visible while lowered).
- **Distance pairs self-correct** (`KeepObstacleMaxAboveMin` etc.): they are genuine ranges
  (`ProximityFactor` divides by their difference), so each slider pushes its sibling to keep
  Min ≤ Max, via direct `.value` writes. `kMaxDist` and `kFriendlyMaxDist` have `hardMin = 1`
  (`kMaxDist` is also the detection ray's length).
- **Runtime derivations:** the file-scope degree→radian `constexpr`s and `kNoHit` (= `kMaxDist`) are
  now computed at use (`NoHit()`, `DegToRad` in `GetNodeContribution`).
- **Safety clamps by consumer trace:** spring K/damping `hardMin = 0` (feed `CriticalDamping`'s
  `sqrt`); `kPowerCurveExponent` `hardMin = 0` (a negative exponent on a base approaching 0 blows the
  lowering target up). Pose angles/translations feed rotation/translation only — unbounded.

Built clean (`release` then `debug`); not yet tested in-game.

---

## RaiseSuppression (`src/RaiseSuppression.h`, `src/RaiseSuppression.cpp`)

Shared timers (fire/melee, movement reversal, crouch start) plus the ADS/sprint/hard-lowered flags
that the lowering systems read to decide when to snap the weapon back up.

### TunableRegistry conversion (menu page "Raise Suppression")

One Core group: three duration/window sliders and two Simulate buttons (Fire Suppression, Crouch Raise). Notable decisions:

- **No master switch.** The feature is a shared gate (read by Proximity/Speed/Crouch lowering, Pitch
  Leveling, InstabilityLayer and others), so the page has no `Enabled` toggle and nothing grays out
  as a whole. The movement thresholds (0.5 / 0.2 / -0.1) stay hardcoded — empirically playtested.
- **`kReversalSuppressDuration` is shared with crouch-start suppression** (the real code already
  reused it); the tooltip says so rather than adding a separate tunable.
- **Simulate buttons start the same timers the real triggers do** (`TriggerFastRaise`,
  `SimulateCrouchRaise`), each grayed out unless a simulation that actually READS that timer is on
  in another tab: Fire Suppression → Proximity-based Lowering's Wall/NPC Proximity (ProximityLower
  reads only the fire timer) or Pitch Leveling's Max Upward/Downward Leveling; Crouch Raise → Pitch
  Leveling's leveling sims or Speed-based Lowering's; Fire Suppression also accepts every Crouch
  Raise requisite plus Button-Toggled Lowering's (see below). CrouchLower's own simulation is
  deliberately NOT a requisite: it bypasses every suppression gate, so neither button would visibly
  do anything with it. Audit of every timer reader (2026-11-07): `SpeedLower` reads `IsSuppressed()`
  AND `IsFastRaiseTriggered()` (fire, reversal and crouch timers); `RelaxedLower` reads only
  `IsFireSuppressActive()` (it resets its pose); `InstabilityLayer` reads the fire timer only as a
  gate on its world-camera weighting (`fireGated`), which matters only while one of its animation
  gates is open — indirect, deliberately not a requisite. Both unconverted readers were wired up
  front with a **provisional** simulate toggle each, declared on a not-yet-converted header (the
  rest of those headers is still `constexpr`; the toggles have no menu page until those features are
  converted, and their final label/placement is settled by their own templates):
  `SpeedLower::kSimSpeedLowering` (now converted — see that section) forces the speed factor to 1.0
  in `Tick()` (still subject to suppression, so all three timers are visible) and gates both
  buttons; `RelaxedLower::kSimToggleLowering` (now converted — see that section) calls the real
  `Toggle()` (same WaterRaise guard as the hotkey path), ends itself in `Tick()` when a gate clears
  the lowering, and gates Fire Suppression only.
- **No Simulate Movement Reversal button** (removed on request): configuring happens while stationary,
  and counterstrafing with the menu closed is trivial, so `kReversalSuppressDuration` carries an
  info Notice saying so instead.
- **Disabled-state tooltips (new shared infra).** `Entry::descriptionWhenDisabled` /
  `ActionSpec::descriptionWhenDisabled` give a grayed-out entry its own tooltip (here: what must be
  on first); when enabled the normal description is shown, which doesn't mention the requisite. ImGui
  reports a disabled widget as not-hovered, so the adapter passes `AllowWhenDisabled` to
  `IsItemHovered` for entries that set one — before this, no disabled entry showed any tooltip.
- **No safety clamps needed.** The durations only seed countdown timers and the window is only
  compared against an elapsed time; a non-positive value simply never triggers.

Built clean (`release` then `debug`); not yet tested in-game.

---

## AdrenalineJitter (`src/AdrenalineJitter.h`, `src/AdrenalineJitter.cpp`)

Two independent oscillator-amplitude contributions sum into one shared 3-axis jitter
oscillator: an adrenaline-rank-driven contribution (`adrenAmp`, requires
`AdrenalineRedone.esp` and rank > 0) and a `WetShiver`-driven wet/cold contribution
(`shiverAmp`, always independent of adrenaline). Both read the same driver values once per tick
(`weaponLerp`, `armLerp`, `armCond`, `combatPressure`; `percLerp` feeds `adrenAmp` only) but apply them through
entirely separate, independently-tunable constant sets — nothing is shared beyond the raw
driver reads.

`adrenAmp`'s gate (`kEnabled && s_espFound && s_adrenalineAV`) is checked inside the adrenaline
branch rather than as an early-return, so the shiver contribution keeps running even when
adrenaline jitter alone is disabled. The gate is bypassed by `kSimMaxJitter`, `kSimRank`, or
ProximityBrace's jitter simulate, so those apply `adrenAmp` even when disabled or the esp is missing.

**The `0.91473` magic constant** (`OnFire()`, `Tick()` and `GetDebugData()`, feeding
`MathUtils::InverseLerp(0.0f, 0.91473f, percLerp)`): the value of
`SpecialScaling::GetPerceptionLerp()`'s own curved output at PER 9, used as the ceiling for
fire-suppression benefit instead of the raw 1.0 a PER 10 stat would produce — a deliberate
design choice so PER 9 already grants full suppression-depth/duration relief without requiring
the true stat cap.

### `ComputeAdrenAmp`/`ComputeShiverScale`

Both `adrenAmp` and `shiverAmp` are computed once (`ComputeAdrenAmp` here,
`WetShiver::ComputeShiverScale` there) and called from both `Tick()` and `GetDebugData()`, so the
two can't drift apart on a future tuning change. `GetDebugData()` calls `ComputeAdrenAmp`
unconditionally (showing the hypothetical state even while disabled), while `Tick()` only applies it
when `kEnabled && s_espFound && s_adrenalineAV` all hold, or a simulate bypass is on.
`WetShiver::ComputeShiverScale` stays owned by `WetShiver` even though `AdrenalineJitter::Tick()` is
its only non-debug caller.

### Menu tunables and simulate toggles (first feature converted to `TunableRegistry`)

All former `inline constexpr` tuning constants are now `TunableRegistry::GAHTunable<T>`, grouped
"Core" (raw waveform: frequencies, modulation, max angles, peak rank/dropoff, fire-suppression
timing) and "Scaling" (adrenaline-amplitude bonuses/penalties) under the "Adrenaline Jitter" menu
page (since changed: the waveform, max-angle and fire-suppression tunables/sims now sit in a "Shared
Oscillator" group mirrored on the Wet Shiver page, so edits affect both) — the template these
categories and per-tunable ranges/defaults came from is the source of truth, not re-derivable from
the code alone. `kAllFreqs[3]`/`kModFreqs[3]` (C-arrays) became three separate named tunables each
(`kRollFreq`/`kPitchFreq`/`kYawFreq`, `kRollModRate`/`kPitchModRate`/`kYawModRate`) per the
template's explicit per-axis naming; `Tick()` and `GetDebugData()` rebuild a local `float[3]` from
them each call instead of indexing a `constexpr` array. `kMaxRoll`/`kMaxPitch`/`kMaxYaw` (radians)
can no longer be file-scope `static constexpr` derived from the now-runtime-mutable `kMaxRollDeg`
etc. — they're computed fresh via `MathUtils::DegToRad` at the top of both `Tick()` and
`GetDebugData()` instead (cheap, no caching needed).

Three simulate mechanisms, all `transient` (never persisted, always reset to their default each
session — see ARCHITECTURE.md#TunableRegistry):
- **`kSimMaxJitter`** (Core) forces `bell = 1.0` unconditionally (bypassing `GetAdrenalineRank()`/
  `BellCurve()` entirely) so the Core waveform sliders can be previewed without
  `AdrenalineRedone.esp` or real peak adrenaline. It also bypasses `Tick()`'s
  `kEnabled && s_espFound && s_adrenalineAV` gate — simulate is a tuning aid, not gameplay.
- **`kSimRank`+`kSimRankValue`** (Core) previews `BellCurve()`'s shape at any rank 1-10, not just
  peak — `kSimRankValue`'s slider is grayed out via `isEnabled = [] { return kSimRank.value; }`
  (F4SE Menu Framework's adapter wraps it by hand in `BeginDisabled`/`EndDisabled`). Has no
  visible effect while `kSimMaxJitter` is also on, since
  that forces bell to 1.0 regardless of rank.
- **`kSimFireSuppress`** (Shared Oscillator) is a `GAHActionButton`, not a tunable — its `invoke` calls
  `AdrenalineJitter::OnFire()` directly, starting the real suppression timer without an actual
  shot. **Confirmed real incident**: this button originally shipped with `.invoke` unset (a plain
  oversight) — pressing it called a null `std::function<void()>`, throwing `std::bad_function_call`.
  An uncaught C++ exception terminates via `abort()`, which does **not** go through F4SE's
  SEH-based crash logger (that only catches structured exceptions like access violations), so the
  game died with no crash log at all — the actual symptom reported. Fixed by wiring the callback
  (a forward-declared `void OnFire();` near the top of the header, since the real declaration
  lives with the rest of the public API further down, after the tunables) and, as defense against
  this exact class of bug recurring for a future `GAHActionButton`, the adapter now null-checks
  before invoking (`F4SEMenuFrameworkIntegration`'s button press) instead of trusting every
  declaration to remember `.invoke`.
- **`kSimPerceptionRank`+`kSimPerceptionRankValue`** (Shared Oscillator, added 2026-09-20) previews fire
  suppression duration (`kFireSuppressMin`/`Max`) at any Perception 1-10 instead of the real live
  stat — same shape as `kSimRank`/`kSimRankValue` just above it. Routes through a new
  `GetEffectivePerceptionLerp()` helper (returns `SpecialScaling::ComputeStatCurve(simulated
  value)` when the toggle is on, else the real `SpecialScaling::GetPerceptionLerp()`) consumed by
  ALL THREE places `percLerp` used to be read directly — `Tick()`, `OnFire()`, and
  `GetDebugData()` — so pressing `kSimFireSuppress` while this is on previews the exact duration
  that simulated Perception level would actually produce, and the ongoing suppression-depth calc
  in `Tick()` also reflects it. `SpecialScaling::ComputeStatCurve()` is a new public wrapper around
  the existing private `GetCurveMult()` (the same curve every cached SPECIAL lerp already uses),
  added specifically so simulate/preview tooling elsewhere can apply the real stat curve to an
  arbitrary value without touching live player state — reusable by any future `kSimXRank`-style
  toggle for another SPECIAL stat. Since `percLerp` also feeds `ComputeAdrenAmp`'s `percFactor`
  (jitter amplitude), the simulated Perception affects jitter amplitude too when no Scaling-group
  simulate toggle is fighting it (that group's own `kSimPerceptionBonus`/`anyScalingSim`
  ground-truth-isolation override, inside `ComputeAdrenAmp`, still wins when active) — expected
  and consistent with how every other simulate toggle in this codebase shares its underlying
  driver with whatever else reads it.
- **Nine Scaling simulate toggles**, one per bonus/penalty fraction (not `kPercCurveExp`, a shape
  exponent rather than a magnitude — it has no toggle of its own, same as `kFallCurveExp`/
  `kPeakRank` sharing Core's rank-simulate mechanism instead of getting their own). Each forces
  its one input to the value that maximizes that factor's effect (e.g. `kSimPerceptionBonus`
  forces `percLerp = 1.0f` inside `ComputeAdrenAmp`, ignoring `SpecialScaling::GetPerceptionLerp()`
  for that call) and its `onChanged` sets `kSimMaxJitter.value = true` — per the template's "this
  automatically toggles maximum jitter on too" — so the isolated effect is visible without also
  needing to be at peak adrenaline rank. Declared directly above its corresponding slider in
  `AdrenalineJitter.h` (not grouped separately) so both adapters render each toggle immediately
  before the value it gates, matching declaration order.

### Ground-truth isolation — why simulating one Scaling factor neutralizes the rest

Confirmed real requirement, added after the initial simulate-toggle implementation: `ComputeAdrenAmp`
computes `anyScalingSim` (an OR across all nine Scaling `kSimX` toggles — Core's `kSimMaxJitter`/
`kSimRank` are **not** included, that's a different kind of preview). While `anyScalingSim` is
true, every input that ISN'T actively being simulated is forced to its *neutral* value instead of
reading live game state, rather than the earlier design (each toggle forced only its own input,
leaving every other input live) — so a single simulate toggle now shows that factor's effect in
true isolation, and stacking several toggles together shows exactly their combined effect with
nothing else contaminating the result. Neutral values differ per term because the multiplier
formulas aren't uniformly shaped: most inputs (`weaponLerp`/`armLerp`/`percLerp`/`combatPressure`/
`speedFactor`/`crouchBlend`) are neutral at `0.0`, `inPowerArmor` is neutral at `false`, but
`armCond` and `apRatio` (`FatigueSystem::GetAPRatio()`) are neutral at `1.0` — their multipliers are framed as
`1 + frac * (1 - input)`, so `input = 1` is what makes the `(1 - input)` term vanish. Getting this
wrong for those two would silently apply full penalty as the "neutral" state instead of none.
`braceMult` (`ProximityBrace::GetStabilityBuff`) is isolated the same way (neutral at `1.0`); it
previously read live state, so a braced player saw a shrunken preview.

`kEnabled` (the master feature toggle, pre-existing before the menu conversion) is now also a
`GAHTunable<bool>` — first tunable declared in Core, persisted, default `true`. This broke
`DebugOverlay.cpp`'s direct `ImGui::Checkbox("Adrenaline Jitter Enabled", &AdrenalineJitter::kEnabled)`
binding (needs an actual `bool*`, and `&kEnabled` is now `GAHTunable<bool>*`) — fixed to
`&AdrenalineJitter::kEnabled.value`. The other ~25 features' still-unconverted `kEnabled`s remain
plain `bool`, so this fix is local to this one call site for now; converting another feature's
`kEnabled` later will need the same one-line fix at its own `DebugOverlay.cpp` binding.

**Page-level status banner**: `AdrenalineJitter::Install()` calls
`TunableRegistry::Registry::Get().SetPageStatus("Adrenaline Jitter", severity, text)` at every one
of its exit paths (esp not found, `TESDataHandler` unavailable, `HC_Adrenaline` missing/invalid,
or the success case) — this is a **page-level** message (top of the whole "Adrenaline Jitter"
pane, in both the in-menu page and its popout, since both call the same `RenderPage`), not a
per-`Entry` `Notice`. See `TunableRegistry`'s own section below for the `SetPageStatus`/
`GetPageStatus` mechanism itself, which is generic — any future feature that needs a top-of-page
message (missing master plugin, incompatible game version, etc.) uses the same call, no new
registry work required.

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
shot-count delta: `scale = 1 / max(0.1, 1 + kRunawayAccumScaleFrac * (instShots - baseShots))`,
then clamped to `[kAttachmentScaleMin, kAttachmentScaleMax]`, so each extra runaway-free shot buys a
diminishing, bounded reduction (the 0.1 floor keeps a negative delta off a zero/negative denominator).

`GetEquippedWeaponData()` centralizes the equipped-items walk + instance-data-with-base-fallback
pattern (see CLAUDE.md) that `ProcRecoil::Fire()`/`GetDebugData()` each used to reimplement
independently.

### TunableRegistry conversion (2026-09-19)

All 3 constants (`kAttachmentScaleMin`, `kAttachmentScaleMax`, `kRunawayAccumScaleFrac`) converted
onto `GAHTunable<float>` under a single "Core" group — no Scaling group, since this feature has no
bonus/penalty fractions to isolate and no simulate toggles. Unlike every other converted feature,
this one had no pre-existing enable/disable concept at all — `Install()`/`Tick()` always ran
unconditionally. Added `kEnabled` (defaults true) as this feature's own master switch: when off,
`RefreshCache()` skips its equipped-weapon walk entirely and writes the neutral value (1.0) to
both cached scales on every refresh, so `GetRecoilImpulseScale()`/`GetRecoilAccumScale()` return
1.0 within `kWeightCacheFrames` of toggling off,
composing with `ProcRecoil` exactly as if no attachment were scaling anything. `kAttachmentScaleMin`/
`Max` bound BOTH `recoilImpulseScale` and `recoilAccumScale` (not just impulse) — this was clarified
with the user before converting since the original inline comment only mentioned "both output
scales" ambiguously.

**Bug (in-game, same day): Min slider above Max crashed with a `std::clamp` debug assertion.**
As `inline constexpr`, `kAttachmentScaleMin < kAttachmentScaleMax` was a compile-time-authored
invariant that could never break. Converting both to independent sliders over the same 0.01–10.0
range removed that guarantee — dragging Min above Max in the menu passed an inverted `lo > hi`
pair straight into `std::clamp`, tripping its precondition assert in a debug build (silently
wrong, not a crash, in release). Fixed by computing `scaleLo = min(kMin, kMax)` / `scaleHi =
max(kMin, kMax)` once per `RefreshCache()` call and clamping against those instead of the raw
tunables directly. General lesson: converting a compile-time-ordered constant PAIR into two
independent runtime sliders needs an explicit reorder step at every consumption site — the
ordering invariant doesn't come along for free just because the menu widget has its own min/max
bounds per-slider.

**Follow-up, same day: self-correcting Min/Max sliders, applied project-wide.** The `RefreshCache()`
reorder above prevents the crash but leaves the two sliders free to visually cross in the menu
(Min showing above Max with no feedback). Added `KeepScaleMaxAboveMin()`/`KeepScaleMinBelowMax()`
(defined in `AttachmentScaling.cpp`, forward-declared in the header — same forward-decl-before-both-
objects-exist pattern as `CQBAiming::SetSimulatedActive`) wired to each tunable's own `onChanged`:
dragging one past the other pushes the other to match, so the pair can never cross. Direct `.value`
assignment (not `setNumeric()`), so this doesn't re-trigger the sibling's own `onChanged`.

Audited every other converted page for the same shape (two independent sliders bounding a range
together) and initially applied the identical treatment even where there's no crash risk (all
consumed via `std::lerp`, not `std::clamp`) to `AdrenalineJitter.h`'s `kFireSuppressMin`/
`kFireSuppressMax` AND to 9 "Calm"/"Stressed" pairs in `ClipSpeed.h`'s "Dips and Reversals" group
(`kChamberDipBaseChance`/`MaxChance`, `kChamberDipMinWidth`/`MaxWidth`,
`kChamberDipMinDepth`/`MaxDepth`, `kChamberReversalBaseChance`/`MaxChance`,
`kChamberReversalMinDuration`/`MaxDuration`, `kChamberReversalMinSpeedMult`/`MaxSpeedMult`,
`kDrawDipBaseChance`/`MaxChance`, `kDrawDipMinWidth`/`MaxWidth`, `kDrawDipMinDepth`/`MaxDepth`).

**Reverted for ClipSpeed, same day: the 9 Calm/Stressed pairs are NOT a min/max range and must
allow "backwards" values.** Per explicit user correction: these tunables aren't a strict min<=max
bound like `AttachmentScaling`'s pair — they're two independent lerp endpoints keyed to combat
pressure (0% = Calm, 100% = Stressed), and the user wants the freedom to set, e.g., a smaller
"Stressed" dip width than "Calm" if that's the tuning they want. Self-correction there was wrong:
it silently overwrote an intentional design choice. Removed `KeepChamberDip*`/`KeepChamberReversal*`/
`KeepDrawDip*` entirely (forward decls in `ClipSpeed.h`, definitions in `ClipSpeed.cpp`, `onChanged`
wiring on all 18 tunable declarations) — these 9 pairs are back to independent sliders with no
cross-slider coupling, matching every other bonus/penalty fraction pair in this codebase.
`AttachmentScaling`'s pair and `AdrenalineJitter`'s `kFireSuppressMin`/`Max` KEEP the self-correcting
treatment — those are genuine min<=max ranges, not Calm/Stressed curve endpoints. **General lesson:
before applying the self-correcting-pair pattern to a Min/Max-named tunable, confirm with the user
whether it's actually a strict range (like a safety clamp) or a pair of independent curve endpoints
that happen to usually go the same direction (like a Calm/Stressed lerp) — the naming alone doesn't
tell you which.**

Also fixed a separate, unrelated latent bug found during this audit: `kChamberDipEdgeMargin`/
`kDrawDipEdgeMargin` (single sliders, not a pair) feed `std::uniform_real_distribution(margin,
1.0-margin)` in `ClipSpeed.cpp`'s `RollDips` — a margin >= 0.5 inverts that distribution's bounds,
same UB/assert class as the `std::clamp` bug above. Fixed at the source by capping both tunables'
declared `.max` to `0.49` instead of `1.0` (stale INI values above the new cap are clamped down
automatically by `TunableRegistry::Load()`'s `setNumeric()` call — no migration step needed). See
`ARCHITECTURE.md#ClipSpeed` is not a separate section; this note lives here since it was found
while auditing AttachmentScaling's own bug class, not as part of a ClipSpeed-focused session.

`SharedTuning::kMinScale`/`kMaxScale` (used by `FatigueSystem.cpp`, `Flinch.cpp`,
`WeightScaling.cpp` the same way `AttachmentScaling` used its own pair) is still plain `inline
constexpr`, not yet converted — flagged here so a future `SharedTuning` conversion applies this
same self-correcting-pair treatment from the start rather than rediscovering the crash.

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

If a stance transition (`CameraHooks::IsStanceTransitionActive()`) starts while camComp tracking
is still open, it commits immediately — freezing at whatever `s_camCompScreen` currently holds —
and never resumes tracking for that ADS hold.

An earlier version paused sampling during the transition and resumed after, assuming the camera
position becomes trustworthy again once it settles. It doesn't: `CameraHooks`' stance-negation
follower relaxes to 0 as the transition finishes, so at full settle the position reflects the
*new* stance. Resuming a diff against the pre-transition hipfire baseline then reads the entire
stance-height change as anchor-swap — since camComp's baseline is only ever captured pre-ADS in
one stance, committing the partial sample is the only safe option after a mid-hold stance change.

The same check applies when tracking starts: if a stance transition is already active on the
first ADS frame, camComp freezes at once without sampling. The re-arm doesn't clear
`s_camCompScreen`, so that freeze holds whatever value the previous ADS hold left behind. Known
limitation, not a bug: crouching while entering ADS shows no problem in-game, and toggling CQB
aim before the ~0.25s ADS transition completes giving the wrong pose is accepted.

### Negation sign convention

The measured displacement, once projected to screen space, is stored negated
(`s_camCompScreen = { -dispScreen.x, -dispScreen.y, -dispScreen.z }`) — `GetNodeContribution`'s
translate output is the offset actually applied to the camera, which must be the negation of
the raw measured drift to cancel it (same `transDev → appliedTrans` relationship
`ReloadADSHold::Update()` uses). Dropping this negation once pushed the viewmodel further from
center instead of cancelling the drift.

### Hipfire baseline settle timer

The hipfire position baseline (`s_hipfireCamPos`) is only (re-)captured once genuinely not-ADS
continuously for `kCamCompHipfireSettleSec` (same idea as `FovSmoothing`'s `s_hipfireFovTarget`
gate, but time-based at 0.3 s where FovSmoothing uses 2 frames), not on the first not-ADS frame —
the camera-bone position is still visibly transitioning throughout the ADS-exit blend, and a short
gate kept re-syncing the baseline to the still-moving pose, causing a jolt on ADS exit.

### Spring stiffness scaling

`ComputeEffectiveSpringK` scales the pose-factor spring's base stiffness by the same
contextual signals `RelaxedLower::GetStiffnessAndDamping` / `ClipSpeed::ComputeRampWindowFromInputs`
already use for their own springs/ramps (weapon/arm weight, movement speed, fatigue, arm
condition, Strength, crouch, combat pressure, power armor) — one shared implementation used by
both `Tick()` and `GetDebugData()`, since CQB only has one spring state, unlike
`RelaxedLower`'s lower/raise branches.

### TunableRegistry conversion (2026-09-18)

Converted onto `TunableRegistry::GAHTunable<T>` per [[project_tunable_registry_conversion]] —
Core (hotkey, remember-default, spring K/zeta, roll/pitch/yaw pose angles) and Scaling (all 9
stiffness bonus/penalty fractions, each with its own simulate toggle). `translateX/Y/Z` were
deliberately left as plain `Params` fields, out of scope for this pass — still editable live via
the debug overlay's own reduced "Tuning: Translate Offset" panel.

**Live tunables are read directly every frame, not cached in a `Params` struct.** Before this
conversion, a `Params` struct held `rollAngle`/`pitchAngle`/`yawAngle`/`springK`/`dampingRatio`/
`translateX`/`Y`/`Z` and `Tick()`/`GetNodeContribution()` read a cached `s_params` copy.
Converting those fields to `GAHTunable<float>` while still reading them through the cached copy
would have required a `SetParams()`-style push on every single edit (mirroring
`TransitionTuning::ADS`'s `BuildSpringParams()`/`onChanged` push pattern) just to make menu edits
visible — unnecessary plumbing for fields with no other consumer. Instead ALL eight fields
(translate included, once `kTranslateX`/`Y`/`Z` were added per the user's follow-up template —
the first template draft omitted them, an oversight) were dropped from `Params`, and the whole
`Params`/`kDefaults`/`SetParams`/`GetParams` API was deleted outright once nothing needed it
anymore. `Tick()`/`GetNodeContribution()`/`GetDebugData()` read `kSpringK`/`kDampingRatio`/
`kPoseRollAngleDeg`/`kTranslateX` etc. directly, so a menu edit is visible on the very next frame
with no push step.

**The debug overlay's old "Tuning (live, no rebuild needed)" panel was removed entirely, not
reduced.** An intermediate version of this conversion kept a reduced "Tuning: Translate Offset"
panel for the still-unconverted translate fields — once those were added as `kTranslateX`/`Y`/`Z`
tunables, EVERY field the old panel edited was now covered by the Menu Framework page, so the
panel was deleted outright, matching `AdrenalineJitter`/`TransitionTuning::ADS`/`::Stance`
precedent (none of those have any overlay "Tuning" panel left either — see the lesson in
`feedback_tunable_conversion_lessons`). The pose-deflection bars in Section 3 (`Trans X/Y/Z`,
`Rot Roll/Pitch/Yaw`) now read `kTranslateX`/`kPoseRollAngleDeg` etc. directly instead of going
through the deleted `Params`/`GetParams()`.

**"Simulate Toggle CQB Aim Pose" auto-enters ADS, but never auto-exits it.** Initial design had
`SetSimulatedActive(true)` gated behind `ComputeAvailable()` (a no-op unless the player was
already, genuinely ADSing — mirroring `Toggle()`'s own gate). The user clarified the intended
behavior is closer to a real convenience toggle: pressing it should get you into ADS if you
weren't already, so the pose is immediately visible, but un-pressing it must never kick you out
of ADS — only the pose itself turns off, exactly as if the player had pressed the real hotkey
while manually staying aimed. Implemented via `InputBlockHooks::RequestSyntheticADSPress()` (a
**one-shot** synthetic press, not the continuous `RequestSyntheticADSHoldPress()`/`Release()` pair
`TransitionTuning::ADS`'s Hold Aim uses) — confirmed via that existing mechanism's own doc
comment/ARCHITECTURE.md history that a single synthetic press is enough to land the game in a
genuinely-aiming `gunState`, which then self-sustains without a continuously-held synthetic input;
the mod's own tracking (`s_awaitingHoldRestoreRelease`) releases the *synthetic* button on its own
once that's confirmed, leaving the player in a completely real, unforced ADS state indistinguishable
from having pressed the real key. This is also why the earlier `ReleaseCQBSimPoseIfActive`
popout/menu-close safety net (modeled on `ReleaseHoldAimIfActive`/`ReleaseHoldCrouchIfActive`) was
removed: those exist because Hold Aim/Hold Crouch are continuously-reasserted overrides with no
natural persistent representation if left engaged with the UI closed. `kSimTogglePose` has no such
risk — its one-shot ADS-entry resolves itself within a few frames regardless, and its own
`s_desiredOn = true` is a legitimate, visible, intentional persistent state (identical to what
pressing the real hotkey leaves behind), not a hidden stuck override.

**Hotkey exposed as a click-then-capture-next-keypress button, matching MagnaScopes' own real
ground-truth implementation — corrected twice, 2026-09-18.** `kHotkeyCode` is the first tunable in
this codebase to need a keybind widget — no TunableRegistry `Kind` supported this before. Two
rounds of correction were needed to land on the actual ground truth:

1. An earlier pass modeled `Kind::kKey` on what looked like `DCCStudios/MagnaScopes`' own Night
   Vision hotkey widget (`ImGuiImpl.cpp`'s `KeyBindingSection` on the vendored `master` checkout, a
   plain `ImGui::Combo` over `mainKey[]`) and shipped a dropdown.
2. The user corrected this to a click-to-capture button — a reasonable, hand-built implementation,
   but not actually ported from MagnaScopes, since a repo-wide grep (including for "thermal" —
   there is no Thermal Vision feature anywhere in the vendored `master` checkout) turned up no
   capture mechanism in that copy at all.
3. The user pointed at a specific location — "Scope Customization" menu's "Hotkeys" section — which
   led to checking `git log`/`git branch -a` in the vendored MagnaScopes repo itself: it has an
   `origin/magnascope` branch, ahead of `master`, containing commit `98a51fc` ("Vision hotkeys:
   capture-to-bind, mouse buttons, modifier families") — the actual ground-truth rework of that
   exact section, never merged to `master` and so absent from what this repo's own `master`-only
   reference had been checked against. **Lesson**: when a referenced feature can't be found in a
   vendored copy, check that copy's OWN other branches/tags before concluding the feature doesn't
   exist anywhere in it — `git branch -a`/`git log --all` on a vendored dependency is cheap and
   should be tried before telling the user their memory of a real feature must be wrong.

Rebuilt a second time to match `98a51fc` structurally (`F4SEMenuFrameworkIntegration.cpp`):
- `TunableSpec<int>::isKey` still selects `Kind::kKey` at construction instead of `Kind::kInt` —
  that part of the design held up across both corrections.
- `kVkKeyNames[]` (still `mainKey[]` ported verbatim, index 0 = "None"/stored value -1, index *i*
  = VK code *i-1*) is kept as the **fallback** tier of `VkKeyDisplayName`, exactly as `98a51fc`
  keeps its own copy of `mainKey[]` for the same purpose — not the primary lookup.
- `VkKeyDisplayName(vk)`: primary lookup is `GetKeyNameTextA` off the active keyboard layout
  (`MapVirtualKeyA(vk, MAPVK_VK_TO_VSC)` to get a scan code, packed into a synthetic WM_KEYDOWN-
  shaped `lParam` — scan code in bits 16-23, extended-key flag in bit 24 for the same fixed set of
  extended keys `98a51fc` lists), falling back to `kVkKeyNames` when that fails, then a
  `"Key 0x%02X"` hex label as the last resort — the exact three-tier chain `98a51fc` uses.
- Capture state is a `VkKeyCapture{ active, armPending, heldAtStart[256] }` struct — matching
  `98a51fc`'s own struct field-for-field — stored in `std::unordered_map<std::string, VkKeyCapture>`
  keyed by the tunable's `key`, rather than `98a51fc`'s two named globals (`nvKeyCapture`/
  `thermalKeyCapture`): a map scales to however many `kKey` tunables ever exist (e.g. a future
  `RelaxedLower` hotkey conversion) without a new global per one, which is the only structural
  difference from the reference and is itself just GunsAreHeavy's own established "N pages, no
  per-page global" precedent (`F4SEMenuFrameworkIntegration.cpp` already does this for popout
  windows) rather than a deviation worth avoiding.
- `ProcessVkKeyCapture` mirrors `98a51fc`'s `ProcessVkKeyCapture` exactly: `armPending` defers the
  `heldAtStart` baseline snapshot to the first poll *after* the click that opened capture (not the
  click itself), and a per-frame sweep clears a stale `heldAtStart` flag once that key is actually
  released — so a key already held when capture started (e.g. a modifier used to navigate the menu)
  CAN still be bound once the player releases it and presses it again. The first (now-superseded)
  click-to-capture attempt snapshotted the baseline synchronously in the click handler and never
  cleared held flags afterward, so it lacked this release-and-rebind capability entirely — a real
  behavioral gap the ground truth doesn't have.
- Escape cancels with no decision; **Tab unbinds** (sets -1) — both handled inside the same capture
  poll, not a separate always-visible "Unbind" button (which the first attempt had and this drop-
  ped, since `98a51fc` has no such button either — Tab-during-capture is the only path back to -1).
- Clicking the button again while already capturing cancels it (`capture.active = !capture.active`)
  — a toggle, not just a starter, same as `98a51fc`.
- `kHotkeyCode`'s `max` was widened from 183 to `kMouseButtonCodeBase + 4` (260) to fit the unified
  mouse-button code space below.

### Mouse buttons and modifier chords — full architectural parity, not just the menu widget (2026-09-19)

The two corrections above only ported `98a51fc`'s MENU-side mechanism. The user clarified the
intent was full parity, including the actual gameplay-side input dispatch `98a51fc` also
rewrote (`main.cpp`'s `BSInputEventReceiver` hook) — not just its capture widget. Ported that half
too, adapted to this codebase's own input architecture (`RE::PlayerInputHandler`'s
`ShouldHandleEvent`/`HandleEvent`, not a raw receiver hook the way MagnaScope's optics/vision keys
work):

**Unified code space** (`TunableRegistry::kMouseButtonCodeBase = 256`): a `Kind::kKey` tunable's
stored value is either a raw keyboard VK code (0-0xFE) or `kMouseButtonCodeBase + n` for a mouse
button, where *n* is `RE::ButtonEvent::idCode`'s own numbering for `RE::INPUT_DEVICE::kMouse`
(0=Left, 1=Right, 2=Middle, 3=X1, 4=X2). This numbering is **inferred from `98a51fc`'s own
arithmetic** (`VK_MBUTTON`→258, `VK_XBUTTON1`→259, `VK_XBUTTON2`→260, i.e. `0x100 + {2,3,4}`), not
independently Ghidra-confirmed in this codebase — corroborated by a second, independent
implementation reaching the same numbers, but still unverified in GunsAreHeavy's own event stream.
`InertiaUpdate.cpp`'s `HandleEvent` logs `F4SE::log::debug("CQBAiming: mouse hotkey fired,
idCode={}", ...)` on every mouse-triggered fire specifically so a wrong assumption is diagnosable
from the F4SE log alone (per the top-level CLAUDE.md's "log liberally" convention) rather than
requiring a fresh Ghidra session if a mouse-bound hotkey ever silently does nothing. Left/Right
mouse stay permanently uncapturable (`ProcessVkKeyCapture`'s mouse scan only checks Middle/X1/X2) —
same as `98a51fc`, since those already mean fire/ADS.

**Modifier chords** (`Kind::kModifier`, `CQBAiming::kHotkeyModifierCode`): a small fixed
None/Shift/Ctrl/Alt `ImGui::Combo`, added as a genuinely new `TunableSpec<int>::isModifier` flag
alongside `isKey` (mutually exclusive; `GAHTunable<T>::KindOf` now takes both runtime bools and
checks `isKey` before `isModifier`). Stored value is `TunableRegistry::kModifierNone` (-1) or the
LEFT-side VK of a pair (`kModifierShiftVk`=160, `kModifierCtrlVk`=162, `kModifierAltVk`=164) —
matching `98a51fc`'s own storage convention exactly, including accepting either physical side at
dispatch time (a stored 160 matches a live 160 OR 161). `kHotkeyModifierCode.isEnabled` grays it
out while `kHotkeyCode` is unbound (-1), since a modifier means nothing without a main key.

**Modifier-held check reads live state, not a tracked event stream — a deliberate simplification
from `98a51fc`, not a partial port.** `98a51fc`'s own `hasCombo`/`hasThermalCombo` booleans are
maintained by watching the modifier key's own press/release `ButtonEvent`s arrive through its raw
receiver hook — necessary there because that hook processes the whole raw event queue procedurally.
GunsAreHeavy's `CQBAiming::IsModifierHeld()` (now forwarding to `HotkeyBinding::IsModifierHeld`)
instead calls `GetAsyncKeyState` directly on the
configured modifier (and its paired side) at the exact moment the main hotkey's `JustPressed` event
fires, in `InertiaUpdate.cpp`'s `HandleEvent`. This needs no separate held-state tracking, doesn't
care whether the modifier was pressed before or after the main key, and doesn't require widening
`ShouldHandleEvent`'s filter to also watch the modifier key's own events (which would have meant
touching `RelaxedLower`'s shared filter path too, for no benefit to a feature that doesn't have a
modifier yet). `GetAsyncKeyState` was already proven safe to call from a menu-render context in
this same session's keybind-capture work; using it from the game-thread `HandleEvent` callback is
the same API, just a different caller.

**`RelaxedLower.h`'s own hotkey is deliberately NOT touched by any of this.** It's still `inline
constexpr std::uint32_t`, not yet converted onto `TunableRegistry` — `InertiaUpdate.cpp`'s shared
`InertiaUpdateHandler` only gained the mouse/modifier branches for `CQBAiming`'s own hotkey path;
`RelaxedLower`'s keyboard-only comparison in `ShouldHandleEvent`/`HandleEvent` is byte-for-byte
unchanged. When `RelaxedLower` is converted, it can reuse `Kind::kKey`/`Kind::kModifier` and this
same `IsMouseHotkey`/`GetMouseHotkeyIndex`/`IsModifierHeld` shape directly — the point of putting
`kMouseButtonCodeBase`/`kModifierNone`/`kModifierShiftVk`/etc. in `TunableRegistry.h` rather than
inside `CQBAiming.h` was exactly so a second feature doesn't have to redeclare them. (Since
changed: `RelaxedLower` was converted; its `kHotkeyCode`/`kHotkeyModifierCode` are now
`Kind::kKey`/`Kind::kModifier` tunables matched through the shared `HotkeyBinding.h` helpers,
mouse included.)

### Menu redesign: one-widget combo capture, unbound default, fixed width (2026-09-19)

Three more corrections from direct user feedback on top of the parity work above, all confined to
the menu side (no further gameplay-hook changes needed):

**Modifier folded into the SAME capture button — no separate dropdown at all.** The Combo-dropdown
modifier design (mirrored from `98a51fc`) was itself the wrong UX: "games that allow key combos
like this listen for the combo directly from the input widget" — hold Ctrl, press X, done, not
"set a Ctrl dropdown, then separately bind X." Implemented via `Entry::pairedModifierKey`/
`TunableSpec<int>::pairedModifierKey`: a `kKey` entry (e.g. `CQBAiming::kHotkeyCode`) names a
sibling `kModifier` entry's own `.key` (`CQBAiming::kHotkeyModifierCode`); `RenderPage` skips
rendering any entry appearing as someone else's `pairedModifierKey` (found via a linear pre-scan,
`FindEntryByKey` used to resolve it back by key when the paired `kKey` entry renders), and the
`kKey` case reads/writes BOTH tunables together. `ProcessVkKeyCapture` gained a second out-param
(`a_outModifier`) and a `CurrentModifier()` helper (checks the generic `VK_SHIFT`/`VK_CONTROL`/
`VK_MENU` — each already reflects either physical side per Win32's own semantics, simpler than the
side-pair check `CQBAiming::IsModifierHeld` needs on the dispatch side, which reads the persisted
value back out instead of live state); Shift/Ctrl/Alt (any side) are now excluded from ever being
captured AS the main key (`IsModifierVk`), so holding one alone never completes a capture — it's
read live at the moment a real main key/button IS captured instead. The button displays the whole
chord (e.g. "Ctrl+X"). `Kind::kModifier`'s own standalone Combo-rendering code was kept, not
deleted, as a fallback for a hypothetical future unpaired `kModifier` tunable, but is unreachable
for `CQBAiming` now that its one modifier is always paired-and-hidden.

**Default changed from `'X'` to unbound (-1).** A shipped default binding a real key/mouse button
risks silently conflicting with whatever the end user already bound to that key elsewhere in their
load order on a fresh install — unbound is the only default that can never collide. This surfaced a
real, latent bug: `RelaxedLower::FillSyntheticSneakReleaseEvent` and
`InputBlockHooks::FillSyntheticReadyWeaponEvent` both deliberately set `idCode = -1` on their
synthetic keyboard-device `ButtonEvent`s (no real key backs them). Before this fix,
`CQBAiming::kHotkeyCode == -1` would have made `InertiaUpdateHandler::ShouldHandleEvent`/
`HandleEvent`'s keyboard-idCode comparison match those two unrelated synthetic presses, toggling
the CQB pose every time RelaxedLower's Sneak-release or ClipSpeed's "Play Drawing Animation" button
fired. Fixed with an explicit `CQBAiming::kHotkeyCode != -1` guard (and the same defensive check
added to `RelaxedLower::kHotkeyCode`, though it can't currently be -1) before either idCode
comparison in `InertiaUpdate.cpp` (since moved into `HotkeyBinding::MatchesEvent`, which never
matches -1 and is shared by both hotkeys). **General lesson**: any future `Kind::kKey` tunable defaulting
to -1/unbound must add this same `!= -1` guard at its own dispatch site before comparing `idCode`
— a synthetic-input-heavy codebase like this one can't safely treat -1 as "just another value that
won't happen to match."

**Fixed-width capture button**, matching `98a51fc`'s own `ImGui::Button(label, {260, 0})` sizing —
`RenderEntry`'s `kKey` case now passes `{260.0f, 0.0f}` instead of auto-sizing to the label text, so
switching between a short key name and the longer "Press a key or mouse button..." listening prompt
doesn't visibly resize the row.

**Confirmed, not a bug**: the user's "left and right click don't [work]" report meant the
exclusion is doing its job — pressing either during capture correctly does nothing, exactly the
intended `98a51fc`-matching behavior (Left/Right mean fire/ADS; binding either to the CQB toggle
would double-fire it on every shot/ADS press). No change made.

**"Simulate Toggle CQB Aim Pose" sets state directly, not flip-and-compare like the real
key.** The real hotkey (`InertiaUpdate.cpp`) calls `Toggle()`, which flips `s_desiredOn`. A
menu checkbox mirroring that flip semantics would desync from its own displayed checked state
(checking it might turn the pose off, if it happened to already be on) — confusing for a
widget whose checked/unchecked state the user expects to directly reflect intent. Added
`SetSimulatedActive(bool)` instead, which sets `s_desiredOn` directly (gated on `kEnabled`;
since changed: turning it on issues a one-shot synthetic ADS press when not already ADSing, see
the "auto-enters ADS" note above). Each Scaling simulate toggle's `onChanged` also calls this (mirroring
`TransitionTuning::ADS`'s `kSimHoldAim.value = true; EngageHoldAim(true);` shape) so its effect
is visible immediately without a separate manual pose-toggle step. `kSimTogglePose` needed its
own popout/menu-close release safety net (`ReleaseCQBSimPoseIfActive`, mirroring
`ReleaseHoldAimIfActive`/`ReleaseHoldCrouchIfActive`) — otherwise leaving it checked when the
page's UI disappears would leave the pose armed to reengage on the player's next real ADS.
(Since changed: `ReleaseCQBSimPoseIfActive` was later removed, see the "auto-enters ADS" note above.)

### Scope IMAD (night vision) suppression

CQB keeps vanilla ADS open, so a scope's zoom-data IMAD (e.g. `zd_ScopeNightVision`, form 00094636)
used to stay on. Confirmed in-game. `UpdateScopeImod`/`ScaleZoomImodStrength` in `CQBAiming.cpp` handle it.

**Where the IMAD lives.** The engine's active-instance list (manager REL::ID 1194835, head node at
manager+0xA0, node = {instance, next}). Instance layout (from the ctor/`StartTransition` decompiles):
+0x10 strength float, +0x24 flags, +0x28 `TESImageSpaceModifier*`, +0x30/+0x38 previous IMAD/strength
(crossfade). Instances are matched by IMAD editor ID prefix `zd_` — a heuristic from the one scope
observed; the trigger's origin was never identified. The vanilla `ScopeMenu` path (`ScopeMenu+0xF0`,
`ScopeMenu::Func4`) does not apply here (`GetMenu("ScopeMenu")` was null and the weapon's
`BGSZoomData::isMod` null while the IMAD was active) — don't revive it.

**Behavior.**
- Every tick the instance's strength is set to `original * (1 - pose factor)`, so toggling CQB mid-ADS
  fades the effect in sync with the pose spring. Original strength is captured the first time an
  instance is seen (even while CQB is off, so a mid-ADS toggle isn't mistaken for a fresh instance and
  cut instantly) and restored once CQB is off and the blend is back to 1.
- A `held` latch pins strength at 0: set when CQB is desired and the blend reaches ~0, when an instance
  first appears with CQB already desired (ADS re-entry with CQB remembered, so it doesn't fade in with
  the pose spring), and at the moment ADS exits with CQB desired (the blend may not have settled yet —
  exiting ~1s after toggling on left blend ~0.02 and a visible exit animation). It is dropped when CQB is
  released while ADS is up, so toggling off then on fades again instead of cutting.
- On ADS exit with the latch set, the instance is removed outright via `Stop(TESImageSpaceModifier*)`
  (REL::ID 217873). The engine resets the instance's strength to 1.0 ~0.7s after ADS exit and plays its
  end animation regardless of our writes, so scaling alone cannot hide it; removal is invisible since the
  effect is already at 0. Removal happens after the list walk (it unlinks nodes).

**Tried and reverted.** `ImageSpaceModifierInstance::Stop(inst)` (REL::ID 1471580, sets flag 0x10) cut
the effect instantly with no fade, still played the end animation on exit, and re-entering ADS with CQB
remembered re-triggered it at full strength.

---

## CrouchLower (`src/CrouchLower.h`, `src/CrouchLower.cpp`)

A crouch-gated pose offset (translate + roll/pitch/yaw), blended in via a critically-damped
spring (`s_crouchFactor`), with a "fast" stiffness used for a suppression-recovery snap. Shares
its lowering-spring shape with `SpeedLower`/`RelaxedLower` — see `ARCHITECTURE.md#MathUtils`
(`PenaltyMult`/`BonusMult`/`ConditionalBonusMult`) for the cross-feature spring-K composition
convention.

### TunableRegistry conversion (2026-09-19)

Converted onto `TunableRegistry::GAHTunable<T>` per [[project_tunable_registry_conversion]] —
Core (firing-suppression toggle, spring K normal/fast, zeta, translate X/Y/Z, roll/pitch/yaw,
fidget threshold) and Scaling (8 stiffness bonus/penalty fractions, each with its own simulate
toggle; no self-referential "Crouch Bonus" term, since this feature *is* the crouch pose).
`kDampingRatio`'s default was corrected from the pre-conversion `1.1f` to `1.2f` per the user's
explicit template value — not a copy-paste artifact, a deliberate retune matching CQBAiming's own
zeta.

**`kIgnoreRaiseSuppression`'s boolean MEANING was flipped, while its identifier/INI key was kept
unchanged, per explicit user instruction.** Before conversion, `true` meant "ignore raise
suppression" (only `RaiseSuppression::IsADSActive()` neutralizes the pose; firing does not). The
user's template relabels this tunable "Use Firing Suppression" with a new description ("Firing
the weapon causes the pose from this system to temporarily neutralize") and a new default of
`false` — under the new meaning, `true` now means "use it" (fire suppression neutralizes the
pose too), the opposite of the pre-conversion constant's `true`. The default flips in lockstep
(`false` now = "don't use it" = old `true` = "ignore it"), so end-user behavior on a fresh install
is unchanged; only the polarity of a manually-flipped tunable would read backwards to anyone who
remembers the old meaning. Every read site (`Tick()`'s suppression ternary, the fast-raise gate,
`GetDebugData()`) was flipped to match — grep this file for "flipped" before touching either
branch again, since the variable name alone no longer hints at its own polarity.

**Core's own simulate toggle(s) force the pose without requiring a real crouch, unlike every
other feature's simulate-pose toggle so far.** CQBAiming's/`TransitionTuning`'s equivalent toggles
inject a real synthetic input (`InputBlockHooks::RequestSyntheticADSPress()` etc.) so the *actual*
game state changes and the normal code path naturally shows the pose. Here, per explicit user
request ("doesn't need to cause the crouch itself"), the simulate toggles are instead read
directly inside `Tick()`/`GetDebugData()` and short-circuit `target` straight to `1.0f`/`0.0f`,
bypassing `MovementScaling::IsCrouching()` and every suppression/gate check entirely — the
simplest option, since unlike ADS there's no risk of leaving the player in a confusing real state
if a toggle is left on (crouching is not a mode the player needs "released" from on menu close).

**Dual simulate toggles, synced (2026-09-19).** The user asked for a SECOND simulate toggle so
both the pose-enable (Normal spring) and pose-disable (Fast spring, the firing-suppression-
recovery snap) transitions can be previewed independently, not just "pose fully on." Implemented
as `kSimCrouchPoseNormal`/`kSimCrouchPoseFast`, kept mirrored to the SAME on/off value at all
times via `SyncSimCrouchPose(a_value, a_fromFast)` (called from each tunable's own `onChanged`,
and from every Scaling simulate toggle's `onChanged` in place of the old single-toggle set). Both
toggles are declared directly under `kEnabled` (not at the bottom of Core, where the original
single toggle mistakenly landed) — declaration order is display order (see
`TunableRegistry::Entry`'s own doc comment), so a Core group's simulate control(s) belong
immediately after the master switch, before the rest of that group's sliders, as a matter of
course on every future conversion.

**Bug (round 1, same day): gating the spring choice on `simActive` silently dropped it the
instant the toggle you clicked settled to the same value as its sibling.** First implementation
had `SyncSimCrouchPose` set a `s_simUseFastSpring` bookkeeping bool, and `Tick()` only applied it
(`s_fastRaiseActive = s_simUseFastSpring`) while `simActive = kSimCrouchPoseNormal ||
kSimCrouchPoseFast` was true. But BOTH toggles always land on the SAME value once synced — so
turning either one OFF leaves both false, `simActive` immediately goes false too, and the branch
that would have applied the just-chosen spring never runs. Confirmed in-game: toggling on via
Normal correctly used the Normal spring, but then toggling off via Fast kept using Normal instead
of switching to Fast — and the same failure the other direction (on via Fast, off via Normal kept
using Fast). **Fix:** `SyncSimCrouchPose` now writes `s_fastRaiseActive` DIRECTLY (not a separate
bookkeeping bool), exactly as if a real fast-raise trigger edge had fired — i.e. treat a simulate
toggle click as an edge event, not a level condition. This lets the ALREADY-EXISTING settle-based
reset (`if (s_crouchFactor <= 0.01f) s_fastRaiseActive = false;` in `Tick()`, previously written
for the real fast-raise path) carry the chosen spring through the whole transition on its own,
regardless of whether `simActive` is still true that same frame — the real detection branch
(`RaiseSuppression::IsFastRaiseTriggered()`) is now gated `!simActive` so it can't stomp a
simulate toggle's own choice mid-preview, but the reset-to-false-on-settle always runs, simulate
or not. Net effect finally matches the user's own example: toggling "Simulate Normal Crouch Pose"
ON previews the pose-ENABLE transition on the Normal spring; toggling "Simulate Fast Crouch Pose"
OFF (from that on-state) previews the pose-DISABLE transition on the Fast spring, and the same
holds starting from the opposite toggle. **General lesson for any future synced-toggle-pair
feature**: when two UI-visible toggles are kept mirrored to the same boolean value, that shared
value alone cannot distinguish "the pair was just set via toggle A" from "via toggle B" once
they've settled — a plain `anyToggle` / `simActive`-style condition is level-based and loses the
distinguishing information the instant both land equal. Any output that must depend on WHICH one
was actually touched has to be written as a direct edge-triggered side effect inside the sync
function itself (or an edge-latched variable read every frame regardless of the pair's current
combined state), never re-derived from the toggles' post-sync values.

**Bug (round 2, same day): the pre-existing settle-based reset stomped the just-latched ENABLE
case, but not the DISABLE case — an asymmetry that made it look like only one direction of one
toggle was broken.** After round 1's fix, `Tick()`'s existing `if (s_crouchFactor <= 0.01f)
s_fastRaiseActive = false;` (written originally only for the REAL fast-raise path, where the flag
can only ever be set true starting from `s_crouchFactor > 0.05f` — see the real-trigger branch
just above it) ran completely unconditionally, every frame, regardless of simulate state. A fresh
ENABLE transition (toggling either simulate toggle ON) starts from `s_crouchFactor ≈ 0` — the
exact condition this reset fires on — so on the very same `Tick()` call where
`SyncSimCrouchPose` had just latched `s_fastRaiseActive = true` for "Simulate Fast Crouch Pose"
turned ON, this reset immediately clobbered it back to `false` before `baseK` was computed,
silently downgrading that frame (and, since nothing re-latches it, the whole transition) to the
Normal spring. A DISABLE transition never hit this: it starts from `s_crouchFactor ≈ 1`, so the
reset condition stays false throughout the transition and only fires once the pose has actually
settled back down at the very end — by which point the transition already played out on the
correct (just-latched) spring. This asymmetry is exactly why the user observed "toggling FAST on
uses Normal (wrong), but toggling FAST off correctly uses Fast" while "Simulate Normal Crouch
Pose" looked entirely fine — Normal-selected transitions were never visibly wrong regardless,
since Normal IS the reset's fallback value. **Fix:** added `&& target <= 0.01f` to the reset
condition — a settle-based clear should only fire once the pose is both physically AT rest
(`crouchFactor` near 0) AND SUPPOSED to be at rest (`target` also near 0); requiring both refuses
to fire on a fresh enable (where `target` is `1.0f`) while still firing correctly once a disable
transition (`target` already `0.0f`) finishes decaying. **General lesson**: a settle/reset
condition written against only one signal (here, just `crouchFactor`) that happened to be safe
under the ORIGINAL caller's invariants (fast-raise could only ever be set true from
`crouchFactor > 0.05f`) can become unsafe the moment a NEW caller (a simulate toggle) violates
that invariant (setting it true from `crouchFactor ≈ 0`) — when reusing an existing reset/cleanup
condition for a new code path, re-derive what state that condition was actually gating on, not
just whether it currently returns the "right" answer for the cases tested so far.

**Scaling's ground-truth isolation pattern matches CQBAiming's exactly** (`ComputeEffectiveSpringK`
forces every non-simulated term neutral while any one Scaling simulate toggle is active) — no
`crouchMult` term exists here, since this feature has no self-referential crouch bonus.

**The debug overlay's Crouch Lower panel is a read-only inspector, not a duplicate editable
"Tuning" panel** — it already only exposed `kEnabled` via `Checkbox` plus live `GetDebugData()`
readouts (deflection bars, spring physics, timeline plot), no tuning sliders, so nothing needed
to be removed per the "retire the old Tuning panel" lesson; only the `Checkbox` binding needed
updating to `&CrouchLower::kEnabled.value` once `kEnabled` became a `GAHTunable<bool>`.

**Converting a header's constants to `GAHTunable` does not, by itself, add a menu page —
`F4SEMenuFrameworkIntegration.cpp`'s pages are hand-registered, not auto-discovered from the
Registry.** Missed in the first pass of this conversion: the page (then still named "Crouch
Lower" — see the rename note below) never appeared in-game even though every tunable existed and
`RenderPage(...)` would have rendered them correctly if called. Every page needs, in
`F4SEMenuFrameworkIntegration.cpp`: a
`WindowInterface*` popout handle (`s_crouchLowerWindow`), an `ApplyPopoutInputCaptureAll()` entry,
`RenderCrouchLowerPage`/`RenderCrouchLowerPopout` functions (following the
`RenderPageOrPopoutStatus`/`RenderPopout` pattern every other page uses), an `AddWindow` call, and
an `AddSectionItem` call — all five spots, all using the exact same string as the tunables'
`.section`. See `ARCHITECTURE.md#MenuFrameworkIntegration` for the full page-registration
mechanism; treat this as a required last step of the conversion pattern going forward, not an
optional one.

**F4SE Menu Framework tab/section name is literally "Crouch-based Lowering" (2026-09-19), not
"Crouch Lower".** The user explicitly corrected the menu tab's display name after the initial
conversion shipped it as "Crouch Lower" (matching the internal `CrouchLower` namespace/filename
by default). Every `.section = "..."` string in `CrouchLower.h`, and every page-name string
literal in `F4SEMenuFrameworkIntegration.cpp`'s `RenderCrouchLowerPage`/`RenderCrouchLowerPopout`/
`AddSectionItem` call, was updated to `"Crouch-based Lowering"` — the C++ identifiers themselves
(`CrouchLower` namespace, `s_crouchLowerWindow`, `RenderCrouchLowerPage`, etc.) were deliberately
left unchanged, since only the user-facing/INI-persisted string was asked to change. **This is a
general pattern to watch for on future conversions**: don't assume a feature's C++/file name is
the intended user-facing tab name — confirm with the user (or check whether they've already
supplied one) before shipping a page, since a mismatch here is corrected as a matter of course,
not a rare edge case.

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

`SpeedLower` and `RelaxedLower` each compose their own contextual spring-K breakdown from a
different subset of terms, with their own `baseK` and frac constants — only the three
multiplicative shapes those terms are built from are shared here (`CrouchLower`/`CQBAiming` use
the same shapes but write them inline) (pairs with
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
field not meaningfully populated for this purpose). The capture instead reads `cam->fovAdjustTarget`
while genuinely hipfire. Since that field is parked at our smoothed value every frame, this is
usually last frame's `s_currentFov`, not `s_trueTarget`, so right after ADS exit the baseline
follows the still-settling smoothed FOV until the spring lands. No visible effect in-game, so left
as is.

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

### TunableRegistry conversion (2026-09-25)

`kEnabled` and the 4 `kSpring` fields (stiffness/dampingMult/maxOffset/maxSpeed) converted to
`GAHTunable<float>`/`GAHTunable<bool>`, one flat "Core" group, page name "FOV Smoothing"
(matches the namespace, no rename needed this time). `kSpring` as a single
`InertiaUpdate::SpringParams` struct was retired — nothing outside `Tick()`/`GetDebugData()`
consumed the whole struct at once (unlike `TransitionTuning::ADS`/`::Stance`, which must push
theirs into `InertiaUpdate`'s cached spring state), so the 4 fields read their tunables directly
every frame with no push step, matching CQBAiming's precedent. Defaults kept byte-for-byte
except `kSpringMaxSpeed`'s range: the user's own template listed "1-100 (600)" — an internally
inconsistent range/default pair — confirmed with the user this was a range typo, not a default
typo; shipped as 1-1000 (matching Stiffness's own range) with the default kept at 600.

Added a new "Hold Aim (Test Zoom)" Core toggle (`kSimHoldAim`) per the user's template note ("hold
aim button like in ads transitions section to test the fov change with zoom") — reuses
`TransitionTuning::ADS::EngageHoldAim` directly rather than duplicating the synthetic-ADS-hold
mechanism, since `InputBlockHooks::RequestSyntheticADSHoldPress/Release` (`s_holdAimEngaged`) is a
single absolute flag, not ref-counted, and FOV Smoothing already reacts to a real/synthetic ADS
engage via its own `rawTarget`/hipfire-gate logic in `Tick()` — no new gameplay wiring needed
beyond forcing the hold. Because the flag is shared and absolute, FOV Smoothing's own toggle and
its `F4SEMenuFrameworkIntegration.cpp` popout/page-close release safety net
(`ReleaseFovSmoothingHoldAimIfActive`) both guard against releasing the hold out from under ADS
Transitions' own Hold Aim toggle if a user happens to have both pages' toggles on at once — only
calls `EngageHoldAim(false)` when `TransitionTuning::ADS::kSimHoldAim.value` isn't ALSO true. The
two toggles are otherwise fully independent and don't mirror each other's displayed state.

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

### `kVignetteOverdriveGain` lives in `Flinch.h`, not here (2026-09-24)

`UpdateAlpha(a_level)` no longer normalizes its input — `a_level` arrives already scaled to `[0,1]`
by `Flinch::Tick` (see `Flinch::kFlinchVignetteMaxLevel` removal, ARCHITECTURE.md#Flinch), so `raw =
a_level` directly; only `Flinch::kVignetteOverdriveAlpha` (formerly `kVignetteOverdriveGain`; the
>1.0 post-normalization headroom multiplier) still applies. That constant was moved out of this file
into `Flinch.h` specifically so it's grouped under Flinch's own tunables for the upcoming F4SE Menu
Framework page, even though it's consumed here. Don't re-add a local copy — `VignetteOverlay.cpp`
references `Flinch::kVignetteOverdriveAlpha`.

---

## Flinch (`src/Flinch.h`, `src/Flinch.cpp`)

Bullet/beam near-miss, grenade whoosh, and explosion flinch — spring-driven rotational/
translational camera kicks fed into `InertiaUpdate`, plus the shared combat-pressure signal and
the flinch-vignette screen effect. Converted to `TunableRegistry` (see
[[project_tunable_registry_conversion]]) on 2026-09-25, on top of several architectural changes
made just ahead of that conversion (documented below, 2026-09-24).

### Two accumulators, two different jobs — don't conflate them

- **`s_flinchAccumulation`** — drives the bullet/beam "sustained suppression" escalation curve
  (`accumMult` in `ApplyFlinchImpulseFromDir`'s non-grenade branch, reached via `TriggerFlinch`:
  starts soft on the first near-miss, ramps toward full strength via
  `kFlinchAccumCurve`/`kFlinchAccumMinScale` as fire continues). It is now also the sole driver of
  flinch-vignette strength (see below). **Grenade whoosh does not participate** — the `a_isGrenade`
  branch in `TriggerFlinch` uses flat multipliers (`kGrenadeWhooshBonusFrac`, ADS attenuation)
  instead, always firing near full strength per event rather than ramping.
- **`s_combatPressure`** — a separate, unrelated 0-1 "how hot is combat right now" signal.
  Flinch only ever *writes* to it (all three sources: bullet/beam, grenade whoosh, explosion,
  each with their own rise constant) and exposes it via `GetCombatPressure()` — nothing inside
  `Flinch.cpp` itself reads it back. It's consumed externally by roughly a dozen other systems
  (ProcRecoil, InertiaUpdate, ClipSpeed, FatigueSystem/Oscillator, WetShiver, CQBAiming,
  CrouchLower, SprintTransition/Modulation, LookInertia, JumpImpulse, RelaxedLower, SpeedLower,
  InstabilityLayer, ViewmodelDoF, AdrenalineJitter). Don't assume the two accumulators are
  interchangeable or that changing one's rise rate affects the other.

Explosions feed **both** accumulators independently: `kCombatPressureLargeRise` (one-shot,
scaled by blast `intensity`) into `s_combatPressure`, and `kExplosionFlinchAccumRise` (also
one-shot, also scaled by `intensity`) into `s_flinchAccumulation`. This means a nearby explosion
temporarily boosts the impulse-escalation curve for *subsequent bullet/beam near-misses* too,
since they now share one pool — an accepted tradeoff (see "Vignette strength" below), not a bug.

### Vignette strength now derives from `s_flinchAccumulation`, not its own accumulator

Previously, flinch/explosion vignette strength (both the native `TESImageSpaceModifier` flash via
`s_applyIMOD` and the screen-space `VignetteOverlay` alpha) was driven by its own independent
accumulator, `s_vignetteLevel`, capped at and normalized against `kFlinchVignetteMaxLevel`
(1.4) — `VignetteOverlay::UpdateAlpha` divided its input by that same constant to get back to
`[0,1]`. Because the cap and the normalizer were the identical constant, `kFlinchVignetteMaxLevel`'s
actual numeric value had **no effect on anything** — it was a self-cancelling unit choice, not a
real strength control, despite reading like one.

`kFlinchVignetteMaxLevel` has been removed entirely. Vignette strength — both the per-event IMOD
flash strength and what `VignetteOverlay::UpdateAlpha` receives every tick — now reads directly
from `s_flinchAccumulation` (already a natural `[0,1]` value). The actual "how strong does a
maxed-out vignette render" control was always `VignetteOverlay::kVignetteOverdriveGain` (applied
*after* normalization with no matching divisor) — that constant has been moved from
`VignetteOverlay.h` into `Flinch.h` (see ARCHITECTURE.md#VignetteOverlay) so it's grouped with
Flinch's other tunables ahead of the F4SE Menu Framework conversion, and is now the sole
peak-strength knob for the `VignetteOverlay` screen alpha. The native IMOD flash is scaled
separately by `kFlinchVignetteStrength * GetFlinchVignetteMult()` (Perception/power armor), and
is skipped entirely once `s_flinchAccumulation` reaches 1.0.

Grenade whoosh still never touches vignette (IMOD or overlay) — unchanged, original behavior,
gated by `!a_isGrenade` in `ApplyFlinchImpulseFromDir`.

**Design history, in order (all explored the same turn):** (1) explosions feeding
`s_flinchAccumulation` via a dedicated rise constant — tried, reverted (rejected: unwanted
cross-talk into bullet/beam's escalation curve). (2) explosions applying the IMOD directly from
raw per-event `intensity` with no persistent state at all — tried, reverted (regression: stopped
sustaining `VignetteOverlay`'s screen alpha entirely, since only `s_flinchAccumulation` fed the
overlay and explosions no longer touched anything persistent). (3) explosions given their own
separate decaying accumulator (`s_explosionVignetteLevel`), combined with `s_flinchAccumulation`
via `max()` for output — tried, reverted (rejected: unnecessary duplicate accumulator when one
already existed). **Final: back to (1)** — explosions rise the shared `s_flinchAccumulation`
via `kExplosionFlinchAccumRise`, accepting the cross-talk into bullet/beam escalation as an
intentional tradeoff rather than adding parallel state.

### Rise-per-event constants are now true per-second rates (framerate-independence fix, 2026-09-24)

`kFlinchAccumRisePerEvent`, `kCombatPressureRisePerEvent`, and
`kGrenadeCombatPressureRisePerEvent` were added directly once per `ProcessProjectile` call with
no `a_dt` scaling, despite being commented "per-tick" — since `ProcessProjectile` runs once per
rendered frame (hooked off each projectile's own `UpdateImpl`), the real rise rate was silently
framerate-dependent: doubling the frame rate doubled the actual rise-per-second. `TriggerFlinch`
now takes an explicit `a_dt` parameter (threaded from `ProcessProjectile`) and all three
constants are multiplied by it. Defaults were rescaled ×90 (this mod's testing framerate) from
their old per-frame values (0.25 → 22.5, 0.20 → 18.0, 0.15 → 13.5) to preserve the in-game feel
at that framerate while making the rate itself framerate-independent going forward. Explosion's
one-shot rises (`kCombatPressureLargeRise`, `kExplosionFlinchAccumRise`) are correctly NOT
`a_dt`-scaled — they fire once per detonation via `ExplosionInit_Hook`, not once per frame, so no
framerate dependence exists there.

### `kSprintSpeedThreshold` removed — redundant with `MovementScaling`'s reference speed

`TriggerSprintInterrupt`'s sprint-detection fallback (`player->sprintToggled ||
speed > threshold`) used a hardcoded `380.0f`, nearly identical to
`MovementScaling::GetRefSpeed()`'s default (375). Replaced with
`MovementScaling::GetCurrentSpeed() > MovementScaling::GetRefSpeed()` directly so the fallback
threshold can't drift out of sync with the mod's actual reference run speed.

### Unit conventions

- `kExplosionMaxRot`/`kExplosionMaxTrans` are **impulse multipliers** — how large a single event's
  push into the spring is, scaled by that event's `intensity`. `kExplosionMaxRotOffset`/
  `kExplosionMaxTransOffset` are a completely different thing: `SpringParams.maxOffset`, the
  spring's own accumulated-displacement ceiling (`IntegrateStep`/`ClampLen` in `InertiaUpdate.cpp`),
  independent of any single impulse's size. `MaxRot`/`MaxTrans` deliberately dwarf the offset caps
  (e.g. explosion: 2000 vs. 6.0) so one near-max-intensity event can saturate the spring outright.
- **Ballistics/grenade mirror this split (2026-11-14).** The old `kFlinchMaxRot`/`kFlinchMaxTrans`
  were impulses mislabeled "Maximum Rotation/Translation" (raising them just scaled the flinch,
  while the real ceiling was hardcoded at offset 20/10). They are now `kFlinchRotImpulseRate`/
  `kFlinchTransImpulseRate`, and the ceilings are real tunables, `kFlinchMaxRotDegrees`/
  `kFlinchMaxTransOffset` (shipped defaults 20°/4 units; the old hardcoded caps were 20/10 spring units). New INI
  keys, so stale `FlinchMaxRot`/`FlinchMaxTrans` values are ignored rather than reinterpreted.
- **Displacement caps are in degrees (rotation) / game units (translation), not spring units.**
  `RefreshSpringParams` divides `kFlinchMaxRotDegrees`/`kExplosionMaxRotDegrees` by the matching
  `*RotDegreesPerUnit` to get the spring's `maxOffset`, so the cap on the rendered rotation stays
  fixed when "Rotation Per Spring Unit" changes (that tunable's `onChanged` refreshes it too).
  Translation spring offsets are summed straight into the view translation, so they already were
  game units. Explosion key renamed `ExplosionMaxRotOffset` → `ExplosionMaxRotDegrees` (default
  30°) so an old saved value isn't reread as degrees.

### Obstruction-blocked beams and missiles (2026-11-15)

"Wall" means any impact short of the player's depth along the projectile's travel (walls, floors,
NPCs, objects) — the tooltips say so. Hits whose `collidee` is the player are excluded: the
player's collision surface sits slightly in front of the eye, so direct beam hits used to be
misclassified as wall-blocked and halved. The beam's old hardcoded `0.5f` is now
`kBeamWallBlockedMult`. A missile that stops at an obstruction never completes its flyby, so it
was weaker than one that passes; `ProcessProjectile` now fires one extra `TriggerFlinch` from
the impact point (once per projectile, `ProjectileState::handledImpact`, reset when `impacts`
is empty so a recycled FormID re-arms), scaled by `kMissileWallImpactMult` (default 6.0, tuned
in-game) with the usual `(1 - d/max)²` falloff (`max` = `kFlinchMaxDistance`) and
`kOneShotEventDt`. Grenades are excluded (they bounce; whoosh handles them). Confirmed in-game
via temporary logging (since removed): the hook runs on the impact frame with `impacts[0]`
populated and `location == data.location`, and the projectile is never updated again afterward,
so `handledImpact` is only a safety net. The impact frame's `measuredSpeed` is truncated (partial
travel divided by the full `dt`, ~2-6k u/s vs ~40k real), which nearly zeroed the event's
`speedScale` (accumulation/combat-pressure share), so the impact uses `ProjectileState::lastSpeed`,
the last full-frame measurement. Direct hits on the player and impacts past the player's
depth correctly don't fire it.

### Ballistics/grenade impulses are per-second rates (framerate-independence fix, 2026-11-14)

`ApplyFlinchImpulseFromDir` used to add a full impulse to the spring velocity on every call —
once per projectile per rendered frame — so total kick scaled with framerate (and with how many
frames a slow grenade spent in range). The impulse is now `rate * intensity * a_dt`, defaults
rescaled ×90 like the accumulation rates above (30 → 2700 rot, 5 → 450 trans; shipped defaults
have since been tuned in-game to 6600/750). `a_dt` is the
**time actually spent in detection range this frame**, not the frame time:
- Non-beam projectiles: `a_dt * SegmentFractionInSphere(...)` over the frame's travel segment, so
  a bullet crossing the range in under one frame is credited its real transit time, not a whole frame.
- Beams are one-shot hitscan with no transit time; they use a fixed `kOneShotEventDt` (1/90 s —
  an arbitrary event length, not a framerate assumption; shared with the missile wall impact below).
  (This also fixes their accumulation/combat-pressure rises, which previously scaled with the
  frame that happened to process the beam.)
- The direction-grid flyby simulation (`TickDirFlyby`) truncates its last step to the remaining
  duration. The old code dropped the whole tick when `elapsed` overshot, so at ≤ ~65 fps (flyby
  = 2*400/52500 ≈ 15 ms) a ballistic simulate applied nothing at all. Explosions are one-shot and
  were never affected.
- Both offset caps are in the same abstract **spring units** as the offset itself, not
  radians/degrees — the degrees/radians conversion (`kFlinchRotDegreesPerUnit` /
  `kExplosionRotDegreesPerUnit`, now `GAHTunable<float>`s, converted on demand via
  `GetFlinchRotRadiansPerUnit()`/`GetExplosionRotRadiansPerUnit()` rather than a paired
  `constexpr`, since a `GAHTunable` can't itself be `constexpr`) only happens downstream in
  `InertiaUpdate::ComputeOrbitedRotationNoJitter`, when the offset is read out for rendering.

### TunableRegistry conversion (2026-09-25)

Converted per the user's own template (iterated across several rounds — see
[[feedback_tunable_template_format]]), reusing the established `CQBAiming`/`ClipSpeed`
ground-truth-isolation and ActionButton patterns rather than inventing new ones. Notable points
for future maintenance:

- **Two genuinely new mechanics were added**, not ports of existing behavior: arm-armor weight
  now factors into Flinch/Explosion spring stiffness (previously only weapon weight did —
  `kFlinch_ArmArmorWeightPenaltyFrac`/`kExplosion_ArmArmorWeightPenaltyFrac`, blended the same way
  ADS's stiffness already blends weapon+arm via `Lerp(1, 1-frac, armLerpEff)`), and a Perception
  stiffness bonus (`kFlinch_PerceptionBonusFrac_Max`/`kExplosion_PerceptionBonusFrac_Max`, higher
  PER → stiffer/faster-settling spring, same additive shape as the existing power-armor bonus).
  Both live in `InertiaUpdate.cpp`'s `GetEffectiveKScale` (`kFlinch_Trans`/`kExplosion_Trans`
  cases) and `GetFlinchScaleData()`/`GetExplosionScaleData()`. `SpringScaleData::statMult` — an
  existing generic "SPECIAL-stat bonus for this spring type" slot, previously unused (`1.0f`) for
  Flinch/Explosion — now carries the Perception multiplier instead of adding a new struct field.
- **"Flinch Scaling" is one shared ground-truth-isolation group spanning three functions.**
  `GetFlinchImpulseScale()`/`GetFlinchImpulseMult()`/`GetFlinchVignetteMult()`, plus the direct
  crouch-bonus check inside `ApplyFlinchImpulseFromDir`/`ApplyExplosionImpulseFromDir`, all share
  one `AnyImpulseScalingSim()` OR-chain (6 toggles: weapon, armor, impulse-Perception,
  vignette-Perception, crouch, power-armor) rather than each function running its own independent
  isolation — activating any one of the 6 forces every other term neutral across all three
  functions at once, matching how they're actually composed together into one `flinchScale` at
  the real call sites.
- **The 8-direction "simulate maximum impulse" grids** (Ballistics/Explosions/Grenade Whoosh/ Flinch
  Accumulation) share one implementation path with real gameplay rather than duplicating impulse
  formulas: `TriggerFlinch`/`ProcessExplosion` (real projectile/explosion hooks) now call through to
  `ApplyFlinchImpulseFromDir`/`ApplyExplosionImpulseFromDir`, which take a local-space direction
  directly (instead of deriving one from world-space geometry) plus four independent bypass flags
  (`skipAccumulation`, `skipVignette`, `skipCombatPressure`, `skipSprintInterrupt`). Real events
  pass all four `false`; the isolated preview grids (Ballistics/Explosions/Grenade Whoosh) pass all
  four `true` (still respecting the character's real current weight/Perception/crouch/power-armor
  scaling, per user decision — only the escalation/vignette/ pressure/sprint side effects are
  suppressed); the Flinch Accumulation grid is the deliberate exception, passing `skipVignette=true`
  only, since its entire point is previewing the real escalation curve build-up (it rises
  accumulation/combat pressure every tick of its flyby). Ballistics/Grenade Whoosh/Flinch
  Accumulation start a flyby (`StartDirFlyby`) that re-applies a max-intensity impulse every tick
  for `2 * maxDist / speed` s, like a real projectile crossing detection range; Explosions stays one
  instant impulse. The 8 compass directions are a shared `kDirectionVectors[8]` table
  (N/NE/E/SE/S/SW/W/NW, only x/z populated) reused by all four grids. The "forward" component must
  sit in the third (z) slot of `RE::NiPoint3` (order x, y, z), not the second: with it in y, pitch
  (driven by `dir.z`) was always zero and the N/S/NW/SE directions gave no vertical reaction. Each
  grid renders as 3 visual rows (NW,N,NE / W,E / SW,S,SE) purely via `.inlineWithPrevious` chaining
  — no changes to the generic menu-framework renderer were needed for this layout.
- **`kVignetteOverdriveGain` → `kVignetteOverdriveAlpha`** (renamed per the user's template,
  functionally unchanged — see `VignetteOverlay`'s own note above). **`kFlinchVignetteDuration`
  was already removed** the session before this conversion (Install()-time-only, never a real
  live tunable — see `Install()`'s own comment) and does not appear in the menu at all.
- **`kSimMaxVignetteAlpha`** is a real, non-`#ifdef`-gated simulate toggle (works in `release`
  builds) forcing `GetVignetteLevel()` to `1.0f` — deliberately separate from
  `VignetteOverlay::kDebugForceMaxVisible`, which stays `GUNSAREHEAVY_OVERLAY`-only and serves a
  different purpose (a dev inspection aid, not an end-user tuning preview).
- **Sprint Interrupt's two simulate buttons are the first delayed-fire ActionButtons in the mod.**
  `SimulateSprintInterruptBlock(duration)` sets a pending flag/duration/5-second countdown;
  `Tick()` decrements it and calls `ApplySprintBlock(duration)` once it crosses zero — the same
  "request now, resolve later in Tick()" shape as `ClipSpeed.cpp`'s notice-timer pattern, just
  with a multi-second delay instead of a single-frame injection. This is a real sprint block
  (forces `sprintToggled` off, arms the real `s_sprintBlockTimer`), not a cosmetic preview.
- **Spring params are genuinely live now, not Install()-time snapshots.** `kFlinchStiffness`/
  `kFlinchDamping`/`kExplosionStiffness`/`kExplosionDamping`/`kExplosionMaxRotOffset`/
  `kExplosionMaxTransOffset` all carry `.onChanged` calling the new `RefreshSpringParams()`
  (moved out of `Install()`'s body into its own function so both can call it) — without this,
  these 6 sliders would move in the menu but never actually reach `InertiaUpdate`'s spring engine,
  the same silent-no-op failure mode `kFlinchVignetteDuration` was removed for.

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
are stepped by the same `MathUtils::StepSpring()` update rule under the same K/damping ratio, so
rise and leveling move with identical timing — they still need separate position/velocity
state since they track different-unit targets with different caps (same pattern the
ADS/Recoil `SpringState`'s per-axis offset uses). Splitting the two channels' *targets*
between node/muzzle while sharing spring *dynamics* reproduces three emergent behaviors
(level-only, Z-only, or both) with no explicit branching, and avoids a raise/lower oscillation
the first version had when rotation derived directly from a near-instant step function of
`s_raiseZ`'s own position.

### Remaining 5 DOF

Roll/pitch/yaw/translate-X/Y are scaled by a `[0,1]` factor *derived* from `raiseZ` itself
(`clamp(raiseZ / kRaiseZFullPoseRange, 0, 1)`), making them impossible to desync. External
systems (`RelaxedLower`, `InputBlockHooks`, `CQBAiming`, `ProximityLower`'s pose) read this same
factor via `GetRaiseFactor()` to decide when WaterRaise dominates them; `CrouchLower` and
`ProximityLower`'s raycast ground/water exclusion use `IsActive()` instead.

**Reset while disabled:** `Tick()` calls `Reset()` on `!kEnabled` before returning, so these getters
read zero. Previously it returned without resetting, and disabling mid-raise left input blocking
and PitchLeveling's water suppression engaged at their last values.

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

### TunableRegistry conversion (menu page "Water Raise")

Groups: Core, Raise Pose, Spring. Notable decisions:

- **Stays hardcoded:** the -0.5 unit floor on `s_raiseZ` and the 0.05 thresholds in `IsActive()`.
- **Angles authored in degrees** (`kRaise{Roll,Pitch,Yaw}AngleDeg`), converted with `DegToRad` at the use sites
  instead of the old file-scope `constexpr` radians; X/Y translation ranges are +/-10 like the other lowering pages.
- **Simulate Water Raise** (`kSimWaterRaise`) overrides `zTarget` with `kRaiseZFullPoseRange` and
  `levelFactorTarget` with 1 right after `ComputeMeasurements()`, so everything downstream (springs, input
  blocking, sprint cancel, ProximityLower suppression) behaves as if the muzzle were fully submerged. Level
  correction still scales with the real look-down pitch. It is hold-style (blocks ADS/sprint while on), so it is
  released by `ReleaseWaterRaiseSimIfActive` on popout close and main-panel close.
- **Safety clamps by consumer trace:** `kRaiseZFullPoseRange` `hardMin = 0.01` (`raiseZ / range`);
  `kInputBlockThreshold` `hardMin = 0.001` (`raiseFactor >= threshold`, zero would block aiming permanently);
  `kSpringK`/`kDampingRatio` `hardMin = 0` (project convention); clearance target and gain `hardMin = 0`.
- `ProximityLower::kSimWaterRaise` is a separate, unrelated toggle that previews that page's own water pose.

Built clean (`release` then `debug`); not yet tested in-game.

---

## WeaponDrift (`src/WeaponDrift.h`, `src/WeaponDrift.cpp`)

Continuous idle sway oscillator (six independent trapezoidal-wave axes) layered under the
other procedural systems, blended out while ADS.

### Why the ADS fade is a continuous spring, not a fixed-duration timer

`s_adsFade` is a damped spring (`kAdsFadeDampingRatio`, critical at its default 1.0) toward 0 (ADS)
/ 1 (hip-fire), fading this channel's amplitude in place — the same way every other orbited channel
fades — instead of an earlier instant-cut + hand-off design that repositioned this rotation from its
sandwiched spot inside the orbited-rotation composition chain to the outermost factor of a different
composition. Since rotation composition doesn't commute, the same numeric value produced a different
net camera rotation in the two positions, causing a single-frame spike. A fixed-duration progress
timer also forces the fade to jump to whatever value the curve takes at t=1 under a new direction on
every ADS toggle, discarding wherever the fade actually was — a spring has no such reset, so
reversing its target just continues integrating smoothly, and rapid ADS toggling never snaps.

### TunableRegistry conversion (menu page "Weapon Drift")

Groups: Core, Timing, ADS Fade, Fidget. Notable decisions:

- **Simulation:** `kSimMaxDriftPositive`/`Negative` (mutually exclusive via `SyncSimMaxDrift`) make `Wave()` return
  +1/-1 for every axis instead of the trapezoid, since the real cycles are 20-40 s. Still multiplied by the
  ADS fade and blend-in. Fidget triggering keeps running on the held wave values, so the toggles themselves can
  trigger a settle fidget on the jump.
- **Min/max pairs** (cycle time, drift timer) can't cross: each slider's `onChanged` drags its partner along
  (`ClampCycleTimes`/`ClampDriftTimers`, direct `.value` writes), and the random pickers also order the pair with
  `std::minmax`, so a swapped loaded config can't hand `uniform_real_distribution` an inverted range.
- **Safety clamps by consumer trace:** cycle times `hardMin = 0.1` (`1 / cycle time`); `kBlendInSpeed`
  `hardMin = 0.01` (zero never fades in); `kRampFraction` hard 0..0.5 (ramps past half a cycle overlap in
  `TrapezoidWave`); spring K/zeta `hardMin = 0` (project convention); drift timers `hardMin = 0.01`.
- `kFidgetCooldown` is newly exposed (previously a constant only this feature used).

Built clean (`release` then `debug`); not yet tested in-game.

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

### TunableRegistry conversion (2026-09-21)

Converted onto `TunableRegistry::GAHTunable<T>` per [[project_tunable_registry_conversion]] —
`kEnabled` ungrouped at page top (matching `ClipSpeed`'s convention), then "ADS" and "Jumping"
groups. Came after a full audit of every constant this file had (see the two entries below and
`ARCHITECTURE.md#FatigueSystem`'s prior sessions) — `kControlPenaltyFrac_Max`/
`kSpringControlPenaltyFrac_Max`/`kStabilityOnsetCurveExp` were all found to be genuine bugs/design
decisions to REMOVE rather than convert, so this pass only covers what actually survived that audit
plus the AP drain/jump constants that hadn't been audited yet (and turned out fine as-is).

**"ADS" group has no standalone hold-style simulate mechanism** (unlike ADS/Stance Transitions'
Hold Aim/Hold Crouch) — per explicit user direction, actually exercising AP drain requires the
player to move while ADS, which is out of scope for a menu-driven preview. Each bonus/penalty
(Weapon Weight Penalty, Full Armor Weight Penalty, Endurance Bonus, Crouch Bonus) still gets its
own Simulate toggle, ground-truth-isolated the standard way, wired into `GetDrainScale()` itself
(now a genuinely isolated function, previously pure real-state). Crouch is a special case: it's
NOT part of `GetDrainScale()`'s own formula (a separate multiplicative term applied only in
`EffectiveDrainRate()`), but its Simulate toggle still joins the SAME "any simulate active" pool
that gates `GetDrainScale()`'s other three terms to neutral — implemented via a shared
`AnyDrainScalingSim()` helper feeding both `GetDrainScale()` and the new `ComputeCrouchDrainMult()`.
Deliberately did NOT extend the Crouch Bonus simulate toggle to `DrainAP()`'s regen branch — regen
only runs in a mutually-exclusive-in-time code path (stationary freeze) from the drain formula this
page's toggles are about, and reusing `kCrouchFatigueRateFrac` there was already real-state-only
before this conversion.

**`GetDrainScale()` is independent of `s_adsActive`, so its ground-truth-isolated preview is always
visible in the debug overlay** (`DebugData::drainScale`), regardless of whether the player is
actually ADS+moving — unlike `EffectiveDrainRate()` (kept real-state-gated, unchanged real
behavior: 0 unless actually ADS and moving). `ComputeCrouchDrainMult()` is exposed the same way
(`DebugData::crouchDrainMult`). `GetDrainScale()` also still feeds jump AP cost
(`kBaseJumpAPCost * GetDrainScale()`) — since weapon/armor/Endurance genuinely affect both real
mechanics, a Simulate toggle previewing one also previews its effect on the other; this is
consistent with every other shared-driver simulate toggle in this codebase (see
`ARCHITECTURE.md#AdrenalineJitter`'s Simulate Perception Rank entry for the same reasoning), not a
leak to guard against.

**"Jumping" group's weight penalty split into Weapon/Armor**, per explicit user direction to match
`TransitionTuning::Stance`'s own weapon-weight/full-armor-weight split shape. The pre-conversion
formula averaged `(weaponLerp + totalArmorLerp) * 0.5` into ONE `kJumpHeightPenaltyFrac_Weight`
term; now `kJumpHeightPenaltyFrac_Weapon`/`kJumpHeightPenaltyFrac_Armor` are two independently-
tunable terms multiplied together (`weaponMult * armorMult`), matching this file's own existing
`kDrainWeaponPenaltyFrac_Heavy`/`kDrainArmorPenaltyFrac_Heavy` naming convention (chosen over
Stance's own suffix style, since the constants live in THIS file next to siblings already using
that convention). New defaults (0.15 weapon / 0.40 armor) came from the user's own template, not
derived from the old combined 0.50 value.

**`kJumpHeightPenaltyFrac_Fatigue` was a real omission in the user's own conversion template** —
listed nowhere despite its curve exponent (`kJumpHeightFatigueCurveExp`) being listed, which would
have shipped a shape constant with nothing left to shape. Caught and confirmed with the user before
writing any code; slotted back in as "Fatigue Penalty," between Full Armor Weight Penalty and
Fatigue Curve Exponent, exactly where the user specified once asked.

**Two genuinely new mechanics added, not just converted** — the user's template asked for these
alongside the conversion, not as separate future work:
- **Power Armor Bonus** (`kJumpHeightBonusFrac_PowerArmor`, default 0.40): `powerArmorMult = inPowerArmor ? (1 + frac) : 1`, mirroring the `(1+frac):1` shape every other Power Armor bonus in this codebase uses (`ProcRecoil::kPowerArmorRecoilBonusFrac`, etc.).
- **Combat Pressure Penalty** (`kJumpHeightPenaltyFrac_CombatPressure`, default 0.20): `combatPressureMult = 1 - frac * Flinch::GetCombatPressure()`, same shape as every other Combat Pressure penalty term (`ProcRecoil::kCombatPressureRecoilPenaltyFrac`, etc.). Required a new `#include "Flinch.h"` in `FatigueSystem.cpp`.

Both join the Jumping group's `anySim` ground-truth-isolation pool (8 members total: weapon, armor,
fatigue, strength, speed, power armor, leg condition, combat pressure) the same way every other
bonus/penalty in the group does.

**"Trigger Jump" (`kSimTriggerJump`, a `GAHActionButton`) injects a REAL synthetic jump input** —
not a math-only preview like the Simulate toggles above it. Required Ghidra RE (no CommonLibF4
coverage for a Jump input handler existed) to confirm the mechanism with the same rigor every other
`InputBlockHooks.cpp` synthetic-input entry documents: `JumpHandler::OnButtonEvent` (0x140f49670)
listens for `strUserEvent == "Jump"` and fires `Actor::Jump()` on a FRESH press only
(`value != 0.0 && heldDownSecs == 0.0`) — stateless, single-edge, no held-state tracked, matching
`RequestSyntheticSneakToggle`'s one-shot-injection shape more than the held-input ones (Fire/
ReadyWeapon/ADS), except Jump fires on the PRESS edge (`value=1.0`) rather than Sneak's RELEASE
edge (`value=0.0`) — no follow-up release event needed. Added
`InputBlockHooks::RequestSyntheticJumpPress()`/`FillSyntheticJumpEvent()` following that exact
precedent, and `FatigueSystem::TriggerSyntheticJump()` as the thin wrapper the button's `.invoke`
calls (forward-declared at the top of `FatigueSystem.h`, mirroring `AdrenalineJitter::OnFire()`'s
own forward-decl pattern). No Hold-style release safety-net needed in
`F4SEMenuFrameworkIntegration.cpp` — it's a one-shot press with no held state to leave stuck,
same as ClipSpeed's Chambering/Draw/Sheathe buttons.

**Jump `DebugData` fields renamed/expanded to match the weight-split and two new mechanics**:
`weightMult` → `weaponMult`/`armorMult`; added `powerArmorMult`/`combatPressureMult`. Every
`FatigueSystem::kXxx` reference in `DebugOverlay.cpp` was checked against the bare-vararg
implicit-conversion gotcha (see `ARCHITECTURE.md#TunableRegistry`) — `kCrouchFatigueRateFrac`
passed bare into `ImGui::BulletText` needed `static_cast<float>(...)`; the `SPECIAL` panel's
`DrawCurveGrid` brace-init-list uses of `kEndDrainBonusFrac_Max` didn't (aggregate-initializer
context, not a bare vararg — same distinction established during the `FatigueOscillator`
conversion). `ImGui::Checkbox(&FatigueSystem::kEnabled)` fixed to `&FatigueSystem::kEnabled.value`.

### Removed double-shaping and consolidated GetControlFactor()/GetSpringControlFactor() (2026-09-19)

`kControlPenaltyFrac_Max`/`kSpringControlPenaltyFrac_Max` used to bake their own max-penalty
fraction directly into these getters' return value, on top of the raw AP-depletion power curve —
unlike every other shared signal in this codebase (`WeightScaling`'s weight lerps,
`SpecialScaling`'s stat lerps, `MovementScaling`'s speed/crouch factors), which all return a raw,
unshaped 0..1 lerp and leave ALL "how much does this matter" shaping to each consumer's own
`k*FatiguePenaltyFrac`-style constant. Every one of `FatigueSystem`'s ~9 downstream consumers
(`InertiaUpdate` for ADS/Stance/Recoil, `Flinch`/explosion, `CrouchLower`, `CQBAiming`,
`JumpImpulse`, `LookInertia`, `RelaxedLower`, `SpeedLower`) already has its own such constant and
applies it via the identical `1 - frac*(1-x)` formula — so the two FatigueSystem-level fractions
were applying the SAME kind of shaping a second time, compounding multiplicatively with each
consumer's own fraction. Concretely: for spring-consumers, the old `GetSpringControlFactor()`
could never drop below 0.20 regardless of how a downstream system's own fraction was tuned, since
FatigueSystem's own floor already capped it upstream — opaque, and not what a menu user moving a
single slider to its max would expect.

Fixed by removing both constants; `GetControlFactor()` now returns the raw, unshaped AP-depletion
curve (still power-curve-shaped by the existing END-dependent `controlPower`, just with no
baked-in max-penalty on top). Each downstream system's own fraction is now the SOLE source of "how
much does fatigue reduce MY stiffness," matching the rest of the codebase.

**`GetSpringControlFactor()` fully consolidated into `GetControlFactor()`, not left as a duplicate
accessor.** Once both constants were gone, the two getters computed the exact same value — an
initial pass kept them as two identically-behaving functions to avoid touching call sites, which
was the wrong call: two names for one value is exactly the kind of redundant surface this whole
audit was about removing. Deleted `GetSpringControlFactor()`/`s_cachedSpringControlFactor`/
`DebugData::springControlFactor` outright and repointed every former caller (`InertiaUpdate`'s
ADS/Stance/Recoil/Flinch/Explosion paths, `Flinch`, `CrouchLower`, `CQBAiming`, `JumpImpulse`,
`LookInertia` ×2, `RelaxedLower`, `SpeedLower`) directly to `GetControlFactor()`. Also renamed
every local variable that used to be named `fK`/`fKSpring`/`fKSpringEff` (across all of the files
above, plus their comments and `LookInertia.h`'s formula-shorthand comments) to
`fatigueFactor`/`fatigueFactorEff` — the old two-name convention was itself a leftover of the two-
getter split and would have kept reading as "these are two different things" even after the
underlying values were unified. `InertiaUpdate::GetEffectiveKScale()` had computed BOTH values via
two separate calls in the same function (one now-redundant call deleted, one shared
`fatigueFactor` local used by every switch case). Overlay's "Spring Ctrl Fact" row removed from
`DebugOverlay.cpp` alongside the field. This is a real gameplay-feel change, not just a
refactor — every consuming system's effective fatigue floor shifted (generally less aggressive,
since the extra multiplicative layer is gone); expect re-tuning/retesting across all ~9 consumers,
not just FatigueSystem's own page, once this is in-game tested.

### kStabilityOnsetCurveExp removed; GetStabilityFactor() consolidated into GetAPRatio() (2026-09-19)

Originally kept `kStabilityOnsetCurveExp` as genuinely load-bearing, multi-consumer, and distinct
from the `GetControlFactor()` double-shaping bug above — `GetStabilityFactor()` (which it shapes)
has 4 real consumers (`AdrenalineJitter`, `FatigueOscillator`, `ProcRecoil`, `WetShiver`), and the
constant is only ever read inside `FatigueSystem.cpp`'s own computation, not duplicated by any
consumer's own logic. That analysis was correct as far as it went, but the user then asked to
remove the exponent entirely and make the sway-onset curve purely linear. Once
`stabilityPower = kStabilityOnsetCurveExp * endMod` and its `std::pow(clamp(t,0,1), stabilityPower)`
are gone, `stabilityRatio` collapses to exactly `1 - (1 - apRatio) = apRatio` — i.e.
`GetStabilityFactor()` becomes byte-for-byte identical to `GetAPRatio()`.

Applying the same "consolidate, don't keep two names for one value" standard from the
`GetSpringControlFactor()` fix above: deleted `GetStabilityFactor()`/`s_cachedStabilityFactor`/
`kStabilityOnsetCurveExp`/`DebugData::stabilityFactor` outright, repointed all 4 consumers to
`FatigueSystem::GetAPRatio()` directly. `AdrenalineJitter.cpp`'s local var renamed `stabilityFactor`
→ `apRatio`; `ProcRecoil.cpp`/`WetShiver.cpp` inline the call (no named local, matching their
sibling terms' style). `FatigueOscillator.cpp::Tick()` needed care: it already had an unrelated
`apRatio` local (Core-level, gated by the Calm/Exhausted simulate toggles, driving breathing
speed/waveform) in the SAME function scope — reusing that name for the new raw read would have
been a genuine redeclaration AND a semantic bug (the sway-onset term was never part of that
simulate-toggle pool; only breathing speed/waveform were). Named the second one `rawApRatio`
instead, with a comment explaining why it deliberately bypasses simulation, preserving the exact
pre-existing behavior (since changed: `rawApRatio` is gone and sway onset now reads the same
simulate-aware `apRatio` as breathing; `ProcRecoil`/`WetShiver` now use named,
simulate-isolated `apRatio` locals). Also removed the now-fully-redundant `s_stability`/
`DebugData::inputStability` field and its overlay row from `FatigueOscillator`'s own debug panel
(the value is already shown one line above via `inputApRatio`) and `FatigueSystem`'s own "Stability
Factor" overlay row for the same reason (`apRatio` already shown in that panel). General lesson:
when a design simplification (removing a curve exponent) happens to collapse two previously-
distinct getters into one, apply the full consolidation this codebase now expects (delete the
duplicate, repoint every caller, remove now-redundant debug surface) rather than treating "the
values happen to match now" as incidental.

---

**AP drain/regen state machine while ADS.** Four states cross standing/crouching ×
stationary/moving (assuming `kStationaryADSDrain` = 0, its default — any non-zero value adds a
constant drain while ADS, so `DrainAP()` never takes the freeze/regen branch, which only runs
when total drain is <= 0):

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
approaches the game's look-clamp (`kMaxPitchAngleDeg`) — unlike `WaterRaise`'s closed-loop
`s_levelFactor` channel, it's open-loop (the spring chases the pitch ramp directly, no
current + deficit feedback), driven by camera pitch and symmetric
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
not a partial scale-down) whenever WaterRaise's is at least as large (`>=`). WaterRaise's own output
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

**Floor/ceiling hits are dropped too (added 2026-11-13).** The terrain/water layer mask only covers
terrain and water; floors, roads, slabs and ceilings are ordinary static objects, so a steep look
at them still read as "close to a wall" even above the threshold (reported as the raycast still
lowering the weapon). While the exclusion is active, `ProximityLower::DoRaycast()` now also
discards a hit whose surface normal is near-vertical (`|normal.z| >= 0.7`, `kFlatSurfaceNormalZ`),
read from `RaycastUtils::GetLastHitNormalZ()` (`hknpCollisionResult::normal`). Only active under
the *pitch* trigger, not WaterRaise's. **Unverified in-game:** whether the engine populates the
normal on this pick path wasn't confirmed; if it reads 0 the rule is simply inert and changes
nothing. The debug overlay's Proximity entry shows "Hit normal Z" and "(flat surface dropped)" to
check this. `ShouldExcludeGroundFromProximity()` doesn't check `kEnabled` itself; it relies on
`PitchLeveling::Tick()` calling `Reset()` while disabled, which zeroes `s_currentPitchRad`.
Without that reset, turning Pitch Leveling off while looking steeply left the exclusion stuck on.

### Simulate Max Upward/Downward Leveling toggles

Converted onto `TunableRegistry` (see ARCHITECTURE.md#TunableRegistry). Unlike `CrouchLower`'s
Scaling simulate toggles — which force a Scaling factor to its extreme *and* neutralize every
other live input, bypassing all suppression, to isolate one factor's effect in preview — these two
toggles only override `s_currentPitchRad` itself (to `±kMaxPitchAngleDeg`) and leave
`ComputeTarget()`'s real ADS/Movement/Fire suppression and the WaterRaise-favoring compare fully
live. This was a deliberate choice, not an oversight: previewing "maximum leveling" is only
meaningful relative to the same gates a real engagement would be subject to (e.g. it should
correctly show no correction while ADS'd), so nothing needed to be bypassed here the way
CrouchLower's per-factor scaling isolation requires.

The pair is mutually exclusive rather than mirrored-equal like `CrouchLower::kSimCrouchPoseNormal`/
`kSimCrouchPoseFast` (which always show the *same* on/off value, differing only in which spring the
resulting transition previews) — Up and Down name genuinely opposite pitch signs that can't both
apply at once, so `SyncSimMaxPitch(a_value, a_isUp)` sets `kSimMaxPitchUp.value = a_value &&
a_isUp` and `kSimMaxPitchDown.value = a_value && !a_isUp` directly: turning either ON drives it
true and its sibling false; turning either OFF (regardless of which was previously active) clears
both back to reading the real camera pitch. No separate edge-latch bookkeeping variable is needed
the way CrouchLower's fast/normal spring choice required one — after sync, `kSimMaxPitchUp`/
`kSimMaxPitchDown` are never ambiguous about which direction is active, since the two values are
never equal while one is engaged.

**Sign convention (bug fixed same day it was implemented):** the toggles name the *resulting
weapon-correction direction* the user sees, not the simulated camera-pitch sign. Leveling
COUNTER-rotates the weapon opposite the camera's own pitch (`cameraPitchDeg` is positive when
looking down), so the first implementation set `kSimMaxPitchUp` to simulate a negative
(looking-up) `s_currentPitchRad`, on the assumption "Up" meant "simulate looking up" — this
produced a DOWNWARD weapon correction (leveling counter-rotating back from the simulated upward
look), which read as backwards in-game. Fixed by flipping the sign map so `kSimMaxPitchUp` drives
`s_currentPitchRad` positive (`kSimMaxPitchDown` negative) — the opposite of what simulating a real
upward look would require — so the toggle's label matches the correction direction actually
applied, not the camera-pitch sign that would organically cause it. Any future toggle that "forces
a preview of leveling/counter-rotation direction X" should be named and signed by the applied
correction's own direction, not by the real-world input that would trigger it.

---

## ClipSpeed (`src/ClipSpeed.h`, `src/ClipSpeed.cpp`)

Frame-by-frame weapon draw/sheathe/chamber/reload speed control via direct Havok clip
manipulation. Player active graph = `manager->GetGraph(activeGraph)` (index 1);
`activeNodes[i]` is `hkbNodeInfo*`, live node = `m_nodeClone` @ +0x08; draw/sheathe clip =
`animationName` contains "Equip"/"Unequip", `mode == 0`; write lever = `clip->playbackSpeed`
(+0xB0). `ReadClipDuration` reads the clip's content duration via the runtime
animation-control chain `clip+0xD0 → +0x38 → +0x18 → hkaAnimation+0x14`, every hop guarded,
returning -1 on anything unexpected. Note `FindEquipClip`'s case-insensitive "Equip" substring
match also matches "Unequip" clips. Intended: the sheathe clip should count too.

### Self-start detection — bug history

`OnBeginDraw()` is normally called from `AnimEventHook`'s `BeginWeaponDraw` handler, but
`Tick()` also runs its own self-start probe every frame while all four trackers are idle,
directly detecting a live Equip or chamber clip instead of waiting for an event. Chamber has no
event trigger at all; this probe is the only caller of `OnBeginChamber()`:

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
Strength/crouch/power-armor bonuses (`ComputeRampWindowFromInputs`, called per clip by
`UpdateChamberRampWindow`/`UpdateDrawRampWindow`). Magazine reload instead uses a flat
constant penalty (`kADSReloadSpeedPenalty`): native speed hip-fire, reduced while genuinely
reloading under aim, further stacked with a zoom-scaled extra penalty
(`kADSReloadZoomSpeedPenalty`, summed not multiplied) ramping from none at 1x zoom to full at
`SharedTuning::kMaxZoomMagnification` — a bigger scope makes fumbling a mag change more
punishing. No other scaling applies to reload; `localTime` there only drives
termination/overlay display.

### `TickTrackedClip` — shared driver, per-instance quirks

Draw/sheathe/chamber/reload all drive the same find → duration-probe → ramp/apply → terminate shape
through one generic `TickTrackedClip`, parameterized per call site: chamber/reload use a looser 0.5s
find-grace (chamber self-starts off `FindChamberClip` with no event; reload starts on
`reloadStateEnter`) vs. draw/sheathe's tight grace (passed per call site as `a_findGraceSec`);
`a_applySpeed` uses the sigmoid ramp for draw/sheathe/chamber and the flat ADS-conditional
multiplier for reload; `a_onEnd` calls each tracker's own end-state cleanup, with chamber/reload
additionally clearing `AnimEventHook::SetReloading(false)`.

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
the single choke point every chamber cycle passes through, reached only via `Tick()`'s self-start
probe, so a fresh roll happens exactly once per cycle) and cleared in
`EndChamberActive()` so a stale roll never bleeds into the next cycle. `ApplyChamberDips()` then
subtracts each active dip's Gaussian falloff from the sigmoid speed at the clip's current
progress `p`.

**Chance, depth, and width all scale linearly with `Flinch::GetCombatPressure()`** between a
baseline (0 pressure) and a worst-case tuning constant (100% pressure) — `kChamberDipBaseChance`/
`kChamberDipMaxChance`, `kChamberDipMinWidth`/`kChamberDipMaxWidth`,
`kChamberDipMinDepth`/`kChamberDipMaxDepth`. Depth/width are shared across all dips in one cycle
(driven by that cycle's pressure snapshot) rather than randomized per dip; only chance/count
varies dip-to-dip. `kChamberDipBaseChance` is deliberately nonzero at 0 pressure — a rare dip can
still happen at full calm, since the underlying premise (an inconsistent human) should hold even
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
and a width-derived minimum spacing (`kDipReach * 2 * width`, see "Reproduced" below) with a bounded
retry loop to keep two dips from landing on top of each other and reading as one wider dip instead of
two distinct ones. (A separate `MinSpacing` slider existed and was removed as redundant: the width rule
already prevents overlap.)

**No separate floor constant.** Early design considered a `kChamberDipFloor` to keep dips from
crushing speed too low, but `kChamberDipMaxDepth` already caps the worst-case subtraction — the
final clamp in `ApplyChamberDips` only needs a hard `0.0f` safety floor to prevent a negative
playback speed, not a tunable one.

The debug overlay's ClipSpeed sigmoid graph bakes the current cycle's rolled dips directly into
the drawn curve (not just the moving current-position dot) so the actual valley shapes are
visible in-game once determined; because a dip can pull a chamber point below the ramp's own
`minSpeed` floor, that graph's canvas normalizes to `[0,1]` instead of `[minSpeed,1]`, with a
thin reference line marking where `minSpeed` sits. That floor (for both the line and the drawn
curve) is `DebugData::rampMinSpeed`: the live `kChamberMinSpeed` while chambering, else
`kDrawMinSpeed`.

### Investigated and reverted: confining dips to before the last audio cue via `hkbClipTriggerArray`

Placing a dip after the chamber clip's last sound cue would look wrong (audio on schedule, visual
stuttering around it). Investigated via Ghidra: `hkbClipGenerator` carries a `triggers` member
(`hkRefPtr<hkbClipTriggerArray>` at `0x98`, `hkbClipTrigger` stride `0x20`: `localTime` at `0x00`,
`relativeToEndOfClip`/`acyclic`/`isAnnotation` bools at `0x18`-`0x1A`). Reverted — logging every
trigger's resolved name across three bolt-action weapons showed they all share one generic clip
whose annotations (`Idle`, `staggerBackLarge`, `throwEnd`) are flow-control/pose markers, not
sound cues; nothing in the array correlates with the actual chamber sound. FO4's chamber-sound
mechanism is evidently something else (not investigated further). Placement is unconditional
(`RollChamberDips()` places centers across `[kChamberDipEdgeMargin, 1 - kChamberDipEdgeMargin]`,
no cue lookup).

`hkbClipTrigger`/`hkbClipTriggerArray` (same confirmed offsets) were later re-added to
`AnimGraphRE.h` for the chamber-reversal system below, which needs annotation *positions*, not
names — the event-name-lookup half was not revived.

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

**Candidate points aren't capped, but firings are.** However many interior annotations a clip has
(within the progress window above) is how many candidate points get their own independent chance
roll. Firings are capped at one per cycle via `s_chamberReversal.hasFired`: once a reversal fires,
`ApplyChamberReversal` disarms every remaining point. Built as "roll every point, then cap how
many actually fire" so raising the cap later wouldn't require touching the rolling logic.
(Uncapped was tried first — multiple mid-cycle reversals in a row read as excessive.)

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

**Reversal dip ("stuck" feel).** Each still-armed point also carries a Gaussian slowdown centered on its
`triggerProgress`, applied by `ApplyReversalApproachDip` (same multiplicative depth convention as
`ApplyDips`). `p` only approaches a point from below, so this is the half-Gaussian leading into the
reversal: the clip decelerates, catches, then rewinds. Width/depth roll once per cycle from combat pressure
(`kChamberReversalDipMin/MaxWidth`/`Depth`, with Calm/Stressed simulate toggles that also force-arm points).
It stops once `hasFired` is set, so it never applies during or after the reversal. Not yet retested in-game.
**Standard dips never overlap reversal dips — placement, not blending.** Multiplying the two crushed
playback to a few percent at the annotation; `max()` and a crossfade both avoided that but still merged
overlapping dips into one wide trough, which is explicitly unwanted (the intended curve is two separate,
distinct dips). So `SeparateDipsFromReversals()` runs right after the reversal points are rolled: any standard
chamber dip within `2 * (dipWidth + reversalDipWidth)` of an armed point (`width` is the Gaussian's sigma, so
this is 2σ per side, ~13% of depth at the boundary; 3σ was tried and judged excessive, and a literal
half-`width` would be only 0.5σ, ~88% depth, i.e. heavy overlap) is re-placed (up to 24 tries, honoring
`kChamberDipEdgeMargin` and the width-based dip spacing) or dropped if nothing fits. Skipped while the
edge-placement simulate toggle is on, since that demo needs its forced positions. Since the
two never overlap, `ApplyChamberDipsWithReversalApproach` just combines with `max()`. Not yet retested in-game.

**Reproduced: Simulate Stressed Width + Depth pinned speed at the floor.** Those toggles force 2 standard dips at
max width/depth, but `RollDips` only spaced dips by a `MinSpacing` slider (0.10) and, after 8 failed retries,
placed the dip anyway. A stressed width of 0.045 means the dips overlap at 0.10 apart, and since standard dips
*sum*, the pair stacks past 1.0. `RollDips` now spaces dips by `kDipReach * 2 * width` (same 2σ-per-side reach
as the reversal separation, shared constant `kDipReach`), retries 24 times, and drops a dip with no free spot
instead of overlapping. The `MinSpacing` sliders and their Simulate Minimum Spacing toggles were then removed
as redundant (the width rule fully covers no-overlap). Also applies to draw/sheathe dips (shared `RollDips`).

**Freeze at the annotation (confirmed from the debug overlay).** Observed: speed
mult exactly 0.000x, progress parked at ~27% (below the 0.30 trigger window, i.e. after a reversal had rewound
and disarmed), timer well past the clip duration. Standard dips *sum*, so overlapping/stacked dips clamp the
multiplier to 0, and at zero speed `p` can never leave the spot. Fixes: (1) the exclusion zone also covers the
rewind itself (`triggerProgress - |speedMult|*duration/clipDuration`), so the clip can't land in a standard dip
after rewinding; (2) a moved dip is spacing-checked against *all* other dips (earlier version only checked
earlier ones and could land on a later one); (3) hardcoded `kDipSpeedFloor` (5% of ramp speed) so no dip stack
can ever fully freeze playback — never exposed, same convention as `MotionLimits.h`.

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
call through. That function checks `s_chamberHasEjected`, reset in `EndChamberActive` and while
`kEnabled` is off (see below), but never in `OnBeginChamber` — the real eject call can arrive before
self-start polling has even set `s_chamber.active`, so resetting there would wipe out a legitimate
eject that already happened moments earlier; see the live-probe note below). It does not gate on
whether a reversal is currently active — the *legitimate* first eject can itself land inside a
reversal window, so gating on "is a reversal active right now" would have suppressed real ejects as
often as duplicate ones. "Has this cycle already ejected" is the correct condition regardless of how
the duplicate call happens to occur. **Confirmed fixed in-game.**

**Live probe, not `s_chamber.active`.** The real animation-driven eject call is dispatched by the
engine and can arrive before `ClipSpeed`'s own once-per-frame self-start polling notices the clip
and sets `s_chamber.active`. `ShouldSuppressCasingEject()` therefore does its own direct
`FindChamberClip` probe at the moment it's called, rather than trusting `s_chamber.active` — this
also correctly returns "not our concern" for non-bolt-action weapons' normal fire-time ejects
(no chamber clip exists for those), so the latch can never wrongly suppress an unrelated weapon.

### Fixed: `OnChamberInterrupt` was ending tracking mid-clip on a false signal

A single physical bolt-throw could occasionally roll and fire a dip or a reversal more than once.
**Confirmed root cause (via logging, two other theories disproven):** `AnimEventHook.cpp` calls
`ClipSpeed::OnChamberInterrupt()` on `"ReloadEnd"`/`"reloadStateExit"`, which also fire partway
through a normal bolt-action chamber clip — bolt-action cycling routes through the same
reload-state-machine events a real magazine reload uses. `OnChamberInterrupt` unconditionally
ended tracking on either, while the clip was still playing; self-start then immediately picked the
same still-live clip back up as a fresh cycle, rolling a second independent dip/reversal/eject
chance for the tail end of the same throw.

**The fix:** `OnChamberInterrupt()` now checks whether a chamber clip is still present via
`FindChamberClip` before ending tracking — a real magazine reload/weapon switch has no live
`"Bolt"`-matching clip, so those interrupts still go through; one firing mid-chamber-clip is
ignored, letting the clip finish under one continuous tracked cycle.

**`IsFreshClipActivation` is a separate, complementary fix**: after a chamber clip genuinely
finishes (`p >= 1.0`), the same node can linger in `activeNodes` at `duration` rather than being
removed immediately, so self-start would re-detect it and re-trigger an
`OnBeginChamber`/`EndChamberActive` loop. `IsFreshClipActivation` rejects a candidate whose local
time is already at/near its own duration.

### `kEnabled` gating gaps

`ShouldSuppressCasingEject()` is hooked independently of `Tick()`, so it kept running its latch
even with `kEnabled` off — and since nothing resets that latch outside `Tick()`'s own cadence, a
disabled mod could get stuck suppressing every eject. It now short-circuits to "never suppress"
and clears the latch while disabled. `Tick()` also now restores original playback speed and clears
all `active` flags the moment `kEnabled` goes false mid-cycle, so `IsChamberActive()`/etc. can't
report a stale "still active" signal to other systems (`InstabilityLayer`, `CameraHooks`) once
disabled.

### Draw/sheathe dips

The same Gaussian dip mechanic now also applies to draw and sheathe, sharing `kChamberDipEnabled` as
its master gate (one menu toggle governs both pools). Draw/sheathe are a materially different
physical action, so they get their own `kDrawDip*` chance/width/depth tuning, mirroring how
`BuildDrawTuning()`/`BuildChamberTuning()` are already separate. Draw and sheathe share one dip pool
(`s_drawDips`) since they're mutually exclusive, rerolled fresh in both
`OnBeginDraw`/`OnBeginSheathe`. No reversals here — that stays chamber-only, since it depends on the
chamber clip's own interior annotations.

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

### "Animation Speed Modulation" menu tab — three real-trigger mechanisms, researched not guessed

Fourth feature converted onto `TunableRegistry` (after `AdrenalineJitter`, `ADSTransitions`,
`StanceTransitions`), and the largest — three of its requested simulate buttons had to trigger
**real gameplay actions** (play the actual chambering/draw/sheathe animation), unlike every prior
simulate toggle in this codebase, which only ever forces a live-game-state *input* to an extreme.
The user explicitly flagged this feature as needing extra care; most of the design work went into
de-risking these three mechanisms via Ghidra decompilation (and one reference mod) before writing
any code.

**Chambering fire trigger.** Ghidra-decompiled `AttackBlockHandler::OnButtonEvent` (a
`HeldStateHandler`, confirmed via `SearchFunctionNames.java`/`DumpAddressInfo.java` against
`Real_Fallout4`) shows `"PrimaryAttack"` is handled with the exact same held-button architecture
already proven working for `"SecondaryAttack"`/ADS in this file
(`this->rightAttackButtonHeld = ...` mirrors `s_adsButtonHeldRaw` exactly). So
`InputBlockHooks::RequestSyntheticFirePress()` (new) injects a synthetic `PrimaryAttack`
press-then-release exactly like `FillSyntheticSecondaryAttackEvent`, just one-shot rather than
level-triggered — a trigger pull is a single tap, not a sustained hold, so (unlike Hold Aim) the
release is unconditional next-frame rather than gated on a confirmed post-fire state. See
`ARCHITECTURE.md#InputBlockHooks`.

**Ammo refund.** Firing a real shot to preview the chamber animation would normally cost a real
round and eventually force a real reload — undesirable for a preview button. `Actor::
GetCurrentAmmoCount`/`SetCurrentAmmoCount` (Ghidra-confirmed at `0x140e70580`/`0x140e70850`,
resolved to `REL::ID(184463)`/`REL::ID(940905)` via the Address Library reverse-lookup script —
see top-level `CLAUDE.md`'s "Address Resolution" section — both thin wrappers forwarding to
`AIProcess`, the same `currentProcess`-forwarding shape CommonLibF4 already uses for the vendored
`Actor::GetCurrentAmmo`) are not vendored in CommonLibF4, so added locally in `ClipSpeed.cpp`'s
anonymous namespace (since moved to `AmmoUtils.h`, shared with ReloadADSHold's simulated reload)
the same ad-hoc way this file already resolves raw Havok offsets
(`ReadClipDuration`'s precedent). `SimulateChamberFiring()` captures the equipped weapon's current
ammo count (force-setting it to `1` first if it's `0`, so "no ammo" is never a blocker — the true
original count, including `0`, is what gets restored), requests the synthetic fire, then leaves a
pending-refund flag for `Tick()` (already running every frame) to resolve: once `IsChamberActive()`
confirms the weapon really does have a chamber clip, or a 1-second timeout elapses (no chamber
clip ever appeared — not a bolt-action weapon / no matching clip), the original ammo count is
restored and, on the timeout path, `kSimChamberFiring` gets an error Notice. `FindChamberClip`
only ever returns non-null while a clip happens to already be playing — there's no static
per-weapon lookup — so this timeout is the only way to detect "no valid chambering animation" at
all.

**Draw/Sheathe trigger.** The user pointed at a different, unrelated mod in the same workspace
(`OTHER PPLS MODS\PutUrGunIn-main`, confirmed targeting the same pre-NG Fallout 4 + CommonLibF4
fork) that solves exactly this problem already, shipped: it calls
`Actor::NotifyAnimationGraphImpl("Unequip")` to trigger a real sheathe, and the real (undetoured)
`RE::ActorEquipManager::EquipObject(...)` to trigger a real draw — **deliberately never touching
the `"ReadyWeapon"` input**, which Ghidra confirmed (independently, this session) is a heavily
overloaded handler that also drives world-activation/grab/pickup logic depending on internal
attack-state and whatever the camera happens to be over at that moment — a real misfire risk this
codebase has no way to rule out from outside. `SimulateSheathe()`/`SimulateDraw()` reuse
PutUrGunIn's exact approach: `NotifyAnimationGraphImpl("Unequip")` guarded on
`weaponState != kSheathed`, and a real `ActorEquipManager::EquipObject` call (weapon found via the
same `equippedItems` lookup pattern `AttachmentScaling.cpp` already established) guarded on
`weaponState == kSheathed` — either path posts an error Notice ("Weapon already
drawn"/"sheathed") instead of acting, when the weapon's already in the target state.

**`GAHActionButton` gained `Notice` support** (mirrors `GAHTunable<T>`'s existing
`SetNotice`/`ClearNotice`/`m_notice` shape exactly) specifically to carry the four error messages
above ("already drawn," "already sheathed," "no weapon equipped," "no chambering animation") —
previously `GAHActionButton` passed `nullptr` for `Entry::getNotice` and had no notice storage at
all. `ActionSpec` also gained `inlineWithPrevious` (already on `TunableSpec<T>`) so the Draw/
Sheathe button pair can share one row.

**Dip/Reversal simulate toggles — the "tricky simulation logic" the user flagged.** Width, Depth,
Reversal Duration, and Reversal Speed are each a Calm/Stressed *pair* lerped from one shared
`Flinch::GetCombatPressure()` reading per roll. A single shared pressure-override (the pattern
every other simulate toggle in this codebase uses) would make "Stressed Width" and "Calm Depth"
toggled together contradictory — both would want to control the same `pressure` variable to
different values. `RollDips`/`EnsureChamberReversalsRolled` instead compute a **separate
effective-pressure value per term** (`pressureForWidth`, `pressureForDepth`, `pressureForDuration`,
`pressureForSpeed`), so any combination of Calm/Stressed toggles across different terms composes
cleanly — each pair only ever affects its own term's lerp input, every other term keeps reading
live combat pressure normally. There's no "isolate from everything else" need the way K-scale
ground-truth-isolation has, since dips are a discrete once-per-cycle roll, not a continuously
blended live system. When any Width/Depth toggle for a pool is active, dip count is force-set to
`2` (rather than left to the probabilistic roll) so a preview never silently produces zero dips;
previewing Reversal Duration/Speed force-arms every reversal point the same way, so the demo
definitely fires instead of relying on the probability roll.

Edge-Placement is a genuinely different kind of simulate toggle — not a neutral/extreme value
substitution at all, but a request for a specific **deterministic** placement to demonstrate a
constraint (per the user's own template: "instead places a dip at either edge"). It bypasses the RNG
outright inside `RollDips`, centering dips at exactly `margin`/`1-margin` (alternating for a forced
2-dip preview). A "demo this constraint" button should be repeatable, not another random sample.
(A Min-Spacing toggle used to work the same way and was removed along with its slider.)

**Fixed array capacity vs. live-editable count.** `kChamberDipMaxCount`/`kDrawDipMaxCount` are
used both as the template's live-editable tunable (range 1-10) and, before conversion, as a
compile-time array bound (`SpeedDip dips[kChamberDipMaxCount]`) — incompatible once the tunable
became a runtime `GAHTunable<int>`. Split into `kChamberDipCapacity`/`kDrawDipCapacity` (fixed
`constexpr int = 10`, never exposed in the menu, the actual array bound) and the live tunable
(`.max` set to that same capacity, so the menu can never request more than the array can hold).

### Post-ship bug pass — found by the user's first real testing session

**Root cause behind most of it: duplicate ImGui widget IDs.** `F4SEMenuFrameworkIntegration.cpp`'s
`RenderEntry` built every widget's ImGui ID purely from its visible label text, with no unique
suffix — fine as long as no two entries on the same page ever shared a label. This tab was the
first to break that assumption: the Chambering and Drawing/Sheathing groups intentionally mirror
each other's Scaling terms (same labels — "Simulate Weapon Weight Penalty," "Initial Playback
Speed," etc.), and the Chamber/Draw Dip pools mirror each other the same way ("Simulate Calm
Width," etc.) — around 20 exact label collisions on one page, all rendered in the same ImGui
window/ID scope. A collision breaks whichever entry loses it (in practice, whichever renders
second — Drawing/Sheathing and its dip toggles, since Chambering registers first): clicks don't
register, checkboxes never show checked, sliders can't be dragged. This is very likely also the
real explanation for the separately-reported "ramp logic doesn't seem to apply to Draw/Chamber" —
the user couldn't actually change `kDrawBaseWindow`/`kChamberBaseWindow` et al. to test it, not
because the ramp math itself was broken. **Fixed** by appending `"##" + entry.key` (already
guaranteed unique — it's the INI persistence key too) to every widget's ImGui label in
`RenderEntry` — `"##"` and everything after it is stripped from what ImGui actually displays, so
the visible text is unchanged. `DearModdingUIIntegration.cpp` was unaffected — its declarative
widget descriptors already key off `entry.key` via a separate `.id` field, distinct from
`.label`, so this whole class of bug is specific to F4SE Menu Framework's raw-ImGui rendering.
Fix applies generically to every current and future page, not just this one.

**`SetCurrentAmmoCount` is not a raw field write — it has real inventory side effects.**
User-reported and confirmed: "a round is taken out of the inventory and loaded directly into the
magazine" rather than the ammo being cleanly refunded. The original refund design (`Set...` up to
`1` before firing if empty, then `Set...` back down/up to the captured original count afterward)
assumed a plain in-memory counter; in practice, increasing the count pulls a fresh round out of
the player's inventory into the magazine (a real, visible reload-adjacent side effect) — so the
post-fire "restore" step, which is itself an increase relative to the just-fired magazine's lower
count, was pulling *another* inventory round rather than reversing the one already fired, a net
ammo loss on every use. **Fixed** by dropping the "restore" step entirely: `SetCurrentAmmoCount`
is now only ever used to go `0`→`1` before firing (so a shot can fire without the player already
having a chambered round — an intentional, expected top-off), and the actual refund is a plain
`RE::TESObjectREFR::AddObjectToContainer` give-back of exactly 1 unit of the weapon's ammo type
(looked up via the already-vendored `AIProcess::GetCurrentAmmo`) once the pending-refund state
resolves. This compensates the player's total ammo pool by exactly the 1 round the simulated shot
cost them, regardless of whether that round came fresh from inventory or from an already-loaded
magazine, without fighting `SetCurrentAmmoCount`'s own semantics at all on the way back down.

**`SimulateDraw`'s `EquipObject` approach was abandoned entirely — see the round-2 entry below for
the real fix.** Two attempts with `ActorEquipManager::EquipObject` (modeled on `PutUrGunIn-main`'s
own call) were tried and both confirmed wrong in-game: `forceEquip=false` (matching PutUrGunIn
exactly) silently did nothing, and `forceEquip=true` did draw the weapon but also locked it as the
forced-equipped item, blocking any weapon switch until a save reload — unacceptable. `EquipObject`
turned out to be the wrong tool for "just redraw the already-equipped weapon" entirely; see below
for what actually works.

**Notices needed to auto-expire.** Both `kSimChamberFiring`'s "no chambering animation" error and
`kSimPlayDraw`/`kSimPlaySheathe`'s "already drawn/sheathed" errors previously persisted forever —
set once via `SetNotice`, never cleared except by that exact same button succeeding again, so a
stale error could easily outlive the condition that caused it (e.g. sheathing the weapon by some
other means after seeing "already drawn" left it stuck showing "already drawn" indefinitely).
Fixed with a simple per-button countdown timer (`kNoticeDisplaySec = 5.0f`), reset whenever
`SetNotice` fires and ticked down in `Tick()`; reaching zero calls `ClearNotice()`.

**Convenience: a second "Simulate Chambering" button was added to the Dips and Reversals group**
(`kSimChamberFiringDips`), calling the exact same `SimulateChamberFiring()` — requested so tuning
dip/reversal values doesn't require scrolling back up to the Chambering group on every test.
Being a distinct `GAHActionButton` instance (separate `Notice` storage from the original), every
call site that sets/clears the Chambering button's Notice does the same to this one too, so an
error surfaces next to whichever copy of the button the user actually has in view.

### Post-ship bug pass, round 2 — found by the user's second real testing session

> DearModdingUI support was later dropped (see the MenuFrameworkIntegration section); its mentions in rounds
> 2–4 are history. F4SE Menu Framework is the only menu backend now.

**`SimulateDraw`'s real fix: a synthetic `"ReadyWeapon"` press, not `EquipObject` at all.**
Round 1 (above) exhausted both `EquipObject` variants without success. The user's own framing —
"drawing the weapon is typically triggered by [a real input]... not sure if that's how it should
be done in code" — pointed at the actual right answer: `ReadyWeapon` genuinely is the only vanilla
lever that draws an already-equipped-but-holstered weapon (there is no separate "Equip" animation
graph event symmetric to `"Unequip"` — confirmed by there being no such event usable the way
`NotifyAnimationGraphImpl("Unequip")` works for sheathe). `InputBlockHooks::
RequestSyntheticReadyWeaponPress()` (new) injects a synthetic `"ReadyWeapon"` press+release,
exactly the same one-shot shape as `RequestSyntheticFirePress`, guarded on
`weaponState == kSheathed` (matching real player intent) to keep the residual misfire risk as low
as reasonably possible. The `ReadyWeaponHandler` overload risk flagged during planning (see
`ARCHITECTURE.md#ClipSpeed`'s original template discussion) is real but was accepted as the least
bad remaining option once both `EquipObject` variants were ruled out — `SimulateSheathe` is
untouched (it already worked correctly via `NotifyAnimationGraphImpl`).

**Ammo refund needed to be fire-confirmed, not assumed.** DearModdingUI-triggered chambering
simulate silently does not fire the weapon at all — the same `InputBlockHooks` synthetic-input
limitation already confirmed for Hold Aim/Hold Crouch (see `ARCHITECTURE.md#ADSTransitions`) now
confirmed for `PrimaryAttack` too. The round-1 refund logic assumed a shot always fired once the
pending-refund state resolved, which meant a DearModdingUI user got a completely free round
(the pre-fire 0→1 magazine top-up, pulled from inventory, was never consumed, then ALSO refunded
1 unit back — a net gain, not a wash). Fixed by adding a genuine "did a shot actually happen"
signal: `FireDeviationHook::GetFireCount()` (new), a monotonic counter incremented inside the real
engine projectile-launch hook regardless of what triggered the shot (real input or synthetic) —
snapshotted before requesting the synthetic press, compared after. If the count changed, refund
proceeds as before (a 1-unit inventory give-back). If it didn't (shot never fired), the pre-fire
top-up is instead reversed exactly via `SetCurrentAmmoCount(..., 0)` (safe here specifically
because we know nothing else touched that count since our own top-up moments earlier), and the
button's error message distinguishes "did not fire" (then a known DearModdingUI limitation) from
"no chambering animation" (a real shot fired, but no bolt-cycle clip was ever detected).

**`GAHActionButton`'s `Notice` doesn't render at all in DearModdingUI.** Confirmed by reading
`DearModdingUIIntegration.cpp`/`Client.h` directly: `SettingsActionRow` (what every
`GAHActionButton` becomes there) has no feedback field whatsoever — only `SettingDescriptor`
(regular tunables) gets `resolveFeedback` wired. This is a structural gap in the host's own action-row
primitive, not something fixable from this project's adapter code. The best available fallback is
the page-level status banner both adapters already support (`Registry::SetPageStatus`, previously
used only by page-wide banners like AdrenalineJitter's esp/AV check) — every `SetNotice`/
`ClearNotice` call site on this page's four action buttons now also calls a small
`SetActionNotice`/`ClearActionNotice` pair that mirrors to `Registry::SetPageStatus`/the newly
added `Registry::ClearPageStatus`. Imprecise (one page-wide slot for potentially four independent
buttons' errors — a later error can clobber an earlier still-relevant one before its own timer
expires) but the only channel DearModdingUI actually renders for an action row's own feedback.

**Group headers made collapsible in F4SE Menu Framework** (`ImGui::CollapsingHeader` with
`ImGuiTreeNodeFlags_DefaultOpen`, replacing the plain `ImGui::SeparatorText`) — requested since
this is the first page with three sizeable groups on one scrolling panel. `DefaultOpen` keeps
every existing page's always-visible behavior unchanged; collapse state isn't persisted across
menu sessions (tracked internally by ImGui's own per-ID state, same as any other ImGui window,
for as long as the window stays open). DearModdingUI's `SettingGroup` already supports collapsing
natively (`expanded` field, defaulting `true`) — no change needed on that side.

### Post-ship bug pass, round 3 — the refund needs to top the MAGAZINE back up, not just the pool

Round 2's fix (above) was half right: it correctly kept the player's total ammo *pool* neutral (a
flat 1-unit `AddObjectToContainer` give-back per confirmed shot) but never touched the *magazine*
count itself, which the real fire had just decremented by 1. User-reported: pressing the
Chambering simulate button repeatedly gradually drains a magazine that started with several
rounds down toward 0 — the pool stays whole, but the gun itself still eventually needs a real
reload, exactly what the refund was meant to avoid entirely.

**Fixed by restoring the magazine to its own pre-press count, not just refunding the pool.**
`s_chamberFireOriginalAmmo` (brought back — round 2 had reduced it to a plain `s_chamberFireToppedUp`
bool once the pool-level give-back seemed sufficient) now captures the exact magazine count
immediately before each press, regardless of whether it was 0 or not. On a confirmed fire, two
steps run in this order:
1. The same 1-unit inventory give-back as before (`AddObjectToContainer`).
2. `SetCurrentAmmoCount(..., s_chamberFireOriginalAmmo)` — tops the magazine itself back up to
   its exact pre-press level. Going *up* via `SetCurrentAmmoCount` always pulls from inventory
   (confirmed real behavior, see round 1's own entry above) — step 1 supplies exactly the 1 round
   step 2 is about to pull, so the net effect across both steps is: magazine restored to its
   pre-press count, inventory pool unchanged, total unchanged. Order matters — give back before
   topping up, so there's always something in inventory for the top-up to pull from.

The "no shot fired" (DearModdingUI) path is simpler and unchanged in spirit: if
`s_chamberFireOriginalAmmo == 0` (the only case anything was touched pre-fire), reverse the 0→1
top-up exactly back to `0`; otherwise nothing was touched at all, so nothing to reverse.

### Post-ship bug pass, round 4

**The "did not fire" Notice was wrongly gated on `kEnabled`.** Whether a shot actually fires has
nothing to do with ClipSpeed's own animation-speed-modulation master toggle — `shotFired` comes
entirely from `FireDeviationHook`, independent of `kEnabled`. With `kEnabled` off, the button did
nothing visible on a failed fire (confirmed by user testing) since the notice was suppressed
alongside `IsChamberActive()`'s own (correctly) `kEnabled`-gated branch. Fixed by ungating the
`!shotFired` branch entirely — only the "no chambering animation" branch still checks `kEnabled`,
since `IsChamberActive()` is genuinely meaningless when ClipSpeed's own tracking is disabled.

**`SimulateDraw`'s `ReadyWeapon` press hits the exact same DearModdingUI synthetic-input
limitation as `PrimaryAttack`.** Confirmed by the user, symmetric to Chambering's own fix: added
`s_playDrawPending`/`s_playDrawTimeout`: the press is only requested while `weaponState ==
kSheathed`, then `Tick()` confirms `weaponState` left `kSheathed` within a 1s timeout — same
shape as `s_chamberFireRefundPending`, just without an ammo side to reconcile. On timeout without
a confirmed draw, posts "The weapon did not draw." instead of
silently doing nothing.

**DearModdingUI's page-level status banner (`page.notes`) was a one-time snapshot, not live —
confirmed to be why round 2's whole DearModdingUI-notice fallback never actually appeared.**
`MakePageFor()` builds a `dmui::SettingsPage` value exactly once, at `Install()` time, handed to
`AddSettingsPage` by value — a `page.notes.push_back(...)` inline in that function call therefore
captures whatever `Registry::GetPageStatus()` returned at that single instant (always `nullopt`,
since nothing calls `SetPageStatus` before `Install()` even runs) and freezes it forever; every
later `SetActionNotice`/`ClearActionNotice` call from `ClipSpeed.cpp` had zero effect on what was
actually displayed. Fixed by moving that logic into `SettingsPage::prepareView` — confirmed via
reading `Client.h` directly that `SettingsPage::Draw()` invokes this callback fresh every time the
page is actually rendered (unlike the static `page` value itself), the same live-per-frame shape
`RenderPage`'s F4SE Menu Framework equivalent already had via directly re-reading
`GetPageStatus()` each render. Per-entry `resolveFeedback` callbacks were never affected by this —
those were already genuine live callbacks, invoked fresh by the host, since the very first version.

**Convenience: Draw/Sheathe buttons duplicated into the Dips and Reversals group too**
(`kSimPlayDrawDips`/`kSimPlaySheatheDips`), placed above the Draw dip parameters — matching
`kSimChamberFiringDips`'s existing precedent for the Chambering side. Same distinct-`Notice`-
instance treatment: every call site that sets/clears the original buttons' Notices does the same
to these two as well.

**Edge-Placement/Min-Spacing dip previews were reading live combat pressure for width/depth,
making the demo dip nearly invisible outside combat.** Both toggles exist to demonstrate a
*positional* constraint (dip placement), not a pressure-driven value — but `RollDips` computed
`width`/`depth` from `pressureForWidth`/`pressureForDepth` unconditionally, which default to live
`Flinch::GetCombatPressure()` when neither toggle's own Calm/Stressed pair is active (which is
always true for these two toggles specifically, since they don't set `calmWidth`/`stressedWidth`/
`calmDepth`/`stressedDepth`). Outside combat that reads as pressure≈0, i.e. essentially
`a_minWidth`/`a_minDepth` — confirmed by the user as "far too shallow to see." Fixed: when either
toggle is active, `width`/`depth` are fixed at the midpoint of their configured
`[min, max]` range instead of any pressure-derived value, guaranteeing a clearly visible demo
regardless of the player's real combat state at the moment.

### Post-ship bug pass, round 5 — Drawing/Sheathing's Scaling *values* were the copy-paste artifact too, not just the struct binding

The AskUserQuestion clarification earlier in this feature's planning (see the Context section
above) resolved which *struct* Drawing/Sheathing's tunables bind to (`kDrawTuning`, not a second
copy of `kChamberTuning`) — but the *numeric defaults* the user's original template gave for that
section were themselves still the artifact: user-confirmed, they were hastily copy-pasted from the
Chambering section's own (correct, intentional) numbers without adjustment, not real intended new
Drawing/Sheathing values. Since no correct replacement numbers were ever given, the 9 Scaling
defaults (`kDrawWeightWindowPenalty` through `kDrawCombatPressureWindowPenalty`) are reverted to
the exact pre-port `kDrawTuning` values that shipped before this conversion began — the only
numbers actually known to be intentional for this section. `kDrawMinSpeed`/`kDrawBaseWindow` and
Chambering's own 9 Scaling defaults were already correct and are untouched.

---

### Chambering simulate: ammo refund order (moved from source comments)

The Chambering button fires a real shot, so it must leave the ammo exactly as it found it. Before
the press it tops the magazine 0 -> 1 from inventory so a shot can fire without a chambered round.
Afterwards, if `FireDeviationHook::GetFireCount()` shows a shot launched, the refund is two steps in
this order: give 1 round back to the inventory pool (`AddObjectToContainer`), then set the magazine
back to its pre-press count (which pulls that round from inventory). Net: magazine restored, pool
and total unchanged. Doing only the first step would let repeated presses drain the magazine to 0.
If no shot fired (the synthetic press can silently fail), the pre-fire top-up is reversed exactly,
not refunded, so no free round appears. The "no shot fired" notice is not gated on `kEnabled`.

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

Fixed by adding a second branch to the deferred task, using `CameraHooks::IsStanceTransitionActive()`
(the same grace window `CQBAiming`/`InstabilityLayer` already use to filter this class of engine
noise) combined with `adsHeld`/`wasAiming`: `!isReloading && stanceTransition && (adsHeld ||
wasAiming)` re-arms the plain booleans with no `ReloadADSHold` engagement, since nothing about the
viewmodel's pose or camera anchor changes on a stance toggle. As a second, independent layer of
protection, `ViewmodelDoFShader::OnADSEnter()` was also made idempotent.

**Regression found via an in-game event trace (2026-11-15) — the branch needs an engine re-Enter.** A real
RMB-press exit landing inside the stance grace window (`stanceWin=true`, `adsHeld` true, `wasAiming`
true at the exit instant) took this branch and re-armed the flag although the engine had really left
ADS (`gunState` 6→0, no `sightedStateEnter` after). The flag then stayed true with the engine not
aiming for ~4.6s until the next press: follower never engaged (vanilla transition ran unadjusted)
and everything reading `IsADSActive()` (Bodycam, etc.) stayed on. Nominal stance toggles differ in
exactly one way: the engine fires Exit, `weaponDraw`, Enter back-to-back in one frame. Fix:
`s_enterSinceLastExit` (cleared on every Exit, set on every Enter) is ANDed into `stanceTransition`
in the deferred task, so a real exit falls through to the genuine-exit branch. Untested for stance
cases where the engine's re-Enter might arrive later than the deferred task (one frame after Exit);
the watchdog below is the backstop for that.

### Stuck-flag watchdog (`AnimEventHook::TickStuckADSWatchdog`)

Backstop for any path that leaves `RaiseSuppression::IsADSActive()` true after the engine stopped
aiming (the exit event may never come, since the engine already left ADS). Ticked from
`InertiaUpdate::DoUpdate`; if the flag is on and `gunState` is not 6/8 for 0.5s it runs the normal
ADS-off unwind and logs a warning. Exempt (timer reset) while not drawn, melee, reloading,
incapacitated, Pipboy, any `ReloadADSHold` state, or inside the stance grace window — the same
exemptions as the trace's desync detector had, plus reloading/stance. 0.5s is hardcoded;
it is a desync filter, not a tunable. A watchdog warning in the log means some path still desyncs
the flag; trace the path rather than relying on the watchdog.

### Other notable findings

- **Chamber tracking is not event-driven.** `initiateBoltStart` also fires on plain semi-auto
  weapons while ADS'd with no bolt clip following; `ClipSpeed` now self-starts chamber tracking
  by detecting the chamber clip's actual presence directly (see `ClipSpeed.cpp`).
- **Water-drinking gate.** Drinking fires `drinkStart`, then ~4s later goes straight to
  `weaponDraw` with no `BeginWeaponDraw` in between (unlike every other draw path), so this
  window can't be caught by the usual draw/sheathe/camera-override events. `s_isDrinking` is
  gated into `IsIncapacitated()` and cleared at `kEventDraw`, and defensively at
  `kEventBeginSheathe`/`CameraOverrideStart` in case the drink is interrupted.
- **CQBAiming's Remember-mode contract.** `CQBAiming::OnADSEnter()` fires on every non-melee
  `sightedStateEnter`, including reload-ADS-hold continuations — required by its
  Remember-mode contract, the opposite of `ViewmodelDoFShader::OnADSEnter()`, which must be
  skipped during a hold continuation.
- **Power-armor climb-in leak.** The PA climb-in sequence fires `CameraOverrideStart` but
  never a matching `Stop`, which would leave `s_cameraOverrideActive`/`IsIncapacitated()`/the
  pipboy fader stuck true for as long as the player stays suited.
  `PowerFirstPersonInitialized`/`FirstPersonInitialized` reliably mark when camera control
  returns to the player, so the handler force-clears the flag there regardless of prior value.

---

## InstabilityLayer (`src/InstabilityLayer.h`, `src/InstabilityLayer.cpp`)

A reactive three-oscillator wobble (faster than `FatigueOscillator`'s breathing sway — roll/
pitch/yaw default to 1.4/1.15/1.02 Hz vs. 0.50/0.35/0.35 Hz, no breathing-plateau warp, no
random drift) that only engages when the weapon is genuinely being moved around by other
systems. It never free-runs.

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
   `kWeightXxx` tunable before combining, since naturally large motions (CQB's
   fixed pose) otherwise dominate the shared amplitude threshold over naturally subtle ones
   (Flinch's near-miss impulse). Explosion is a separate spring channel from Flinch, sharing
   only the composited matrix, and reads via its own accessor with its own weight.

Permanently excluded from both sources: `AdrenalineJitter`, `FatigueOscillator`, `ProcRecoil`,
`WetShiver` — none read directly, and `ProcRecoil`'s animation-driven muzzle-climb only reaches
source 1 during a gated window (further suppressed by the fire gate). The ADS follower's
steady-state offset is also excluded from source 2 (only its transition gates source 1),
analogous to Sprint/`RelaxedLower`/`ReloadADSHold`'s own held offsets.

Both sources use matrix transpose-multiply for rotation deltas (see below), and their deltas sum
before computing external speed. Both seed on their first frame after `Install()`/`Reset()`
(source 2 via `s_directReadSeeded`); source 1 also re-seeds every frame its gate is closed.
Source 2 used to start from a zero/identity baseline instead, so the first `Tick()` after a reset
read any already-held direct-read pose (CQB, crouch, lean, …) as a one-frame external-speed spike.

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
real effect elsewhere is untouched either way. Player-state scaling (`ComputeMagnitudeMult`/
`ComputeTauMult`) mirrors `ClipSpeed::TuningParams`' contributor set as a sum of terms,
`1 + Σ penalty·x − Σ bonus·x` (not a per-term product), applied unclamped to both oscillator
magnitude and amp-smoothing tau — a bonus (STR/crouch/
power armor) can push felt magnitude/tau below base, a penalty (weight/speed/fatigue/limb
condition/combat pressure) above it, with no ceiling.

### Why kWeightCrouchLower needs a runtime-only compensation multiplier

`kMagCrouchBonus` (the Magnitude group's crouch term) scales the *whole* oscillator's magnitude, not
per-contributor, so it can't be structurally excluded from `CrouchLower`'s own held
crouched-state contribution — both are gated on the same crouching span. Without
compensation, `CrouchLower`'s contribution would be suppressed twice (once by its own weight,
once by the global crouch bonus). `Tick()` applies a runtime-only compensation multiplier
(`1 / max(1 - kMagCrouchBonus, 0.01)`) on top of the configured `kWeightCrouchLower`, derived live
so it tracks `kMagCrouchBonus` even if retuned — `kWeightCrouchLower` itself must stay at its plain
configured value and never have a compile-time bump baked in, or the compensation
double-counts.

### Third independent oscillator + removed self-derived pivot-compensation translate (2026-09-25)

Two bugs fixed in the same pass, both found by direct comparison against `FatigueOscillator`'s
own 2026-09-19 fix for the identical shapes:

1. **Roll and yaw shared one phase.** The original two-sine Lissajous advanced `s_phase1`/
   `s_phase2`, with roll = `sin(phase1)`, pitch = `sin(phase2)`, and yaw = `cos(phase1)` — yaw
   was locked into a fixed 90°-offset relationship with roll rather than moving independently,
   the same coupling `FatigueOscillator` had before its own "Third independent oscillator" fix.
   Replaced with three genuinely independent phases/frequencies (`s_phaseRoll`/`s_phasePitch`/
   `s_phaseYaw`, `kOscFreqRoll`/`kOscFreqPitch`/`kOscFreqYaw` — `kOscFreqYaw` is a new constant,
   1.02 Hz, since yaw never had its own frequency before), all driven by plain `sin` of their own
   phase. Deliberately did NOT port `FatigueOscillator`'s breathing-phase warp (inhale/exhale
   smoothstep plateaus) or its per-axis frequency drift-jitter — both are specific to that
   system's AP-driven "breathing" character, not this layer's externally-triggered instability
   shake; confirmed with the user this scope is intentional for this pass (drift-jitter can be
   reconsidered later if in-game testing shows the motion reading too metronomic).
2. **Redundant self-derived pivot-compensation translate removed.** `Tick()` used to compute
   `s_oscTrans` via the same hardcoded `pivot - R*pivot` local-linearization trick
   `FatigueOscillator::Tick()` had before its own 2026-09-19 fix (see that section's "Redundant
   self-derived pivot-compensation translate removed" entry) — but `s_oscRot` (this function's
   rotation output) already flows into `InertiaUpdate::ComputeOrbitedRotationNoJitter`, which
   orbits it around the SAME centralized weapon-node pivot every other orbited source (Crouch/
   Lean/PitchLeveling/FatigueOscillator) uses. The local translate was therefore redundant with,
   and axis-mismatched against, that centralized orbit — `s_oscTrans` is now pinned to `{0,0,0}`,
   matching `FatigueOscillator`'s pure-rotation convention. Not yet confirmed fixed in-game — the
   old translate's actual visible effect (if any) hasn't been isolated by testing; both builds
   clean is the only verification so far.

### TunableRegistry conversion (2026-09-25)

Every constant converted: `kEnabled` + a new `kSimMaxOscillation` in Core (forces the amplitude
smoothing target straight to 1.0 every frame, bypassing the external-motion speed signal
entirely — previews the oscillator's own shape/frequencies without needing to trigger any other
system's motion first), the 6 remaining Core sliders (ref speeds, amp tau, 3 osc frequencies, 3
max angles), all 20 Weighting sliders, and the 9+9 Scaling (Magnitude)/Scaling (Tau) bonus/penalty
fractions (each with its own ground-truth-isolation Simulate toggle, two fully independent
isolation pools — see below). `ScalingTuning`/`kMagnitudeTuning`/`kTauTuning`/`Params`/`kDefaults`/
`SetParams`/`GetParams` all retired outright: nothing outside `Tick()` needed the whole struct at
once, so every field is read directly off its own `GAHTunable` every frame (CQBAiming precedent).
`DebugOverlay.cpp`'s old "Tuning (live, no rebuild needed)" panel was removed entirely, matching
every other fully-converted feature.

**Weighting group has no simulate toggles — a deliberate scope decision, not an oversight.** The
initial template called for a per-entry "Simulate `<System>`" toggle on each of the 20 Weighting
sliders, intended to suppress every OTHER weighted system's contribution while that OTHER
system's own real/simulated motion is manually triggered elsewhere (e.g. enable "ADS Transitions"
here, then go toggle ADS Transitions' own Hold Aim to preview just that system's weighting in
isolation) — and further, to distinguish a system's REAL motion (which should always count) from
its SIMULATED motion via its own menu toggle (which should be suppressed here unless explicitly
opted into). Investigating what that actually requires found only 3 of the 20 weighted systems
(ADS Transitions' `kSimHoldAim`, CQB Aiming's `kSimTogglePose`, Crouch-based Lowering's
`kSimCrouchPoseNormal`/`kSimCrouchPoseFast`) expose a PERSISTENT "currently simulated" flag to
distinguish real from simulated in the first place — 6 more (Animation Modulation ×3, Combat
Flinch ×2, Jump Impulses) only have one-shot `GAHActionButton` triggers whose resulting motion is
physically real and indistinguishable from genuine gameplay once triggered, and the remaining 11
aren't converted at all yet. Given that fragmentary coverage, the user opted for simplicity:
InstabilityLayer reacts to every weighted system's motion the same way whether it's real or
triggered via that system's own menu — no suppression, no per-entry toggle. Weighting values
factor into normal gameplay motion exactly as before; testing one system's contribution just means
going to that system's own page and triggering its motion, same as before this conversion.

**Follow-up (2026-09-30): per-Weighting-entry "Simulate" toggles added after all — a different
mechanism from the one rejected above, not a reversal of it.** The rejected design (above) needed
each system's own real motion to actually be suppressed/isolated, which only 3/20 systems support.
This one sidesteps that entirely: each Weighting slider now has its own transient `kSimWeight<X>`
bool (`Kind::kBool`, own row via `.inlineWithPrevious` on the paired weight slider) that, while
`kSimMaxOscillation` (Core) is active, isolates that system's own configured weight value and
applies it directly as a multiplier onto the oscillator's persistent max-amplitude preview — no
need for the system to actually be moving at all, since it previews the *weight number itself*,
not that system's real contribution. Multiple active toggles combine via `(std::max)(...)`, the
same combination idiom `Tick()` already uses for `animWeight` a few lines above (`animWeight =
(std::max)(animWeight, kWeightXxx.value)` per active animation gate) — reused here rather than
inventing a new combination rule. Has zero effect unless `kSimMaxOscillation` is on: the whole
`weightingSimMult` computation is gated inside that toggle's own `if` block in `Tick()`, and
defaults to `1.0f` (no-op) whenever no `kSimWeight<X>` toggle is active, so ordinary gameplay is
unaffected either way. Lets the player answer "what's the biggest possible oscillation system X's
weight could ever produce" directly from the Weighting page, without leaving it to retune another
system's page.

---

## JumpImpulse (`src/JumpImpulse.h`, `src/JumpImpulse.cpp`)

A critically-damped spring kicked on the jump takeoff edge (barrel dips down/pitches on liftoff,
settles back to rest) — one impulse magnitude scaling group and one spring-stiffness scaling
group, fed by the same player-state contributors (weapon/arm-armor weight, Strength, AP,
movement speed, power armor, arm condition, Combat Pressure) as most other springs in this
codebase. Crouch deliberately excluded from both groups.

### TunableRegistry conversion (2026-09-25)

All tuning constants converted: `kEnabled`, a `Trigger Jump` action button (Core group, reuses
`FatigueSystem::TriggerSyntheticJump` directly rather than duplicating a wrapper around
`InputBlockHooks::RequestSyntheticJumpPress` — same underlying synthetic-jump mechanism as
`FatigueSystem`'s own "Trigger Jump" button on its own page, just a second button here), the 4
core spring constants, and 4 safety caps. Scaling (Magnitude) and Scaling (Stiffness) each got
their own fully independent 8-toggle ground-truth-isolation pool (`ComputeMagnitudeInputs()`/
`ComputeStiffnessInputs()`), matching `InstabilityLayer`'s just-established two-pool precedent.

**Preserved a pre-existing, easy-to-miss distinction between the two groups' own "Fatigue
Penalty" term**: `Tick()` already read two DIFFERENT fatigue accessors before this conversion —
Magnitude's `fatigueImpulseMult` uses `FatigueSystem::GetAPRatio()` (raw AP ratio), while
Stiffness's `fatigueKMult` uses `FatigueSystem::GetControlFactor()` (the shaped fatigue-penalty
curve every OTHER stiffness-type consumer in this codebase reads — see `ARCHITECTURE.md
#FatigueSystem`'s "GetSpringControlFactor() consolidated into GetControlFactor()" entry). Each
group's own `ComputeXInputs()` isolates its OWN simulate toggle against its OWN correct source
function — collapsing this into one shared source (as InstabilityLayer's structurally similar
`ComputeMagnitudeInputs()`/`ComputeTauInputs()` correctly do, since IT genuinely reads the same
`GetAPRatio()` for both groups) would have been a silent regression here specifically. Both builds
clean; not yet committed or in-game tested.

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
  Conventional rotation, PitchLeveling, WaterRaise, AdrenalineJitter, InstabilityLayer's
  oscillation.
  Translation for all of these still flows through `GetProceduralTransform` unaffected.
- **Legacy camera-local path** (composed directly in `GetProceduralTransform`'s `a_rotate`):
  rotates the camera around its own eye. Five systems stay here: **Sprint** (pre-conjugated
  into the camera world frame separately for heading-independence, unrelated to the orbit
  mechanism); **Stance** (drives the stance-proxy skeleton node, not the camera, so orbiting
  doesn't apply); **RelaxedLower** (its rotation+translation "hold, then release" illusion is
  tightly coupled as one unit — splitting rotation onto the orbit path broke that coupling,
  since translation smoothing stopped working); **the ADS rotation smoother** (used to live on
  the orbit path, where its correction applied with inverted handedness — imperceptible on a
  small ready→ADS sweep but visibly overshooting on the large GunDown→ADS sweep);
  **ReloadADSHold** (its hold rotation is composed camera-local onto `finalProc` in `CameraHooks`,
  plus its own camComp pivot-orbit for position). The ADS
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

### Orbit stack order: motion terms outside pose terms

Each orbited system computes its rotation against the unmodified camera reference — no system's
rotation feeds another's input (e.g. Look Inertia isn't affected by CrouchLower, nor vice versa).
In the matrix product, though, rotations don't commute: a factor to the *right* of another has its
axes re-rotated by it on screen. This was observed directly: with Look Inertia as the rightmost
factor and an extreme CrouchLower roll (near upside-down), the look-inertia lag went the wrong way
on screen, because the roll rotated its axes.

So `ComputeOrbitedRotationNoJitter` puts the motion terms (Look Inertia, flinch/explosion, recoil,
sway, instability, drift) to the *left* of `lowerRot`, which holds the pose offsets (speed, crouch,
strafe, proximity, jump, lean, water raise, pitch leveling). `GetOrbitedRotation` likewise
left-composes AdrenalineJitter. Under this order, a pose offset never re-rotates a motion term. A
motion term only tilts a pose offset by its own small angle, which reads on screen as that motion
applied on top. A product can't make two large rotations on different axes fully independent: two
large pose offsets (e.g. crouch roll + speed pitch) still interact by their order within `lowerRot`.

### Why GetTotalDeviationMatrix composes in this specific order

Composes `sprintHold × legacy × orbited × barrelPose`. The goal is for the bullet to aim where the
visually-composited barrel actually ends up pointing. The mod rotates the viewmodel *camera*, not the
weapon, so the on-screen barrel is the animation pose seen through the inverse of that camera
rotation. Inverting reverses the camera's `sprint × legacy × orbited` order. The bullet's column read
(`MatVecMul(D, forward)`) is a second transpose, which restores that order and puts the
(already-transposed) barrel pose on the right. The previous `barrelPose(incl. sprint) × orbited ×
legacy` order was confirmed wrong in-game with the overlay's comparison ring. The dots converged once
RelaxedLower's legacy transition settled, but the alternate `legacy × orbited` order tracked the
barrel better mid-transition. With RelaxedLower's settled pitch pose plus an extreme CrouchLower roll,
both dots missed the barrel, since the barrel pose was on the wrong side in both. The new order was
then confirmed in-game to track the barrel in both cases. ReloadADSHold's camera rotation is not included (firing mid-reload isn't a case).

Uses the jitter-*excluded* rotation directly rather than calling `GetOrbitedRotation` and
algebraically cancelling jitter back out.

The barrel-pose fold-in measures the live weapon-node orientation relative to a captured
neutral "ready" pose (`CameraHooks::GetBarrelPoseDeviation`) — a direct pose measurement that
captures animation-driven barrel pointing `GetProceduralTransform`'s rotate doesn't know about
(sprint pose, relaxed-lower pose, etc.), transposed because the measured delta is neutral→current
and the bullet deviation needs the opposite handedness. The smoothed sprint weapon hold
(`GetSprintRotation`) sits leftmost, matching where `CameraHooks` composes it onto the legacy
rotation; identity when not sprinting.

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

## ADSTransitions (`src/TransitionTuning.h`, `src/TransitionTuning.cpp`)

Second feature converted onto `TunableRegistry` (after `AdrenalineJitter` — see that section and
`#TunableRegistry`/`#MenuFrameworkIntegration` for the shared infrastructure this reuses
unchanged). Converts `TransitionTuning::ADS` from `inline constexpr` to `GAHTunable<T>`;
`TransitionTuning::Stance` was untouched at the time (since changed: converted too — see
`#StanceTransitions`).

### The weight-scaling "folding" question — checked, and a real related gap fixed

Before converting, checked whether `GetEffectiveKScale`'s `kADS`/`kADS_Rot` case folded weapon
weight and arm-armor weight into one combined lerp. It doesn't — `weaponLerp` and `armLerp` were
already two independent accessor calls, combined by multiplying two separately-derived multipliers.
There was a real, related gap though: the arm-armor side's penalty magnitude was a bare literal
`0.6f` inside `Lerp(1.0f, 0.6f, armLerp)` — no named constant, no curve exponent (unlike the weapon
side, which has both `kWeightPenaltyFrac` and `kWeaponWeightCurveExp`). Fixed by adding
`kArmWeightPenaltyFrac` (default `0.30`, i.e. a 30% reduction at max arm-armor weight; was `0.20`
when added) replacing that literal — `Lerp(1.0f, 1.0f - kArmWeightPenaltyFrac, armLerp)`. No curve
exponent was added for arm weight — not requested, and the weapon side's exponent exists
specifically because weapon weight varies far more widely than armor weight across the game's item
roster.

`kWeightPenaltyFrac`'s default was changed `0.70` → `0.60` during this conversion, since
returned to `0.70` (current default). Added alongside it: the four genuinely new Scaling
terms (`kMoveSpeedPenaltyFrac`, `kCrouchBonusFrac`, `kPowerArmorBonusFrac`,
`kCombatPressurePenaltyFrac`) added to `GetEffectiveKScale`'s ADS case and its debug-overlay
duplicate `GetADSScaleData()`, reusing the exact accessors/shape already established by the
`kRecoil_*` case (`MovementScaling::GetSpeedFactor()`/`GetCrouchBlend()`,
`SpecialScaling::IsInPowerArmor()`, `Flinch::GetCombatPressure()`) — Movement/Combat-Pressure are
penalties (`MathUtils::LinearPenaltyKMult`), Crouch/Power-Armor are bonuses (`1.0f + frac * ...`),
matching both the Recoil precedent's shape and the template's own bonus/penalty wording per term.

### Missing master `kEnabled` — fixed post-session

The initial conversion (above) omitted a master enable switch — every other feature converted
onto `TunableRegistry` has one (see `AdrenalineJitter::kEnabled`), but this tab shipped without
one. Fixed by adding `TransitionTuning::ADS::kEnabled` (Core group, defaults `true`).

What it gates: the two `TickSpring` calls in `InertiaUpdate::DoUpdate` for `SpringType::kADS`/
`kADS_Rot`. When off (and no simulate toggle bypassing it — see below), the springs don't tick and
`s_adsState`/`s_adsRotState` are explicitly `Reset()` every frame instead of just being skipped —
deliberate: skipping the tick alone would leave whatever offset/velocity the spring had at the
moment of disabling frozen in place (e.g. mid-recoil-settle), which would read as a stuck pose
rather than "no effect." Actual ADS aiming itself is untouched either way — this only gates the
spring-driven settle/follower motion layered on top of it, same scope as every other spring type's
K-scale in this file.

Bypass: `kEnabled.value || kSimHoldAim.value`, mirroring `AdrenalineJitter`'s
`kSimMaxJitter || kSimRank || kEnabled` bypass precedent exactly — every Scaling simulate toggle in
this tab already forces `kSimHoldAim.value = true` in its own `onChanged` (see the Scaling group
below), so checking `kSimHoldAim` alone covers all of them without each needing its own bypass
check, same reasoning `AdrenalineJitter` uses for routing every Scaling sim toggle through
`kSimMaxJitter`.

### Ground-truth isolation — same design as `AdrenalineJitter`'s

`GetEffectiveKScale`'s ADS case and its `GetADSScaleData()` duplicate both compute `anyScalingSim`
(an OR across all nine Scaling `kSimX` toggles) and force every non-simulated input to its neutral
value while it's true — see `ARCHITECTURE.md#AdrenalineJitter`'s "Ground-truth isolation" entry
for the full rationale, which applies here unchanged. Neutral values for this feature's specific
formulas: `weaponLerp`/`armLerp`/`strLerp`/`speedFactor`/`crouchBlend`/`combatPressure` are neutral
at `0.0`, `inPowerArmor` at `false`, but `fKSpring` and `armCond` are neutral at `1.0` (their
multipliers are `1 - frac * (1 - input)`, so `input = 1` is what zeroes the penalty term) — the
same "not uniformly 0" trap as `AdrenalineJitter`'s `armCond`/`stabilityFactor`, just with the
opposite sign convention on the formula (`-frac*(1-input)` here vs. `+frac*(1-input)` there) —
still neutral at `1.0` either way, but worth being deliberate about per-formula rather than
assuming a pattern from one feature carries over exactly to the next.

### Spring params are cached, not read fresh — the one structural difference from `AdrenalineJitter`

Every other tunable in this system so far is read fresh via `operator T()` inside the function
that uses it, every call, with no caching concern. `TransitionTuning::ADS`'s 8 spring-param
tunables (translation/rotation × stiffness/dampingMult/maxOffset/maxSpeed) are different:
`AnimEventHook::ConfigureSprings()` pushes them into `InertiaUpdate` **once**, at install, via
`SetSpringParams`, and `InertiaUpdate::DoUpdate()`'s per-frame `TickSpring` reads that cached
copy, never the source constants again. Making these live-editable means each one's `.onChanged`
must rebuild the whole `SpringParams` struct from all 4 of its sibling tunables
(`BuildSpringParams()`/`BuildSpringRotParams()` in `TransitionTuning.cpp`) and re-push it via
`SetSpringParams` — writing just the one changed scalar would silently do nothing, since nothing
reads it again until the next full-struct push.

`kSpringRotMaxOffsetDenom` (default `8.0f`) is the **denominator** the template asks for
("Rotation Spring Maximum Offset Denominator"), not the raw radians value the struct actually
wants — `BuildSpringRotParams()` computes `.maxOffset = MathUtils::PI / kSpringRotMaxOffsetDenom.value`
at push time, matching how the original code derived `PI / 8.f` as a compile-time constant.

### "Hold Aim (Test Motion)" — why it's not a copy of MagnaScopes' own mechanism

MagnaScopes' "Hold Aim" (real source, confirmed by reading it directly) does
`player->SetInIronSightsImpl(true/false)` plus plays a vanilla sighted-enter/exit idle from a
game-thread update hook. GunsAreHeavy doesn't need that: it already has a better-integrated
mechanism — `InputBlockHooks`' synthetic-input-queue splice (see
`ARCHITECTURE.md#InputBlockHooks`'s `RequestSyntheticADSHoldPress`/`Release` entry) — which drives
the *real* engine input pipeline, so every one of this codebase's several existing ADS-state
consumers (`RaiseSuppression`, `FatigueSystem`, `ProximityBrace`, `CQBAiming`,
`CameraHooks::IsADSTracking()`, and the `TransitionTuning::ADS` springs themselves via
`AnimEventHook`'s real `sightedStateEnter`/`sightedStateExit` handlers) reacts exactly as it would
to genuine player aiming, with no new parallel "fake ADS" flag needed anywhere.

Each Scaling simulate toggle's `.onChanged` both forces its own input to maximum effect *and*
engages Hold Aim (`kSimHoldAim.value = true; EngageHoldAim(true);`) — one step more explicit than
`AdrenalineJitter`'s equivalent (which only auto-enables its own max-jitter toggle), per the
template's own "demoed via the Core toggle" framing for this feature specifically.

### Historical note: DearModdingUI divergence (now moot)

An earlier revision of this mod also supported DearModdingUI. Toggling Hold Aim via F4SE Menu
Framework's checkbox correctly engaged ADS; the identical toggle via DearModdingUI's checkbox
silently did not, even with diagnostic logging confirming this codebase's own code (the value
change, `onChanged`, `EngageHoldAim`, the atomic flag, and the actual per-frame synthetic-input
injection into `PerformInputProcessing`) ran correctly and identically regardless of which adapter
triggered it — the divergence was inside DearModdingUI's own closed-source host DLL, not fixable
from this repo. This was the deciding case behind dropping DearModdingUI support entirely (see
`#MenuFrameworkIntegration`) rather than continuing to chase it. The `InputBlockHooks`
synthetic-input-queue mechanism itself remains exactly as designed — it drives the *real* engine
input pipeline, so every existing ADS-state consumer (`RaiseSuppression`, `FatigueSystem`,
`ProximityBrace`, `CQBAiming`, `CameraHooks::IsADSTracking()`, and the `TransitionTuning::ADS`
springs themselves via `AnimEventHook`) reacts exactly as it would to genuine player aiming, with
no parallel "fake ADS" flag needed anywhere.

### Hold Aim safety net

Confirmed decision (asked explicitly, since it adds real complexity): forced aim auto-releases
whenever the ADS Transitions UI disappears from view while `kSimHoldAim` is still on, covering
three paths — the popout's own Close button, unchecking "Open in popout window," and the whole
F4SE panel closing (`kCloseMenu`, covering Hold Aim toggled directly in the main in-menu page with
the popout never opened). Implemented via a small `ReleaseHoldAimIfActive()` helper in
`F4SEMenuFrameworkIntegration.cpp`, and a new optional trailing `std::function<void()> a_onClose`
parameter on `RenderOpenPopoutToggle` (defaults to `nullptr` for every other page, so every other
page is unaffected); the shared popout (`RenderSharedPopout`) fires it on close.

`kCloseMenu` skips a page's release while the open popout is showing that page. Opening the popout
closes the main panel (`RequestCloseMainPanel()` → `kCloseMenu`), so without that check Hold Aim
turned on in-panel was released just by moving the page to the popout. Another page taking the
shared popout still releases it (a fourth path), since its controls are no longer visible.
`ReleaseHoldAimIfActive()` leaves the synthetic ADS input engaged while FOV Smoothing's own Hold
Aim is on, mirroring `ReleaseFovSmoothingHoldAimIfActive()`.

---

## StanceTransitions (`src/TransitionTuning.h`, `src/TransitionTuning.cpp`)

Third feature converted onto `TunableRegistry` (after `AdrenalineJitter` and `ADSTransitions` —
see those sections for the shared infrastructure reused unchanged here). Converts
`TransitionTuning::Stance` from `inline constexpr` to `GAHTunable<T>`. Unlike ADS's spring, the
Stance spring (`InertiaUpdate::SpringType::kStance`/`kStance_Rot`) is not a spike-and-settle seed
model — it's driven continuously every frame by `CameraHooks.cpp:816`'s
`InertiaUpdate::UpdateStanceFollower()` call, fed live crouch/lean deltas computed from the
crouch-window state machine and body-lean offset in the same block.

### Genuinely smaller parameter set than ADS's — confirmed by direct reading, not assumed

Stance never had an arm-condition term (stance is leg-driven, not arm-driven) and, before this
conversion, had no crouch/power-armor/combat-pressure bonus/penalty terms at all. It also already
used `WeightScaling::GetTotalArmorWeightLerp()` (full-body armor, not arm-only) blended via a bare
`0.6f` literal — the same unnamed-literal gap ADS's arm-weight term had — now replaced with
`kFullArmorWeightPenaltyFrac` (default `0.60`, matching the literal it replaces).

### `kWeaponWeightCurveExp` removed, not exposed — confirmed erroneous carry-over

Before conversion this actively fed both the live K-scale case and the debug-overlay duplicate
(`std::pow(weaponLerp, kWeaponWeightCurveExp)`), applying an ADS/Recoil-style exponent shape to
Stance's weapon-weight penalty. Per explicit user instruction, this was an erroneous carry-over
from the ADS/Recoil pattern and has been removed entirely (not just left un-exposed in the menu) —
`weaponLerpEff` is now used directly/linearly in both places, with no `pow()` call anywhere in the
Stance K-scale path.

### "Hold Crouch (Test Motion)" — three wrong approaches before the Ghidra-confirmed real one

ADS in Fallout 4 is a **held** input — releasing the button exits ADS immediately — which is
exactly why `InputBlockHooks` has to keep re-injecting a synthetic "still pressed" event into the
real input queue every frame to sustain Hold Aim. **Crouch in Fallout 4 is a toggle input, not a
held one** — pressing the crouch key once flips the player's sneak state and it stays flipped with
no key needing to stay held. Getting *that* distinction right didn't turn out to be the hard part —
finding the actual mechanism the real toggle uses did.

**Three approaches were tried and confirmed wrong in-game before the real one was found:**

1. Writing `player->stance = 1u`/`0u` directly. Reasoning: every read-side consumer in this
   codebase (`CameraHooks.cpp:758/780/786`, `Flinch.cpp:195/224/523`, `MovementScaling.cpp:43`)
   reads that same raw field, so writing it seemed sufficient. **Wrong** — confirmed by reading the
   vendored CommonLibF4 header (`Actor.h:565`): `stance` is a plain packed bitfield on `ActorState`
   with no setter semantics of its own — a value the engine's own sneak logic *writes*, not one
   anything downstream *reads as a command*. User confirmed in-game: no animation, no camera height
   change at all — "a flag that flips when the player *does* crouch, but not the actual lever."
2. `Actor::SetSneaking(bool)` (`Actor.h:716`) — a real non-stub virtual, seemingly the sanctioned
   engine setter. **Also confirmed wrong in-game** — the user re-tested, still no real crouch.
3. `Actor::forceSneak` (`Actor.h:554-555`, a bitfield sitting next to the well-known `forceRun`
   override lever), found via extracting `Fallout4 - Interface.ba2`'s strings looking for a loose
   `ControlMap.txt`. **Also confirmed wrong in-game** — same result as the first two.

**The real mechanism, found via Ghidra decompilation of the actual vanilla input handler** (see
top-level `CLAUDE.md`'s Ghidra section for the headless workflow used):
`SearchFunctionNames.java` against `Real_Fallout4` located `SneakHandler::ShouldHandleEvent` and
`SneakHandler::OnButtonEvent`; decompiling both with `DumpAddressInfo.java` gave the ground truth
directly from the game's own code, not inference from naming:

```cpp
// SneakHandler::ShouldHandleEvent — matches strUserEvent == "Sneak" (confirmed literal, same
// naming convention as ADS's "SecondaryAttack"), plus a camera-state guard (not VATS).
bool SneakHandler::ShouldHandleEvent(InputEvent* p0) {
    if (p0->QUserEvent()->data == "Sneak" && !PlayerCamera::QCameraEquals(0xc)) return true;
    return false;
}

// SneakHandler::OnButtonEvent — triggers ONLY on the RELEASE edge (value == 0.0), with NO
// held/press state tracked anywhere in the function. Calls PlayerControls::DoAction(...)
// directly — not stance, not SetSneaking, not forceSneak.
void SneakHandler::OnButtonEvent(ButtonEvent* p0) {
    if (p0->value == 0.0 && (p0->heldDownSecs > 0.0 || p0->heldDownSecs == 0.0)) {
        if (PlayerControls::DoAction(..., 0x30, 2)) { /* SneakModeEntered/Exited tutorial event */ }
    }
}
```

This explains why all three prior attempts failed identically: the real toggle path goes through
`PlayerControls::DoAction`, driven by the vanilla input pipeline — none of `stance`, `SetSneaking`,
or `forceSneak` sit anywhere on that path. It also confirms two things the fix depends on: (1) the
UserEvent string is exactly `"Sneak"`, and (2) the handler is **stateless** — it reacts to any
single button event with `value == 0.0`, with no paired "press" event required first. So unlike
ADS's Hold Aim (a *held* input needing continuous per-frame re-injection), Hold Crouch needs
exactly **one** synthetic release-shaped event per toggle.

**Implementation**: `InputBlockHooks::RequestSyntheticSneakToggle()` (new, alongside the existing
Hold Aim machinery) queues a single-shot `std::atomic<bool> s_pendingSneakToggle`, consumed via
`.exchange(false)` in `HookedPerformInputProcessing` and spliced in via
`FillSyntheticSneakReleaseEvent()` (mirrors `FillSyntheticSecondaryAttackEvent`'s in-place-fill
convention, always `value=0.0f`/`strUserEvent="Sneak"` — there's no synthetic "press" variant for
Sneak, since the handler doesn't need one). `TransitionTuning::Stance::EngageHoldCrouch(bool)`
(new, in `TransitionTuning.cpp`, mirroring `ADS::EngageHoldAim`'s shape) only actually requests the
toggle when the player's real current `stance` differs from what's requested — `stance` is still
confirmed *accurate as a read* of real crouch state (every other consumer in this codebase already
relies on it that way), just useless as a *write* target; this guards against injecting a redundant
toggle that would flip the player the wrong way. `kSimHoldCrouch`'s `.onChanged` and
`F4SEMenuFrameworkIntegration.cpp`'s `ReleaseHoldCrouchIfActive()` both just call
`EngageHoldCrouch(self.value)`/`EngageHoldCrouch(false)` — no per-frame reassertion anywhere
(removed from `InertiaUpdate::DoUpdate()` entirely), since a real toggle, once flipped, stays
flipped in persistent engine state on its own; continuously re-injecting it would instead spam the
toggle in and out every frame. Does not preview Uneducated Shooter's lean — out of scope for this
toggle by explicit design (lean still contributes to the live spring normally when a lean mod is
actually active; only the *preview* toggle is crouch-only).

### `kSpringMaxOffset`'s range widened past the usual 1-100, to fit an already-shipped default

Every other Core spring tunable in this tab has its default comfortably inside a `1-100` range
(including two sitting exactly at the upper bound, Translation/Rotation Max Speed at `100`/`100` —
matching the pre-existing constants exactly, left as-is). Translation Spring Maximum Offset is the
one exception: its pre-existing default is `150.0f` (a runaway guard for combined crouch+lean
travel, per the file's own long-standing comment — crouch ~40 + 60° lean ~52 ≈ 66, with headroom).
Rather than silently clamp that default down to fit a uniform `1-100` range (a live behavior change
nobody asked for), the range was widened to `1-200` specifically for this one tunable.

### `kEnabled` and Hold Crouch safety net — same shape as ADS's

`kEnabled` added proactively (not in the original request) for the same reason it was just added to
`ADSTransitions` this session — every converted feature should have one, and its absence in ADS was
an explicitly-confirmed oversight. Gated inside `InertiaUpdate::UpdateStanceFollower()` itself
(not via a `TickSpring` call, since Stance doesn't go through that path) — when off and Hold Crouch
isn't bypassing it, both spring states are `Reset()` and the function returns zeroed output instead
of skipping the tick and leaving a mid-motion offset frozen. Unlike ADS's Scaling simulate toggles,
Stance's only set `kSimHoldCrouch.value = true` (bypassing `kEnabled`) without calling
`EngageHoldCrouch(true)`. `ReleaseHoldCrouchIfActive()` in
`F4SEMenuFrameworkIntegration.cpp` mirrors `ReleaseHoldAimIfActive()` exactly — same three release
paths (popout Close button, unchecking "Open in popout window," whole-panel `kCloseMenu`) — even
though Hold Crouch's mechanism differs from Hold Aim's, the "left engaged when the UI disappears"
risk is identical, so the same safety net applies, including the skip while the popout shows
this page (see `#ADSTransitions`' "Hold Aim safety net"). Water Raise's simulate toggle and FOV
Smoothing's Hold Aim get the same skip for their own pages.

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
"overlay", "vignette" or "HandRefraction" (plus "Blood"/"Dirt"/"Dust"/"Snow" only when under
"Camera"); the zoom term below applies only to the mod's own vignette.

The distance-compensated zoom term (`scaleZoom = activeZoom * localOffset.x/s_lockBaseForwardDist`)
keeps screen-space coverage identical as the node moves forward/back during ADS (the scope
pushes it forward) — required even under CQB, which forces the FOV back to hipfire but doesn't
undo the ADS weapon-raise pose. Gated to ADS/CQB only, since applying it to unrelated motion (a
flinch, a hit reaction) would drag the term toward zero and collapse the vignette.

### Natural-FOV base tracking

FO4's first-person `PlayerCamera` state stays `kFirstPerson` for the entire ADS hold (no distinct
iron-sights mode), so camera state alone can't distinguish "resting" from "steady, fully zoomed."
An earlier ratio heuristic against the current base was a one-way ratchet — raising viewmodel FOV
via the console ratchets the base up, but it can never come back down.

The fix keys off `RaiseSuppression::IsADSActive()` instead — true only for an actual ADS hold, so
any stable, non-ADS reading resyncs the base unconditionally in either direction. CQB forces the
live FOV to hipfire without exiting ADS state, so a settled CQB-forced-hipfire read is trusted the
same way, gated on `FovSmoothing::IsHipfireFovValid()` so an early CQB toggle can't resync against
an unset value. The sustained-stability requirement is gated on `notAiming` for the accumulation
itself (not just the final check), and the resync is a one-shot capture (latched until the next
active-aiming period re-arms it) rather than a continuous re-lock, so `zoomFactor` doesn't
trivially collapse to 1.0 mid-settle while the FOV spring's tail is still converging.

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

**Rest-pose capture** is the basis of the whole negation, guarded two ways: (1) transition-complete
— `player->stance` flips to standing on the frame the crouch key is *released*, while the bone is
still mid-rise, so `s_crouchWindowOpen` (the authoritative "still transitioning" signal) gates
re-capture instead of the raw stance flag. (2) neutral-stance — an upward self-heal replaces the
stored rest pose with any settled, standing, un-leaned reading that's higher than it, covering a
save loaded mid-crouch (one-directional, since standing is always higher than crouching).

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

Rotation sources split into two families: **legacy, camera-pivot** (Sprint, ReloadADSHold, ADS,
RelaxedLower, and StrafeRoll's ADS share — composed camera-local, applied last on top of the orbit
result, preserving their correct in-place handedness) and **orbited** (everything else — recoil,
Flinch, Explosion, sway, instability oscillator, WeaponDrift, SpeedLower, CrouchLower, StrafeRoll's
hip share, ProximityLower, JumpImpulse, LeanPositioning, WaterRaise, PitchLeveling, LookInertia,
AdrenalineJitter — composed via `OrbitAroundPivot` around the real Weapon node, so the weapon spins
about itself instead of arcing; degenerates to plain in-place rotation only if the "Weapon" bone
isn't found). Stance isn't part of this composition — it lives on `stanceProxy`.

The orbit is computed against `origRot`, the untouched pre-legacy rotation, not a camera with
legacy rotation already baked in — baking in ADS's fast-changing legacy rotation first
distorted every orbited system's pivot-relative geometry and desynced their blending, causing
a visible snap at ADS transitions.

**CQB's rotation** is folded into the reference frame fed to `OrbitAroundPivot`
(`origRotWithCqb = MatMul(cqbRot, origRot)`), not conjugated around the orbit result — an earlier
conjugation attempt applied `cqbRot` roughly twice. CQB's rotation is spring-driven and changes
smoothly rather than snapping at an animation event, so touching `origRot` here is lower-risk than
the ADS case above, but not fully proven — watch for snap/distortion at ADS transitions. Do not
move it to be conjugated around `newCamRot` alongside ADS/Sprint/RelaxedLower without new
information — tried once to fix a LookInertia-lag/CQB-tilt mismatch, broke ordinary look-tracking
generally, and that mismatch remains unresolved.

**The translate fix** (`camRotForTrans = MatMul(cqbRot, s_origCamR)`) follows the same principle:
CQB's rotation is folded into the projection matrix, not the local vector — three earlier attempts
at pre-rotating the local vector all produced a visible orbit as roll changed, since the camera
renders rolled by `cqbRot` but the translate was projected via the un-rolled `s_origCamR` alone.
`s_origCamR` itself must stay un-rolled, since it's read again for the legacy/orbit composition.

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
translation smoothing, rotated by the orbited rotation (pivot-corrected, below) then
`sprint hold × s_procRotate` in the node frame, then converted back to world. Unlike the viewmodel
camera's `finalProc`, this omits the ReloadADSHold rotation (and its camComp pivot correction) and
`cqbRot`, and applies the sprint rotation unconditionally. Measured relative to `cameraNode`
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

`IsADSTracking()` requires: Pipboy not active, `RelaxedLower::IsGatingADS()` false, weapon drawn,
not melee, and within `TransitionTuning::ADS::kEnterTrackWindowSec` of starting aim (while still
aiming) or `kExitTrackWindowSec` of stopping it (0.25s each) — not the whole ADS hold, otherwise
firing/chambering motion mid-aim gets measured as ADS delta and accumulates indefinitely. Both
timers are edge-triggered (armed once, on the frame ADS actually starts/stops), not re-primed every
active frame — re-priming the exit timer every active frame silently defeated the enter-window gate
once added.

At the call site, Sprint owns the frame when actively tracking; `ReloadADSHold` excludes the
follower for `IsActive()`, `IsLingering()` and `IsBypassingADSFollower()` (the simulated reload's
ADS entry) but not the rest of `IsExiting()` (at most one frame, since the exit now ends at the
linger boundary) — excluding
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

### Neutral reference re-captured on every draw (2026-11-15)

Previously `s_neutralWeaponRelRotValid` was cleared only when `firstPerson3D` changed (e.g. save
load), so a reference captured for one weapon/pose persisted across holster, redraw and weapon
swaps. Suspected (unconfirmed) cause of fire-deviation angles staying distorted until a save
reload. Now the reference is invalidated whenever `!weaponReady || ClipSpeed::IsDrawActive()`, so
it re-captures on the first frame after each draw completes. Sprint, ADS and relaxed lowering
can't occur mid-draw, so the capture pose is clean. Treat as a hypothesis until retested in-game.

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
subtracts `s_camStanceDispWorld` — the stance proxy's own displacement of the Camera bone (the
stance follower's smoothing applied over vanilla crouch/lean, not the raw crouch/lean itself) —
before handing it here, so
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
render-camera rotation when the hold engages/exits (the live rotation on the `Begin()`/`End()`
frame; the position references come from the previous frame's captured pose). Projecting the anchor
displacement through the live view rotation instead of the engage-time rotation made a large
scope offset sweep across the screen as the player looked around during the hold
("pivoting"). The anchor offset is fixed relative to the rig (it rotates with the view), so
projecting through the engage-time rotation reproduces the constant screen offset and holds it
steady, while pure translation (crouch, walk) still updates it normally.

### camComp freeze (pitched-crouch jitter fix)

The anchor swap is a discrete, one-time event that fully ramps in during the ADS→hip blend
(~0.26s); once settled, every other camera-bone motion during the hold (crouch, walk, look) is
shared by the weapon and already cancels in the smooth raw `relPosScreen`. So after the blend
(implemented as `s_easeTimer >= kReloadHold_BeginTransitionSec`, not detected settling), camComp
freezes to its settled screen-space value instead of recomputing — recomputing let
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
snapshot is ~0 and the clamp is skipped entirely; (2) third-party movement-speed mods applying a
temporary `speedMult` get frozen out, since a hard ceiling doesn't track a live change mid-reload.

**Fix:** capture a RATIO (aimed-speed / live-speedMult-derived base speed) that persists across
ADS sessions; the ceiling is recomputed every frame as `(live speedMult now) * (last known
ratio)`. Sampled via an unconditional one-frame-back cache, captured synchronously by
`CaptureExitPose()` at the true `sightedStateExit` instant — not gated on `IsADSActive()`, which
is this mod's own flag and re-arms one deferred task-frame *after* the engine has already
reverted to hip-fire speed, so a live sample gated on it would grab the already-reverted value.

**Stability-gated capture:** releasing the forward-move key right at `sightedStateExit` can bake
in a transient low reading. `s_lastFrameStableNaturalMovementSpeed` only updates while the
frame-to-frame rate of change stays below `kAimSpeedStableRateThreshold = 40.0f`, freezing through
any transient rather than blending toward it. `s_lastKnownAimSpeedRatio` starts at a reasonable
default (160) rather than 0 and is never reset — a general "how much does aiming reduce this
player's speed" fact that persists across weapon swaps.

**Floor safeguard:** precise timing can still slip a near-zero ceiling past the stability gate, so
`kMinValidAimSpeedCeiling = 28.0f` rejects any ceiling below this floor, falling back to the last
ceiling that did clear it rather than skipping the clamp entirely.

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
`kReloadHold_BeginTransitionSec` plateau, distinguishing it from the rest of the active hold where
genuine reload motion is let through — `InstabilityLayer` gates on `IsActive() &&
!IsInBeginTransition()`, so the plateau and the whole exit stay out of its oscillation gate.
`IsLingering()` is true while `IsExiting()` and still within the exit's full-negation linger; since
the exit hands off to the ADS follower as soon as the linger elapses (no decay phase), it differs
from `IsExiting()` by at most one frame — `CameraHooks` uses this (not the broader `IsExiting()`) to
gate the ADS follower, since excluding the whole exit let the follower back in mid-linger where its
own corrective motion undermined the linger's intent.

### Suppression-flag lifecycle bug fix

`ClearSuppressionForNewReload()` clears `IsSuppressedThisReload()` on every
`ReloadEnd`/`reloadStateExit` (in the handler deferred one task-frame, skipped if a new reload has
already started), regardless of whether the hold was active, so a mid-reload
player release only suppresses re-engagement for the rest of *that* reload cycle. Previously
the flag was only cleared by `Reset()`, so it stuck permanently once set until the next
weapon-sheathe/pipboy/camera-override reset.

### TunableRegistry conversion (menu page "ADS Reloading")

One Core group: Enabled, a "Simulate Reload While Aiming" button, and four sliders (the hold
timings; translation is always negated in full, so it isn't tunable). No Scaling group — the hold has
no weight/fatigue/SPECIAL scaling. The teleport threshold is hardcoded in `MotionLimits.h` (see the
MotionRejectionLimits section); an exposed slider was added here and later reverted.

**Simulate Reload While Aiming** is a game-thread state machine (`TickSimulation`, called every frame
from `InertiaUpdate`); the button only raises an atomic request flag because it runs on the menu thread.
- **No new input.** Ghidra (2026-11-08): `ReadyWeaponHandler::OnButtonEvent` (0x140f49d80) treats a
  short press+release as a RELOAD (`DoAction(0x6c)`) when the weapon is drawn and has an ammo form, a
  draw when sheathed, and a long hold as sheathe; there is no separate Reload handler. So the existing
  `RequestSyntheticReadyWeaponPress()` is the reload press.
- **Stages:** validate (weapon drawn, not melee, has an ammo type) → adjust ammo → sustained synthetic
  ADS hold (`RequestSyntheticADSHoldPress`) → once the ADS transition has fully settled, send the ReadyWeapon
  press → wait for the reload and the hold's own `End()` to finish → release the hold and restore ammo.
  Every stage has a timeout and `Reset()` aborts it, so the synthetic aim and any ammo change can never be
  left behind. The hold release is skipped while ADS Transitions' or FOV Smoothing's own Hold Aim toggle
  still wants the shared flag.
- **Wait for the ADS transition, not just `gunState`.** `gunState` reads "aiming" as the transition
  starts, so reloading on that cut the ~quarter-second transition short. The reload press now waits
  until `gunState` reads aiming, `RaiseSuppression::IsADSActive()` (sightedStateEnter fired) and
  `!CameraHooks::IsADSTracking()` (the ADS follower's enter window elapsed) have held together for
  0.1 s.
- **The ADS follower spring is bypassed for the simulated ADS entry.** The entry tracking window feeds the
  vanilla transition's pose motion into the kADS follower spring; waiting out the vanilla transition isn't
  enough, because the follower's offset is still settling when the reload hold takes over and its handoff
  (the follower is gated off while the hold is active) snapped the viewmodel. While the simulation is in its
  entering-ADS stage `ReloadADSHold::IsBypassingADSFollower()` closes the same gate in `CameraHooks` that
  the hold itself uses, so no follower offset ever accumulates for that entry (the vanilla transition plays
  raw) and nothing is left to snap. Only that initial entry is bypassed: the re-entry after the reload still
  goes through the follower via the hold's normal `SeedADSFollower` handoff.
- **A synthetic hold counts as a held ADS button.** `InputBlockHooks` previously derived
  `IsADSButtonHeld()` from the real input queue only, so the reload code saw no hold and would have
  injected a spurious resume press at reload end. A sustained synthetic hold now sets the raw held flag,
  matching a real hold.
- **Ammo.** A reload can't start on a full magazine or with an empty reserve, so before the press: if
  the magazine is full one round is dropped from it, and if the reserve is then empty one round is given
  to the player. Confirmation is the magazine count rising, never assuming the press landed. Afterwards
  `RestoreSimulatedAmmo` makes total ammo (magazine + reserve) equal what it was, apart from what a real
  reload moved from reserve to magazine: a deficit is given to the reserve (`AddObjectToContainer`, since
  `SetCurrentAmmoCount` going up pulls from the inventory), a surplus is dropped from the magazine (or,
  if it still sits in reserve, pulled into the magazine and dropped). With no completed reload the
  magazine is also topped back to its original count. Totals come from live counts read at restore time
  (the magazine is re-read before the top-back), so the
  full-magazine/empty-reserve case needs no special handling whichever way lowering the count behaves.
- **`AmmoUtils.h`** (new, header-only) holds `GetCurrentAmmoCount`/`SetCurrentAmmoCount`/
  `FindEquippedWeapon` (moved out of ClipSpeed.cpp, which now uses them) plus `GetMagazineCapacity`,
  `GetReserveCount` (sums matching `inventoryList->data` stacks) and `GiveAmmo`.
- While the simulation runs the button is grayed out with an "already in progress" tooltip.
- No safety clamps: the durations only seed timers and the fraction only blends, so there is no
  `sqrt`/`pow`/division site to guard.

Built clean (`release` then `debug`); not yet tested in-game. In particular unconfirmed: whether the
game resumes ADS by itself at reload end under a synthetic hold (the code assumes it behaves like a real
hold), and the exact behavior of lowering the magazine count (handled by the restore logic either way).

---

## RelaxedLower (`src/RelaxedLower.h`, `src/RelaxedLower.cpp`)

Matches the spring+steady-state-tracking+teleport-rejection pattern already documented in
sibling files like `SprintTransition`/`ReloadADSHold`.

### `GetStiffnessAndDamping`/`SpringKBreakdown`

Mirrors `SpeedLower`/`CrouchLower`'s own convention — one implementation, called with
whichever spring (Lower/Raise) is active, shared by `Tick()` and `GetDebugData()` so
the two can't drift apart.

### Hotkey VK-code convention

`kHotkeyCode` is matched via `HotkeyBinding::MatchesEvent`: for `RE::INPUT_DEVICE::kKeyboard` it is
compared directly against `ButtonEvent::idCode` (mouse buttons use `kMouseButtonCodeBase + n`).
FO4's keyboard `idCode` matches the Win32 virtual-key table: letters/digits are plain char literals,
everything else uses the named `VK_*` constants from `<Windows.h>`.

### Per-stack tuning rationale

Two independent spring stacks — Lower (GunDown) and Raise (GunUp) (Fast Raise was removed; see below):

- **Lower** is stiffer at baseline (`kLower_BaseK = 90` vs Raise's `kRaise_BaseK = 60`) with a combat-pressure
  PENALTY (reluctant to relax the weapon down under fire).
- **Raise** has a combat-pressure BONUS instead (a reflexive snap-up when danger is near — the
  opposite framing from Lower).
- Fidget/sound-settle thresholds are independent per-feature knobs — `CrouchLower`/`SpeedLower`
  have their own equivalents that happen to share default values but must stay separately
  tunable.
- `MotionLimits::kTeleportDistSq` rejects teleport/anim-swap position spikes per-tracker (hardcoded; see the
  MotionRejectionLimits section).
- The pose-spring clamps (`kPoseSpring_MaxTransLen`/`MaxRotLen`) exist to prevent the
  lowered/raised pose from clipping through the camera.

### TunableRegistry conversion (menu page "Button-Toggled Lowering")

Groups: Core, Lowering Spring, Lowering Scaling, Raising Spring, Raising Scaling, Pose Tracking.
Notable decisions:

- **Fast Raise removed outright (dead code).** `s_fastRaiseActive` was only ever reset, never set, and
  `kFastRaise_*`/`IsFastRaise()` had no consumer: firing from the GunDown pose isn't something the game
  allows, so fire suppression (and sprint) simply `Reset()`s the pose instead. Deleted the constants,
  state, `IsFastRaise()` and the overlay's "Fast Raise State" row rather than exposing inert sliders.
- **Hotkey = same robustness as CQB Aiming.** `kHotkeyCode` (default unbound, -1) is a `Kind::kKey`
  with a paired `kHotkeyModifierCode`, accepting keyboard or mouse buttons plus a Shift/Ctrl/Alt
  chord. The matching logic that used to live as three CQBAiming-only helpers is now the shared
  `HotkeyBinding.h` (`MatchesEvent`/`IsModifierHeld`/`IsMouse`/`MouseIndex`); CQBAiming's own helpers
  delegate to it and `InertiaUpdate`'s input handler uses it for both hotkeys. `-1` never matches
  (several synthetic events use `idCode = -1`). The handler re-checks the modifier for RelaxedLower's
  hotkey at dispatch time, as CQB's does. The header sets `NOMINMAX` before `<Windows.h>` — without it
  the min/max macros broke `std::min` in `InertiaUpdate.cpp`.
- **`kWeaponWeightCurveExp`** (was hardcoded 1.5 in `GetStiffnessAndDamping`) is a Core tunable shared
  by both springs; `hardMin = 0` (`pow(0, negative)`).
- **Two isolation pools** (Lowering Scaling, Raising Scaling), one per spring stack. `GetStiffnessAndDamping`
  picks the pool for the stack in use, so a Raise toggle isolates only the raise that follows turning the
  lowering simulation off. Lowering toggles start a simulated lowering if idle
  (`EngageSimLoweringIfIdle`); Raising toggles deliberately don't.
- **Pose Tracking:** `kPoseSpring_MaxRotLenDeg` is authored in degrees and converted with `DegToRad`
  at each `ClampLen` use (same as `JumpImpulse::kMaxRotDeg`); the overlay's `maxRotLen` stays in
  radians. Defaults for the translation/rotation clamps follow the user's template (20 units, 180°),
  which differ from the old constants (8 units, 90°). `SnapToStep` never snaps an in-range value below
  the slider minimum (found via a since-reverted teleport-threshold slider: min 1, step 100 snapped to
  0, which rejected every pose delta).
- **Safety clamps by consumer trace:** spring K/damping `hardMin = 0` (`effectiveC` takes `sqrt(K)`);
  `PenaltyMult`/`BonusMult`-shaped fracs get the one-sided `hardMax = 1`/`hardMin = -1`, while the two
  `LinearPenaltyKMult`-guarded ones (movement, lowering combat pressure) stay open; both clamp
  lengths `hardMin = 0` (`ClampLen`); `kTransitionDuration` `hardMax = 10` — `IsGatingADS()` closes
  the ADS follower's tracking gate for that long after every toggle (it doesn't block aiming itself), so
  a huge typed value would leave ADS transitions untracked.
- **`kSimToggleLowering`** (formerly provisional) is now the real Core simulate toggle; Raise
  Suppression's buttons still key off it.

Built clean (`release` then `debug`); not yet tested in-game.

---

## SpeedLower (`src/SpeedLower.h`, `src/SpeedLower.cpp`)

Speed-driven weapon lowering plus a sideways strafe shift: a spring-smoothed `lowerFactor` follows a
curve of the player's smoothed movement speed, blends toward a lowered pose, and is raised again by
`RaiseSuppression`'s fire / reversal / crouch timers (via the fast spring).

### TunableRegistry conversion (menu page "Speed-based Lowering")

Groups: Core, Rifle Pose, Pistol Pose, Spring, Scaling (declaration order is display order). Notable
decisions:

- **`kSimSpeedLowering`** (the toggle first added for Raise Suppression) is the real Core simulate toggle:
  it forces the speed factor to 1.0 in `Tick()` but is still subject to suppression, so fire, movement
  reversal and crouch raising all show. Raise Suppression's buttons still key off it.
- **Strafe simulation:** `kSimStrafeLeft`/`kSimStrafeRight` are mutually exclusive (`SelectSimulatedStrafe`,
  direct `.value` write) and force the strafe target to `+/-kMaxStrafeLateral` (right = +, matching
  `MovementScaling::GetStrafeFactor()`'s sign), still gated by suppression.
- **Pistol pose simulation** forces `isPistol` even with Use Pistol Pose off; like every Scaling toggle it
  also switches `kSimSpeedLowering` on, since a pose or stiffness change is only visible while lowered.
- **One isolation pool** (Scaling): while any of its 8 toggles is on, every other term in
  `ComputeEffectiveSpringK` reads neutral (lerps 0, fatigue/arm-condition factors 1, power armor off). No
  movement penalty exists in this group by design (the lowering is already speed-driven), the weapon
  weight penalty is linear with no curve exponent, and combat pressure is a BONUS.
- **`kSpeedSmoothingRate`** is new: it was a hardcoded `8.0` in `Tick()`'s speed smoothing.
- **Radians derived at use:** the file-scope degree->radian `constexpr`s are gone; `GetNodeContribution`
  and `GetDebugData()` convert with `DegToRad` (debug fields stay in radians).
- **Safety clamps by consumer trace:** spring K/damping `hardMin = 0` (`CriticalDamping` takes `sqrt(K)`);
  `kLoweringCurveExp` `hardMin = 0` (`pow(t, negative)` blows up as t -> 0 near the moving threshold);
  `kSpeedSmoothingRate` `hardMin = 0` (negative diverges); `kMaxStrafeLateral` `hardMin = 0`
  (`std::clamp(v, -1.5k, 1.5k)` has `lo > hi` for negative k); the `PenaltyMult`/`BonusMult` fracs get the
  one-sided `hardMax = 1`/`hardMin = -1`. Pose angles/translations feed rotation/translation only.

Built clean (`release` then `debug`); not yet tested in-game.

---

## SprintSpeedModulation (`src/SprintSpeedModulation.h`, `src/SprintSpeedModulation.cpp`)

Speed-modulated sprint onset: a ramp from the player's running speed up to the vanilla sprint speed, with a
scaling-driven ramp time (weight, armor, fatigue, agility, crouch, power armor, leg condition, combat
pressure). When the sprint ends the modifier is removed at once and only the ramp progress decays
(so a quick re-sprint starts partway up the ramp). It works by adding/removing a `kTemporary` modifier on the
`speedMult` actor value.

### TunableRegistry conversion (menu page "Sprint Speed Modulation")

Groups: Core (Enabled, ramp curve exponent, base/minimum ramp time, decay window) and Scaling (eight
seconds-added/removed terms, each with a simulate toggle). Notable decisions:

- **`kSprintSpeedMult` (1.8) stays a plain `constexpr`** — the observed vanilla sprint multiplier the
  whole ramp is built around, deliberately not exposed.
- **Nothing to see in the menu.** The feature changes the player's real movement speed, so there is no
  visual preview while standing still. Instead `Update()` refreshes an info Notice on Base Ramp Time every
  0.25 s with the ramp time the current stats/settings produce ("Current ramp time: 1.35 s").
- **One isolation pool** (Scaling): while any of the 8 simulate toggles is on, every other term in
  `GetRampTime()` reads neutral (lerps 0, AP/leg-condition factors 1, power armor off), and the toggled
  term is forced to its maximum. The isolation lives in `GetRampTime()` itself, so it applies to real
  sprints too — sprinting with the menu closed feels the isolated term, and the info message reads the
  same value. No term is a movement term, by design: the pre-sprint speed already seeds the ramp via the
  pre-warm.
- **Safety clamps by consumer trace:** `kRampCurveExp` `hardMin = 0.01` (the pre-warm takes
  `pow(x, 1/exp)`); `kMinRampTime` `hardMin = 0.01` (it floors the ramp time that `dt / rampTime`
  divides by, so a fully-bonused ramp can't reach zero). `kDecayWindow` needs none — the code already
  floors it at 0.05 s. The seconds terms need none: a negative one just flips a penalty into a bonus and
  the ramp time is floored by `kMinRampTime` anyway.
- `std::max`/`std::min` calls that took a tunable directly (`kMinRampTime`, `kDecayWindow`) now read
  `.value` — template deduction can't see through `GAHTunable<T>`'s conversion.

Built clean (`release` then `debug`); not yet tested in-game.

---

## SprintTransition (`src/SprintTransition.h`, `src/SprintTransition.cpp`)

Entry/exit transition for the sprint pose: on sprint start the animation's weapon deviation is cancelled
by a Hill curve that fades out over a scaled window; on sprint end (or a jump while sprinting) the captured
entry offset settles back the same way.

### TunableRegistry conversion (menu page "Sprint Transitions")

Groups: Entry, Entry Scaling, Exit, Exit Scaling (Enabled sits in Entry). Notable decisions:

- **Curve exponent exposed.** The old fixed exponent 5 is now `kSprintEntry_Steepness` /
  `kSprintExit_Steepness` (defaults 4.25 entry / 2.0 exit, `hardMin` 0.01; both were 5.0 when
  exposed). `HillBlend` uses the ratio form `1 / (1 + (K/t)^n)`, identical to `t^n / (K^n + t^n)`
  but overflow-safe at high exponents.
- **Window floor exposed.** The old `max(0.1, K)` is `kSprintEntry_MinWindow` / `kSprintExit_MinWindow`
  (default 0.10, `hardMin` 0.01) — it keeps `K` positive so `pow(K/t, n)` can't go NaN.
- **Two isolation pools** (Entry Scaling, Exit Scaling): while any simulate toggle in a pool is on, every
  other term in that window's `K` reads neutral and the toggled term is forced to its maximum. The
  isolation lives in `ReadEntryInputs()` / `ReadExitInputs()`, so it applies to real sprints and exits
  (test by sprinting with the menu closed); the overlay reads the same values. There is deliberately no
  sprint simulation that moves the character.
- **Safety clamps by consumer trace:** `kSprint_MinBlend` hard 0..1 (`clamp(x, MinBlend, 1)` inverts its
  bounds above 1); `kSprintExit_FastSettleRate` `hardMin` 0 (`exitDt = dt * rate`, negative runs the timer
  backwards). Window bases need none — `MinWindow` floors the total.
- Spike/teleport rejection limits stay hardcoded (see MotionRejectionLimits below), corrected for the
  mod's own stance displacement.

Built clean (`release` then `debug`); not yet tested in-game.

---

## StrafeRoll (`src/StrafeRoll.h`, `src/StrafeRoll.cpp`)

Roll tilt of the weapon while strafing: a smoothed strafe factor scaled by the Agility lowering bonus drives
a roll that is split between an orbit-pivot path (hip) and a camera-local path (ADS) by an ADS blend spring.

### TunableRegistry conversion (menu page "Strafe Roll")

One Core group: Enabled, Simulate Strafing Left/Right, Maximum Roll Angle, Spring Stiffness, Damping Ratio,
ADS Blend Spring Stiffness. Notable decisions:

- **No Scaling group.** The only scaling is the shared Agility lowering magnitude (`SharedTuning`), which
  Crouch/Speed-based Lowering also read, so it is not owned here.
- **Simulate pair** is mutually exclusive (`SyncSimStrafe`, direct `.value` writes) and forces the roll
  target to +/-1, bypassing the Agility mult like `SpeedLower`'s sim, so the full configured roll shows.
  Right = +, matching `MovementScaling::GetStrafeFactor()`.
- **ADS blend spring exposed** (`kAdsBlendSpringK`, damping stays critical at 1.0). `LookInertia`'s two
  same-valued hardcoded springs (`kAdsFadeSpringK`, `kBodycamBlendSpringK`) were exposed in the same pass;
  the latter is grayed unless Conventional mode with Bodycam-in-ADS is on.
- **Safety clamps by consumer trace:** both Strafe Roll spring stiffnesses (and LookInertia's two new ones) `hardMin = 0` (`sqrt(K)` in the damping
  formula, and K = 0 freezes the spring); `kDampingRatio` `hardMin = 0` (negative zeta diverges) — the same bounds every other spring in the project uses.

Built clean (`release` then `debug`); not yet tested in-game.

---

## MotionRejectionLimits (cross-cutting policy)

Every pose tracker that follows the weapon through an animation (`SprintTransition`, `ReloadADSHold`,
`RelaxedLower`, and the ADS follower in `CameraHooks`) rejects a frame whose measured pose jumps too far
at once, treating it as a teleport / anchor swap / animation swap: **10 units** (`LenSq < 100`) of
translation and **0.5 rad** per axis of rotation (**1.2 rad** base for the ADS follower). **Policy
(2026-11-09): these are hardcoded for every system and never exposed in a menu** (the exposed
"Teleport Rejection Threshold" sliders on ADS Reloading and Button-Toggled Lowering were reverted). They live
in `MotionLimits.h`.

**Hard constraint:** a hardcoded limit must never truncate motion the configurable options can produce.
The measured pose is weapon-vs-camera: vanilla animation plus the mod's own stance-proxy motion on the
camera node. Static audit result and how each part is satisfied:
- **Translation (option C, "keep config out of the check").** The stance follower only smooths vanilla
  stance motion, so it can't normally create more per-frame motion than vanilla — but its output speed is
  bounded only by the spring's maximum-speed tunable times the 0.1 s frame clamp (10 units at the slider's
  100 units/s, more if a larger value is typed), which sits exactly at the limit. So `CameraHooks` computes
  this frame's change in the camera's stance displacement (`s_camStanceDispWorld`) in `relPosScreen`'s frame
  (`stanceDeltaScreen`) and each tracker's jump check adds it back (the measured pose contains `-S`), so
  stance motion can never trip the check. Only the *check* is corrected: the negation math is untouched, so
  tuned behavior is unchanged.
- **Rotation (option B, "derive from the configured maxima").** The only configurable source that CREATES
  camera rotation is Bodycam lag on the stance proxy, bounded by `kBodycamMaxAngleDeg`/
  `kBodycamMaxRollAngleDeg` (sliders up to 45 degrees). `MotionLimits::RotSpikeRad()` raises each base limit
  by `2 x` that maximum (a full extreme-to-extreme swing in one frame) while Bodycam lag is in use
  (`kUseBodycamMode` or `kBodycamInADS`), and by nothing otherwise. The stance follower's rotation output
  can't exceed its vanilla input, so it needs no term.
Re-check this whenever a new tunable can move the measured pose. Not yet play-tested.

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

### TunableRegistry conversion (menu page "Viewmodel Depth of Field")

Groups: Blur, Pulses, Combat Pressure, Reticle. Notable decisions:

- **`kDepthThresholdUnits` (1.02) stays a hardcoded `constexpr`** (empirical); **`kDebugVisualizeMode` stays a
  plain `int` on the debug overlay only** (diagnostic, not a menu setting).
- **Simulation:** `kSimADSBlur` holds the persistent blur at full ramp (`rampFactor = 1`, no focus pulse);
  `kSimShot` calls `OnFire()`; `kSimADSEntry` runs a one-shot ramp/focus pulse on its own timer
  (`s_simEntryElapsed`, ends after `kImpulseDecayDuration`) without needing real ADS; `kSimCombatPressure`
  substitutes 100% for `Flinch::GetCombatPressure()`. The two toggles are grayed while Persistent DoF is off,
  since they only act on the persistent path. All still gated on first person.
- **Greying:** Persistent DoF off grays Global Blur Strength and the Combat Pressure group; ADS Focus Impulse is
  grayed unless Focus Pulse On ADS Entry is on.
- **Safety clamps by consumer trace:** `kImpulseDecayDuration` `hardMin = 0.01` (`elapsed / duration`);
  `kFadeWindowWidthFraction` `hardMin = 0.01` (the shader divides by the window); `kFadeWindowCenterFraction`
  0..1 (`c + (1 - c) * pull` overshoots otherwise); strengths/radius/growth/padding `hardMin = 0`.
- `kReticleMaskPaddingPx` snaps in whole pixels (`step = 1`).

Built clean (`release` then `debug`); not yet tested in-game.

### D3D11 pipeline-state save/restore around the passes

Every render pass (min/max reduction, hex-bokeh Prep/DilateH/DilateV/Vertical+Diagonal, composite)
unconditionally sets device-context state, and `HookedPresent` hands control on to `s_origPresent`
(and any other Present hook chained after us, e.g. F4SE Menu Framework) right afterward. A
`PipelineStateGuard` (RAII, declared just above `RenderFrame()`) is constructed after the early
resource checks and before the first state change, so it captures and then restores on every exit
path: input layout, topology, VS/PS, blend state + factor + sample mask, rasterizer state,
viewports, render targets + DSV, PS SRV slots 0–8, PS samplers 0–1, and PS constant buffer b0.
Vertex/index buffers, the depth-stencil state, and non-PS stages are never touched by DoF, so they
aren't saved. Class instances on the VS/PS are not preserved (FO4 doesn't use them).

This was added as a hardening measure, not as the fix for any specific reported symptom: every
pass fully re-specifies its own state each frame, which cuts against the old gap explaining the
*sticky, restart-only* artifact. Built clean (`release` then `debug`); confirmed in-game as
a no-regression change (DoF, HUD/menus, overlay all behave normally). `DebugOverlay.cpp` gets the same protection from Dear ImGui's
own backend backup/restore. One piece of inherited state is also explicitly neutralized: every pass
binds its own rasterizer state with `ScissorEnable = FALSE`, so a scissor rect left by upstream
D3D11 hooking can't clip its draws.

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

A genuine hexagonal bokeh filter (John White / Colin Barre-Brisebois, SIGGRAPH 2011, as shipped in
Battlefield 3), the series' improved 2-pass version. Two other approaches were rejected first: a
single-pass Poisson disc kernel (reads grainy at a large radius), and a downsampled level chain —
a GPU mip chain (blocky, box filters don't converge to round), then Dual Kawase (fixes the
boxiness but converges toward a Gaussian smear and reads pixelated). The hex filter runs at full
resolution with a continuous per-pixel radius; its three 120°-spaced directional averages form an
actual hexagonal aperture rather than a Gaussian falloff.

`VerticalDiagonalPS` computes the vertical/diagonal directional averages off the dilated source
(reference Pass 1); `ViewmodelDoF.hlsl`'s `PSMain` re-blurs those into two rhombi and averages
them into the final hexagon (reference Pass 2), including the reference's half-sample-offset fix
for the double-bright seam where rhombi overlap. Each tap is weighted by its own CoC (the "scatter
as gather" trick that stops a sharp texel bleeding into a blurred neighbor — an earlier floor-clamp
on this weight was removed to match the reference exactly). Sampling is deliberately not filtered
by gun-vs-world classification or reweighted by brightness (both tried and rejected — they read as
content-aware inpainting and oversaturated bokeh respectively).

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
user-tunable blur radius exceeded it. It is still hard-capped at 48 steps (`MAX_DILATE_STEPS`);
blur sliders pushed far past default can exceed the cap and bring back a fainter, farther-out edge.

### Composite timing: Present-time writes only

Composites at Present time — the only mechanism that has reliably shown up on screen. A plain
Present hook composited after UI was already baked in, blurring UI too. A pre-UI snapshot via
`IMenu::PreDisplay` captured too early (before tonemap/color-grade/bloom), so the diff was
dominated by post-processing instead of UI. Seven separate attempts to write the composite into
the game's own mid-pipeline render targets all produced zero visible result, even for a trivial
solid-color clear — the failure was in the write mechanism itself, never isolated further. The
current version keeps Present-time writing: the blur's color source is a copy of the Present-time
backbuffer, and only the UI/reticle masks come from captures taken earlier in the frame — see "UI
mask" below for how that capture evolved. Both mask captures run (in first person) whenever a
composite can land on screen (`MasksWantedThisFrame()`): during ADS, the ADS ramp/focus pulse, the
ADS simulate toggle, or a fire pulse still decaying. They used to run only during ADS, so a
hip-fire pulse composited with no UI mask and blurred UI over viewmodel pixels.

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
`ID3D11DeviceContext::DrawIndexed` (a MinHook body patch; see RESOLVED below) and identifies the
reticle by matching bound vertex/index-buffer GPU identity against the reticle node's own
mesh — the same technique DCCStudios/MagnaScopes uses for its own reticle vertex-rescaling
feature. The GPU buffer-identity field offsets are cross-confirmed against MagnaScopes' own
vendored CommonLibF4 fork. The reticle node itself is resolved once per frame at
`DrawWorld::Render_PreUI` entry by plain name search under `firstPerson3D` (`ReticleNode`, then
`Reticle:0`) — identity only, no structural validation — and every TriShape under it contributes
one buffer identity.

Once identified, the draw is replayed TWICE more — into a pair of isolated off-screen render
targets, `s_reticleIsolatedBlackTex` (cleared to solid black) and `s_reticleIsolatedWhiteTex`
(cleared to solid white) — ported from DCCStudios/MagnaScopes' own
`BeginAutomaticSTSReticleLayerCapture`/`ApplyAutomaticSTSReticleColorSuppression`, replacing an
earlier "diff the live scene buffer before/after this draw" approach (see the RESOLVED entries
below). A single black-background capture alone can't distinguish "nothing drawn" from "dark
content alpha-blended" (see the crosshair/red-dot RESOLVED entry below), so both HLSL files' OR
two signals: non-zero in the black capture (catches additive content like a red-dot sight), and
reconstructed alpha `1 - (white_result - black_result)` from the black/white pair (catches
ordinary alpha-blended content of any color). The real, authored draw is then performed
unmodified so the reticle still renders normally. Multiple reticle sub-meshes in one frame union
for free: only the first matching draw each frame clears the isolated buffers.

### RESOLVED: reticle mask broke under a DLAA-style temporal upscaler; before/after diffing replaced entirely

The original mechanism diffed the *live scene color render target* before and after the reticle's
draw call (the same technique `HookedImageSpaceRenderMenus` uses for UI). That broke specifically
under jarari/fo4test's "Native AA": the mask inverted (touched vs. untouched) with only the
reticle's own geometry reading as untouched. Extensive D3D11-hook-based investigation found no
D3D11-visible cause, and RenderDoc couldn't be used to dig further — loading it in-process makes
NVIDIA's NGX runtime silently disable DLSS/DLAA. A screenshot of the broken mask showed thin black
curves tracing object silhouettes against an otherwise white field — the signature of an
edge-aware temporal reconstruction diff. Root cause: DLSS's neural evaluation runs as compute work
on a separate, independently-scheduled D3D12 queue inside Streamline's D3D11-D3D12 bridge,
invisible to any D3D11 hook and racing with our diff.

**Fix**: stop diffing the live scene buffer at all. Replaced with the isolated-redirect-capture
mechanism described above (ported from DCCStudios/MagnaScopes). Since the isolated capture
textures are never touched by Streamline, there's nothing for its temporal pass to race against.

This does NOT retire the DRS sub-rect UV remap in `ReticleTouched`/`RawReticleTouchedAny` (`uv *
g_viewParams.zw`, the same `RenderTargetManagerShim`-sourced ratio used for `SceneDepth`): the
isolated textures are still sized to the reticle draw's bound target at capture time (its full
allocation, with DRS content only in the top-left sub-rect, same as `SceneDepth`), while the
composite shader samples them at full output resolution. The capture *mechanism* changed; the
sub-rect risk on its *size* did not.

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
render resolution, not the true output resolution. "Depth resolution" and "Backbuffer resolution"
both read correctly in the overlay, ruling out a resolution-tracking bug at the C++ level. The UI
diff mask and reticle diff mask debug-visualize modes — which never touch `SceneDepth` — rendered
correctly full-screen throughout, isolating the cause to `SceneDepth`'s content specifically.

CONFIRMED root cause: a DRS-style upscaler allocates its depth buffer at max (output) resolution
but the 3D pass only ever WRITES a top-left sub-rectangle matching the CURRENT internal render
resolution — color gets a dedicated late-stage upscale pass, but nothing upscales depth the same
way (it's an internal TAA/reconstruction aid, discarded after use). So `s_lastMainDSVTex`'s
`GetDesc()` dimensions describe the *allocation*, not the *valid content region* — full-screen UV
sampling against it reads stale/cleared depth outside the small corner where the 3D pass actually
wrote, so viewmodel/world classification only ever finds "viewmodel" pixels within that corner.

Two D3D11-hook-based fix attempts were tried and abandoned: (1) `CopySubresourceRegion`-ing just
the sub-rectangle out of the oversized DSV — this silently wrote nothing (the destination stayed
zero-initialized), making every pixel read as near-zero depth; (2) tracking the actual internal
viewport via a new `RSSetViewports` hook and remapping sampling UV by it — form-correct, but the
depth resource is bound with more than one viewport per frame (the low-res geometry pass, plus at
least one later full-resolution pass), and "last/smallest viewport wins" heuristics kept latching
onto the wrong one.

**Actual fix**: stop reverse-engineering the ratio from D3D11 state and read it from the engine
directly. FO4 has its own native Dynamic Resolution Scaling mechanism, exposed via
`RE::BSGraphics::RenderTargetManager::GetDynamicWidthRatio()`/`GetDynamicHeightRatio()` — not
covered by this project's vendored CommonLibF4, so shimmed as a raw offset per the "Unwrapped-type
shims" convention (top-level CLAUDE.md). Singleton and offsets (`RenderTargetManagerShim` in
`ViewmodelDoFShader.cpp`: `REL::ID{1508457}`, `widthRatio` at `+0xF88`, `heightRatio` at `+0xF8C`)
were cross-confirmed against `fallout4-community-shaders`' vendored (Dear-Modding-FO4) CommonLibF4
fork and independently verified against this project's own Address Library database. jarari/fo4test's
upscaler evidently rides this same vanilla engine mechanism — reading it directly replaces the
entire viewport-tracking heuristic with two authoritative float reads per frame. `SceneDepth` is
still copied/reduced at its full (oversized) allocation size; only the UV remap's scale source
changed. No offset is needed (DRS is always top-left-anchored), so the remap reuses
`ConstantBufferData::viewParams.zw` rather than a dedicated cbuffer field.

### RESOLVED: `RenderTargetManagerShim` wild-pointer crash (one indirection level too many)

The shim crashed reproducibly on the first frame the DoF pipeline fully engaged. Root cause:
`GetDynamicResolutionRatios()` used `REL::Relocation<void**> s_ptr{...}; auto* manager = *s_ptr;`
— the shape this codebase normally uses for "a global variable that holds a pointer"
(`s_ptr_1stPersonCamera`'s pattern). But `RenderTargetManager` is a static object embedded
directly AT the resolved address (confirmed against `fallout4-community-shaders`' matching
single-pointer usage) — one level of indirection, not two. The extra dereference read the
object's own first 8 bytes as a bogus pointer and then read `+0xF88`/`+0xF8C` off that wild
address, an access violation almost every time.

Fixed by matching Community Shaders' exact shape: `REL::Relocation<void*> s_ptr{...}; auto*
manager = s_ptr.get();` (single pointer, no dereference) — the resolved address directly IS the
manager's location. General lesson: when porting a `REL::Relocation`-based accessor from another
project, match its template's pointer arity exactly rather than pattern-matching against a
different existing convention in this file that happens to look similar.

### KNOWN LIMITATION: black rectangle with jarari/fo4test's upscaler + ENB together

With both jarari/fo4test's upscaling/frame-gen and ENB active at once, the composite draws a solid
black rectangle sized to the upscaler's internal render resolution in the screen's upper-left
corner — for the blur AND every debug-visualize mode, including the UI/reticle diff modes that
don't touch depth (a different, unrelated failure mode from the depth-buffer sections above). Each
tool alone works correctly; only the three-way combination with GunsAreHeavy breaks.

Root cause (confirmed by reading fo4test's source, `jarari/fo4test` on GitHub): fo4test renders
the real 3D scene in DX11, then pushes it through its own D3D12 proxy swapchain for
upscale/frame-generation. Its `D3D12UIComposite.cpp` composites DX11-rendered content (game UI,
third-party overlays) onto that DX12 output via a before/after diff of the DX11 buffer taken
around the game's UI-drawing window. `SceneColor` reads back black at our composite time under
this exact combination, meaning our capture runs before fo4test has populated that DX11-side
buffer for the cycle — our subsequent opaque-black write then gets picked up by fo4test's
diff-compositor as "new content" and blended onto the upscaled 3D scene at internal resolution,
producing the observed rectangle. ENB's own `d3d11.dll` proxying most likely shifts *when*
fo4test's hooks install relative to GunsAreHeavy's, which is why adding ENB is what breaks an
otherwise-working fo4test-alone setup.

**Not fixed, and not expected to be fixable from this side** — it depends on hook-installation
ordering across three independent D3D11/DXGI-hooking codebases, not anything this file's own
compositing logic controls. A "skip compositing if `SceneColor` reads blank" guard was considered
and deliberately not added: the visible black rectangle is a more useful failure signal than a
silent no-op. Mitigation: don't combine ENB with this class of upscaler while the shader is
enabled, or disable it (`ViewmodelDoFShader::kEnabled`) for that combination.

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
a private capture texture before this mod's hook ever saw the call, so the diff compared buffers
that never matched. Several `PSSetShaderResources`-watcher variants were tried to catch the
redirected resource and rejected, each breaking a different way.

When before/after diffing was replaced by the single-black-background isolated-redirect-capture
mechanism (see "GPU draw-call identification" above), a *different* bug surfaced: on a hunting
rifle whose scope reticle is a crosshair plus a separately-drawn red-dot sub-mesh, only the red
dot got masked. This was initially misdiagnosed as a MagnaScopes-interception problem and a
`PSSetShaderResources`-watcher hybrid was built to compensate — it regressed the DLAA case and
still didn't fix the crosshair, disproving the interception theory: the bug reproduced identically
with MagnaScopes completely inactive. Removed entirely.

**Actual root cause**: a single black-background capture can't distinguish "nothing was drawn
here" from "something dark/black was alpha-blended here" — a property of the capture background
color, unrelated to MagnaScopes. The crosshair's own color (black, a common scope-crosshair
contrast color) made it invisible against a black background.

**Fix**: capture against BOTH a black and a white background, reconstructing true alpha coverage
independent of the reticle's own drawn color — the black/white pair and OR-of-two-signals
mechanism described under "Reticle exclusion" above. No MagnaScopes-specific mechanism is needed
at all: the black/white pair is captured for every reticle sub-mesh identically regardless of
whether MagnaScopes intercepts it, and correctly reconstructs coverage either way.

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

Each system also exposes a `kUsePistolPose` menu tunable (mirrored as a debug-overlay checkbox) so
the end user can disable the pistol-specific posing and fall back to the single rifle-shaped pose
everywhere, without disabling the whole lowering mechanic. The transient `kSimPistolPose` overrides
both: it forces the pistol pose regardless of the equipped weapon or this toggle.

---

## Known gaps (owner-confirmed, not derivable from code)

- **`LoweringBlock.cpp`** — an earlier reactive correction via `GetGraphVariable` was disabled
  due to unspecified stability issues and isn't expected to return; there's no recoverable
  detail behind it.
- **`RaiseSuppression.cpp`** — the movement-reversal detector's thresholds (0.5 "pure axis"
  magnitude, 0.2 cross-axis tolerance, -0.1 sign-flip product) are arbitrary values arrived at
  through playtesting, not derived from a formula. Treat as empirically-tuned magic constants
  with no deeper rationale to recover.
