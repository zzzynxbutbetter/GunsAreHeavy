# StanceTransitions (`src/TransitionTuning.h`, `src/TransitionTuning.cpp`)

`TransitionTuning::Stance` tunables. Unlike ADS's spike-and-settle seed model, the Stance spring
(`InertiaUpdate::SpringType::kStance`/`kStance_Rot`) is driven **continuously** every frame by
`CameraHooks.cpp`'s `InertiaUpdate::UpdateStanceFollower()`, fed live crouch/lean deltas from the
crouch-window state machine and body-lean offset. Shared infrastructure and sibling:
`ADSTransitions.md`, `TunableRegistry.md`.

## Parameter set

- Smaller than ADS's: no arm-condition term (stance is leg-driven). Uses
  `WeightScaling::GetTotalArmorWeightLerp()` (full-body armor, not arm-only), blended via
  `kFullArmorWeightPenaltyFrac` (0.60, formerly a bare `0.6f` literal).
- **`kWeaponWeightCurveExp` was removed** (not just un-exposed): it was an erroneous carry-over of the
  ADS/Recoil `pow(weaponLerp, exp)` shape. `weaponLerpEff` is used linearly in both the live K-scale case
  and its overlay duplicate; there is no `pow()` in the Stance K-scale path.
- **`kSpringMaxOffset` range is 1–200**, not the tab's usual 1–100: its pre-existing default is 150 (a
  runaway guard for combined crouch+lean travel: crouch ~40 + 60° lean ~52 ≈ 66, with headroom). Widened
  the range instead of silently lowering a live default.

## `kEnabled`

Gated inside `UpdateStanceFollower()` itself (Stance doesn't go through `TickSpring`): when off (and Hold
Crouch isn't bypassing it) both spring states are `Reset()` and zeroed output is returned, not skipped
(skipping would freeze a mid-motion offset). Stance's Scaling sim toggles only set
`kSimHoldCrouch.value = true` (bypassing `kEnabled`) and do **not** call `EngageHoldCrouch(true)`
(unlike ADS's, which engage Hold Aim).

## Hold Crouch (Test Motion)

ADS is a *held* input (so Hold Aim needs a continuous synthetic stream); **crouch is a toggle**. Finding
the real lever took three wrong attempts, all confirmed wrong in-game (no animation, no height change):

1. **Writing `player->stance = 1u/0u`.** `stance` is a packed bitfield on `ActorState` the engine's sneak
   logic *writes*; nothing downstream reads it as a command. It remains an accurate *read* of crouch state
   (the other consumers rely on it).
2. **`Actor::SetSneaking(bool)`** (`Actor.h:716`): a real virtual, still no crouch.
3. **`Actor::forceSneak`** (`Actor.h:554-555`, next to `forceRun`): same result.

**Real mechanism (Ghidra, `SneakHandler::ShouldHandleEvent`/`OnButtonEvent`):** the handler matches
`strUserEvent == "Sneak"` (camera guard: not VATS) and acts **only on the RELEASE edge**
(`value == 0.0 && heldDownSecs >= 0`), statelessly, calling `PlayerControls::DoAction(..., 0x30, 2)`;
none of `stance`/`SetSneaking`/`forceSneak` is on that path. So Hold Crouch needs exactly **one**
synthetic release-shaped event per toggle.

`InputBlockHooks::RequestSyntheticSneakToggle()` sets a one-shot `s_pendingSneakToggle` consumed via
`.exchange(false)` in `HookedPerformInputProcessing` and spliced by `FillSyntheticSneakReleaseEvent()`
(always `value=0.0f`, `strUserEvent="Sneak"`; no synthetic press variant needed).
`TransitionTuning::Stance::EngageHoldCrouch(bool)` requests the toggle **only when the real `stance`
differs from the requested one** (guards against flipping the wrong way). No per-frame reassertion
(removed from `InertiaUpdate::DoUpdate()`): a real toggle stays flipped in engine state, and
re-injecting each frame would spam it. It does not preview Uneducated Shooter's lean (crouch-only by
design; lean still contributes to the live spring when a lean mod is active).

### Safety net

`ReleaseHoldCrouchIfActive()` in `F4SEMenuFrameworkIntegration.cpp` mirrors `ReleaseHoldAimIfActive()`
(same three release paths and the skip while the popout shows this page; see `ADSTransitions.md`), even
though the mechanism differs, since a toggle left engaged with the UI gone is the same risk. Water Raise's
simulate toggle and FOV Smoothing's Hold Aim get the same skip.
