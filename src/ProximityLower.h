#pragma once
#include <RE/Fallout.h>
#include "TunableRegistry.h"

namespace ProximityLower {
    // Forward-declared (defined in ProximityLower.cpp) so the entries below can name them.
    void OnSimProximityChanged(bool a_isNpc, bool a_on);
    void EngageSimLoweringIfIdle();
    void KeepObstacleMaxAboveMin();
    void KeepObstacleMinBelowMax();
    void KeepNpcMaxAboveMin();
    void KeepNpcMinBelowMax();

    // Tuning: see ARCHITECTURE.md#ProximityLower.

    // ---- Core ----

    // Master switch. Also drives LoweringBlock — disabling this unblocks vanilla proximity
    // lowering — and grays out every other entry on this page.
    inline TunableRegistry::GAHTunable<bool> kEnabled{{
        .section = "Proximity-based Lowering", .group = "Core", .key = "Enabled", .label = "Enabled",
        .description = "Master switch. Also drives LoweringBlock, so disabling this lets vanilla "
            "proximity lowering through again. Every other setting on this page (including "
            "Simulate toggles) is grayed out while off.",
        .defaultValue = true,
    }};

    // Mutually exclusive. Each forces full lowering, bypassing detection but still respecting the gates that raise
    // the weapon (ADS, sprint, relaxed lowering, fire suppression).
    inline TunableRegistry::GAHTunable<bool> kSimWall{{
        .section = "Proximity-based Lowering", .group = "Core", .key = "SimWall",
        .label = "Simulate Wall Proximity",
        .description = "Forces full lowering using the normal spring, as if standing against an "
            "obstacle. Turns off Simulate NPC Proximity.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { OnSimProximityChanged(false, self.value); },
    }};
    inline TunableRegistry::GAHTunable<bool> kSimNPC{{
        .section = "Proximity-based Lowering", .group = "Core", .key = "SimNPC",
        .label = "Simulate NPC Proximity",
        .description = "Forces full lowering using the NPC spring, as if facing a friendly or "
            "neutral NPC. Turns off Simulate Wall Proximity.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { OnSimProximityChanged(true, self.value); },
    }};
    // Edge-latched in OnSimProximityChanged: affects only the raise that follows a simulated
    // lowering being turned off.
    inline TunableRegistry::GAHTunable<bool> kSimFastRaise{{
        .section = "Proximity-based Lowering", .group = "Core", .key = "SimFastRaise",
        .label = "Simulate Fast Raise",
        .description = "When a simulated lowering is turned off, raises using the fast spring "
            "instead of the normal or NPC one, like the real raise after firing.",
        .defaultValue = false, .transient = true,
    }};

    // See ARCHITECTURE.md#Pistol-pose-override. false = always use the rifle pose.
    inline TunableRegistry::GAHTunable<bool> kUsePistolPose{{
        .section = "Proximity-based Lowering", .group = "Core", .key = "UsePistolPose",
        .label = "Use Pistol Pose",
        .description = "When a pistol is equipped, use the Pistol Pose below instead of the Rifle Pose",
        .defaultValue = true,
    }};
    inline TunableRegistry::GAHTunable<bool> kLowerOnFriendly{{
        .section = "Proximity-based Lowering", .group = "Core", .key = "LowerOnFriendly",
        .label = "Lower On Friendly NPCs",
        .description = "Lower the weapon when facing friendly or allied NPCs (members of your "
            "faction) up close",
        .defaultValue = true,
    }};
    inline TunableRegistry::GAHTunable<bool> kLowerOnNeutral{{
        .section = "Proximity-based Lowering", .group = "Core", .key = "LowerOnNeutral",
        .label = "Lower On Neutral NPCs",
        .description = "Lower the weapon when facing neutral NPCs up close",
        .defaultValue = true,
    }};

    inline TunableRegistry::GAHTunable<float> kInputBlockThreshold{{
        .section = "Proximity-based Lowering", .group = "Core", .key = "InputBlockThreshold",
        .label = "Input Block Threshold",
        .description = "Percentage of full lowering above which firing and aiming are blocked",
        .defaultValue = 0.30f, .min = 0.01f, .max = 1.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kPowerCurveExponent{{
        .section = "Proximity-based Lowering", .group = "Core", .key = "PowerCurveExponent",
        .label = "Power Curve Exponent",
        .description = "Exponent to apply to how quickly lowering ramps up as you get closer. >1 "
            "makes lowering start softly and become sharp near the closest distance",
        .defaultValue = 2.5f, .min = 0.1f, .max = 10.0f,
        .hardMin = 0.0f, // pow(near-zero base, negative) blows up the lowering target — see ARCHITECTURE.md#TunableRegistry
    }};
    // Settle-fidget threshold, lowerFactor-units/sec. See ARCHITECTURE.md#FidgetSound.
    inline TunableRegistry::GAHTunable<float> kFidgetSettleSpeedThreshold{{
        .section = "Proximity-based Lowering", .group = "Core", .key = "FidgetSettleSpeedThreshold",
        .label = "Fidget Threshold",
        .description = "Velocity threshold at which a fidget animation is triggered while the "
            "lowering settles",
        .defaultValue = 0.30f, .min = 0.01f, .max = 1.0f,
    }};

    // ---- Distances (game units). Each Min/Max pair is a genuine range (ProximityFactor divides
    // by their difference), so each slider pushes the other to keep Min <= Max. ----

    inline TunableRegistry::GAHTunable<float> kMinDist{{
        .section = "Proximity-based Lowering", .group = "Distances", .key = "MinDist",
        .label = "Obstacle Full Lowering Distance",
        .description = "Distance in units from an obstacle (wall, door, etc.) below which the "
            "weapon is fully lowered",
        .defaultValue = 25.0f, .min = 1.0f, .max = 500.0f, .hardMin = 0.0f,
        .onChanged = [](TunableRegistry::GAHTunable<float>&) { KeepObstacleMaxAboveMin(); },
    }};
    inline TunableRegistry::GAHTunable<float> kMaxDist{{
        .section = "Proximity-based Lowering", .group = "Distances", .key = "MaxDist",
        .label = "Obstacle Detection Distance",
        .description = "Distance in units from an obstacle beyond which no lowering applies. "
            "Also the length of the detection ray",
        .defaultValue = 250.0f, .min = 1.0f, .max = 1000.0f,
        .hardMin = 1.0f, // also the detection ray's length — a zero-length raycast is degenerate
        .onChanged = [](TunableRegistry::GAHTunable<float>&) { KeepObstacleMinBelowMax(); },
    }};
    inline TunableRegistry::GAHTunable<float> kFriendlyMinDist{{
        .section = "Proximity-based Lowering", .group = "Distances", .key = "FriendlyMinDist",
        .label = "NPC Full Lowering Distance",
        .description = "Distance in units from a friendly or neutral NPC below which the weapon "
            "is fully lowered",
        .defaultValue = 300.0f, .min = 1.0f, .max = 1000.0f, .hardMin = 0.0f,
        .onChanged = [](TunableRegistry::GAHTunable<float>&) { KeepNpcMaxAboveMin(); },
    }};
    inline TunableRegistry::GAHTunable<float> kFriendlyMaxDist{{
        .section = "Proximity-based Lowering", .group = "Distances", .key = "FriendlyMaxDist",
        .label = "NPC Detection Distance",
        .description = "Distance in units from a friendly or neutral NPC beyond which no "
            "lowering applies",
        .defaultValue = 600.0f, .min = 1.0f, .max = 1000.0f, .hardMin = 1.0f,
        .onChanged = [](TunableRegistry::GAHTunable<float>&) { KeepNpcMinBelowMax(); },
    }};

    // ---- Spring ----

    inline TunableRegistry::GAHTunable<float> kSpringK_Normal{{
        .section = "Proximity-based Lowering", .group = "Spring", .key = "SpringK_Normal",
        .label = "Normal Spring Stiffness",
        .description = "Spring stiffness used for lowering and raising in normal circumstances",
        .defaultValue = 200.0f, .min = 1.0f, .max = 1000.0f,
        .hardMin = 0.0f, // negative K feeds sqrt() in the damping-C formula — see ARCHITECTURE.md#TunableRegistry
    }};
    inline TunableRegistry::GAHTunable<float> kSpringK_Fast{{
        .section = "Proximity-based Lowering", .group = "Spring", .key = "SpringK_Fast",
        .label = "Fast Spring Stiffness",
        .description = "Spring stiffness used to raise the weapon quickly after firing",
        .defaultValue = 300.0f, .min = 1.0f, .max = 1000.0f, .hardMin = 0.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kSpringK_NPC{{
        .section = "Proximity-based Lowering", .group = "Spring", .key = "SpringK_NPC",
        .label = "NPC Spring Stiffness",
        .description = "Spring stiffness used when lowering is driven by an NPC, softer so it "
            "feels more relaxed",
        .defaultValue = 30.0f, .min = 1.0f, .max = 1000.0f, .hardMin = 0.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kDampingRatio{{
        .section = "Proximity-based Lowering", .group = "Spring", .key = "DampingRatio",
        .label = "Spring Damping Zeta",
        .description = "Damping ratio zeta for the spring that smooths lowering and raising",
        .defaultValue = 1.1f, .min = 0.01f, .max = 2.0f,
        .hardMin = 0.0f, // negative zeta injects energy every step instead of removing it
    }};

    // ---- Rifle Pose (reached at full lowering) ----

    inline TunableRegistry::GAHTunable<float> kMaxRollAngleDeg{{
        .section = "Proximity-based Lowering", .group = "Rifle Pose", .key = "MaxRollAngleDeg",
        .label = "Roll Angle",
        .description = "Roll angle applied to the weapon at full lowering",
        .defaultValue = -15.0f, .min = -180.0f, .max = 180.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kMaxPitchAngleDeg{{
        .section = "Proximity-based Lowering", .group = "Rifle Pose", .key = "MaxPitchAngleDeg",
        .label = "Pitch Angle",
        .description = "Pitch angle applied to the weapon at full lowering",
        .defaultValue = 0.0f, .min = -180.0f, .max = 180.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kMaxYawAngleDeg{{
        .section = "Proximity-based Lowering", .group = "Rifle Pose", .key = "MaxYawAngleDeg",
        .label = "Yaw Angle",
        .description = "Yaw angle applied to the weapon at full lowering",
        .defaultValue = 55.0f, .min = -180.0f, .max = 180.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kMaxTranslateX{{
        .section = "Proximity-based Lowering", .group = "Rifle Pose", .key = "MaxTranslateX",
        .label = "X Translation",
        .description = "Units along the X direction the weapon translates at full lowering",
        .defaultValue = 0.00f, .min = -10.0f, .max = 10.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kMaxTranslateY{{
        .section = "Proximity-based Lowering", .group = "Rifle Pose", .key = "MaxTranslateY",
        .label = "Y Translation",
        .description = "Units along the Y direction the weapon translates at full lowering",
        .defaultValue = 0.00f, .min = -10.0f, .max = 10.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kMaxTranslateZ{{
        .section = "Proximity-based Lowering", .group = "Rifle Pose", .key = "MaxTranslateZ",
        .label = "Z Translation",
        .description = "Units along the Z direction the weapon translates at full lowering",
        .defaultValue = -2.5f, .min = -10.0f, .max = 10.0f,
    }};

    // ---- Pistol Pose. See ARCHITECTURE.md#Pistol-pose-override. ----

    // Forces the pistol pose even with no pistol equipped (and even with Use Pistol Pose off).
    inline TunableRegistry::GAHTunable<bool> kSimPistolPose{{
        .section = "Proximity-based Lowering", .group = "Pistol Pose", .key = "SimPistolPose",
        .label = "Simulate Pistol Pose",
        .description = "Forces the Pistol Pose regardless of the equipped weapon, so it can be "
            "tuned without a pistol equipped. Also starts a simulated wall lowering if none is "
            "running.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { if (self.value) EngageSimLoweringIfIdle(); },
    }};
    inline TunableRegistry::GAHTunable<float> kPistolRollAngleDeg{{
        .section = "Proximity-based Lowering", .group = "Pistol Pose", .key = "PistolRollAngleDeg",
        .label = "Roll Angle",
        .description = "Roll angle applied to a pistol at full lowering",
        .defaultValue = -6.0f, .min = -180.0f, .max = 180.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kPistolPitchAngleDeg{{
        .section = "Proximity-based Lowering", .group = "Pistol Pose", .key = "PistolPitchAngleDeg",
        .label = "Pitch Angle",
        .description = "Pitch angle applied to a pistol at full lowering",
        .defaultValue = 60.0f, .min = -180.0f, .max = 180.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kPistolYawAngleDeg{{
        .section = "Proximity-based Lowering", .group = "Pistol Pose", .key = "PistolYawAngleDeg",
        .label = "Yaw Angle",
        .description = "Yaw angle applied to a pistol at full lowering",
        .defaultValue = 4.0f, .min = -180.0f, .max = 180.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kPistolTranslateX{{
        .section = "Proximity-based Lowering", .group = "Pistol Pose", .key = "PistolTranslateX",
        .label = "X Translation",
        .description = "Units along the X direction a pistol translates at full lowering",
        .defaultValue = 1.5f, .min = -10.0f, .max = 10.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kPistolTranslateY{{
        .section = "Proximity-based Lowering", .group = "Pistol Pose", .key = "PistolTranslateY",
        .label = "Y Translation",
        .description = "Units along the Y direction a pistol translates at full lowering",
        .defaultValue = -2.0f, .min = -10.0f, .max = 10.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kPistolTranslateZ{{
        .section = "Proximity-based Lowering", .group = "Pistol Pose", .key = "PistolTranslateZ",
        .label = "Z Translation",
        .description = "Units along the Z direction a pistol translates at full lowering",
        .defaultValue = 1.0f, .min = -10.0f, .max = 10.0f,
    }};

    // Water Raise Blend: alternate pose blended in as WaterRaise's raise factor rises, so lowering near a wall
    // doesn't push the weapon into the water. No Z: WaterRaise handles that itself.

    inline TunableRegistry::GAHTunable<bool> kSimWaterRaise{{
        .section = "Proximity-based Lowering", .group = "Water Raise Blend", .key = "SimWaterRaise",
        .label = "Simulate Water Raise",
        .description = "Forces Water Raise's raise factor to maximum so the blended pose is "
            "visible without standing near water. Also starts a simulated wall lowering if none "
            "is running.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { if (self.value) EngageSimLoweringIfIdle(); },
    }};
    inline TunableRegistry::GAHTunable<float> kProximityWaterRaiseRollDeg{{
        .section = "Proximity-based Lowering", .group = "Water Raise Blend", .key = "WaterRaiseRollDeg",
        .label = "Roll Angle",
        .description = "Roll angle the lowered pose blends toward as Water Raise engages, so "
            "lowering near a wall or NPC doesn't push the weapon into the water",
        .defaultValue = -22.0f, .min = -180.0f, .max = 180.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kProximityWaterRaisePitchDeg{{
        .section = "Proximity-based Lowering", .group = "Water Raise Blend", .key = "WaterRaisePitchDeg",
        .label = "Pitch Angle",
        .description = "Pitch angle the lowered pose blends toward as Water Raise engages",
        .defaultValue = 12.0f, .min = -180.0f, .max = 180.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kProximityWaterRaiseYawDeg{{
        .section = "Proximity-based Lowering", .group = "Water Raise Blend", .key = "WaterRaiseYawDeg",
        .label = "Yaw Angle",
        .description = "Yaw angle the lowered pose blends toward as Water Raise engages",
        .defaultValue = 55.0f, .min = -180.0f, .max = 180.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kProximityWaterRaiseX{{
        .section = "Proximity-based Lowering", .group = "Water Raise Blend", .key = "WaterRaiseX",
        .label = "X Translation",
        .description = "Units along the X direction the lowered pose blends toward as Water Raise engages",
        .defaultValue = -2.5f, .min = -50.0f, .max = 50.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kProximityWaterRaiseY{{
        .section = "Proximity-based Lowering", .group = "Water Raise Blend", .key = "WaterRaiseY",
        .label = "Y Translation",
        .description = "Units along the Y direction the lowered pose blends toward as Water Raise engages",
        .defaultValue = 1.5f, .min = -10.0f, .max = 10.0f,
    }};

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
        float        hitDist;     // raw hit distance, no-hit sentinel (kMaxDist) if no hit
        bool         hasHit;
        float        kMaxDist;
        bool         groundWaterExcluded; // ground/water layers excluded this frame — see DoRaycast()
        bool         groundWaterExcludedByPitch; // same exclusion, triggered by steep PitchLeveling angle instead
        float        hitNormalZ;      // surface normal Z of the raw hit (0 if no hit / not populated)
        bool         flatSurfaceRejected; // hit dropped as floor/ceiling-like while the steep-pitch exclusion was active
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
