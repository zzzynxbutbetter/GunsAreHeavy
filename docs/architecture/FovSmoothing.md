# FovSmoothing (`src/FovSmoothing.h`, `src/FovSmoothing.cpp`)

Critically damped spring driving `RE::PlayerCamera::fovAdjustCurrent`/`fovAdjustTarget` toward the engine's
own target, replacing vanilla's `fovAdjustPerSec` ramp so FOV zoom settles on the ADS position/rotation
spring's timeline.

## Edge-detected target

Both `fovAdjustCurrent` and `fovAdjustTarget` are parked at our smoothed value every frame, so
`cam->fovAdjustTarget` mostly reads back last frame's write; treating it as "the target" would be
self-referential and stall. `s_trueTarget` updates only when the raw field differs from `s_lastParkedFov`
(vanilla reacted to a real event: ADS/VATS/Pip-Boy…), including `ReloadADSHold`'s forced
`sightedStateExit`, so FOV relaxes to natural during the hold as it would with the mod disabled.

**Both fields are parked** because vanilla's `fovAdjustPerSec` ramp keeps running whatever we do to
`fovAdjustCurrent` alone; an untouched target let vanilla keep chasing the real target and periodically
re-snap our value. With current == target vanilla's ramp has nothing to do. `adjustFOV` is forced true so
the engine re-derives the frustum from `fovAdjustCurrent` every frame.

## Hipfire FOV baseline

CQB's "1x zoom" override needs an "unzoomed" reference. `RE::PlayerCamera::firstPersonFOV` gave garbage
in-game (wrong offset/layout or unpopulated), so it's captured from `cam->fovAdjustTarget` while genuinely
hipfire. Since that field is parked at our smoothed value, it's usually last frame's `s_currentFov`, so right
after ADS exit the baseline follows the settling FOV until the spring lands (no visible effect; left as is).

**Capture requires 2 consecutive non-ADS frames.** `RaiseSuppression::IsADSActive()` flips false
synchronously at `sightedStateExit` but vanilla's `fovAdjustTarget` hasn't caught up for that frame and
still reads the just-exited (possibly scoped) value. Capturing on that frame (e.g. an ADS-reload's forced
exit) clobbered the baseline for the session. The reload-continuation path re-arms
`RaiseSuppression::SetADS(true)` one deferred task-frame later, so two false frames reject the blip at the
cost of one frame of latency (same "gap-frame" pattern as `ReloadADSHold.cpp`'s aim-speed-ratio capture).

## Tunables

- `kEnabled` and the 4 spring fields are read live (no `InertiaUpdate::SpringParams` push; unlike
  `TransitionTuning::ADS/Stance`, nothing needs the whole struct). `kSpringMaxSpeed` is range 1–1000 with
  default 600 (the template's "1-100 (600)" was a range typo, confirmed).
- **Hold Aim (Test Zoom)** (`kSimHoldAim`) reuses `TransitionTuning::ADS::EngageHoldAim`.
  `InputBlockHooks::s_holdAimEngaged` is a single absolute flag, not ref-counted, so
  `ReleaseFovSmoothingHoldAimIfActive` (popout/page-close net) calls `EngageHoldAim(false)` only when
  `TransitionTuning::ADS::kSimHoldAim.value` isn't also true. The two toggles are otherwise independent and
  don't mirror each other's displayed state.
