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

    bool IsSuppressed();
    bool IsFastRaiseTriggered();

    void Reset();

    bool IsHardLowered(); // true when the weapon cannot be raised at all (e.g. proximity/manual lower)
    void SetHardLowered(bool a_lowered);

    bool IsFireSuppressActive();
    bool IsADSActive();
    bool IsSprinting();

    // Movement-only subset of IsFastRaiseTriggered() (excludes fire suppression) — for
    // movement-gated features like PitchLeveling that shouldn't react to a plain gunshot.
    bool IsMovementSuppressed();
}
