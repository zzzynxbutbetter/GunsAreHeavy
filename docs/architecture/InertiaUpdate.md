# InertiaUpdate (`src/InertiaUpdate.h`, `src/InertiaUpdate.cpp`)

The central spring-physics hub: one independent spring per tunable event category (ADS, Recoil, Stance,
Flinch, Explosion; each with its own K/damping), plus direct-assignment "follower" channels (Sprint,
ReloadADSHold) that own their easing curves instead of spring integration.

## Orbit vs. legacy camera-local rotation

- **Orbit path** (`GetOrbitedRotation`/`ComputeOrbitedRotationNoJitter` via `MathUtils::OrbitAroundPivot`):
  the camera rotates *around the real Weapon node*, so the weapon appears to rotate about itself with real
  pivot displacement. Used by recoil, Flinch, Explosion, sway, WeaponDrift, SpeedLower, CrouchLower,
  StrafeRoll (partial), ProximityLower, JumpImpulse, LeanPositioning, LookInertia's Conventional rotation,
  PitchLeveling, WaterRaise, AdrenalineJitter, InstabilityLayer. Their translation still flows through
  `GetProceduralTransform` unaffected.
- **Legacy camera-local path** (composed in `GetProceduralTransform`'s `a_rotate`, rotating around the eye).
  Five stay here:
  - **Sprint**: pre-conjugated into the camera world frame for heading-independence.
  - **Stance**: drives the stance-proxy node, not the camera.
  - **RelaxedLower**: its rotation+translation "hold, then release" illusion is one coupled unit; moving
    rotation to the orbit path broke it (translation smoothing stopped working).
  - **ADS rotation smoother**: on the orbit path its correction had inverted handedness (imperceptible on a
    small ready→ADS sweep, visibly overshooting on the large GunDown→ADS sweep). The ADS offset uses a `-=`
    accumulation (`offset = -cumulative`) vs. RelaxedLower's `+cumulative`, so `GetProceduralTransform`
    negates the ADS offset.
  - **ReloadADSHold**: composed camera-local onto `finalProc` in `CameraHooks`, plus its own camComp pivot.
- **StrafeRoll** splits its roll between both paths by an ADS blend: orbiting around the weapon node
  displaces the camera laterally (invisible at hip, drifts iron sights off-center in ADS), so it eases to
  pure legacy roll in ADS.
- **CQB** is on neither path here: its rotation lives in `CameraHooks.cpp`'s `HookedMove1stPersonToOrigin`,
  folded into the reference matrix fed to `OrbitAroundPivot`. Two earlier placements were reverted (composed
  in `GetProceduralTransform`, leaving every orbited system in the pre-CQB-tilt frame; conjugated around the
  orbit result while also left in `GetProceduralTransform`, double-counting). Don't re-add it here without
  removing it from `CameraHooks.cpp`. Its *translation* isn't rotated by `cqbRot` here either (three forms
  all orbited as roll changed); the fix is what `CameraHooks` projects through (`s_origCamR` augmented with
  `cqbRot`, like Sprint). See `CameraHooks.md`.

## Orbit stack order: motion terms outside pose terms

Each orbited system computes its rotation against the unmodified camera reference (none feeds another), but
the matrix product doesn't commute: a factor to the *right* has its axes re-rotated by those to its left.
Observed directly: with Look Inertia rightmost and an extreme CrouchLower roll (near upside-down), look lag
went the wrong way on screen. So `ComputeOrbitedRotationNoJitter` puts **motion terms** (Look Inertia,
flinch/explosion, recoil, sway, instability, drift) to the *left* of `lowerRot`, which holds the **pose
offsets** (speed, crouch, strafe, proximity, jump, lean, water raise, pitch leveling); `GetOrbitedRotation`
left-composes AdrenalineJitter. A pose offset never re-rotates a motion term; a motion term only tilts a pose
by its own small angle. Two large pose offsets (crouch roll + speed pitch) still interact by their order
inside `lowerRot`.

## `GetTotalDeviationMatrix` order

Composes `sprintHold × legacy × orbited × otherMods × barrelPose` so the bullet aims where the composited barrel actually
points. The mod rotates the viewmodel *camera*, so the on-screen barrel is the animation pose seen through
the inverse of that camera rotation. Inverting reverses `sprint × legacy × orbited`; the bullet's column read
(`MatVecMul(D, forward)`) is a second transpose that restores it and puts the (already-transposed) barrel
pose on the right. The old `barrelPose(incl. sprint) × orbited × legacy` was confirmed wrong with the
overlay's comparison ring (dots converged after RelaxedLower's transition settled, and `legacy × orbited`
tracked better mid-transition; with a settled RelaxedLower pitch plus extreme CrouchLower roll both dots
missed). The new order was confirmed in-game in both cases. ReloadADSHold's rotation is not included.

- `otherMods` is `CameraHooks::GetExternalCameraRotation` (Gun Mover's tilt): a camera write that sits under
  GAH's own, so it goes innermost among them. Identity when no other mod rotates the camera.
- Uses the jitter-*excluded* rotation directly rather than calling `GetOrbitedRotation` and cancelling
  jitter algebraically.
- The barrel-pose fold-in (`CameraHooks::GetBarrelPoseDeviation`) measures live weapon-node orientation
  against a captured neutral "ready" pose: a direct measurement of animation-driven barrel pointing
  (sprint pose, relaxed-lower pose, …) that `GetProceduralTransform` doesn't know about; transposed because
  the delta is neutral→current and the bullet needs the opposite handedness. `GetSprintRotation` sits
  leftmost (as in `CameraHooks`); identity when not sprinting.
- **Return the composed matrix directly** as a camera-relative rotation; never decompose into two scalar
  angles added onto world `xAngle`/`zAngle` (a first-order approximation valid near level aim that diverges,
  yaw-only and worsening with pitch, near vertical). Callers use `MathUtils::ComposeWorldAimAngles`.

## `SeedADSFollower`

Used by `ReloadADSHold` to hand its exit-residual hold to the ADS-follower spring once the linger elapses,
instead of both correcting the same output at once (a janky ADS exit if the player releases ADS soon after a
reload). The follower's K/damping then settles the seeded offset to zero from a baseline captured fresh off
the raw pose.
