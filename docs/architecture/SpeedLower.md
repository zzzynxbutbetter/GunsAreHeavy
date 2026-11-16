# SpeedLower (`src/SpeedLower.h`, `src/SpeedLower.cpp`)

Speed-driven weapon lowering plus a sideways strafe shift: a spring-smoothed `lowerFactor` follows a curve of
the player's smoothed movement speed, blends toward a lowered pose, and is raised again by
`RaiseSuppression`'s fire / reversal / crouch timers (via the fast spring). Groups: Core, Rifle Pose, Pistol
Pose, Spring, Scaling. Pistol pose selection: see `PistolPoseOverride.md`.

- **`kSimSpeedLowering`** is the Core simulate toggle: forces the speed factor to 1.0 in `Tick()` but stays
  subject to suppression, so fire, reversal and crouch raising all show. Raise Suppression's buttons key off
  it.
- **Strafe simulation:** `kSimStrafeLeft/Right` are mutually exclusive (`SelectSimulatedStrafe`, direct
  `.value`) and force the strafe target to `+/-kMaxStrafeLateral` (right = +, matching
  `MovementScaling::GetStrafeFactor()`), still gated by suppression.
- **Pistol pose simulation** forces `isPistol` even with Use Pistol Pose off; like every Scaling toggle it also
  switches `kSimSpeedLowering` on, since a pose/stiffness change is only visible while lowered.
- **One isolation pool** (Scaling, 8 toggles): every other term in `ComputeEffectiveSpringK` reads neutral
  (lerps 0, fatigue/arm-condition factors 1, power armor off). By design there is no movement penalty (the
  lowering is already speed-driven), the weapon weight penalty is linear (no curve exponent), and combat
  pressure is a BONUS.
- `kSpeedSmoothingRate` was a hardcoded `8.0` in `Tick()`. Degree→radian is converted at use (`DegToRad` in
  `GetNodeContribution`/`GetDebugData()`).
- **Bounds:** spring K/damping `hardMin = 0` (`CriticalDamping` takes `sqrt(K)`); `kLoweringCurveExp`
  `hardMin = 0` (`pow(t, negative)` blows up as t → 0 near the moving threshold); `kSpeedSmoothingRate`
  `hardMin = 0` (negative diverges); `kMaxStrafeLateral` `hardMin = 0` (`std::clamp(v, -1.5k, 1.5k)` has
  `lo > hi` for negative k); `PenaltyMult`/`BonusMult` fracs one-sided `hardMax = 1`/`hardMin = -1`. Pose
  angles/translations feed rotation/translation only (unbounded).
