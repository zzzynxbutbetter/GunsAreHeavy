#pragma once
#include <RE/Fallout.h>

namespace ProximityLower {
    // Also drives LoweringBlock — disabling this unblocks vanilla proximity lowering.
    inline bool kEnabled = true;

    // See ARCHITECTURE.md#Pistol-pose-override. false = always use the rifle pose below.
    inline bool kUsePistolPose = true;

    // ---- Tuning constants ----
    inline constexpr float kMinDist = 25.0f;   // full lowering below this (game units)
    inline constexpr float kMaxDist = 250.0f;  // zero lowering above this
    inline constexpr float kNoHit   = kMaxDist;

    inline constexpr float kFriendlyMinDist = 300.0f;  // full lowering below this for NPCs
    inline constexpr float kFriendlyMaxDist = 600.0f;  // zero lowering above this for NPCs
    inline constexpr bool  kLowerOnFriendly = true;    // lower on friendly/allied NPCs
    inline constexpr bool  kLowerOnNeutral  = true;    // lower on neutral NPCs

    inline constexpr float kMaxRollAngleDeg  = -20.0f;
    inline constexpr float kMaxPitchAngleDeg = 0.0f;
    inline constexpr float kMaxYawAngleDeg   = 45.8f;
    inline constexpr float kMaxTranslateX = 1.0f;
    inline constexpr float kMaxTranslateY = -2.0f;
    inline constexpr float kMaxTranslateZ = -5.5f;   // game units

    // Pistol pose. See ARCHITECTURE.md#Pistol-pose-override.
    inline constexpr float kPistolRollAngleDeg  = -5.0f;
    inline constexpr float kPistolPitchAngleDeg = 65.0f;
    inline constexpr float kPistolYawAngleDeg   = 4.0f;
    inline constexpr float kPistolTranslateX = -1.0f;
    inline constexpr float kPistolTranslateY = -2.0f;
    inline constexpr float kPistolTranslateZ = 2.0f;

    inline constexpr float kSpringK_Normal = 200.0f;
    inline constexpr float kSpringK_Fast   = 300.0f;
    inline constexpr float kSpringK_NPC    = 30.0f;  // softer/more relaxed for NPCs
    inline constexpr float kDampingRatio   = 1.1f;   // over-damped zeta (C = 2*zeta*sqrt(K))

    inline constexpr float kInputBlockThreshold = 0.30f; // fraction of lowering required to block input
    inline constexpr float kPowerCurveExponent  = 4.0f;  // >1 convex (soft onset, sharp near maxDist)

    // Settle-fidget threshold, lowerFactor-units/sec. See ARCHITECTURE.md#FidgetSound.
    inline constexpr float kFidgetSettleSpeedThreshold = 0.3f;

    // Alternate pose blended toward as WaterRaise's raise factor rises, so being near both a
    // wall/NPC and water doesn't shove the weapon into the water. No Z here — WaterRaise's own
    // clearance-tracking Z addition (InertiaUpdate.cpp) already handles that independently.
    inline constexpr float kProximityWaterRaiseRollDeg  = -8.6f;
    inline constexpr float kProximityWaterRaisePitchDeg = 0.0f;
    inline constexpr float kProximityWaterRaiseYawDeg   = 45.8f;
    inline constexpr float kProximityWaterRaiseX     = -15.0f;
    inline constexpr float kProximityWaterRaiseY     = -2.0f;

    void Install();
    void Tick(float dt);
    void Reset();
    void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate);
    bool IsActive();
    float GetLowerFactor();
    float GetInputBlockThreshold();

#ifdef GUNSAREHEAVY_OVERLAY
    struct RayDebugData {
        RE::NiPoint3 rayOrigin;   // camera world position (ray start)
        float        dirX, dirY, dirZ;
        float        hitDist;     // raw hit distance, kNoHit if no hit
        bool         hasHit;
        float        kMaxDist;
        bool         groundWaterExcluded; // ground/water layers excluded this frame — see DoRaycast()
        bool         groundWaterExcludedByPitch; // same exclusion, triggered by steep PitchLeveling angle instead
    };
    RayDebugData GetLastRayDebug();

    struct DebugData {
        RayDebugData ray;
        float lowerFactor = 0.f;
        float lowerVelocity = 0.f;
        bool  fastRaiseActive = false;
        bool  npcDominant = false;

        // Dynamic factors
        float proxFactor = 0.f;
        float npcFactor = 0.f;
        float target = 0.f;

        // NPC telemetry
        bool  npcFound = false;
        float npcDistance = 0.f;
        bool  npcIsFriendly = false;
        bool  npcIsNeutral = false;

        // Springs
        float stiffnessK = 0.f;
        float dampingC = 0.f;
        
        // Power curve
        float powerCurveExponent = 4.0f;

        // Settle fidget
        float fidgetSpeed = 0.f;
        bool  fidgetWasMoving = false;

        // Applied value = lowerFactor * maxXxx (see GetNodeContribution)
        float maxTranslateX = 0.f;
        float maxTranslateY = 0.f;
        float maxTranslateZ = 0.f;
        float maxRollAngle  = 0.f;
        float maxPitchAngle = 0.f;
        float maxYawAngle   = 0.f;

        bool  isPistolEquipped = false;
    };

    DebugData GetDebugData();
#endif
}
