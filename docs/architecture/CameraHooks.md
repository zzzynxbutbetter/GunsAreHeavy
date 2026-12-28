# CameraHooks (`src/CameraHooks.h`, `src/CameraHooks.cpp`)

The central hook file: owns the viewmodel camera, the world-camera stance proxy, muzzle/projectile
origin tracking, and the ADS-follower gate chain feeding `InertiaUpdate`'s ADS spring. Densest file
in the project: read this before touching anything here.

## Camera identity

Two entirely separate mechanisms; everything below assumes the distinction.

- **`s_ptr_1stPersonCamera`** (`REL::ID 380177`, hooked via `Set1stPersonCameraLocation` /
  `Move1stPersonToOrigin`) is **viewmodel-only**: moving it changes how the weapon/hands render and
  nothing else (confirmed against GunMover, which hooks the same functions/ID for the same purpose). Every system that manipulates it (SpeedLower, CrouchLower,
  RelaxedLower, Sprint, ADS spring, ReloadADSHold, StrafeRoll, ProximityLower, JumpImpulse,
  LeanPositioning, LookInertia, AdrenalineJitter, WaterRaise, sway/jitter oscillators) is confined to
  the viewmodel by construction.
- **`stanceProxy`** is a skeleton node injected upstream of the "Camera" bone in `firstPerson3D`
  (same node-insertion technique as UneducatedShooter's lean nodes). Moving it changes what the
  engine derives the real world-visible camera from, so its smoothed crouch/lean motion reaches the
  real camera and the viewmodel rides along.

**Raw `NiCamera` axis convention.** `GetRenderRotationFromNode`'s remap (bone: X=right, Y=up,
Z=backward) is only for the "Camera" bone; applying it to `s_ptr_1stPersonCamera`'s `world.rotate`
misaligns the basis. Raw `NiCamera` (matching `ApplyScreenLock`): local X=forward, Z=right, Y=up.
Its rows are not guaranteed unit length: normalize before dot-product projection.

Thirteen systems (CQB, WeaponDrift, Flinch, Flinch Explosion, SpeedLower, CrouchLower,
LeanPositioning, LookInertia, PitchLeveling, ProximityLower, JumpImpulse, StrafeRoll, WaterRaise)
need the "Camera"-bone/world-camera side but can't reach it through `s_ptr_1stPersonCamera`'s
smoothing and cosmetic oscillators. `InstabilityLayer.cpp` reads each system's own contribution API
instead; see its `Tick()` before adding a feature that must pick one camera.

## Overlay screen-lock correction

The vignette quad sits ~30 units in front of the viewmodel camera, so rotating/translating that
camera pivots it like a barrel tip (a position swing `world.rotate` can't fix). The overlay's frame
isn't camera-aligned, so the muzzle-style local-frame form would invert its translation. Instead keep
each geom at a constant position in the camera frame:
`offset = camR_orig^T * (geom.world.translate - camT_orig)`, reapplied as
`camT_new + camR_new * offset`. It tracks translation and rotation and is facing-independent.
For third-party overlay mods (e.g. GMOTW) it recursively applies to any geometry named or
ancestored "overlay", "vignette" or "HandRefraction" (plus "Blood"/"Dirt"/"Dust"/"Snow" only under
"Camera"); the zoom term applies only to the mod's own vignette.

The distance-compensated zoom term (`scaleZoom = activeZoom * localOffset.x/s_lockBaseForwardDist`)
keeps screen coverage constant as the node moves with the ADS weapon raise. Required even under CQB
(forces FOV back to hipfire but doesn't undo the ADS raise). Gated to ADS/CQB only: on flinch/hit
motion it would drag toward zero and collapse the vignette.

**Other mods' camera rotation.** `Move1stPersonToOrigin` overwrites the viewmodel camera's `world.rotate`
with the source camera's (pointer at `REL::ID 1444212`; confirmed by decompile). Gun Mover detours that
function and left-multiplies its own rotation afterwards, so reading the viewmodel camera back after the call
includes it. Overlays are laid out against the source camera's rotation (`s_engineCamR`), which keeps them
screen-locked; using `s_origCamR` tilted the vignette with Gun Mover's rotation. The difference,
`s_externalCamRot = s_origCamR * source^T`, feeds `GetTotalDeviationMatrix` so shots follow it. Gun Mover's
*translation* needs neither: it edits the `Set1stPersonCameraLocation` argument, after `s_origCamT` is read.
The muzzle origin needs both (`ApplyExternalCamera`): the shift is `s_origCamT - a_loc` after the call (the
engine only reads `a_loc`), applied before the rotation because the camera turns about its shifted position,
and both go in before GAH's own orbit, to the pivot as well. Gun Mover also shifts `fireNode` itself, only
approximately; its untouched offset is read from the `_GM_ORIGPROJ` child it creates.
This relies on GAH's hook being outermost (installed at `kGameLoaded`, Gun Mover at `kGameDataReady`).
Confirmed in-game with Gun Mover 1.17 (vignette and muzzle position).

**Cached source pose.** The engine doesn't refresh an overlay's `world` while the game is paused, but this
hook keeps running, so reading `world` back compounded the camera delta every frame (overlays spun with the
console open). Each geom caches its camera-frame source pose and the transform last written; while `world`
still equals that write, the cache is reused. The cache is cleared when `firstPerson3D` changes.

**Refraction layers anchor to the unmodified camera position.** Geoms whose shader property has the
refraction flag (`BSGeometry+0x138`, `flags` bit 15, the bit `SetRefractionRecurse` @ 0x1427cd3f0 reads) get
the modified camera's rotation but `s_origCamT` as position. The flag comes from `bRefraction` in the material
(GMOTW `Refraction1-6.BGEM` and `HandRefraction.BGEM`; the `Stage`/vignette materials lack it), which routes
a layer through the engine's refraction imagespace effect. Matching the flag, not the name, also covers other
mods' distortion layers.

With the normal anchor, GMOTW's `Refraction:11` moved with every mod system (zooming on jump impulse) while
the other layers held. The inferred reason is that the refraction pass renders with the new rotation and the
old position; only the on-screen result is confirmed. Tried and no help: also writing the transforms before
culling. `HandRefraction` hasn't been specifically checked.

## Natural-FOV base tracking

FO4's `PlayerCamera` stays `kFirstPerson` for the whole ADS hold, so camera state can't separate
"resting" from "steady, fully zoomed". An earlier ratio heuristic was a one-way ratchet (raising
viewmodel FOV via console ratchets the base up, never back down).

Now keyed off `RaiseSuppression::IsADSActive()` (true only for a real ADS hold): any stable non-ADS
reading resyncs the base in either direction. CQB forces live FOV to hipfire without leaving ADS
state, so a settled CQB hipfire read is trusted too, gated on `FovSmoothing::IsHipfireFovValid()`.
Stability accumulation is gated on `notAiming` itself (not just the final check), and the resync is
a one-shot latched until the next active-aiming period (not a continuous re-lock), so `zoomFactor`
doesn't collapse to 1.0 while the FOV spring tail converges.

## Stance component isolation

The stance follower negates the Camera bone's stance motion so the spring re-applies it smoothly,
cancelling *only* stance (reload, jump, draw, sheathe, idle sway pass untouched). Driving the bone
to an absolute rest pose would cancel everything, so three sources are separated:

- **Lean**: entirely in Uneducated Shooter's `CameraInserted1st` node plus `s_bodyLeanOffset` on
  the third-person side. Exactly separable, never gated: recompose the chain with that node at rest.
- **Crouch** shares the Camera bone's local translate with every animation, so it's separated in
  *time*: a window opens when `player->stance` flips and lasts
  `TransitionTuning::Stance::kCrouchTransitionSec` (vanilla's fixed transition). The offset
  accumulates inside the window and is frozen outside; at close it snaps to an exact multiple of the
  learned crouch vector so nothing the animation did mid-window gets baked in. **The window advances
  in animation time (`dt * animationMult`), not wall clock:** a raw `dt` accumulator closed early
  under a slowed graph, snapping the camera and (on first crouch) permanently corrupting the learned
  vector's magnitude. A settle heuristic (infer done from the bone going still) was rejected: it
  can't tell "crouch finished" from "nothing animating", and fails when something else animates the
  camera mid-transition.
- **Body displacement**: UES's lean physically moves the player (`data.location` slides by
  `-s_bodyLeanOffset`) and the world camera rides along, invisible in `firstPerson3D`; read straight
  off UES's third-person `CameraInserted` node.

**Rest-pose capture** underlies the negation and is guarded two ways: (1) transition-complete:
`player->stance` flips to standing on the frame the crouch key is *released* while the bone is still
rising, so `s_crouchWindowOpen` (the authoritative signal) gates re-capture, not the raw stance flag;
(2) neutral-stance: an upward self-heal replaces the stored rest pose with any settled, standing,
un-leaned reading that's higher (covers a save loaded mid-crouch; one-directional since standing is
always higher).

`s_camStanceDispWorld` (used by `ReloadADSHold`'s anchor-swap compensation) is measured from the live
transform, **not** additively reconstructed from the differently-lagged crouch/lean signals (the
additive form left a residual open for lean's entire hold, since lean has no freeze window, baking a
permanent offset into `ReloadADSHold`'s frozen camComp). The stance block runs before
`ReloadADSHold::Update` so it reads the current frame's value.

**Bodycam stance-proxy rotation needs two basis conjugations.** `GetStanceLagContribution`'s
pitch/yaw are in render/camera convention but `stanceProxy` is in skeleton node space (similarity
`P^T * D * P`), and even there its local axes aren't `cameraNode`'s (`raw.rot` is the second change
of basis). Skipping either reads as axis-swapped lag.

## Engine node composition

```
childWorld.translate = parentWorld.translate + VecMatMul(childLocal.translate, parentWorld.rotate)
childWorld.rotate    = MatMul(childLocal.rotate, parentWorld.rotate)
```
`MathUtils::MatVecMul(R, v)` is the *transpose* of the first line (world direction → parent frame).
Right for "what local vector produces this world displacement" (stance negation's world-up
projection); wrong for composing a transform (it reinforced a lever-arm swing instead of cancelling).

The vertical part of the stance negation's eased offset must act along **world up**, not the proxy
frame's Z: the first-person skeleton root pitches with the camera, so a local-Z push tilts and the
crouch slides diagonally (`sin(pitch)`). The horizontal part is fine (pitch rotates about the
lateral axis).

## Pivot vs. orbit rotation composition (`HookedMove1stPersonToOrigin`)

- **Legacy camera-pivot** (Sprint, ReloadADSHold, ADS, RelaxedLower, StrafeRoll's ADS share):
  composed camera-local, applied last on top of the orbit result, preserving their in-place handedness.
- **Orbited** (recoil, Flinch, Explosion, sway, instability oscillator, WeaponDrift, SpeedLower,
  CrouchLower, StrafeRoll's hip share, ProximityLower, JumpImpulse, LeanPositioning, WaterRaise,
  PitchLeveling, LookInertia, AdrenalineJitter): `OrbitAroundPivot` around `GetOrbitPivot`
  (the Weapon node at sight depth, see "Sight-depth pivot" below) so the weapon spins about itself instead of arcing (plain in-place rotation if the "Weapon" bone is
  missing). Stance isn't part of this; it lives on `stanceProxy`.

The orbit is computed against `origRot`, the **untouched pre-legacy rotation**. Baking in ADS's
fast-changing legacy rotation first distorted every orbited system's pivot-relative geometry and
desynced blending (visible snap at ADS transitions).

**CQB rotation** is folded into the orbit's reference frame (`origRotWithCqb = MatMul(cqbRot,
origRot)`), not conjugated around the result (an earlier conjugation applied it roughly twice). CQB is
spring-driven (smooth), so touching `origRot` is lower-risk than for ADS but not fully proven: watch
for snap at ADS transitions. **Do not** conjugate it around `newCamRot` alongside ADS/Sprint/
RelaxedLower: tried once for a LookInertia-lag/CQB-tilt mismatch, it broke ordinary look-tracking, and
that mismatch remains unresolved.

**Translate fix** (`camRotForTrans = MatMul(cqbRot, s_origCamR)`): CQB's rotation goes into the
projection *matrix*, not the local vector. Three attempts at pre-rotating the local vector all
orbited as roll changed (camera renders rolled by `cqbRot`, translate was projected via un-rolled
`s_origCamR`). `s_origCamR` itself must stay un-rolled (read again for legacy/orbit composition).

**`s_procTranslate` timing.** The combined viewmodel translate from every `GetProceduralTransform`
contributor is applied in `HookedMove1stPersonToOrigin`, not `HookedSet1stPersonCameraLocation`: the
latter runs before `s_origCamR` refreshes, so reprojecting through it used a one-hook-stale rotation
(look/lean ADS-reload-hold jitter proportional to angular velocity).

**ReloadADSHold camComp lever arm.** camComp (see `ReloadADSHold.md`) bakes a constant translation
into the held offset to cancel the lateral/vertical part of the ADS↔hipfire anchor-swap teleport
(negligible for irons, tens of units for reflex sights). The depth component is deliberately excluded
so the camera dollies forward at the true anchor-swap depth, getting the arms out of a scope's sight
picture. Rotating the camera about its own eye sweeps anything offset from it, so an extra position
correction pivots around a point offset by camComp's depth-excluded vector: *not* the Weapon node
(that's the general orbit path; splitting rotation onto it would break the pose-delta hold-then-
release coupling shared with RelaxedLower/SprintTransition). Only a camera-position correction is
folded in; rotation composition is untouched.

## Sight-depth pivot

`GetOrbitPivot`, used by the viewmodel orbit and its fire-origin reproduction: the `Weapon`
node's left/right and height, moved along the barrel to the depth of the weapon's `P-Scope` connect
point. Falls back to the `Weapon` node itself.

### Why sight depth

Orbit feel was judged best with the pivot near the eye-side iron sight. The `Weapon` node is the weapon
model's origin, and only some models put it there. `P-Scope` is the optic mount, so it is a stand-in for
the rear sight, not the sight itself: on the 10mm it sits about 7 units ahead of the node, where the node
already felt right.

`kSightPivotMaxDepth` exists because some mounts are nowhere near an aiming position (launchers, Junk Jet at about
60); such weapons keep the node pivot. It was picked from an offline survey, not tuned in game.

### Rejected for now

- **`P-Grip` or the right hand:** both sit behind the wanted point on rifles such as the hunting rifle.
- **Sight line from `WPNIdleSighted` plus a mesh search:** gives the true line height, but picking the
  rear sight along it needed a heuristic that failed on some guns.

### Runtime notes

- `BSConnectPoint::Parents` is shimmed in `CameraHooks.cpp` from F4SE's layout and identified by vtable.
- Each attached part carries its own list, so the `Weapon` subtree is walked and the first `P-Scope` wins.
- Depth is composed from **local** transforms: `CameraHooks` rewrites world transforms in that subtree.
- The result is latched per attached model and weapon instance; a miss is retried every frame.

## Muzzle / projectile-origin tracking

Computed look-independently in the camera frame: raw barrel offset from the camera in the screen
frame (`GetRenderRotationFromNode`) plus procedural translation smoothing, rotated by the orbited
rotation (pivot-corrected) then `sprint hold × s_procRotate` in node frame, then back to world. Unlike
the viewmodel camera's `finalProc` it omits the ReloadADSHold rotation (and its camComp pivot
correction) and `cqbRot`, and applies the sprint rotation unconditionally.

- **Measured relative to `cameraNode`** (raw first-person bone), not `*s_ptr_1stPersonCamera`:
  `FireDeviationHook` adds it to the engine's own projectile origin, which tracks the true eye, not
  this mod's viewmodel illusion (using the viewmodel camera broke tracking).
- The orbited rotation moves position and rotation together, so a world-fixed point (the muzzle) needs
  the matching pivot-offset correction; naive rotation dropped the position term and the marker
  spiralled away from the barrel under pure roll.
- **ADS origin blend:** the offset is scaled by `1 - s_adsOriginBlend` so ADS shots start at the camera;
  `Misc::kMuzzleOriginInADS` (off by default) skips the scaling. See `FireDeviationHook.md`.
- **The fire node is never moved.** An earlier design moved the projectile node (backing up its
  original position) and offset the muzzle flash to match through a `MuzzleFlashPosition3D` hook. The
  node move was replaced by `FireDeviationHook` adding `s_muzzleCamRelRenderPos` to the launch origin,
  which left the muzzle-flash hook subtracting a zero offset, so it was removed.
- Translation channels are fetched early but added *after* the rotation step, like the viewmodel
  camera (adding earlier couples a system's roll into its vertical translation: seen as CrouchLower's
  roll leaking into horizontal drift).

## ADS-follower gate chain

`IsADSTracking()` requires: Pipboy inactive, `RelaxedLower::IsGatingADS()` false, weapon drawn, not
melee, and within `TransitionTuning::ADS::kEnterTrackWindowSec` of starting aim (while aiming) or
`kExitTrackWindowSec` of stopping (0.25s each), **not the whole hold** (else firing/chambering motion
mid-aim accumulates as ADS delta). Both timers are edge-triggered (armed once on the ADS start/stop
frame); re-priming the exit timer every active frame silently defeated the enter-window gate.

At the call site Sprint owns the frame when tracking; `ReloadADSHold` excludes the follower for
`IsActive()`, `IsLingering()` and `IsBypassingADSFollower()` (the simulated reload's ADS entry) but
not the rest of `IsExiting()` (at most one frame). Excluding the whole exit let corrective motion
show through the linger (whose purpose is masking all motion); excluding nothing starved a
player-initiated mid-reload release.

**Baseline (re)capture reuses the last frame's pose**: the ADS anchor can swap on the very frame
tracking starts, so baselining one frame early puts the swap into that frame's delta instead of
silently eating it.

Diagnosing silent drops: a frame can pass all gates yet lose tracking (teleport/rotation-spike
rejection resets the baseline; `DebugData::RejectReason` `kTeleport`/`kRotSpike`/`kGateClosed`/
`kBaselineRecapture`), or produce zero visible correction if `InertiaUpdate`'s output kill-switch
(`s_pipboyFader`, driven by Pipboy, a third-party integration and `AnimEventHook::IsIncapacitated()`)
zeroes it downstream; hence `DebugData`'s application-side fields (`springOffsetTrans/Rot`, `kScale`,
`pipboyFader`, `outputSuppressed`).

## Weapon-ready timing

`weaponReady` ("weaponDraw") does not mean the draw animation finished (the arm keeps moving after it
fires in power armor). The barrel-pose-deviation neutral capture defers to `ClipSpeed`'s tracked
equip-clip local time/duration while the draw clip is active.

**Neutral reference is invalidated whenever `!weaponReady || ClipSpeed::IsDrawActive()`**, so it
re-captures on the first frame after each draw. Previously `s_neutralWeaponRelRotValid` cleared only
when `firstPerson3D` changed, so a reference from one weapon/pose persisted across holster, redraw
and weapon swaps. Suspected (unconfirmed) cause of fire-deviation angles staying distorted until a
save reload; sprint/ADS/relaxed lowering can't occur mid-draw so the capture pose is clean. Treat as
a hypothesis until retested in-game.
