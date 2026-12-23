# AdrenalineJitter (`src/AdrenalineJitter.h`, `src/AdrenalineJitter.cpp`)

Two independent oscillator-amplitude contributions sum into one shared 3-axis jitter oscillator: an
adrenaline-rank-driven one (`adrenAmp`, requires `AdrenalineRedone.esp` and rank > 0) and a
`WetShiver`-driven wet/cold one (`shiverAmp`, always independent of adrenaline). Both read the same
driver values once per tick (`weaponLerp`, `armLerp`, `armCond`, `combatPressure`; `percLerp` feeds
`adrenAmp` only) but apply them through separate, independently tunable constant sets.

- `adrenAmp`'s gate (`kEnabled && s_espFound && s_adrenalinePerk`) is checked *inside* the adrenaline
  branch rather than as an early return, so shiver keeps running with adrenaline jitter disabled. The
  gate is bypassed by `kSimMaxJitter`, `kSimRank` or ProximityBrace's jitter simulate.
- **`0.91473` magic constant** (`OnFire()`, `Tick()`, `GetDebugData()`, in
  `MathUtils::InverseLerp(0.0f, 0.91473f, percLerp)`): the value of
  `SpecialScaling::GetPerceptionLerp()`'s curved output at PER 9, used as the fire-suppression-benefit
  ceiling so PER 9 already grants full depth/duration relief without the true stat cap.
- **`ComputeAdrenAmp` / `WetShiver::ComputeShiverScale`** are each computed once and called from both
  `Tick()` and `GetDebugData()` so they can't drift. `GetDebugData()` calls `ComputeAdrenAmp`
  unconditionally (shows the hypothetical state while disabled); `Tick()` applies it only when the gate
  holds or a simulate bypass is on. `ComputeShiverScale` stays owned by `WetShiver`.
- The waveform, max-angle and fire-suppression tunables/sims live in a "Shared Oscillator" group
  **mirrored** on the Wet Shiver page (`GAHTunableMirror`), so edits affect both.

## Tunables

- Per-axis tunables (`kRollFreq`/`kPitchFreq`/`kYawFreq`, `kRollModRate/…`) replaced the
  `kAllFreqs[3]`/`kModFreqs[3]` C-arrays; `Tick()`/`GetDebugData()` rebuild a local `float[3]`. Radian
  maxima are computed via `MathUtils::DegToRad` at the top of each call (they can't be file-scope
  `constexpr` from runtime-mutable degrees).
- `kEnabled` is a `GAHTunable<bool>`; the overlay binds `&AdrenalineJitter::kEnabled.value`.
- **Page-level status:** `Install()` calls `Registry::SetPageStatus("Adrenaline Jitter", …)` on every
  exit path (esp not found, `TESDataHandler` unavailable, `HC_AdrenalinePerk` missing, success).
  See `TunableRegistry.md`.

## Simulate mechanisms (all `transient`)

- **`kSimMaxJitter`** forces `bell = 1.0` (bypassing `GetAdrenalineRank()`/`BellCurve()`) so waveform
  sliders can be previewed without the esp or peak adrenaline; also bypasses the `Tick()` gate.
- **`kSimRank` + `kSimRankValue`** preview `BellCurve()`'s shape at any rank 1–10 (value slider grayed via
  `isEnabled`). No visible effect while `kSimMaxJitter` is on (it forces bell to 1.0).
- **`kSimFireSuppress`** is a `GAHActionButton` whose `.invoke` calls `OnFire()` directly (forward-declared
  `void OnFire();` near the header top). **Real incident:** it once shipped with `.invoke` unset; pressing it
  called a null `std::function`, throwing `std::bad_function_call`. An uncaught C++ exception calls
  `abort()`, which F4SE's SEH-based crash logger does **not** catch, so the game died with no crash log.
  The adapter now null-checks before invoking any button.
- **`kSimPerceptionRank` + `kSimPerceptionRankValue`** preview fire-suppression duration at any PER 1–10
  via `GetEffectivePerceptionLerp()` (`SpecialScaling::ComputeStatCurve(simulated)` when on, else the real
  `GetPerceptionLerp()`), consumed by all three `percLerp` readers (`Tick()`, `OnFire()`,
  `GetDebugData()`). `SpecialScaling::ComputeStatCurve()` is a public wrapper over the private
  `GetCurveMult()` for any future `kSimXRank` toggle. It also affects jitter amplitude via
  `percFactor` unless a Scaling-group sim's isolation overrides it, as with any shared-driver toggle.
- **Nine Scaling simulate toggles**, one per bonus/penalty fraction (not `kPercCurveExp`, `kFallCurveExp`,
  `kPeakRank`: shape, not magnitude; the latter two share Core's rank sim). Each forces its input to
  maximize that factor and its `onChanged` sets `kSimMaxJitter.value = true` so the isolated effect is
  visible without peak rank. Declared directly above their slider (display order).

## Ground-truth isolation

`ComputeAdrenAmp` computes `anyScalingSim` (OR of the nine Scaling toggles; Core's `kSimMaxJitter`/
`kSimRank` are not included). While true, every input **not** being simulated is forced to its *neutral*
value instead of live state, so one toggle shows its factor in true isolation and several show exactly
their combined effect. Neutrals differ per term: `weaponLerp`/`armLerp`/`percLerp`/`combatPressure`/
`speedFactor`/`crouchBlend` at `0.0`, `inPowerArmor` at `false`, but **`armCond` and `apRatio` at `1.0`**
(framed as `1 + frac*(1 - input)`, so `input = 1` zeroes the term). Getting those wrong applies full
penalty as "neutral". `braceMult` (`ProximityBrace::GetStabilityBuff`) is isolated too (neutral 1.0); it
used to read live state so a braced player saw a shrunken preview. Derive the neutral per formula; don't
assume the pattern carries over.

## Rank comes from the perk, not `HC_Adrenaline`

The `HC_Adrenaline` actor value is a kill counter, not the rank: `HC_ManagerScript.ModAdrenaline` clamps it to
0..`KillsForAdrenalinePerkLevel` x 10 (3 x 10 = 30 under Adrenaline Redone). The rank is that divided by
kills-per-rank, held as the 10-rank perk `HC_AdrenalinePerk` (`00000811`), which `GetAdrenalineRank()` reads.
Reading the perk stays right if a mod changes kills-per-rank. Don't go back to the actor value: it peaked and
died out far too early.

**Invariant:** `BellCurve`'s fall-off input is clamped to [0,1] **before** `pow`. A value over 10 once made
it NaN, which reached the 1st-person camera and hid the viewmodel; Reset Mod Systems could not help.
