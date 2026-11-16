# JumpImpulse (`src/JumpImpulse.h`, `src/JumpImpulse.cpp`)

A critically damped spring kicked on the jump takeoff edge (barrel dips and pitches on liftoff, settles
back), with one impulse-magnitude scaling group and one spring-stiffness scaling group fed by the usual
player-state contributors (weapon/arm-armor weight, Strength, AP, movement speed, power armor, arm condition,
combat pressure). **Crouch is deliberately excluded from both groups.**

- **Trigger Jump** (Core action button) reuses `FatigueSystem::TriggerSyntheticJump` directly (same mechanism
  as FatigueSystem's own button; see `FatigueSystem.md`).
- **Two fully independent 8-toggle isolation pools** (`ComputeMagnitudeInputs()`/`ComputeStiffnessInputs()`),
  like `InstabilityLayer`.
- **The two groups' "Fatigue Penalty" terms read different accessors, on purpose.** Magnitude's
  `fatigueImpulseMult` uses `FatigueSystem::GetAPRatio()` (raw AP ratio); Stiffness's `fatigueKMult` uses
  `FatigueSystem::GetControlFactor()` (the shaped fatigue curve every other stiffness consumer reads; see
  `FatigueSystem.md`). Each group's `ComputeXInputs()` isolates its own toggle against its own source.
  Collapsing them into one source (as `InstabilityLayer`'s similar functions correctly do, since *it* reads
  `GetAPRatio()` for both) would be a silent regression here.
