# RaiseSuppression (`src/RaiseSuppression.h`, `src/RaiseSuppression.cpp`)

Shared timers (fire/melee, movement reversal, crouch start) plus the ADS/sprint/hard-lowered flags the
lowering systems read to decide when to snap the weapon back up.

- **No master switch.** It's a shared gate (read by Proximity/Speed/Crouch lowering, Pitch Leveling,
  InstabilityLayer and others), so the page has no `Enabled` toggle. The movement-reversal thresholds
  (0.5 pure-axis magnitude, 0.2 cross-axis tolerance, -0.1 sign-flip product) stay hardcoded: arbitrary,
  empirically playtested, no deeper rationale to recover.
- **`kReversalSuppressDuration` is shared with crouch-start suppression** (the code already reused it); the
  tooltip says so instead of adding a tunable.
- **No safety clamps:** the durations only seed countdown timers and the window is compared to elapsed time.

## Simulate buttons

They start the same timers the real triggers do (`TriggerFastRaise`, `SimulateCrouchRaise`) and are grayed
unless a simulation that actually READS that timer is on in another tab:

- **Fire Suppression** requires Proximity-based Lowering's Wall/NPC Proximity (ProximityLower reads only the
  fire timer), Pitch Leveling's Max Upward/Downward sims, any Crouch Raise requisite, or Button-Toggled
  Lowering's `kSimToggleLowering`.
- **Crouch Raise** requires Pitch Leveling's sims or Speed-based Lowering's `kSimSpeedLowering`.
- **`CrouchLower`'s own simulation is deliberately not a requisite:** it bypasses every suppression gate, so
  neither button would visibly do anything.
- Reader audit: `SpeedLower` reads `IsSuppressed()` AND `IsFastRaiseTriggered()` (fire, reversal, crouch
  timers); `RelaxedLower` reads only `IsFireSuppressActive()` (it resets its pose); `InstabilityLayer` reads
  the fire timer only as a gate on its world-camera weighting (`fireGated`), indirect, so not a requisite.
  Re-audit this when a new reader appears.
- **No Simulate Movement Reversal button:** configuring happens while stationary and counterstrafing with the
  menu closed is trivial; `kReversalSuppressDuration` carries an info Notice instead.
- **Disabled-state tooltips** (shared infra): `Entry::descriptionWhenDisabled`/
  `ActionSpec::descriptionWhenDisabled` give a grayed entry its own tooltip (what must be on first). ImGui
  reports a disabled widget as not-hovered, so the adapter passes `AllowWhenDisabled` to `IsItemHovered` for
  entries that set one (previously no disabled entry showed any tooltip).
