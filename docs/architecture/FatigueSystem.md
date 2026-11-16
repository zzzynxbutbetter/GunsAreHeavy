# FatigueSystem (`src/FatigueSystem.h`, `src/FatigueSystem.cpp`)

## AP drain/regen state machine while ADS

Four states, standing/crouching × stationary/moving (assuming `kStationaryADSDrain` = 0, its
default; any non-zero value adds constant drain while ADS so `DrainAP()` never takes the
freeze/regen branch, which only runs when total drain ≤ 0):

- **Standing, stationary:** AP frozen. Each frame the system counteracts vanilla regen by latching
  the AP on entry and draining back any upward delta. (Vanilla FO4 does not suppress AP regen during
  ADS on its own; this is the only thing stopping it.)
- **Standing, moving:** drain scales linearly with speed (`kMovementDrainRate` at reference run speed).
- **Crouching (`kCrouchFatigueRateFrac` = 0.50, on both drain and regen):** stationary regenerates
  at 50% of the player's true live vanilla rate (`restoreAPRate` actor value, so it includes Agility/
  perks); moving drain is halved. The freeze latch advances by the applied regen each frame so the
  next frame doesn't read the mod's own regen as a vanilla delta to fight.

**Regen isn't delta-tracked.** Passing through a fraction of vanilla's per-frame regen delta failed
because vanilla applies a post-sprint delay and near-full-AP slowdown that often makes the delta
imperceptible. Instead compute a fixed fraction of the true rate and apply it every frame.

## Fatigue signals: one shaping layer, consumers own their fractions

Every shared signal in this codebase (`WeightScaling` lerps, `SpecialScaling` lerps, `MovementScaling`
factors, and now `FatigueSystem`) returns a **raw, unshaped 0..1** value; each consumer's own
`k*FatiguePenaltyFrac` applies `1 - frac*(1-x)`. Do not bake a max-penalty into a shared getter.

- `GetControlFactor()` returns the raw AP-depletion power curve (still shaped by the END-dependent
  `controlPower`). `kControlPenaltyFrac_Max`/`kSpringControlPenaltyFrac_Max` were removed: they applied
  a second shaping layer that compounded with each consumer's own fraction (e.g. the old
  `GetSpringControlFactor()` could never fall below 0.20 however a downstream fraction was tuned). The
  ~9 consumers (`InertiaUpdate` ADS/Stance/Recoil, `Flinch`/explosion, `CrouchLower`, `CQBAiming`,
  `JumpImpulse`, `LookInertia`, `RelaxedLower`, `SpeedLower`) now each solely own "how much does
  fatigue reduce MY stiffness". Local variables are named `fatigueFactor`/`fatigueFactorEff` (old
  `fK`/`fKSpring*` names implied two distinct things).
- **`GetSpringControlFactor()` was deleted**, not kept as an alias: once both constants were gone it
  returned the same value as `GetControlFactor()`. Two names for one value is redundant surface.
- **`GetStabilityFactor()` and `kStabilityOnsetCurveExp` were removed**: with a linear sway-onset curve
  `stabilityRatio` collapses to exactly `apRatio`, so the 4 consumers (`AdrenalineJitter`,
  `FatigueOscillator`, `ProcRecoil`, `WetShiver`) read `GetAPRatio()` directly. In
  `FatigueOscillator::Tick()` the Core `apRatio` (gated by Calm/Exhausted simulate toggles) already
  existed in the same scope; consumers use named, simulate-isolated `apRatio` locals. **General rule:**
  when simplifying a curve collapses two getters into one, delete the duplicate, repoint every caller
  and remove the redundant debug rows (overlay "Spring Ctrl Fact"/"Stability Factor" rows were removed).
- Gameplay-feel note: removing the extra layer made every consumer's effective fatigue floor generally
  less aggressive; re-tune across all ~9 consumers.

## Drain scaling and simulate toggles

- "ADS" group has **no hold-style simulate** (exercising AP drain needs the player to move in ADS).
  Weapon Weight, Full Armor Weight, Endurance and Crouch bonus/penalty each get a ground-truth-isolated
  Simulate toggle wired into `GetDrainScale()` (a genuinely isolated function). Crouch isn't in
  `GetDrainScale()`'s formula (a separate multiplicative term in `EffectiveDrainRate()` via
  `ComputeCrouchDrainMult()`) but joins the same "any simulate active" pool through the shared
  `AnyDrainScalingSim()`. The Crouch simulate is deliberately **not** applied to `DrainAP()`'s regen
  branch: regen runs in a mutually exclusive code path (stationary freeze) and already used
  `kCrouchFatigueRateFrac` from real state only.
- `GetDrainScale()` is independent of `s_adsActive`, so its isolated preview is always visible in the
  overlay (`DebugData::drainScale`, `crouchDrainMult`) regardless of actual ADS+movement;
  `EffectiveDrainRate()` stays real-state-gated (0 unless ADS and moving). `GetDrainScale()` also feeds
  jump AP cost (`kBaseJumpAPCost * GetDrainScale()`), so a simulate toggle previews both: consistent
  with every shared-driver simulate toggle (see `AdrenalineJitter.md`), not a leak.

## Jumping

- **`GetTrueBaseJumpHeight` reads the GMST, not `charController->jumpHeight`.** The engine's
  `bhkCharacterController::Jump` writes `controllerScale * height * kHavokUnitsPerGameUnit` into
  `jumpHeight`, and `Actor::Jump`'s normal player path sets `height = fJumpHeightMin` for a non-swimming
  jump with no jump-height AV. `jumpHeight` is an uninitialized placeholder until `Jump()` has fired
  once; the GMST stays correct if an MCM/settings mod changes it at runtime.
- Weight penalty is split into `kJumpHeightPenaltyFrac_Weapon`/`_Armor`, multiplied (`weaponMult *
  armorMult`), mirroring `kDrainWeaponPenaltyFrac_Heavy`/`kDrainArmorPenaltyFrac_Heavy` naming (the
  old single term averaged weapon and armor lerps). Also: `kJumpHeightPenaltyFrac_Fatigue` (shapes
  `kJumpHeightFatigueCurveExp`), Power Armor bonus `(1 + frac)` (`kJumpHeightBonusFrac_PowerArmor`) and
  Combat Pressure penalty `1 - frac * Flinch::GetCombatPressure()`
  (`kJumpHeightPenaltyFrac_CombatPressure`; `FatigueSystem.cpp` includes `Flinch.h`). The group's
  `anySim` isolation pool has 8 members (weapon, armor, fatigue, strength, speed, power armor, leg
  condition, combat pressure). `DebugData`: `weaponMult`, `armorMult`, `powerArmorMult`,
  `combatPressureMult`.
- **"Trigger Jump" (`kSimTriggerJump`) injects a REAL synthetic jump.** `JumpHandler::OnButtonEvent`
  (0x140f49670) listens for `strUserEvent == "Jump"` and calls `Actor::Jump()` on a FRESH press only
  (`value != 0.0 && heldDownSecs == 0.0`): stateless, single-edge, fires on the PRESS edge (`value=1.0`;
  Sneak fires on RELEASE) so no follow-up release. `InputBlockHooks::RequestSyntheticJumpPress()`/
  `FillSyntheticJumpEvent()` follow the one-shot precedent; `FatigueSystem::TriggerSyntheticJump()` is
  the button's `.invoke` (forward-declared in the header like `AdrenalineJitter::OnFire()`). No
  hold-release safety net is needed: one-shot, no held state.

## Overlay gotcha

A bare `GAHTunable` passed to a C vararg (`ImGui::BulletText`) needs `static_cast<float>(...)`;
brace-init-list contexts (e.g. `DrawCurveGrid`) don't. Use `&k.value` for `ImGui::Checkbox`. See
`TunableRegistry.md`.
