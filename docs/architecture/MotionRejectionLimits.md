# MotionRejectionLimits (cross-cutting policy)

Every pose tracker that follows the weapon through an animation (`SprintTransition`, `ReloadADSHold`,
`RelaxedLower`, and the ADS follower in `CameraHooks`) rejects a frame whose measured pose jumps too far at
once, treating it as a teleport / anchor swap / animation swap: **10 units** (`LenSq < 100`) of translation
and **0.5 rad** per axis of rotation (**1.2 rad** base for the ADS follower). **Policy: these are hardcoded
for every system and never exposed in a menu** (exposed "Teleport Rejection Threshold" sliders on ADS
Reloading and Button-Toggled Lowering were reverted). They live in `MotionLimits.h`.

**Hard constraint:** a hardcoded limit must never truncate motion the configurable options can produce. The
measured pose is weapon-vs-camera: vanilla animation plus the mod's own stance-proxy motion on the camera
node.

- **Translation (keep config out of the check).** The stance follower only smooths vanilla stance motion, so it
  can't normally create more per-frame motion than vanilla, but its output speed is bounded only by the
  spring's max-speed tunable times the 0.1 s frame clamp (10 units at 100 units/s, more if a larger value is
  typed): exactly the limit. So `CameraHooks` computes this frame's change in the stance displacement
  (`s_camStanceDispWorld`) in `relPosScreen`'s frame (`stanceDeltaScreen`) and each tracker's jump check adds
  it back (the measured pose contains `-S`), so stance motion can't trip the check. Only the *check* is
  corrected; the negation math is untouched.
- **Rotation (derive from the configured maxima).** The only configurable source that CREATES camera rotation
  is Bodycam lag on the stance proxy, bounded by `kBodycamMaxAngleDeg`/`kBodycamMaxRollAngleDeg` (sliders to
  45°). `MotionLimits::RotSpikeRad()` raises each base limit by `2 x` that maximum (a full extreme-to-extreme
  swing in one frame) while Bodycam lag is in use (`kUseBodycamMode` or `kBodycamInADS`), else by nothing. The
  stance follower's rotation can't exceed its vanilla input, so it needs no term.

**Re-check this whenever a new tunable can move the measured pose.** Not yet play-tested.
