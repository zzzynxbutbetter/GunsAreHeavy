# PoseGuard (`src/PoseGuard.h`, `src/PoseGuard.cpp`)

Keeps a broken value (NaN, infinity or absurd) from staying in the camera, FOV or pose, and records it for bug
reports. Added for a report of a raised gun and stuck white screen that survives save loads. **Hypothesis,
unconfirmed:** that report is a latched invalid value. The guard has not fired or been tested in-game.

## Where it checks

| Source | Check site | On failure |
|---|---|---|
| Engine camera (before mod) | `CameraHooks` `GuardViewmodelCamera` | nothing to restore; report only |
| Camera | same | the engine's pose is put back |
| Stance proxy | `HookedRunActorUpdates` | proxy set to identity, stance negation re-learned |
| Procedural pose | after `GetProceduralTransform` | zero/identity |
| FOV | `FovSmoothing` (camera values and spring) | camera FOV adjust zeroed, spring re-seeded |

The camera FOV check runs before `FovSmoothing::kEnabled`: the value lives in the engine's `PlayerCamera`, so
turning the feature off would otherwise strand it, and `Reset` would read it back.

Bounds are in `MotionLimits.h`, far above configurable motion (see `MotionRejectionLimits.md`).

## Recovery and logging

- Any failure queues `InertiaUpdate::RequestFullReset()`, at most once a second so a persistent bad input can't
  reset every frame.
- `kPostLoadGame` also queues a full reset: pose state used to carry across save loads.
- `kDiagnosticLogging` (Miscellaneous page, off by default) gates **logging only**, so end users' logs stay
  small. Each source logs once per save load.
- With it on, **Reset Mod Systems** first writes a `[Snapshot]` block. This catches values that are wrong but
  finite and in bounds, which no automatic check sees.
