# AnimEventHook (`src/AnimEventHook.cpp`)

Central animation-event dispatch: a vtable hook on `BSAnimationGraphEvent::ProcessEvent` at player
offset `0x038`, filtered to the player's own sink (NPC events ignored). Drives the draw/sheathe/ADS/
reload/drink/camera-override state flags used throughout the mod, plus reactive vanilla-lowering recovery.

## `gunState` is transitional, not a boolean

`player->gunState` churns through sub-state codes across a reload/transition and reads `{6,8}`
("aiming") reliably only at the exact instant `sightedStateExit` fires (a task-frame later it has moved
on). Polling it in the deferred re-engage task never worked. Capture it synchronously into
`s_wasAimingAtLastExit` at `sightedStateExit` and hand the task that value ("capture now, decide
later", like `ReloadADSHold::CaptureExitPose()`).

## Deferred teardown (one task-frame)

The `ReloadEnd`/`reloadStateExit` and `kEventADSExit` handlers defer teardown one task-frame because:

- **Crouch/stand mid-reload restarts the reload.** A lone `reloadStateExit` (no `ReloadEnd`) is followed
  the same tick by draw/sneak/reload-restart events with no fresh `sightedStateExit`.
  `ReloadADSHold::Begin()` is only scheduled from a fresh `sightedStateExit`, so synchronous teardown
  left it unable to re-engage. Tear down only if the reload didn't immediately restart.
- **RaiseSuppression stuck-true.** `ReloadADSHold::Begin()` refuses to engage if the player already
  released ADS earlier in the same reload (`s_suppressedThisReload`). An earlier re-arm branch set the
  `RaiseSuppression`/`FatigueSystem`/`ProximityBrace` ADS flags true unconditionally, so in the suppressed
  case nothing engaged but `RaiseSuppression::IsADSActive()` stuck true until restart. Gate the re-arm on
  `!ReloadADSHold::IsSuppressedThisReload()`.

## Reload continuation

When `sightedStateExit` fires and a reload follows in the same batch, ADS is simulated through the reload
via `ReloadADSHold`. The synchronous exit handler tears down the plain ADS booleans and captures the exit
pose immediately (not deferred, so the reference is the true interruption pose) but **deliberately does not
call `ViewmodelDoFShader::OnADSExit()`**: `OnADSEnter()` has visible side effects (focus pulse, ramp
reset), so Exit-then-Enter across the one-frame gap would blip DoF on every ADS-held reload. The deferred
task decides via `s_isReloading` plus `adsHeld`/`wasAiming` whether to re-arm (continuation) or call the
real `OnADSExit()`. `s_isReloading` is set unconditionally at reload start. It used to be gated on a "chamber expected"
flag set by `WeaponFire`, but a stale flag from a `WeaponFire` with no `ReloadEnd` wrongly suppressed it
for a genuine later reload. That flag has since been removed; chambering is detected by ClipSpeed's
self-start probe (`ClipSpeed::IsChamberActive()`).

**CQBAiming's Remember-mode contract is the opposite:** `CQBAiming::OnADSEnter()` fires on every non-melee
`sightedStateEnter`, including reload-hold continuations.

## Stance-transition continuation

A plain crouch/stand toggle while ADS'd also produces a spurious exit with no reload (the duplicate guard
only covers `ReloadADSHold::IsActive()`), which reset the DoF ramp each time. The deferred task has a
second branch: `!isReloading && stanceTransition && (adsHeld || wasAiming)` re-arms the plain booleans
with no `ReloadADSHold` (nothing changes about pose/anchor on a stance toggle), using
`CameraHooks::IsStanceTransitionActive()` (the grace window `CQBAiming`/`InstabilityLayer` use).
`ViewmodelDoFShader::OnADSEnter()` is also idempotent as a second layer.

**Regression: the branch needs an engine re-Enter.** A real RMB-press exit inside the stance grace window
(`stanceWin`, `adsHeld`, `wasAiming` all true) took the branch and re-armed the flag although the engine
had left ADS (`gunState` 6→0, no `sightedStateEnter`). The flag stayed true ~4.6s: follower never engaged
and everything reading `IsADSActive()` (Bodycam, …) stayed on. Real stance toggles differ in one way: the
engine fires Exit, `weaponDraw`, Enter back-to-back in one frame. `s_enterSinceLastExit` (cleared on Exit,
set on Enter) is ANDed into `stanceTransition`. **Known issue:** the engine's re-Enter does arrive later than
the deferred task (one frame) in some stance changes, which can drop the viewmodel DoF while changing stance;
the watchdog is the backstop. Unresolved.

## Stuck-flag watchdog (`TickStuckADSWatchdog`)

Backstop for any path that leaves `RaiseSuppression::IsADSActive()` true after the engine stopped aiming
(the exit event may never come). Ticked from `InertiaUpdate::DoUpdate`: flag on and `gunState` not 6/8 for
0.5s → normal ADS-off unwind + warning. Timer resets while not drawn, melee, reloading, incapacitated,
Pipboy, any `ReloadADSHold` state, or inside the stance grace window. 0.5s is hardcoded (a desync filter,
not a tunable). A watchdog warning means some path still desyncs the flag: trace it.

## Synthetic-press CTD

Toggle-aim mods send one press/release then keep the player aiming internally, so
`InputBlockHooks::IsADSButtonHeld()` reads false almost immediately and vanilla never fires a fresh
`sightedStateEnter` as it settles back into ADS after a reload. The fix nudges the graph via
`InputBlockHooks::RequestSyntheticADSPress()` only when `!IsADSButtonHeld()`. A past refactor that violated
`RequestSyntheticADSPress`'s build-in-place construction rules (see `InputBlockHooks.md`) caused a
reproducible CTD.

## Other findings

- **Chamber tracking is not event-driven**: `initiateBoltStart` also fires on semi-auto ADS shots with no
  bolt clip; `ClipSpeed` self-starts by probing for the clip (see `ClipSpeed.md`).
- **Water-drinking gate.** `drinkStart`, then ~4s later straight to `weaponDraw` with no `BeginWeaponDraw`,
  so the usual events can't catch it. `s_isDrinking` is gated into `IsIncapacitated()`, cleared at
  `kEventDraw`, and defensively at `kEventBeginSheathe`/`CameraOverrideStart` if interrupted.
- **Power-armor climb-in leak.** It fires `CameraOverrideStart` with no matching `Stop`, which would leave
  `s_cameraOverrideActive`/`IsIncapacitated()`/the pipboy fader stuck while suited.
  `PowerFirstPersonInitialized`/`FirstPersonInitialized` reliably mark control returning to the player, so
  the handler force-clears the flag there.
