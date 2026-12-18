# Misc (`src/Misc.h`)

The "Miscellaneous" menu page: home for menu-system functionality that belongs to no one feature's tab.
Header-only (like `SharedTuning.h`): a single `GAHActionButton`, no `.cpp`, `#include`d from `main.cpp` so
its self-registration links in.

## "Disable All Simulation Toggles": a generic registry sweep

Ensures a player can't carry a simulate/test toggle into normal play. Implemented as a **generic sweep**, not
a hardcoded list, so a future feature's toggles are covered the moment they're declared:

```cpp
for (entry : Registry::Get().All())
    if (entry.transient && entry.kind == kBool && entry.getNumeric() != 0) entry.setNumeric(0);
```

It goes through each entry's `setNumeric()` (not a raw `.value` write) so `onChanged` side effects fire: e.g.
resetting ADS Transitions' `kSimHoldAim` calls `EngageHoldAim(false)`, actually releasing the synthetic input
instead of just unchecking the box while still aimed. Transient non-bool entries (e.g. `kSimRankValue`) are
left alone (inert once their paired bool is off).

**It also calls `WetShiver::DryOff()`** after the sweep: Wet Shiver's rain/water sims drive the *real*
build-up envelopes (persisted in the co-save), so switching the toggles off would still leave the player
shivering until cooldown. The envelopes aren't a transient registry entry the sweep can reach, hence the
explicit call.

## "Reset Mod Systems": full runtime reset

Recovery for a corrupted fire deviation angle that sheathe/draw doesn't clear. Sheathe only runs
`ResetWeaponSprings()` (+ReloadADSHold/CQB), which keeps the stance spring and leaves several caches alone.
The button calls `InertiaUpdate::RequestFullReset()`, which only sets an atomic flag (the menu runs off the game
thread); `DoUpdate()` consumes it on the game thread and runs `PerformFullReset()`:

- `ResetSpring()` (every spring *including* stance, plus all feature `Reset()`s it already fans out to)
- `ReloadADSHold`, `CQBAiming`, `SprintTransition`, `SprintSpeedModulation`, `ProximityBrace`, `WeaponDrift`,
  `LeanPositioning` resets and `ProcRecoil::ResetAccumulation()`
- `CameraHooks::ResetTrackingState()`: neutral barrel-pose reference (`s_neutralWeaponRelRot`, which feeds the
  barrel pose deviation and so the deviation angle), ADS/frame baselines, stance rest
- `FireDeviationHook::Reset()`: cached per-shot deviation matrix, last fire frame, shot camera position

Tunables are untouched; this is not a reset-to-defaults. Which of these caches actually holds the corruption is
unknown. The reset itself is verified in-game to work as intended; what causes the distorted angles in the
first place is still undiagnosed (suspected: the captured neutral barrel pose).

`LimbPainOverride::kEnabled` also lives on this page; see `LimbPainOverride.md` for why it's not keyed
`"Enabled"`.
