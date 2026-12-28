# GunsAreHeavy — Architecture & Design Rationale (index)

This is the *why* behind non-obvious design decisions in `src/`: rationale, invariants, sign/unit
conventions, and "we tried X and reverted it" history that doesn't belong in source comments meant for a
public modding audience. Source files keep short comments describing *what*/*how*; the *why* lives in
**one small file per feature under [`docs/architecture/`](docs/architecture/)**.

## How to use this

- **Source pointers still work.** `See ARCHITECTURE.md#Feature` in a comment means
  `docs/architecture/<Feature>.md`. Two aliases: `#Pistol-pose-override` →
  `PistolPoseOverride.md`, and "Known Gaps" → `KnownGaps.md`.
- **Read only the file for the feature you're touching** (plus the cross-cutting ones it links). Don't load
  the whole directory; each file is a few KB, the largest (`ClipSpeed`, `ViewmodelDoFShader`) ~17 KB.
- **Files record current state, not history.** Each holds invariants, conventions, empirically tuned
  constants, rejected approaches (what was tried, why it failed, why the current approach avoids it), real
  incidents worth not repeating, and open/unverified items. Session-by-session narrative ("round 2 fix",
  "converted on <date>") belongs in `git log`, not here. When you change a feature, update its file to the new
  current state rather than appending a changelog entry.
- **Status honesty:** anything marked "unverified", "hypothesis" or "not yet retested" has not been
  confirmed in-game. Don't promote it to "fixed" from reasoning alone; only a retest does.
- A feature with no file has no hidden rationale: its short inline comments are the whole story. Add a file
  when you make a genuinely non-obvious decision (see the project `CLAUDE.md`).

## Cross-cutting (read these first when they apply)

| File | Covers |
|---|---|
| [TunableRegistry](docs/architecture/TunableRegistry.md) | `GAHTunable` design, persistence, mirrors/pairs, **slider range vs. hard clamp and how to choose a bound** |
| [MenuFrameworkIntegration](docs/architecture/MenuFrameworkIntegration.md) | Menu adapter, page registration, widget-ID/layout rules, popout window + freeze investigation |
| [MathUtils](docs/architecture/MathUtils.md) | Matrix conventions, `OrbitAroundPivot` derivation, naming convention, shared spring helpers |
| [InertiaUpdate](docs/architecture/InertiaUpdate.md) | Spring hub; orbit-vs-legacy rotation paths; composition order; deviation matrix |
| [CameraHooks](docs/architecture/CameraHooks.md) | Viewmodel vs. world camera, stance proxy, composition, ADS-follower gates, muzzle tracking, sight-depth orbit pivot |
| [MotionRejectionLimits](docs/architecture/MotionRejectionLimits.md) | Hardcoded teleport/spike limits policy |
| [SharedTuning](docs/architecture/SharedTuning.md) | What may live in the shared tuning header |
| [KnownGaps](docs/architecture/KnownGaps.md) | Owner-confirmed gaps not derivable from code |

## Input, animation and event plumbing

| File | Covers |
|---|---|
| [AnimEventHook](docs/architecture/AnimEventHook.md) | Event dispatch, deferred teardown, ADS continuation, stuck-flag watchdog |
| [InputBlockHooks](docs/architecture/InputBlockHooks.md) | Input hook, synthetic-input rules (CTD), one-shot vs. sustained, handler table |
| [AnimGraphRE](docs/architecture/AnimGraphRE.md) | Havok behavior type port and provenance |
| [FireDeviationHook](docs/architecture/FireDeviationHook.md) | Projectile launch hook |
| [RaycastUtils](docs/architecture/RaycastUtils.md) | `bhkPickData` sourcing and reuse |

## Weapon handling: lowering, pose and stance

| File | Covers |
|---|---|
| [ADSTransitions](docs/architecture/ADSTransitions.md) · [StanceTransitions](docs/architecture/StanceTransitions.md) | ADS/stance follower springs, Hold Aim, Hold Crouch (real mechanism) |
| [CQBAiming](docs/architecture/CQBAiming.md) | CQB pose, camComp, hotkey capture, scope-IMAD suppression |
| [ReloadADSHold](docs/architecture/ReloadADSHold.md) | Reload-while-ADS hold, anchor-swap compensation, simulated reload |
| [ScopeBranchOverride](docs/architecture/ScopeBranchOverride.md) | Forces the scope's ADS model visible during the reload hold and chambering ("Use Black Scope Fix") |
| [ReloadBlurOverride](docs/architecture/ReloadBlurOverride.md) | Clears the Cinematic Reloads blur during ADS reloads only |
| [CrosshairHide](docs/architecture/CrosshairHide.md) | Hides the HUD crosshair during ADS reloads only |
| [RelaxedLower](docs/architecture/RelaxedLower.md) · [SpeedLower](docs/architecture/SpeedLower.md) · [CrouchLower](docs/architecture/CrouchLower.md) · [ProximityLower](docs/architecture/ProximityLower.md) · [WaterRaise](docs/architecture/WaterRaise.md) · [PitchLeveling](docs/architecture/PitchLeveling.md) · [PistolPoseOverride](docs/architecture/PistolPoseOverride.md) | Contextual lowering systems |
| [ProximityBrace](docs/architecture/ProximityBrace.md) · [RaiseSuppression](docs/architecture/RaiseSuppression.md) | Brace buffs; shared raise timers/flags |
| [SprintTransition](docs/architecture/SprintTransition.md) · [SprintSpeedModulation](docs/architecture/SprintSpeedModulation.md) · [StrafeRoll](docs/architecture/StrafeRoll.md) · [JumpImpulse](docs/architecture/JumpImpulse.md) · [LeanPositioning](docs/architecture/LeanPositioning.md) | Movement-driven pose |
| [ClipSpeed](docs/architecture/ClipSpeed.md) | Draw/sheathe/chamber/reload speed, dips, reversal, `CasingEjectGuard` |

## Motion, fatigue and reactive effects

| File | Covers |
|---|---|
| [LookInertia](docs/architecture/LookInertia.md) · [FovSmoothing](docs/architecture/FovSmoothing.md) | Look lag (Conventional/Bodycam), FOV spring |
| [FatigueSystem](docs/architecture/FatigueSystem.md) · [FatigueOscillator](docs/architecture/FatigueOscillator.md) · [InstabilityLayer](docs/architecture/InstabilityLayer.md) · [WeaponDrift](docs/architecture/WeaponDrift.md) | AP drain, idle sway, reactive wobble, drift |
| [Flinch](docs/architecture/Flinch.md) · [ProcRecoil](docs/architecture/ProcRecoil.md) · [AttachmentScaling](docs/architecture/AttachmentScaling.md) · [VignetteOverlay](docs/architecture/VignetteOverlay.md) | Suppression flinch, per-shot recoil, OMOD scaling, vignette |
| [AdrenalineJitter](docs/architecture/AdrenalineJitter.md) · [WetShiver](docs/architecture/WetShiver.md) · [LimbPainOverride](docs/architecture/LimbPainOverride.md) · [WeightScaling](docs/architecture/WeightScaling.md) | Jitter, shiver, MAIM painkiller mask, weight cache |
| [Fidgets](docs/architecture/Fidgets.md) · [FidgetSound](docs/architecture/FidgetSound.md) | Post-fire fidgets, settle sound/anim triggers |
| [ViewmodelDoFShader](docs/architecture/ViewmodelDoFShader.md) | Depth-of-field pipeline, masks, D3D11 hooking environment |
| [Misc](docs/architecture/Misc.md) | "Miscellaneous" page, Disable All Simulation Toggles |
| [PoseGuard](docs/architecture/PoseGuard.md) | Invalid-value checks, recovery, opt-in diagnostic logging and snapshot |
