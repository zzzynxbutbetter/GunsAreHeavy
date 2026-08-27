#pragma once

namespace MovementScaling
{
    // Centralized speed calculation and storage.
    // Called once per frame from InertiaUpdate.
    void Tick(RE::PlayerCharacter* a_player, float a_dt);

    // --- Raw Data ---
    [[nodiscard]] float GetCurrentSpeed();      // horizontal world units/s
    [[nodiscard]] float GetSpeedFactor();       // [0.0, 1.0+] relative to kRefSpeed
    [[nodiscard]] float GetStrafeFactor();      // [-1.0, 1.0+] relative to kRefSpeed (positive = right)
    [[nodiscard]] float GetRefSpeed();          // reference run speed (default 375)
    [[nodiscard]] float GetMovingThreshold();   // stationary dead-zone (default 10)
    [[nodiscard]] bool  IsCrouching();          // stance detection
    [[nodiscard]] float GetCrouchBlend();       // [0.0 = standing, 1.0 = crouched]

    // --- Smoothed Data (opt-in; rate-limited follower of GetCurrentSpeed(), see SharedTuning::kSmoothedSpeedRate) ---
    // Raw GetCurrentSpeed()/GetSpeedFactor() are unaffected and remain the default for all existing
    // consumers. Switch a feature to these only when sudden speed changes should ease in instead of snap.
    [[nodiscard]] float GetSmoothedSpeed();
    [[nodiscard]] float GetSmoothedSpeedFactor();

    // Feature-specific response fracs have all moved to their owning features (FatigueOscillator,
    // ProcRecoil, SpeedLower, FatigueSystem). This provider now exposes only raw movement data.

#ifdef GUNSAREHEAVY_OVERLAY
    struct DebugData {
        float currentSpeed = 0.f;
        float smoothedSpeed = 0.f;
        float speedFactor = 0.f;
        float strafeFactor = 0.f;
        float refSpeed = 0.f;
        float movingThreshold = 0.f;
        bool isCrouching = false;
        float crouchBlend = 0.f;
        
    };

    DebugData GetDebugData();
#endif
}
