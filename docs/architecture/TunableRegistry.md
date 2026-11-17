# TunableRegistry (`src/TunableRegistry.h`, `src/TunableRegistry.cpp`)

## Design

- **Self-registering objects.** `GAHTunable<T>` registers into `Registry` from its constructor, so
  a declaration is one line with no matching call site. Each is an `inline` namespace-scope
  singleton (same lifetime as `SharedTuning::kX`), so the registry never supports removal;
  `Registry::Add` only grows the vector during static init, so `All()` is final and stable by the
  time anything reads it.
- **Closures, not `void*` + type tag.** Modeled on Addictol's `SettingEntry`, but `Entry` stores
  `std::function<float()>`/`<void(float)>` capturing `this`: simpler, and the indirection only runs
  while a menu is open.
- **`TunableSpec<T>` designated-initializer aggregate** instead of ~10 positional parameters
  (silent wrong-bool bugs). MSVC enforces declaration order for designated initializers, so
  `transient` is declared *before* `onChanged`/`isEnabled`.
- **`operator T()` is load-bearing.** Converting `inline constexpr float kFoo` to a `GAHTunable<float>`
  requires no change at any read site. Do not remove it.
- **Other kinds.** `Kind::kAction` + `GAHActionButton`/`ActionSpec` is the same pattern for a
  button (always `transient`; interleaved by declaration order via `Entry::invoke`/`isEnabled`).
  `Kind::kKey` is a `GAHTunable<int>` selected by `TunableSpec<int>::isKey` (a runtime bool passed
  to `KindOf`, checked before `isModifier`); stored value is a raw VK code, -1 = unbound. See
  `CQBAiming.md` for the capture mechanism.
- **Group note.** `GAHGroupNote` registers text on `Registry` keyed by (section, group), drawn once
  under the group header.
- **Known race assumption.** If both menu frameworks were open, editing one `GAHTunable::value`
  from each is a same-thread ordering race (both render on the render thread). Left unguarded;
  revisit with a per-entry mutex only if it becomes real.

## Page status — `Registry::SetPageStatus`/`GetPageStatus`

A `Notice` keyed by `section` shown once at the top of a page (e.g. "AdrenalineRedone.esp not
found, this feature cannot be active"). `m_pageStatus` is a flat vector (linear scan, a handful of
pages); `SetPageStatus` overwrites in place. Call once from a feature's `Install()` covering every
exit path, not per frame; the adapter reads it at the top of each page render.

## Persistence

- SimpleIni (`simpleini` in `vcpkg.json`, header-only, no CMake target: wired via explicit
  `find_path`/`target_include_directories`). One `GunsAreHeavy.ini` beside the DLL (same
  convention as MagnaScopes). INI section = `Entry::section`, key = `Entry::key`: a stable id kept
  separate from the display `label` so relabeling can't orphan a saved value. `kSwitch` persists as
  `"1"`/`"0"` like `kBool` (it was once skipped and reset every session).
- `IniPath()` resolves the module from the address of a local static in this TU
  (`GetModuleHandleExA`), so it always yields GunsAreHeavy's own image regardless of load order or
  CWD (MO2 launches with a non-game-root CWD).
- `Registry::Load()` runs once at the end of `F4SEPlugin_Load` (static init has finished, so every
  tunable is registered). It goes through `setNumeric`, so every `onChanged` fires here, before
  any feature's `Install()`.
- `Registry::Save()` is **not** per-frame or per-edit; it's wired to F4SE Menu Framework's
  menu-close event (fo4test's convention).
- `Entry::transient` skips both `Load()` and `Save()`: for simulate/debug toggles, which must
  always start at default so one left on can't carry into a later session.

## Simulate toggles — ground-truth isolation (`SimIsolation.h`)

Each Scaling group's simulate toggles form a pool. While any toggle in the pool is on, the input it
simulates reads its full-effect value and every other input in the pool reads neutral, so the preview
shows exactly one term's effect with no live game state mixed in. Every input is sampled through one
of three helpers, named for which end is "full effect":

- `SimIsolation::Lerp` (simulated 1, neutral 0): weight lerps, SPECIAL lerps, speed, crouch blend,
  combat pressure.
- `SimIsolation::Factor` (simulated 0, neutral 1): fatigue control factor, AP ratio, limb condition.
- `SimIsolation::Flag` (simulated true, neutral false): power armor, crouching.

Each feature still builds its own `anySim` (an OR of that pool's toggles), since pools differ per
group. The helpers take the live value eagerly: every live input is a side-effect-free getter (cached
values or actor-value reads), so evaluating it while a toggle is on is harmless.

## Mirror rows — `GAHTunableMirror`

A tunable has one `section` and pages render by section, so a setting shared by two features
(Adrenaline Jitter's waveform, also driving Wet Shiver) can't be declared twice. A mirror copies
the source's `Entry` (same closures over the source's storage, same label/range/default/`onChanged`)
under a different section/group/key. Both rows read/write one value: no sync code, no feedback
loop. The mirror is `transient` so only the source persists. Constraints: the source must be
registered first (include its header before declaring the mirror: inline variables initialize in
order within a TU); the mirror needs its own unique `key` (seeds the ImGui id); it copies the
source's `isEnabled`, so a source gate applies too. If the source isn't found the mirror silently
doesn't register, so a missing row means a missing include. Use a group note, not a per-row notice,
for "shared with ..." messages.

## Pair rendering

- **`pairedModifierKey`** (kKey ↔ kModifier): `RenderPage` hides the named sibling; the kKey case
  reads/writes both. See `CQBAiming.md`.
- **`pairedFloatKey`** (Left/Right float pair, for `LeanPositioning`'s six lean maxima): set on
  the "Left" `GAHTunable<float>`, naming the "Right" sibling's `.key`; `RenderFloatPairEntry`. A
  separate field from `pairedModifierKey` because it pairs kFloat↔kFloat. **Shape:** one shared
  label/description line, then ONE row split into two columns (`ImGui::Columns(2, nullptr, false)`),
  an ordinary horizontal `SliderFloat` in each, each with its **own** Reset button. Rejected: two
  stacked full-width sliders (just two independent entries); vertical `VSliderFloat` bars (user
  explicitly didn't want them).

## Slider range vs. hard clamp

`min`/`max` is only the slider's displayed drag range. `hardMin`/`hardMax` (default: `T`'s full
finite range) is the **real clamp** `GAHTunable::setNumeric` applies however the value arrives
(drag, Ctrl+Click typed entry, INI load). `RenderEntry` does not set `ImGuiSliderFlags_AlwaysClamp`,
so a typed value may exceed `min`/`max` up to `hardMin`/`hardMax`. A tight slider range must not be
a wall, but a value that breaks math downstream must still be refused.

**Why a central clamp at all (real incident).** ImGui's Ctrl+Click entry accepts out-of-range values
by default. A user got an out-of-range ADS Transitions Scaling fraction this way; its simulate
toggle fed it into a live spring K-scale and produced persistent, restart-only rendering
corruption. The clamp belongs in `setNumeric` (not the widget) so it covers the adapter, a
hand-edited INI, and any future adapter.

**NaN.** `std::clamp` returns NaN unchanged (every comparison is false), and ImGui parses via
`strtof`, which accepts `"nan"`. `setNumeric` checks `std::isnan(v)` first and falls back to
`hardMin`. `"inf"` was never a problem: default bounds are finite and clamp compares Inf correctly.

### Choosing a bound: trace the consumer, not the shape

**Add `hardMin`/`hardMax` only where the value reaches a `sqrt`/`pow`/division/`std::clamp(lo,hi)`
site.** A convention proven for one system's spring-K group does not transfer to another just
because the algebra looks the same. Rules that held up:

1. **Spring K / damping ratio** → `hardMin = 0`. `effectiveC = 2*zeta*sqrt(K)` is unguarded
   everywhere: negative K → NaN, negative zeta injects energy (divergence). No `hardMax`.
2. **A spring's `MaxOffset`/`MaxSpeed`/`MaxRot*` cap** → `hardMin = 0` (lo of
   `std::clamp(offset, -k, k)`; negative makes lo > hi, UB).
3. **Divisors** (`maxOffset = PI / this`, `kExternalRefSpeed*`, `kMissileSpeedRef`,
   `kGrenadeWhooshRefSpeed`, `kExplosionForceReference`, `kExplosionFlinchMinRadius`,
   `kOcclusionThicknessScale`) → small positive epsilon (0.01).
4. **Penalty/bonus fracs multiplying a spring K that is then `sqrt()`'d**, classified per tunable
   by its actual formula in the owning `.cpp`:
   - `(1 - frac*x)` penalty → `hardMax = 1` (drivers are normalized to `[0,1]`); `hardMin` open (a
     negative penalty is just a bonus: harmless).
   - `(1 + frac*x)` bonus → `hardMin = -1`; `hardMax` open.
   - Since `effectiveK` is a *product* of factors, keeping each non-negative keeps the product
     non-negative with no knowledge of siblings.
   - Fracs already routed through `MathUtils::LinearPenaltyKMult`'s `max(0.10, ...)` floor (or a
     `(std::max)(floor, ...)` with the floor as the FIRST arg, NaN-safe) get **no** bound.
   - Sum-shaped groups (`InstabilityLayer`'s `1 + Σadded − Σsubtracted`): classify each term by sign
     (`hardMin=-1` added, `hardMax=1` subtracted) so one slider can't drag the sum negative.
5. **`pow(base, exp)` where base can be exactly 0** → `hardMin = 0` on the exponent
   (`kWeaponWeightCurveExp`, `kFlinchAccumCurve`, `kJumpHeight*CurveExp`): `pow(0, negative)` = Inf.
6. **Int used as a fixed-array loop bound** (`ClipSpeed` dip max counts) → `hardMax` MUST equal the
   array's compile-time capacity (`kChamberDipCapacity`/`kDrawDipCapacity`): a genuine overflow.
7. **Int rank in a hardcoded `pow()` falloff capped at `kMaxRank`** (`AdrenalineJitter`
   `SimRankValue`/`PeakRank`) → `hardMax = 10`; `PeakRank` also `hardMin = 1` (`BellCurve` divides).
8. **Oscillator frequencies/breath speeds fed to `std::fmod`** → generous `±1000`
   (`kOscFreq*`, `kFreq*`, `kBreathSpeed*`): cheap insurance.
9. **`kAttachmentScaleMin/Max`** → `hardMin = 0` (bound a `std::clamp`; the pair's `onChanged`
   already prevents crossing).
10. **`kAmpSmoothingTau`** → `hardMin = 0`.

**Bounds removed after tracing the real consumer** (a `>1.0` value only flips a sign, no crash):
- `FatigueOscillator` Scaling group: amplitude only feeds `sin`/`cos`, and `effectiveSwayFloor` is
  already clamped to `[0,1]`; the file has no `sqrt`/`pow`.
- `Flinch` "Flinch Scaling" fracs: they scale an impulse into `InertiaUpdate::ApplyImpulse`, whose
  only `sqrt` takes a sum of squares (≥ 0 for any sign). "Flinch Accumulation": rise/decay is
  `min`/`max`-clamped to `[0,1]` before `pow()`.
- `InstabilityLayer` Scaling (Magnitude)/(Tau): magnitude only scales a degree value into `sin()`;
  tau feeds `(std::max)(tau*tauMult, 1e-3f)` and a `[0,1]`-clamped `smoothAlpha`.

**Bounds deliberately kept** on a different rationale: `FatigueSystem` ADS drain fracs
(`kDrainWeaponPenaltyFrac_Heavy`/`kDrainArmorPenaltyFrac_Heavy`, bonus-shaped → `hardMin=-1`),
`kCrouchFatigueRateFrac` (direct multiplier → `hardMin=0`), and the Jumping-group fracs (penalty
→ `hardMax=1`, bonus → `hardMin=-1`). They feed `charController->jumpHeight` and `ModActorValue`
(AP): our code never `sqrt`/`pow`s them, but an extreme finite value (e.g. `1e30`) reaching engine
physics/AV internals is unverifiable, so a defensive margin stays.
