# FidgetSound (`src/FidgetSound.h`, `src/FidgetSound.cpp`)

Lower/raise settle sound and the `fidgetStart` anim-event trigger.

## Native sound call

`PlaySoundByFormID` calls `REL::ID(376497)` with a 12-byte `SoundHandle` passed by value (`id=0xFFFFFFFF` =
new handle, `unk04=0`, `flags=1`); signature confirmed against SimpleImpact-main's `src/main.cpp`.

## Trigger shape: one threshold, arm then fire

Every trigger is driven by exactly **one** threshold per site: arm (`wasMoving = true`) while *speed* is
above `a_threshold`, fire once (latched) the first tick speed is at/below that **same** threshold. Both
entry points end in `TriggerFidget()` (sends `fidgetStart`). There is no separate "moving" threshold: the
arm/fire edge already prevents chatter. A two-threshold (hysteresis) draft was rejected as redundant tuning
surface. Each site has one `kFidgetSettleSpeedThreshold`, not a pair.

Originally `UpdateLowerRaiseFidget` crossed a fixed *factor* percentage ("75% lowered") and five newer sites
each had their own trigger shape. Unified: "settling" is more precisely *speed near zero* than any one
system's offset/magnitude/factor convention. Direction-awareness (which sound, which latch) is now the only
difference between the entry points.

- `UpdateLowerRaiseFidget`/`FidgetState`: direction-aware (`a_isLowering` selects
  `PlayLowerSound()`/`PlayRaiseSound()` and `lowerFired`/`raiseFired`). Used by `CrouchLower`, `SpeedLower`,
  `RelaxedLower`. Each has its own `kFidgetSettleSpeedThreshold`; **do not merge into `SharedTuning`** (see
  that file). **Does not roll `kFidgetChance`**: it's a functional transition cue, not decorative.
- `TryTriggerSettleFidget`/`SettleFidgetState`: direction-agnostic, for `LeanPositioning`, `WeaponDrift`,
  `Flinch`, `LookInertia`, `ProximityLower`.

## Which speed drives the lower/raise cue

`CrouchLower`/`SpeedLower` have one lowering spring (`s_crouchFactor/Velocity`, `s_lowerFactor/Velocity`)
applied as a direct proportional pose, so its velocity *is* the on-screen rate of motion: feed it directly.

`RelaxedLower` has a **second** spring, `s_transOffset`/`s_rotOffset` (`s_transVelocity`/`s_rotVelocity`),
built by reprojecting the weapon's actual rendered screen-space pose against a snapshot from transition
start (including GunDown/GunUp's own animation). `s_lowerFactor`/`s_lowerVelocity` is only the internal 0→1
ramp, so it's redundant. The pose-lock spring settling to zero is the real "visibly at rest" signal:
`UpdateLowerRaiseFidget` is fed `std::sqrt(LenSq(s_transVelocity) + LenSq(s_rotVelocity))`: one settle
detector, not two. (An earlier second `TryTriggerSettleFidget` on that spring alongside an
`s_lowerVelocity`-driven call fired off the wrong signal and double-counted the motion.)

## Real velocity vs. numeric-diff pseudo-velocity

`TryTriggerSettleFidget` is agnostic to the speed source:

| Site | Speed source |
|---|---|
| `LookInertia` | Real spring velocity (`s_turnRot.velocity`/`s_pitchRot.velocity`, Conventional). **Bodycam numeric-diffs the combined yaw/pitch envelope magnitude**: its hold-envelope `.velocity` is force-zeroed during the fast EMA attack, which would misreport "settled" mid-attack. |
| `ProximityLower` | Real spring velocity (`s_lowerVelocity`); magnitude-based and direction-agnostic. |
| `LeanPositioning` | Numeric-diff of `s_factor` (`s_springVelocity` is force-zeroed by design: a direct readout of `GetSmoothedLeanRollRad()`, not an integrated spring). |
| `Flinch` | Numeric-diff of `InertiaUpdate::GetFlinchContribution`'s rotational magnitude (the springs live in `InertiaUpdate`, which exposes offset not velocity). |
| `WeaponDrift` | Numeric-diff of each axis's raw `TrapezoidWave` **before** the `s_blendFactor`/`s_adsFade` multiplier; diffing post-amplitude output reads every ADS-fade/blend-in as movement on all six axes. |

## `WeaponDrift` shared cooldown

It alone has six concurrent axes that can cross the threshold in the same short window and each roll a
fidget. One `s_fidgetCooldownTimer` (`kFidgetCooldown`, `WeaponDrift.h`) gates all six: once any axis fires,
the timer resets and other axes' calls are skipped (not evaluated, so their arm/settle latch doesn't
advance) until it elapses: a burst collapses into one fidget.

## `SharedTuning::kFidgetChance`

`TryTriggerSettleFidget` rolls this flat 0–1 probability on every settle edge across its five sites: the
single dial for how often fidgets fire, independent of each site's threshold. A failed roll still consumes
the edge (disarms) so it doesn't re-roll every frame.
