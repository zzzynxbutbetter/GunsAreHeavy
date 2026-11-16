# SprintTransition (`src/SprintTransition.h`, `src/SprintTransition.cpp`)

Entry/exit transition for the sprint pose: on sprint start the animation's weapon deviation is cancelled by a
Hill curve that fades out over a scaled window; on sprint end (or a jump while sprinting) the captured entry
offset settles back the same way. Groups: Entry, Entry Scaling, Exit, Exit Scaling (Enabled sits in Entry).

- **Curve exponent and window floor are tunable.** The old fixed exponent 5 is `kSprintEntry_Steepness`/
  `kSprintExit_Steepness` (defaults 4.25 / 2.0, `hardMin` 0.01). `HillBlend` uses the ratio form
  `1 / (1 + (K/t)^n)`, identical to `t^n / (K^n + t^n)` but overflow-safe at high exponents. The old
  `max(0.1, K)` is `kSprintEntry_MinWindow`/`kSprintExit_MinWindow` (0.10, `hardMin` 0.01): it keeps `K`
  positive so `pow(K/t, n)` can't go NaN.
- **Two isolation pools** (Entry Scaling, Exit Scaling): while any toggle in a pool is on, every other term in
  that window's `K` reads neutral and the toggled term is forced to its maximum. The isolation lives in
  `ReadEntryInputs()`/`ReadExitInputs()`, so it applies to **real sprints** too (test by sprinting with the
  menu closed); the overlay reads the same values. There is deliberately no simulation that moves the
  character.
- **Bounds:** `kSprint_MinBlend` hard 0..1 (`clamp(x, MinBlend, 1)` inverts above 1);
  `kSprintExit_FastSettleRate` `hardMin = 0` (`exitDt = dt * rate`, negative runs the timer backward). Window
  bases need none (`MinWindow` floors the total).
- Spike/teleport rejection limits are hardcoded, corrected for the mod's own stance displacement (see
  `MotionRejectionLimits.md`).
