# ReloadADSHold (`src/ReloadADSHold.h`, `src/ReloadADSHold.cpp`)

Holds the weapon's ADS sight picture steady when a reload forces the player out of ADS mid-aim,
then hands off once the reload ends or the player releases ADS deliberately.

## Active-hold negation curve

Translation is always negated 100% for the whole hold (any drift breaks sight/scope alignment; not
tunable). Rotation: `negRot(t)` plateaus at ~1.0 for `kReloadHold_BeginTransitionSec` (masking the
engine's ADS→hipfire blend as the hold engages), then decays linearly over `kReloadHold_BlendWindowSec`
to the nonzero floor `kReloadHold_SustainFrac` so the reload's arm motion reads as tactile rotation.
Not a sigmoid from t=0 (it would let several units of the large, fast blend through when full
cancellation matters most). The decay uses `SmootherStep01` (5th order: zero 1st and 2nd derivative
at both ends); the cubic `SmoothStep01` zeroes velocity but its curvature jumps, reading as a
rounded-but-sharp corner. `…BeginTransitionSec` is named "Begin" to avoid colliding with
`kReloadHoldExit_LingerSec` ("Exit" = leaving the hold at the *end* of the reload).

## Exit: linger, then hand off (no second decay curve)

`End()`: hold full negation for `kReloadHoldExit_LingerSec` (masks the game's post-reload hip→ready
settle, which otherwise shows through unnegated as the viewmodel "snapping" toward ADS), then hand off
directly to the ADS-follower spring (`InertiaUpdate::SeedADSFollower`). An earlier design decayed its
own held offset in parallel with the follower (which re-engages the instant the linger clears); the two
independently timed corrections fought over the same output and janked the ADS exit.
`CancelForPlayerRelease()` has no linger: handoff on the next `Update()`.

**Pose-capture timing.** `CaptureExitPose()` runs synchronously (not deferred) the instant
`sightedStateExit` fires, using the *previous* frame's pose: the ADS/hip camera-anchor swap is an
atomic side effect of the flag flipping, so a synchronous capture still sees the post-swap pose.
`Begin()` uses this captured pose, not the live pose at whichever frame the deferred engage decision
lands on (the hip blend has already started moving by then). `End()` likewise uses the pose from the
frame *before* it fires: the reload-end event has its own smaller engine pose discontinuity, and using
the live pose would bake it into the exit residual's start reference while `s_exitCapturedOffset` reads
the previous frame's held offset (pre-jump), a baseline mismatch.

## Camera-anchor-swap compensation (camComp)

The "Camera" bone's world position is captured when the pose references are. `relPosScreen` is
weapon-minus-this-bone, so when the engine teleports the bone between the sight/scope anchor and the
hipfire anchor, that motion contaminates `transDev` as phantom weapon motion and full negation then
dollies the viewmodel-only camera to cancel it (the "viewmodel slide" bug, worst on scopes/reflex).
Subtracting the bone's movement since capture (projected into the screen frame) leaves `transDev` as
pure weapon motion.

- The camera position passed in is stance-free: `CameraHooks` subtracts `s_camStanceDispWorld` (the
  stance proxy's displacement of the Camera bone) so shared body motion cancels and the weapon
  follows crouch/lean. Subtracting a raw center-of-mass bone instead also moved during the reload
  animation and corrupted the hold.
- **Depth is deliberately not cancelled** (lateral/vertical only), letting the real depth swap dolly
  the camera forward on scoped ADS-reload-holds so arms don't intrude on the sight picture (replaced a
  synthetic-push constant, since removed).
- **Reverted experiments:** replacing the frozen basis + freeze-after-blend with several live-rotation-
  basis variants was confirmed worse (reopened the slide, reversed direction mid-hold, or added
  pitched-crouch jitter). Do not retry a live-basis variant without new information.
- **Render-camera rotation freeze.** `s_refCamRenderRot`/`s_exitCamRenderRot` freeze the render
  rotation on the `Begin()`/`End()` frame (position references come from the previous frame's pose).
  Projecting through the live rotation made a large scope offset sweep across the screen as the player
  looked around ("pivoting"). The offset is fixed relative to the rig (rotates with the view), so the
  engage-time rotation holds it steady, while pure translation (crouch, walk) still updates normally.
- **Freeze after the blend (pitched-crouch jitter).** The anchor swap is a one-time event that fully
  ramps in during the ADS→hip blend (~0.26s); afterward all other camera-bone motion (crouch, walk,
  look) is shared with the weapon and cancels in the smooth raw `relPosScreen`. So camComp freezes to its
  settled screen-space value at `s_easeTimer >= kReloadHold_BeginTransitionSec` (time-based, not detected
  settling); recomputing let stance-displacement reconstruction imperfections leak in (a pitched
  crouch's transient forward excursion appeared as look jitter). The world-space twin
  (`s_frozenCamCompWorldVec`) mirrors the live-then-frozen lifecycle so `CameraHooks`' rotation-arc
  compensation stays live during the ramp itself. See `CameraHooks.md` for the lever-arm pivot.

## Movement-speed clamp: ratio, not absolute snapshot

Real ADS slowdown is engine-driven and **not** via `ActorValue::speedMult` (it reads identically in and
out of ADS; clamping it had no effect). The lever is `RE::MovementData::movementSpeed`, mutated each
frame through the `IMovementPlayerControlsFilter::FilterControllerOutput` vtable slot
`PlayerCharacter` implements. It is a capture-and-clamp: a ceiling that never boosts.

A frozen absolute snapshot fails twice: ~0 if the player wasn't moving at capture (clamp skipped), and
third-party `speedMult` mods get frozen out. So capture a **ratio** (aimed speed / live
`speedMult`-derived base) that persists across ADS sessions; each frame the ceiling is
`(live speedMult) * (last known ratio)`.

- Sampled via an unconditional one-frame-back cache captured synchronously by `CaptureExitPose()` at
  the true `sightedStateExit`, **not gated on `IsADSActive()`** (this mod's own flag re-arms one deferred
  task-frame *after* the engine reverts to hip speed, so a gated live sample grabs the reverted value).
- **Stability gate:** `s_lastFrameStableNaturalMovementSpeed` updates only while frame-to-frame change
  < `kAimSpeedStableRateThreshold = 40.0f`, freezing through transients (releasing forward at
  `sightedStateExit` can bake in a low reading). `s_lastKnownAimSpeedRatio` starts at 160 (not 0) and is
  never reset: it's a general fact about this player's aiming slowdown, persisting across weapon swaps.
- **Floor:** `kMinValidAimSpeedCeiling = 28.0f` rejects a near-zero ceiling that slips past the gate,
  falling back to the last valid one.

## Masking-window queries and flag lifecycle

- `IsInBeginTransition()`: `IsActive()` and within the initial plateau. `InstabilityLayer` gates on
  `IsActive() && !IsInBeginTransition()`, keeping the plateau and the whole exit out of its gate.
- `IsLingering()`: `IsExiting()` and within the linger. Since the exit hands off as soon as the linger
  elapses, it differs from `IsExiting()` by at most a frame; `CameraHooks` uses this (not `IsExiting()`)
  to gate the ADS follower, since excluding the whole exit let the follower in mid-linger.
- `ClearSuppressionForNewReload()` clears `IsSuppressedThisReload()` on every `ReloadEnd`/
  `reloadStateExit` (in the handler deferred one task-frame, skipped if a new reload has started),
  whether or not the hold was active, so a mid-reload player release only suppresses re-engagement for
  that reload. It was previously cleared only by `Reset()` and stuck until the next sheathe/pipboy/
  camera-override reset.

## Menu page "ADS Reloading"

One Core group: Enabled, a "Simulate Reload While Aiming" button, and four sliders (hold timings). No
Scaling group, no safety clamps (durations only seed timers, the fraction only blends). The teleport
threshold is hardcoded in `MotionLimits.h` (see `MotionRejectionLimits.md`); an exposed slider was added
and reverted.

**Simulate Reload While Aiming** is a game-thread state machine (`TickSimulation`, per frame from
`InertiaUpdate`); the button only raises an atomic request flag (it runs on the menu thread).

- **No new input.** Per Ghidra, `ReadyWeaponHandler::OnButtonEvent` (0x140f49d80) treats a short
  press+release as a RELOAD (`DoAction(0x6c)`) when the weapon is drawn and has an ammo form, a draw when
  sheathed, a long hold as sheathe; there is no separate Reload handler, so
  `RequestSyntheticReadyWeaponPress()` is the reload press.
- **Stages:** validate (drawn, not melee, has ammo type) → adjust ammo → sustained synthetic ADS hold
  (`RequestSyntheticADSHoldPress`) → once the ADS transition has settled, ReadyWeapon press → wait for the
  reload and the hold's own `End()` → release the hold and restore ammo. Every stage has a timeout and
  `Reset()` aborts, so synthetic aim and ammo changes are never left behind. Hold release is skipped
  while ADS Transitions' or FOV Smoothing's Hold Aim still wants the shared flag.
- **Wait for the transition, not just `gunState`** (it reads "aiming" as the transition *starts*; reloading
  then cut the ~0.25s transition short). Require `gunState` aiming + `RaiseSuppression::IsADSActive()` +
  `!CameraHooks::IsADSTracking()` held together for 0.1s.
- **The ADS follower is bypassed for the simulated entry** (`IsBypassingADSFollower()` closes the same
  gate the hold uses). Waiting out the vanilla transition isn't enough: the follower's offset is still
  settling when the hold takes over, and the handoff snapped the viewmodel. Only that initial entry is
  bypassed; re-entry after the reload still goes through the follower via `SeedADSFollower`.
- **A synthetic hold counts as a held ADS button** (`InputBlockHooks::IsADSButtonHeld()` was derived from
  the real queue only, so reload code injected a spurious resume press at reload end).
- **Ammo.** A reload can't start on a full magazine or empty reserve, so beforehand: full magazine → drop
  one round; reserve then empty → give one. Confirm by the magazine count rising, never assume the press
  landed. `RestoreSimulatedAmmo` makes total (magazine + reserve) equal the original apart from what a real
  reload moved: deficit → give to reserve (`AddObjectToContainer`; `SetCurrentAmmoCount` upward pulls from
  inventory), surplus → drop from the magazine (or pull from reserve then drop). No completed reload → also
  top the magazine back. Totals come from live counts at restore time, so the full-magazine/empty-reserve
  case needs no special handling either way lowering the count behaves.
- `AmmoUtils.h` (header-only) holds `GetCurrentAmmoCount`/`SetCurrentAmmoCount`/`FindEquippedWeapon`
  (moved from ClipSpeed.cpp), `GetMagazineCapacity`, `GetReserveCount` (sums matching
  `inventoryList->data` stacks), `GiveAmmo`. The button is grayed with an "already in progress" tooltip
  while running.

**Unconfirmed in-game:** whether the game resumes ADS by itself at reload end under a synthetic hold (code
assumes it behaves like a real hold), and the exact effect of lowering the magazine count (the restore
logic handles either).
