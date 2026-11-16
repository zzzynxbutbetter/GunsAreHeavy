# ADSTransitions (`src/TransitionTuning.h`, `src/TransitionTuning.cpp`)

`TransitionTuning::ADS` tunables: the ADS follower spring's K-scaling, spring params and Hold Aim test
motion. See `StanceTransitions.md` for the sibling. Shared infrastructure: `TunableRegistry.md`,
`MenuFrameworkIntegration.md`.

## Scaling

- `GetEffectiveKScale`'s `kADS`/`kADS_Rot` case combines weapon weight and arm-armor weight as two
  independent multipliers (not one folded lerp). The arm-armor side was a bare literal `0.6f` in
  `Lerp(1.0f, 0.6f, armLerp)`; it is now `kArmWeightPenaltyFrac` (`Lerp(1.0f, 1.0f - frac, armLerp)`). No
  curve exponent for arm weight: the weapon side has `kWeaponWeightCurveExp` because weapon weight varies
  far more across the item roster.
- Four further Scaling terms (`kMoveSpeedPenaltyFrac`, `kCrouchBonusFrac`, `kPowerArmorBonusFrac`,
  `kCombatPressurePenaltyFrac`) live in `GetEffectiveKScale`'s ADS case and its overlay duplicate
  `GetADSScaleData()`, reusing the `kRecoil_*` accessors (`MovementScaling::GetSpeedFactor()/
  GetCrouchBlend()`, `SpecialScaling::IsInPowerArmor()`, `Flinch::GetCombatPressure()`). Movement/Combat
  Pressure are penalties (`MathUtils::LinearPenaltyKMult`); Crouch/Power Armor are bonuses
  (`1.0f + frac * ...`).
- **Ground-truth isolation** is the `AdrenalineJitter` design (see its file). Both `GetEffectiveKScale`'s
  ADS case and `GetADSScaleData()` compute `anyScalingSim` over the nine Scaling toggles. Neutrals:
  `weaponLerp`/`armLerp`/`strLerp`/`speedFactor`/`crouchBlend`/`combatPressure` at `0.0`,
  `inPowerArmor` false, **`fKSpring` and `armCond` at `1.0`** (`1 - frac*(1 - input)`).

## `kEnabled`

The master switch gates the two `TickSpring` calls in `InertiaUpdate::DoUpdate` for `kADS`/`kADS_Rot`.
When off (and no simulate bypass) the springs aren't ticked **and `s_adsState`/`s_adsRotState` are
`Reset()` every frame**: skipping the tick alone would freeze whatever offset/velocity existed at the
moment of disabling (mid-recoil-settle) as a stuck pose. Real ADS aiming is untouched; only the
spring-driven settle/follower layer is gated. Bypass is `kEnabled.value || kSimHoldAim.value`: every
Scaling sim toggle forces `kSimHoldAim.value = true`, so checking `kSimHoldAim` alone covers them all.

## Spring params are cached, not read fresh

Unlike tunables read through `operator T()` at use, `AnimEventHook::ConfigureSprings()` pushes the 8
spring-param tunables (translation/rotation × stiffness/dampingMult/maxOffset/maxSpeed) into
`InertiaUpdate` **once** via `SetSpringParams`; `DoUpdate()`'s per-frame `TickSpring` reads that copy.
So each one's `.onChanged` must rebuild the whole `SpringParams` from all four siblings
(`BuildSpringParams()`/`BuildSpringRotParams()`) and re-push it; writing one scalar silently does nothing.
`kSpringRotMaxOffsetDenom` (8.0) is a **denominator**: `.maxOffset = MathUtils::PI /
kSpringRotMaxOffsetDenom.value` at push time (hardMin 0.01, see `TunableRegistry.md`).

## Hold Aim (Test Motion)

Not MagnaScopes' mechanism (`player->SetInIronSightsImpl(true/false)` plus a vanilla sighted idle).
GunsAreHeavy uses `InputBlockHooks`' synthetic-input-queue splice (`RequestSyntheticADSHoldPress`/
`Release`, see `InputBlockHooks.md`), which drives the *real* engine input pipeline, so every ADS
consumer (`RaiseSuppression`, `FatigueSystem`, `ProximityBrace`, `CQBAiming`,
`CameraHooks::IsADSTracking()`, and these springs via `AnimEventHook`'s real `sightedStateEnter/Exit`)
reacts as to genuine aiming, with no parallel fake-ADS flag. Each Scaling sim toggle's `.onChanged`
forces its input to maximum **and** engages Hold Aim (`kSimHoldAim.value = true; EngageHoldAim(true);`).

DearModdingUI's checkbox silently failed to engage Hold Aim even though this codebase's code ran
identically (the divergence was in its closed-source host); that was the deciding case for dropping
DearModdingUI support (see `MenuFrameworkIntegration.md`).

### Safety net

Forced aim auto-releases whenever the ADS Transitions UI disappears while `kSimHoldAim` is on: popout
Close button, unchecking "Open in popout window", whole panel closing (`kCloseMenu`, covering Hold Aim
toggled in the main page with no popout), and another page taking the shared popout.
`ReleaseHoldAimIfActive()` in `F4SEMenuFrameworkIntegration.cpp`, fired via the optional trailing
`std::function<void()> a_onClose` on `RenderOpenPopoutToggle` (default `nullptr`; `RenderSharedPopout`
fires it on close).

- **`kCloseMenu` skips a page's release while the open popout is showing that page.** Opening the popout
  closes the main panel (`RequestCloseMainPanel()` → `kCloseMenu`); without the check Hold Aim set
  in-panel was released just by moving the page to the popout.
- `ReleaseHoldAimIfActive()` leaves the synthetic ADS engaged while FOV Smoothing's own Hold Aim is on
  (mirrors `ReleaseFovSmoothingHoldAimIfActive()`).
