# InputBlockHooks (`src/InputBlockHooks.h`, `src/InputBlockHooks.cpp`)

MinHook on `PlayerControls::PerformInputProcessing` (`HookedPerformInputProcessing`) to track raw ADS-held
state and block/neutralize/inject input events for other features (`ProximityLower`, `RaiseSuppression`,
`WaterRaise`, `ReloadADSHold`, plus the simulate buttons).

## `IsADSButtonHeld`

Reads the raw `SecondaryAttack` event value from each frame's queue (keeping the last reading on frames
with none), decoupled from the anim graph's `sightedState` events, which are unreliable mid-reload and
don't fire for toggle-aim mods that synthesize a held input. While Hold Aim is engaged the debounce input
is `raw || holdAimEngaged`, but Hold Aim is **never written into the raw reading** (its synthetic release
frames are spliced after this read; a forced-held raw value used to stay stuck after Hold Aim ended).
A synthetic *sustained* hold counts as held (see `ReloadADSHold.md`).

**Release debounce (`kAdsReleaseDebounceFrames` = 4).** Re-engaging is immediate; releasing needs 4
consecutive zero frames, filtering a one-frame zeroing glitch seen during reload animations.

## Construction rules for synthetic events

`RE::ButtonEvent` is `__declspec(novtable)`: the default ctor omits vtable init, so
`FillSyntheticButtonEvent` patches the vtable into *that exact object's* memory, and the patch is
not copied or moved. Returning a local by value dropped it and caused a reproducible CTD on the first virtual
call. **Every caller declares its own `RE::ButtonEvent`, passes it by reference and uses that object
directly.** Every synthetic event (ADS, fire, ReadyWeapon, Sneak, Jump) goes through this one builder,
which differs per event only in device, user-event name and press/release.

## Why synthetic injection exists

Neutralizing a queued event (zeroing `value`/`heldDownSecs`) only works for vanilla hold-to-aim, which
streams a fresh event every held frame. A toggle-aim mod sends one press/release and goes silent, so there's
nothing to intercept.

## Dominance block must not set `disabled=true` for held inputs

ADS (`"SecondaryAttack"`) and Sprint (`"Sprint"`) are HELD states tracked by a `HeldStateHandler`
(`PrimaryAttack` = left mouse). Disabling the event makes the handler skip it, so an active hold never gets
its release and sticks. Zeroing `value`/`heldDownSecs` without disabling lets the handler see a legitimate
"not held". Fire/Melee/Throw aren't held-state tracked that way and do set `disabled=true`.

## The two-click-to-exit-ADS bug

`ReloadADSHold` calls `RequestSyntheticADSPress()` as a simulated hold ends, nudging vanilla's post-reload
aim-resume check. For a toggle-aim mod that lone press leaves `gunState` "not aiming" for a frame, which such
mods treat as a cancel and reset their toggle: the player needed two real clicks to exit. **Fix:** once
vanilla resumes aiming (`gunState` 6/8) send a follow-up synthetic *release*, reproducing a real toggle-on
click's gesture. `s_awaitingHoldRestoreRelease` tracks it: abandoned if a real `SecondaryAttack` arrives,
timed out after `kHoldRestoreTimeoutMaxFrames` (~3s). One synthetic release per frame; WaterRaise's cancel is
checked first (the two are mutually exclusive in practice).

## Sustained holds: level-triggered streams

`RequestSyntheticADSHoldPress`/`Release` (for Hold Aim and the simulated reload) are a pair **separate from**
`RequestSyntheticADSPress`: that one's consumer sets `s_awaitingHoldRestoreRelease`, which would auto-release
a held toggle within a frame. The hold pair never touches `s_awaitingHoldRestoreRelease`/
`s_holdRestoreTimeoutFrames`.

**A sustained hold must be a sustained stream of events, not a press/release pair.** The first version
injected a one-shot press then a one-shot release and behaved like a toggle (on → ADS permanently; off →
nothing; on again while aiming → exits). `s_holdAimEngaged` (`std::atomic<bool>`, written from the menu
thread) is now level-triggered and re-read every frame: while true a fresh synthetic press is injected every
frame (like a real hold's continuous stream); when false, release frames continue for
`kAdsReleaseDebounceFrames + 2` frames (`s_holdAimReleaseFramesRemaining`, game-thread only) so receiving-end
debounce sees enough zero reads. A discrete pair works for `RequestSyntheticADSPress()` only because real
player input is already sustaining the hold: it just nudges past a glitch.

## One-shot synthetic inputs (all Ghidra-confirmed handlers)

| Request | Handler / event | Edge |
|---|---|---|
| `RequestSyntheticSneakToggle` | `SneakHandler`, `"Sneak"`, `DoAction(…, 0x30, 2)` | RELEASE (`value=0`) |
| `RequestSyntheticJumpPress` | `JumpHandler::OnButtonEvent` 0x140f49670, `"Jump"` → `Actor::Jump()` | fresh PRESS (`value != 0 && heldDownSecs == 0`) |
| `RequestSyntheticFirePress` | `AttackBlockHandler::OnButtonEvent`, `"PrimaryAttack"` | press then unconditional next-frame release |
| `RequestSyntheticReadyWeaponPress` | `ReadyWeaponHandler::OnButtonEvent` 0x140f49d80, `"ReadyWeapon"` | press+release (reload / draw / sheathe by state and hold time) |

Sneak and Jump are stateless single-edge (one event, no follow-up). Real-world uses: `StanceTransitions.md`
(Hold Crouch), `FatigueSystem.md` (Trigger Jump), `ClipSpeed.md` (Chambering/Draw simulate),
`ReloadADSHold.md` (simulated reload). Never synthesize a `"ReadyWeapon"` press outside a caller that has
validated the weapon state (the handler is overloaded: it also drives activation/grab/pickup). Several
synthetic events *can* chain in one frame (below); a `-1` `idCode` on these keyboard-device events is
deliberate, so hotkey matchers must not treat -1 as a match (see `CQBAiming.md`).

## Event ordering (one release slot per frame)

Only the synthetic *release* slot is single per frame (WaterRaise cancel or hold-restore). Every other
injection prepends onto the queue head, so several can chain in one frame: the reload-resume press links to
that release, then Hold Aim, Sneak, Jump, Fire and ReadyWeapon each stack on top, in that order. There is no
priority logic beyond this ordering.
