# RelaxedLower (`src/RelaxedLower.h`, `src/RelaxedLower.cpp`)

Button-toggled lowering (drives GunDown/GunUp). Follows the spring + steady-state tracking +
teleport-rejection pattern of `SprintTransition`/`ReloadADSHold`.

- **`GetStiffnessAndDamping`/`SpringKBreakdown`**: one implementation (like `SpeedLower`/`CrouchLower`),
  called with whichever spring (Lower/Raise) is active, shared by `Tick()` and `GetDebugData()`.
- **Two independent spring stacks**, Lower (GunDown) and Raise (GunUp). Lower is stiffer at baseline
  (`kLower_BaseK = 90` vs `kRaise_BaseK = 60`) with a combat-pressure PENALTY (reluctant to relax the weapon
  under fire); Raise has a combat-pressure BONUS (reflexive snap-up when danger is near). Fidget/settle
  thresholds are independent per feature (`CrouchLower`/`SpeedLower` equivalents share defaults but must stay
  separately tunable).
- `MotionLimits::kTeleportDistSq` rejects teleport/anim-swap spikes per tracker (hardcoded; see
  `MotionRejectionLimits.md`). The pose-spring clamps (`kPoseSpring_MaxTransLen`/`MaxRotLen`) stop the
  lowered/raised pose clipping through the camera.
- **Fast Raise was removed (dead code).** `s_fastRaiseActive` was only ever reset, never set; firing from
  GunDown isn't allowed by the game, so fire suppression (and sprint) just `Reset()`s the pose.

## "Use Proximity Lowered Pose" (`kUseProximityPose`, default off)

Skips GunDown/GunUp; `ProximityLower` reads `IsPoseLowered()` and springs to factor 1, using its own pose tunables
(rifle/pistol) and normal spring. The choice is latched per lowering (`s_usingPose`), so changing the option while
lowered still raises the right way. It works with Proximity-based Lowering disabled (`s_buttonOwned` keeps that
feature ticking until the pose settles; no detection runs).

- No animation change, so no pose-lock transition, no `HardLowered`, and LoweringBlock does not block raise events.
- The weapon is engine-ready while posed, so fire would shoot from the lowered pose. `InputBlockHooks` eats an
  attack/melee/throw press and toggles back up; the proximity input block threshold then holds fire until raised.
- ADS, sprint, fire suppression and water clear it as they do the GunDown mode.

## Hotkey

`kHotkeyCode` (default unbound, -1) is a `Kind::kKey` with paired `kHotkeyModifierCode`, accepting keyboard
or mouse buttons plus a Shift/Ctrl/Alt chord, matched via the shared `HotkeyBinding.h`
(`MatchesEvent`/`IsModifierHeld`/`IsMouse`/`MouseIndex`; `-1` never matches since synthetic events use
`idCode = -1`; see `CQBAiming.md`). For `kKeyboard` it compares `ButtonEvent::idCode` directly (FO4's
keyboard `idCode` matches the Win32 VK table: letters/digits as char literals, the rest `VK_*`); mouse is
`kMouseButtonCodeBase + n`. The handler re-checks the modifier at dispatch. The header sets `NOMINMAX`
before `<Windows.h>`: otherwise the min/max macros broke `std::min` in `InertiaUpdate.cpp`.

## Menu page "Button-Toggled Lowering"

Groups: Core, Lowering Spring, Lowering Scaling, Raising Spring, Raising Scaling, Pose Tracking.

- `kWeaponWeightCurveExp` (was hardcoded 1.5) is a Core tunable shared by both springs, `hardMin = 0`.
- **Two isolation pools** (Lowering, Raising Scaling), one per stack; `GetStiffnessAndDamping` picks the
  pool for the stack in use, so a Raise toggle isolates only the raise that follows turning the lowering
  simulation off. Lowering toggles start a simulated lowering if idle (`EngageSimLoweringIfIdle`); Raising
  toggles deliberately don't. `kSimToggleLowering` is the real Core simulate toggle; Raise Suppression's
  buttons key off it.
- **Pose Tracking:** `kPoseSpring_MaxRotLenDeg` is authored in degrees (`DegToRad` at each `ClampLen`; the
  overlay's `maxRotLen` stays radians). Clamp defaults follow the template (20 units, 180°; old constants
  were 8 units, 90°). **`SnapToStep` never snaps an in-range value below the slider minimum** (found via a
  since-reverted teleport slider: min 1, step 100 snapped to 0, rejecting every pose delta).
- Bounds: spring K/damping `hardMin = 0` (`sqrt(K)`); `PenaltyMult`/`BonusMult`-shaped fracs get one-sided
  `hardMax = 1`/`hardMin = -1`, while the two `LinearPenaltyKMult`-guarded ones (movement, lowering combat
  pressure) stay open; clamp lengths `hardMin = 0` (`ClampLen`); **`kTransitionDuration` `hardMax = 10`**:
  `IsGatingADS()` closes the ADS follower's tracking gate for that long after every toggle (it doesn't block
  aiming), so a huge value would leave ADS transitions untracked.
