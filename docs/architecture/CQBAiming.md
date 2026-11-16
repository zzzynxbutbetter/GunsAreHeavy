# CQBAiming (`src/CQBAiming.h`, `src/CQBAiming.cpp`)

A toggleable close-quarters aiming pose: a fixed 6DOF offset from the normal ADS pose, blended in
via a critically-damped spring (`s_factor`), plus an anchor-swap compensation mechanism (camComp)
that cancels the camera-position jump some weapons (especially scoped ones) have when entering ADS.

## camComp

Mirrors `ReloadADSHold.cpp`'s camComp: track camera-bone displacement (current vs. a captured
hipfire baseline) live only for a short blend window after CQB's ADS session begins, then freeze.
The camera-bone position isn't stance-invariant, so continuous diffing would leak crouch/lean/look
motion in as "anchor swap". camComp exists to capture the discrete, one-time ADS-anchor teleport.

- **Freeze the screen-space projection (`s_camCompScreen`), not the world vector.** The anchor
  offset is fixed relative to the rig (rotates *with* the view). Re-projecting a frozen world
  vector through the live render rotation let a depth-dominant displacement (a scoped weapon's
  swap is mostly forward) bleed into lateral/vertical axes as the view rotated. Project through
  the engage-time rotation instead.
- **Negation convention.** Stored negated (`s_camCompScreen = { -dispScreen.x, -y, -z }`):
  `GetNodeContribution`'s translate is the offset applied to the camera, which must be the
  negation of the measured drift to cancel it (same `transDev → appliedTrans` as
  `ReloadADSHold::Update()`). Dropping it pushed the viewmodel further off-center.
- **Re-arm on the not-ADS→ADS edge of `a_isADSActive`, not CQB's toggle.** Keying to CQB's own
  edge let off/on within one ADS hold resample a different-stance camera position as a fresh
  anchor swap. Tracking runs on `a_isADSActive` so it finishes even if CQB is toggled on late;
  `GetNodeContribution` gates the visual effect behind CQB's pose factor.
- **Stance transition mid-tracking: commit immediately, never pause-and-resume**
  (`CameraHooks::IsStanceTransitionActive()`). Resuming after the transition reads the entire
  stance-height change as anchor swap (the stance-negation follower relaxes to 0, so the position
  reflects the *new* stance while the baseline is the old one). The same check applies at start: a
  transition already active on the first ADS frame freezes at once without sampling. The re-arm
  doesn't clear `s_camCompScreen`, so that freeze holds the previous hold's value. Known accepted
  limitation: toggling CQB before the ~0.25s ADS transition completes gives the wrong pose.
- **Hipfire baseline settle timer.** `s_hipfireCamPos` is recaptured only after
  `kCamCompHipfireSettleSec` (0.3s) of continuous not-ADS (cf. `FovSmoothing`'s 2-frame gate): the
  camera bone is still visibly moving through the ADS-exit blend, and a short gate resynced the
  baseline to the moving pose, jolting on exit.

## Spring stiffness scaling

`ComputeEffectiveSpringK` scales the pose spring's base K by the same signals as
`RelaxedLower::GetStiffnessAndDamping` / `ClipSpeed::ComputeRampWindowFromInputs` (weight, speed,
fatigue, arm condition, Strength, crouch, combat pressure, power armor). One shared implementation
for `Tick()` and `GetDebugData()`, since CQB has one spring state.

## Tunables

- **Read live, no cached `Params` struct.** `Tick()`/`GetNodeContribution()`/`GetDebugData()` read
  `kSpringK`/`kDampingRatio`/`kPoseRollAngleDeg`/`kTranslateX…` directly so a menu edit shows next
  frame with no `SetParams()`-style push. The `Params`/`kDefaults`/`GetParams` API and the
  overlay's "Tuning" panel were deleted (the menu page covers every field; same precedent as
  `AdrenalineJitter`/`TransitionTuning`).
- **"Simulate Toggle CQB Aim Pose" sets `s_desiredOn` directly** (`SetSimulatedActive(bool)`), not
  the real hotkey's flip, so the checkbox can't desync from its displayed state. Turning it on
  issues a **one-shot** `InputBlockHooks::RequestSyntheticADSPress()` if not already ADSing (a
  single synthetic press lands in a genuinely-aiming `gunState` that self-sustains; the mod
  releases the synthetic button itself). Turning it off never exits ADS. Hence no
  `ReleaseCQBSimPoseIfActive` menu-close safety net (that exists for continuously-reasserted
  overrides like Hold Aim/Crouch): the one-shot resolves within frames, and `s_desiredOn = true` is
  a legitimate persistent state identical to the real hotkey. Each Scaling simulate toggle's
  `onChanged` also calls it so its effect is immediately visible.
- Menu widget for the hotkey: see "Hotkey binding" below.

## Hotkey binding (`Kind::kKey` / `kModifier`; shared via `HotkeyBinding.h`)

- **Capture widget** mirrors MagnaScopes' real implementation, commit `98a51fc` ("Vision hotkeys:
  capture-to-bind, mouse buttons, modifier families") on its `origin/magnascope` branch, which was
  never merged to `master` and so was missing from the vendored checkout. **Lesson:** when a
  referenced feature isn't in a vendored copy, run `git branch -a` / `git log --all` on it before
  concluding it doesn't exist.
  - `VkKeyDisplayName`: `GetKeyNameTextA` off the active layout (scan code via `MapVirtualKeyA`,
    extended-key bit for the same fixed key set), fallback `kVkKeyNames[]` (`mainKey[]` verbatim,
    index 0 = "None"/-1), then `"Key 0x%02X"`.
  - State is `VkKeyCapture{ active, armPending, heldAtStart[256] }` per tunable key, in an
    `unordered_map` (scales to more `kKey` tunables with no new global). `ProcessVkKeyCapture`:
    `armPending` defers the `heldAtStart` snapshot to the first poll *after* the opening click, and
    a per-frame sweep clears a held flag once released, so a key held at capture start can still be
    bound after release+repress. Escape cancels, **Tab unbinds (-1)** (no separate Unbind button),
    clicking again while capturing cancels. Fixed width `{260, 0}` so the prompt doesn't resize the row.
  - `kHotkeyCode`'s `max` = `kMouseButtonCodeBase + 4` (260).
- **Unified code space** (`TunableRegistry::kMouseButtonCodeBase = 256`): stored value is a keyboard
  VK (0–0xFE) or `256 + n`, *n* = `RE::ButtonEvent::idCode` for `kMouse` (0 Left, 1 Right, 2 Middle,
  3 X1, 4 X2). **Inferred from `98a51fc`'s arithmetic, not Ghidra-confirmed in this codebase.**
  The dispatch path logs `CQBAiming: mouse hotkey fired, idCode={}` so a wrong assumption is
  diagnosable from the F4SE log. Left/Right stay uncapturable (they mean fire/ADS; binding would
  double-fire on every shot).
- **Modifier chords** (`Kind::kModifier`, `kHotkeyModifierCode`): stored as `kModifierNone` (-1) or
  the LEFT-side VK (`kModifierShiftVk`=160, `kModifierCtrlVk`=162, `kModifierAltVk`=164); dispatch
  accepts either side. **Checked live** via `GetAsyncKeyState` at the moment the main key's
  `JustPressed` fires (a deliberate simplification of `98a51fc`'s tracked event stream): needs no
  held-state tracking, ignores press order, and doesn't require widening `ShouldHandleEvent`'s
  filter.
- **One widget, whole chord.** The modifier is folded into the main capture button
  (`pairedModifierKey` on `Entry`/`TunableSpec<int>`; `RenderPage` skips any entry named as someone
  else's `pairedModifierKey`; the `kKey` case reads/writes both). `CurrentModifier()` uses generic
  `VK_SHIFT/CONTROL/MENU` (either side); modifiers are excluded from being captured *as* the main
  key (`IsModifierVk`). Button shows e.g. "Ctrl+X". Standalone `kModifier` Combo rendering is kept
  only as a fallback for a hypothetical unpaired tunable.
- **Default is unbound (-1)**: a shipped default can silently collide with a user's other binding.
  This exposed a bug: `RelaxedLower::FillSyntheticSneakReleaseEvent` and
  `InputBlockHooks::FillSyntheticReadyWeaponEvent` set `idCode = -1` on synthetic keyboard events,
  so an unbound `kHotkeyCode == -1` matched them and toggled the CQB pose whenever those fired.
  `HotkeyBinding::MatchesEvent` never matches -1. **Any `kKey` tunable that can default to -1 must
  guard `!= -1` before comparing `idCode`.**

## Scope IMAD (night vision) suppression

CQB keeps vanilla ADS open, so a scope's zoom-data IMAD (e.g. `zd_ScopeNightVision`, form 00094636)
stayed on. `UpdateScopeImod`/`ScaleZoomImodStrength` in `CQBAiming.cpp` handle it.

- **Where it lives.** Engine active-instance list (manager REL::ID 1194835, head at manager+0xA0,
  node = {instance, next}). Instance (from the ctor/`StartTransition` decompiles): +0x10 strength
  float, +0x24 flags, +0x28 `TESImageSpaceModifier*`, +0x30/+0x38 previous IMAD/strength
  (crossfade). Matched by editor-ID prefix `zd_`, a heuristic from the one scope observed; the
  trigger's origin was never identified. The vanilla `ScopeMenu` path (`ScopeMenu+0xF0`,
  `ScopeMenu::Func4`) does not apply (`GetMenu("ScopeMenu")` null, `BGSZoomData::isMod` null while
  active). Don't revive it.
- **Behavior.** Each tick strength = `original * (1 - pose factor)`, fading with the pose spring.
  Original is captured the first time an instance is seen (even with CQB off, so a mid-ADS toggle
  isn't mistaken for a fresh instance and cut) and restored once CQB is off and the blend is 1.
- **`held` latch pins strength at 0** when CQB is desired and the blend reaches ~0; when an instance
  first appears with CQB already desired (so ADS re-entry doesn't fade in); and at ADS exit with CQB
  desired (the blend may not have settled: exiting ~1s after toggling left blend ~0.02 and a
  visible exit animation). Dropped when CQB is released while ADS is up, so off→on fades again.
- **On ADS exit with the latch set, remove the instance** via `Stop(TESImageSpaceModifier*)`
  (REL::ID 217873), after the list walk (it unlinks nodes). The engine resets strength to 1.0 ~0.7s
  after ADS exit and plays its end animation regardless of our writes, so scaling alone can't hide
  it; removal is invisible since strength is already 0.
- **Tried and reverted:** `ImageSpaceModifierInstance::Stop(inst)` (REL::ID 1471580, sets flag
  0x10): cut instantly with no fade, still played the end animation, and re-entering ADS with CQB
  remembered re-triggered full strength.
