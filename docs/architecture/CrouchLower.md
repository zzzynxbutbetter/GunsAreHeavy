# CrouchLower (`src/CrouchLower.h`, `src/CrouchLower.cpp`)

A crouch-gated pose offset (translate + roll/pitch/yaw) blended in via a critically-damped spring
(`s_crouchFactor`), with a "fast" stiffness used for a suppression-recovery snap. Shares its lowering
spring shape with `SpeedLower`/`RelaxedLower`; see `MathUtils.md` (`PenaltyMult`/`BonusMult`/
`ConditionalBonusMult`) for the spring-K composition convention. Menu tab name is literally
**"Crouch-based Lowering"** (every `.section` string and page-name literal); the C++ identifiers keep
`CrouchLower`. Don't assume a feature's C++ name is its tab name: confirm before shipping a page.

## Firing-suppression tunable polarity

`kIgnoreRaiseSuppression`'s identifier and INI key are unchanged but its **meaning is flipped**:
relabeled "Use Firing Suppression", default `false`. `true` now means fire suppression neutralizes the
pose too (previously `true` meant "ignore it"). The default flips in lockstep so a fresh install behaves
the same; every read site (`Tick()` suppression ternary, fast-raise gate, `GetDebugData()`) was flipped.
Grep this file for "flipped" before touching either branch: the name no longer hints at its polarity.

## Simulate toggles

- **They force the pose without a real crouch**: `Tick()`/`GetDebugData()` short-circuit `target` to
  `1.0f`/`0.0f`, bypassing `MovementScaling::IsCrouching()` and every gate. (CQB's/`TransitionTuning`'s
  equivalents inject real synthetic input instead.) Safe because crouching needs no "release on menu
  close".
- **Dual toggles, mirrored** (`kSimCrouchPoseNormal`/`kSimCrouchPoseFast`, `SyncSimCrouchPose(a_value,
  a_fromFast)`, called from each `onChanged` and every Scaling sim toggle). They preview the pose-ENABLE
  transition (Normal spring) and DISABLE transition (Fast spring, the suppression-recovery snap)
  independently. A Core group's simulate control(s) are declared immediately after the master switch
  (declaration order is display order).
- **A synced pair can't encode which toggle was touched.** Both always land on the same value, so a
  level condition like `simActive = Normal || Fast` loses that information as soon as both settle equal
  (turning one OFF leaves both false → `simActive` false → the chosen spring is never applied).
  `SyncSimCrouchPose` instead writes `s_fastRaiseActive` **directly as an edge event**, as if a real
  fast-raise trigger had fired. The real detection branch (`RaiseSuppression::IsFastRaiseTriggered()`)
  is gated `!simActive` so it can't stomp a simulate choice.
- **Reset condition needs both signals.** The settle reset `if (s_crouchFactor <= 0.01f &&
  target <= 0.01f) s_fastRaiseActive = false;` was written for the real path, where the flag is only set
  from `s_crouchFactor > 0.05f`. A simulated ENABLE starts from `crouchFactor ≈ 0`, so the reset clobbered
  the just-latched flag the same tick (silently using the Normal spring), while DISABLE (starts at 1.0)
  was unaffected: an asymmetry that looked like one broken direction of one toggle. Requiring `target`
  also near 0 means "at rest AND supposed to be at rest". **Lesson:** when reusing a reset condition for
  a new caller, re-derive what invariant it was relying on.
- Scaling ground-truth isolation matches `CQBAiming` (`ComputeEffectiveSpringK` forces non-simulated
  terms neutral). No `crouchMult` term: this feature *is* the crouch pose.
- `kDampingRatio` default is 1.2 (deliberate retune matching CQBAiming's zeta).
- The overlay's Crouch Lower panel is a read-only inspector (`GetDebugData()`); `kEnabled` is bound via
  `&CrouchLower::kEnabled.value`.

## New page checklist

Converting constants to `GAHTunable` does **not** add a menu page: pages are hand-registered, not
discovered. Missing registration means the page never appears even though every tunable exists. See
`MenuFrameworkIntegration.md`: a `Render<X>Page()` wrapper plus an `AddSectionItem` call using the exact
`.section` string.
