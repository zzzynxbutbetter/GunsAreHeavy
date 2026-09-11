#pragma once

namespace PitchLeveling
{
    inline bool kEnabled = true;

    inline constexpr float kPitchWindowDeg = 0.0f; // deadzone: pitch stays fully locked within this window
    inline constexpr float kMaxPitchAngleDeg = 80.0f; // ramp's far end (game's real pitch clamp)

    // How far leveling can ever pull the weapon, not how strong the pull is. See ARCHITECTURE.md#PitchLeveling.
    inline constexpr float kMinFollowFrac = 0.20;

    inline constexpr float kSpringK      = 80.0f; // engagement-blend spring
    inline constexpr float kDampingRatio = 1.2f;

    // [0,1] ramp threshold for ProximityLower's ground/water raycast exclusion.
    inline constexpr float kProximityExcludeGroundRampThreshold = 0.10f;

    void Install();
    void Tick(float dt);
    void Reset();

    // Rotation-only (outTranslate always zeroed) — pure pitch counter-rotation.
    void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate);

    bool IsActive();

    float GetLevelBlend(); // [0,1] engagement blend (ramp x suppression, sprung)

    bool ShouldExcludeGroundFromProximity();

#ifdef GUNSAREHEAVY_OVERLAY
    struct DebugData
    {
        bool  suppressedADS      = false; // RaiseSuppression::IsADSActive()
        bool  suppressedMovement = false; // RaiseSuppression::IsMovementSuppressed()
        bool  suppressedFire     = false; // RaiseSuppression::IsFireSuppressActive()
        bool  suppressedWater    = false; // WaterRaise::GetLevelCorrectionRad() >= candidate

        float cameraPitchDeg = 0.f; // live, signed — positive = looking down
        float windowDeg      = 0.f;
        float maxPitchDeg    = 0.f;
        float minFollowFrac  = 0.f;

        float rampTarget         = 0.f; // this frame's un-sprung engagement target
        float levelBlend         = 0.f; // sprung engagement blend actually applied
        float levelBlendVelocity = 0.f;

        float appliedCorrectionDeg = 0.f; // the counter-rotation actually written to outRotate

        float stiffnessK = 0.f;
        float dampingC   = 0.f;
    };

    DebugData GetDebugData();
#endif
}
