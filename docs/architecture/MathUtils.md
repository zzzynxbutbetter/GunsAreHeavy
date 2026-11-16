# MathUtils (`src/MathUtils.h`)

Central math/matrix library. Two conventions are load-bearing and kept as short warning comments in the
source too, because misreading them silently produces wrong-but-plausible camera code:

- **World/local matrix convention.** The engine-provided `camRot` (e.g. a node's `world.rotate`) maps
  WORLD → LOCAL via `MatVecMul(camRot, v)`: the opposite of a self-built matrix like
  `GetCameraRotationMatrix`'s output (local-to-world). Swapping `camRot`/`MatTranspose(camRot)` without
  checking which kind is in hand is the most common way to introduce a heading-dependent bug here.
- **`OrbitAroundPivot`'s asymmetric transpose.** The rotation term uses `rotDelta` untransposed
  (`MatMul(rotDelta, camRot)`); the position term uses `MatTranspose(rotDelta)`. Using `rotDelta`
  untransposed in both collapses the orbit into an in-place rotation with no pivot displacement. Do not
  "simplify" without redoing the derivation below.

## Tuning-constant naming

`_PenaltyFrac`/`_BonusFrac` classify by **gameplay outcome for the player** ("does turning this up make the
thing better or worse to play with"), not by whether the formula adds or subtracts. A driver affecting two
opposing outcomes (e.g. one "crouch AP flow rate" throttling both drain and bonus-regen) is neutral: name it
`_RateFrac` and document both effects. `_Seconds` is additive game-seconds; `_CurveExp` is a `std::pow()`
exponent reshaping a `[0,1]` curve. Every `_PenaltyFrac`/`_BonusFrac` carries a one-line formula comment at
its declaration (the suffix alone no longer implies the sign).

## `ComposeWorldAimAngles`

Adding a camera-relative deviation's roll/pitch onto world aim angles is only a first-order approximation
near level aim; as `baseXAngle` nears vertical a fixed camera-relative "yaw" diverges from the matching
world yaw (longitude lines near the poles). This rotates the actual local forward vector with the camera's
real basis at the base angle, then re-extracts world angles, correct at any pitch.

## `LinearPenaltyKMult`

`max(floor, 1.0 - frac * x)`: linear rather than a hyperbolic divisor so a config value maps intuitively to
"how much is lost at the reference point". Its hard clamp is why a low floor needs a pow curve instead (see
`LookInertia.md`).

## `OrbitAroundPivot` derivation

Orbits a camera around a world-space pivot so a rotation delta R in camera-local axes (the small-angle
convention of `GetCameraRotationMatrix`/`InertiaUpdate`'s springs) makes a fixed world point at `pivot`
(e.g. the real Weapon node) render as spinning about itself, not arcing across the screen. Degenerates to
camera-pivot when `pivot == camPos`. R must be conjugated through the camera's current world orientation
before touching world-space quantities (its axes are only meaningful relative to the current facing).

Let Rw be the world-space rotation such that a body fixed at `pivot` with local-to-world orientation `L`
rotating about its own origin sends `P → pivot + Rw*(P - pivot)`. Matching the OLD camera looking at that
rotated body against the NEW camera looking at the real unmoved body, with world→local `camRot` and
`L = camRot^T`:

```
camRot_new = camRot_old * Rw
camPos_new = pivot + Rw^T * (camPos_old - pivot)
```

`rotDelta` is Rw in camera-local axes: `Rw = camRot_old^T * rotDelta * camRot_old`. Substituting collapses
`camRot_new` to `MatMul(rotDelta, camRot_old)` (left-multiply, no transpose); it does *not* cancel in
`camPos_new`, which needs `MatTranspose(rotDelta)`. The differing transposition is intentional. `camRot` is
the engine `world.rotate`, which maps world → local (`CameraHooks::GetRenderRotationFromNode` applies it
untransposed).

## Shared helpers

- **`PenaltyMult`/`BonusMult`/`ConditionalBonusMult`**: the three multiplicative shapes `SpeedLower` and
  `RelaxedLower` compose their own K breakdowns from, with their own `baseK`/fracs (`CrouchLower`/`CQBAiming`
  write the same shapes inline). Pairs with `LinearPenaltyKMult` for the floored variant.
- **`ReprojectRelativePose`**: the reprojection step `RelaxedLower::Update` and both
  `ReloadADSHold::Update` branches run against their own reference pose; transpose-multiply, not Euler
  subtraction (reasoning in `InstabilityLayer.md`).
- **`StepSpring`/`SpringVelocityStep`/`SpringPositionStep`**: shared critically-damped integration factored
  out of near-identical copies in `LookInertia`, `PitchLeveling`, `WaterRaise`, `InertiaUpdate`,
  `RelaxedLower`. `StepSpring` is scalar (explicit target). The 3-axis form is split into velocity and
  position steps because every call site clamps velocity (`ClampLen`) between accelerating and integrating
  position; one combined step would drop the clamp or apply it in the wrong place. `dragCoeff` on
  `SpringVelocityStep` is optional per-axis `v*|v|` drag (`InertiaUpdate` only) for a thick-fluid feel that
  limits high-speed snaps.
- **`ResolveModFormID`**: this plugin's own light/full FormID for a locally authored form
  (`VignetteOverlay::Install`); centralized since it isn't feature-specific.
