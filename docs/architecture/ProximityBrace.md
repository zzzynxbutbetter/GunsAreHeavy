# ProximityBrace (`src/ProximityBrace.h`, `src/ProximityBrace.cpp`)

ADS-only wall/corner/ledge detection (8 raycast phases, one per tick) that classifies the current brace and
blends a per-system stability buff (recoil, sway, jitter, flinch, shiver), each applied by its consumer as
`(1 - buff)`. Groups: Core, Detection Ranges, one buff group per brace type (Ledge / Corner / Side Wall /
Rear Wall).

- **`kEnabled` off zeros the buffs.** `Tick()` used to return early and freeze whatever buff was last
  blended, despite the header claiming every channel read back 0.
- **Reset distance is runtime.** `NoHitDist()` (the largest probe range) seeds each slot's `dist` on
  `Reset()`/`SetADS()`; it can't be `constexpr` once ranges are sliders. Hit/miss tests still compare against
  `RaycastUtils::kNoHit`.

## Simulation

- **Simulate Brace toggles** (Ledge/Corner/Side Wall/Rear Wall) are mutually exclusive
  (`SelectSimulatedBrace` writes siblings' `.value` directly so their `onChanged` doesn't re-fire) and force
  `s_currentBrace`, bypassing the ADS gate, the raycasts and the warm-up. Buffs then flow through every
  consumer's own simulation.
- **Per-buff Simulate toggles** (5 per group, 20 total) force that group's brace type AND make the buffed
  system visibly active. Each consumer asks `ProximityBrace::IsSystemSimulated(system)` itself (the brace
  never pokes consumer state): Recoil → `ProcRecoil::Tick` fires sustained automatic shots; Sway →
  `FatigueOscillator` forces `apRatio = 0` (like Exhausted); Jitter → `AdrenalineJitter` treats it as
  `kSimMaxJitter`; Flinch → `Flinch::Tick` fires a max ballistic flinch every 2 s cycling the 8 directions;
  Shiver → `WetShiver::GetShiverAmp01` returns 1.0 (bypassing wetness, enable, Aquaboy/Aquagirl).
- Only one brace type can be simulated at a time: turning any toggle on (Core or channel) clears every sim of
  a different type via a table of all toggles (`SimGroups`) and direct `.value` writes.

## Bounds

The four ray lengths and `kLedgeHeightOffset` (also the down ray's length) `hardMin = 1` (zero-length
raycast is degenerate). `kBuffBlendSpeed` `hardMin = 0` (negative makes the first-order blend diverge). Buffs
have **no `hardMax`**: every consumer only multiplies an amplitude/impulse by `(1 - buff)`, never
`sqrt`/`pow`, so >1.0 just flips a sign.
