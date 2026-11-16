# StrafeRoll (`src/StrafeRoll.h`, `src/StrafeRoll.cpp`)

Roll tilt of the weapon while strafing: a smoothed strafe factor scaled by the Agility lowering bonus drives a
roll split between an orbit-pivot path (hip) and a camera-local path (ADS) by an ADS blend spring (rationale
for the split in `InertiaUpdate.md`). One Core group: Enabled, Simulate Strafing Left/Right, Maximum Roll
Angle, Spring Stiffness, Damping Ratio, ADS Blend Spring Stiffness.

- **No Scaling group:** the only scaling is the shared Agility lowering magnitude (`SharedTuning`), which
  Crouch/Speed-based Lowering also read, so it isn't owned here.
- **Simulate pair** is mutually exclusive (`SyncSimStrafe`, direct `.value`) and forces the roll target to
  +/-1, bypassing the Agility mult (like `SpeedLower`'s sim) so the full configured roll shows. Right = +,
  matching `MovementScaling::GetStrafeFactor()`.
- **ADS blend spring exposed** (`kAdsBlendSpringK`, damping critical at 1.0). `LookInertia`'s two same-valued
  hardcoded springs (`kAdsFadeSpringK`, `kBodycamBlendSpringK`) were exposed in the same pass; the latter is
  grayed unless Conventional mode with Bodycam-in-ADS is on.
- **Bounds:** both Strafe Roll spring stiffnesses (and LookInertia's two) `hardMin = 0` (`sqrt(K)`, and K = 0
  freezes the spring); `kDampingRatio` `hardMin = 0` (negative zeta diverges).
