# WetShiver (`src/WetShiver.cpp`)

Environmental shivering (cold/wet) that reuses the `AdrenalineJitter` oscillator: shiver amplitude adds into
`AdrenalineJitter`'s `ampScale`, so it looks identical to and composes with adrenaline jitter, and works
without `AdrenalineRedone.esp`. Two independent envelope sources (rain exposure, water submersion) each
drive a `[0,1]` amplitude via the same grace/soak model.

## Grace/soak model

Each source tracks `soak` in `[0, maxGrace]`: rises while active, falls while inactive; accumulation starts
only once `soak` reaches the top, decay only at 0, so reversing direction needs a full grace period.
Exploit-resistant: a brief opposite blip moves `soak` by only its own duration, so rapid toggling can't
shortcut the grace, while a brief interruption of an already-settled phase resumes quickly. Between 0 and
`maxGrace` the envelope holds. `TickGrace` clamps `soak` to the live grace each tick so lowering the slider
mid-soak can't strand it above the new top.

## Shelter detection: acoustic-space trigger volumes

Sky mode stays `kFull` under a "fake interior" (a `BGSAcousticSpace` trigger volume over an exterior
building that switches audio to interior reverb), so weather mode can't detect cover.
`IsRainyWeatherActive()` is deliberately **not** gated on the parent cell's interior flag (mods render
exterior weather through open ceilings in interior cells). The shelter signal is whether the camera is
inside the acoustic space's oriented trigger primitive (box or sphere).

- **SEH-guarded raw offsets, not the engine API.** The primitive lives in the reference's `ExtraPrimitive`
  data, which CommonLibF4 doesn't wrap. Calling virtual `BGSPrimitive::IsInside` on a pointer from an
  assumed offset crashed (the offset doesn't hold for every reference). Candidate offsets are probed through
  `SafeRead`/`SafeReadRaw` (SEH-guarded `memcpy`): a wrong offset fails a plausibility check and the next is
  tried. Containment is computed against the reference's own world transform.
- **Two timers.** Volume *resolution* (cell reference iteration + primitive resolution) is expensive and
  slow-changing: 5s. *Containment* against the cached list is cheap and must track the live position: 0.5s.
  Only the volume list can be stale, never containment. Both hardcoded.

## Water

- `bhkCharacterController` reports `waterHeight`/`actorHeight` in Havok units (meters); reference position
  is in game units. `kHavokToGame = 1 / 0.0142875 ≈ 69.99`, confirmed empirically against the player's feet
  height (hardcoded).
- **Exterior-only.** Interior "water" is placed water objects, not a cell water plane (cell water height is
  0 indoors), so submersion can't be determined. Rain shiver keys off `Sky` mode and is unaffected.

## Menu page "Wet Shiver"

Groups Core / Shared Oscillator / Rain / Water / Scaling.

- **No oscillator of its own.** Waveform (frequencies, modulation, max angles) and post-fire suppression are
  Adrenaline Jitter's, shown here as `GAHTunableMirror` rows (one value, saved once under "Adrenaline
  Jitter", editable from either page; see `TunableRegistry.md`). `WetShiver.h` includes `AdrenalineJitter.h`
  so sources register first. Both pages show a `GAHGroupNote` ("shake both together") under "Shared
  Oscillator"; on Adrenaline Jitter that group holds the waveform rows plus fire-suppression sims/min/max
  (moved out of "Core", which keeps the adrenaline-only rank/curve entries).
- **Simulate Maximum Shiver** makes `GetShiverAmp01()` return 1, bypassing the enable switch, wetness, power
  armor and Aquaboy/Aquagirl (same precedent as Adrenaline's sims). Every Scaling sim turns it on.
- **Scaling sims use the isolation pool** (others neutral: `apRatio` and `armCond` at 1, the rest 0; Brace
  stays live), overriding inputs inside `ComputeShiverScale` so the overlay and `AdrenalineJitter::Tick()`
  agree.
- **Rain/Water sims drive the real envelopes** (`IsExposedToRain()` true; `frac` = 1) so grace, ramp and
  cooldown can be tuned; power armor still blocks accumulation. The envelopes are in the co-save, so a
  simulated build-up cools down for real afterward: **Dry Off** (`WetShiver::DryOff()`) zeroes the state.
- Bounds: ramp and cooldown divide (`hardMin 0.01`); graces are compared, not divided (`hardMin 0`). Bonus
  fractions are `1 - frac*x` so reductions are `0..1` (no negative amplitude); penalties are `1 + frac*x`,
  `hardMin 0`. Endurance Relief `0..1` (`endScale >= 0`).
