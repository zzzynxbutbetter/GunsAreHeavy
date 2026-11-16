# AttachmentScaling (`src/AttachmentScaling.h`, `src/AttachmentScaling.cpp`)

Reads the equipped weapon instance's already-patched `BGSAimModel` (post-OMOD `ApplyMods`) directly,
rather than enumerating OMODs and replaying their MUL+ADD property deltas: every instance already carries
its own mod-patched `BGSAimModel`, so replaying would recompute a value the engine already attached.

`GetEquippedWeaponData()` centralizes the equipped-items walk + instance-data-with-base-fallback pattern
(see CLAUDE.md) that `ProcRecoil::Fire()`/`GetDebugData()` used to reimplement.

## Accum scale

Not a raw base/instance ratio of `AimModelRecoilShotsForRunaway`: it's a small shot count (often 1–10), so
a ratio blows up for lightly modded weapons (1→6 shots = 6x despite a minor buff). Instead a saturating
function of the additive delta: `scale = 1 / max(0.1, 1 + kRunawayAccumScaleFrac * (instShots - baseShots))`
(the 0.1 floor keeps a negative delta off a zero/negative denominator), clamped to
`[kAttachmentScaleMin, kAttachmentScaleMax]`. `kAttachmentScaleMin/Max` bound **both** `recoilImpulseScale`
and `recoilAccumScale`.

## `kEnabled`

This feature had no enable concept originally. Off: `RefreshCache()` skips its equipped-weapon walk and
writes neutral 1.0 to both cached scales each refresh, so `GetRecoilImpulseScale()`/`GetRecoilAccumScale()`
return 1.0 within `kWeightCacheFrames` and compose with `ProcRecoil` as if no attachment scaled anything.

## Min/Max pair rules

- **Converting a compile-time-ordered constant pair to two independent sliders loses the ordering
  invariant.** Min dragged above Max passed an inverted `lo > hi` to `std::clamp`, tripping its debug
  assertion (silently wrong in release). `RefreshCache()` computes `scaleLo = min(kMin, kMax)` /
  `scaleHi = max(kMin, kMax)` once and clamps against those (every consumption site needs the reorder).
- **Self-correcting pair:** `KeepScaleMaxAboveMin()`/`KeepScaleMinBelowMax()` (defined in
  `AttachmentScaling.cpp`, forward-declared in the header, like `CQBAiming::SetSimulatedActive`) wired to each
  tunable's `onChanged`: dragging one past the other pushes the other (direct `.value` assignment, so the
  sibling's `onChanged` doesn't re-fire). The pair can never cross. `AdrenalineJitter`'s
  `kFireSuppressMin`/`Max` get the same treatment.
- **Not every Min/Max-named pair is a range.** `ClipSpeed`'s 9 Calm/Stressed pairs (dip/reversal chance,
  width, depth, duration, speed mult) are two independent lerp endpoints keyed to combat pressure
  (0% = Calm, 100% = Stressed), and the user wants "backwards" values (e.g. a smaller Stressed width). Self-
  correction there silently overwrote a deliberate design and was removed. **Confirm whether a Min/Max
  pair is a strict range or independent curve endpoints before applying self-correction; the naming doesn't
  tell you.**
- **Margin caps.** `kChamberDipEdgeMargin`/`kDrawDipEdgeMargin` feed `uniform_real_distribution(margin,
  1.0-margin)` in `ClipSpeed.cpp`'s `RollDips`; a margin ≥ 0.5 inverts the bounds (same UB/assert class).
  Their declared `.max` is capped at `0.49` (stale INI values are clamped down by `Load()`'s `setNumeric`).
- `SharedTuning::kMinScale`/`kMaxScale` (used by `FatigueSystem.cpp`, `Flinch.cpp`, `WeightScaling.cpp`) is
  still plain `inline constexpr`; a future conversion should apply the self-correcting-pair treatment from
  the start.
