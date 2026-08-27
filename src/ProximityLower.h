#pragma once
#include <RE/Fallout.h>

namespace ProximityLower {
    // Master enable switch for this feature. When false, Tick() short-circuits (skips the raycast
    // and NPC-proximity scan), and IsActive()/GetLowerFactor()/GetNodeContribution() all read back
    // the spring at rest (0/false/zero). Also drives LoweringBlock — see LoweringBlock.cpp — so
    // disabling this unblocks vanilla proximity lowering. Maps 1:1 to a future MCM toggle.
    inline bool kEnabled = true;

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

    inline constexpr float kSpringK_Normal = 200.0f;
    inline constexpr float kSpringK_Fast   = 300.0f;
    inline constexpr float kSpringK_NPC    = 30.0f;  // softer/more relaxed for NPCs
    inline constexpr float kDampingRatio   = 1.1f;   // over-damped zeta (C = 2*zeta*sqrt(K))

    inline constexpr float kInputBlockThreshold = 0.30f; // fraction of lowering required to block input
    inline constexpr float kPowerCurveExponent  = 4.0f;  // >1 convex (soft onset, sharp near maxDist)

    // "ProximityWaterRaise" pose — blended toward (from the lowered pose above) as WaterRaise's
    // raise factor rises, so being near both a wall/NPC and water doesn't shove the weapon into
    // the water. Magnitude is still gated by lowerFactor (this file's own proximity raycast) —
    // WaterRaise's factor only selects which pose direction to lean toward. See GetNodeContribution.
    // No Z component here: WaterRaise's own unconditional clearance-tracking Z addition (applied
    // in InertiaUpdate.cpp, independent of ProximityLower) already keeps the muzzle above water
    // regardless of what this system's Z contributes, so blending Z here would be redundant.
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
        // True when this frame's raycast had ground/water layers excluded because WaterRaise
        // needed the clearance — see DoRaycast()'s suppressGroundWater. Mirrored on the Water
        // Raise debug tab too (computed there from the same WaterRaise accessors).
        bool         groundWaterExcluded;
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

        // Live max constants (kMaxTranslateX/Y/Z, kMaxRollAngle/PitchAngle/YawAngle) — exposed so
        // the overlay's deflection bars scale/multiply against the real tuning constants instead
        // of a hardcoded duplicate. Real applied value = lowerFactor * maxXxx (see GetNodeContribution).
        float maxTranslateX = 0.f;
        float maxTranslateY = 0.f;
        float maxTranslateZ = 0.f;
        float maxRollAngle  = 0.f;
        float maxPitchAngle = 0.f;
        float maxYawAngle   = 0.f;
    };

    DebugData GetDebugData();
#endif
}
