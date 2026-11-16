# SprintSpeedModulation (`src/SprintSpeedModulation.h`, `src/SprintSpeedModulation.cpp`)

Speed-modulated sprint onset: a ramp from running speed up to the vanilla sprint speed, with a scaling-driven
ramp time (weight, armor, fatigue, agility, crouch, power armor, leg condition, combat pressure). When the
sprint ends the modifier is removed at once and only the ramp progress decays (a quick re-sprint starts
partway up). It adds/removes a `kTemporary` modifier on the `speedMult` actor value.

- **`kSprintSpeedMult` (1.8) stays a plain `constexpr`:** the observed vanilla sprint multiplier the whole
  ramp is built around; deliberately not exposed.
- **No visual preview** (it changes real movement speed): `Update()` refreshes an info Notice on Base Ramp
  Time every 0.25 s with the ramp time the current stats produce ("Current ramp time: 1.35 s").
- **One isolation pool** (Scaling, 8 sim toggles): every other term in `GetRampTime()` reads neutral (lerps 0,
  AP/leg-condition factors 1, power armor off) and the toggled term is forced to its maximum. The isolation
  lives in `GetRampTime()` itself, so it applies to **real sprints** too: sprinting with the menu closed feels
  the isolated term and the info message reads the same value. No term is a movement term by design (the
  pre-sprint speed already seeds the ramp via the pre-warm).
- **Bounds:** `kRampCurveExp` `hardMin = 0.01` (pre-warm takes `pow(x, 1/exp)`); `kMinRampTime`
  `hardMin = 0.01` (floors the ramp time that `dt / rampTime` divides by). `kDecayWindow` needs none (code
  floors it at 0.05 s); the seconds terms need none (negative flips penalty to bonus; `kMinRampTime` floors).
- `std::max`/`std::min` calls that take a tunable (`kMinRampTime`, `kDecayWindow`) must read `.value`:
  template deduction can't see through `GAHTunable<T>`'s conversion.
