#pragma once

namespace MovementScaling
{
    void Tick(RE::PlayerCharacter* a_player, float a_dt);

    // --- Raw Data ---
    [[nodiscard]] float GetCurrentSpeed();      // horizontal world units/s
    [[nodiscard]] float GetSpeedFactor();       // [0.0, 1.0+] relative to kRefSpeed
    [[nodiscard]] float GetStrafeFactor();      // [-1.0, 1.0+] relative to kRefSpeed (positive = right)
    [[nodiscard]] float GetRefSpeed();          // reference run speed (default 375)
    [[nodiscard]] float GetMovingThreshold();   // stationary dead-zone (default 10)
    [[nodiscard]] bool  IsCrouching();          // stance detection
    [[nodiscard]] float GetCrouchBlend();       // [0.0 = standing, 1.0 = crouched]

    // Rate-limited follower of GetCurrentSpeed() (opt-in; see SharedTuning::kSmoothedSpeedRate) —
    // use only when a feature should ease into speed changes instead of snapping.
    [[nodiscard]] float GetSmoothedSpeed();
    [[nodiscard]] float GetSmoothedSpeedFactor();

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
