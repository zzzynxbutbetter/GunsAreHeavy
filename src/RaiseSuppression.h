#pragma once

namespace RaiseSuppression
{
    // ---- Tuning constants ----
    inline constexpr float kFireSuppressDuration     = 1.5f; // keep lower suppressed this long after fire
    inline constexpr float kReversalSuppressDuration = 0.6f; // suppress lowering after a movement reversal
    inline constexpr float kReversalWindow           = 0.3f; // max gap between opposite keys to count as a reversal

    void Install();
    void Tick(float dt);

    void SetADS(bool isADS);
    void OnFire();
    void OnMelee();
    void TriggerFastRaise();

    // Returns true if lowering should be forced to 0 (weapon raised)
    bool IsSuppressed();
    
    // Returns true if a snappy response (fast raise) is triggered
    bool IsFastRaiseTriggered();

    void Reset();

    // Returns true if the weapon is in a state where it CANNOT be raised 
    // (e.g. proximity/manual lower active).
    bool IsHardLowered();
    void SetHardLowered(bool a_lowered);

    // Returns true if s_fireSuppress > 0
    bool IsFireSuppressActive();

    // Returns true if s_adsActive
    bool IsADSActive();

    // Returns true if the player is currently sprinting
    bool IsSprinting();

    // True while a counter-strafe reversal or a just-started crouch is suppressing raise/leveling
    // behavior — the movement-only subset of IsFastRaiseTriggered() (excludes fire suppression,
    // which SpeedLower/CrouchLower use but a purely movement-gated feature like PitchLeveling
    // should not — a plain gunshot shouldn't force the weapon back to tracking camera pitch).
    bool IsMovementSuppressed();
}
