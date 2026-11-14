#pragma once

#include "TunableRegistry.h"

namespace PitchLeveling
{
    // Forward-declared here so the Core simulate toggles' onChanged callbacks below can reference
    // it by name — mirrors CrouchLower::SyncSimCrouchPose's forward-decl pattern.
    void SyncSimMaxPitch(bool a_value, bool a_isUp);

    // Tuning: see ARCHITECTURE.md#PitchLeveling.

    inline TunableRegistry::GAHTunable<bool> kEnabled{{
        .section = "Pitch Leveling", .group = "Core", .key = "Enabled", .label = "Enabled",
        .description = "Master switch. When off, pitch leveling produces no counter-rotation, and "
            "every other setting on this page (including Simulate toggles) is grayed out.",
        .defaultValue = true,
    }};

    // Simulate pair: force engagement to preview maximum leveling regardless of real pitch. Mutually exclusive via
    // SyncSimMaxPitch, and still gated by the real suppression checks. See ARCHITECTURE.md#PitchLeveling.
    inline TunableRegistry::GAHTunable<bool> kSimMaxPitchUp{{
        .section = "Pitch Leveling", .group = "Core", .key = "SimMaxPitchUp",
        .label = "Simulate Max Upward Leveling",
        .description = "Forces leveling to apply its maximum correction, pointing the weapon upward, "
            "for preview. Still gated by real ADS/Movement/Fire/Water suppression. Synced with "
            "Simulate Max Downward Leveling below — turning either ON turns the other OFF.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
            SyncSimMaxPitch(self.value, /*a_isUp=*/true);
        },
    }};
    inline TunableRegistry::GAHTunable<bool> kSimMaxPitchDown{{
        .section = "Pitch Leveling", .group = "Core", .key = "SimMaxPitchDown",
        .label = "Simulate Max Downward Leveling",
        .description = "Forces leveling to apply its maximum correction, pointing the weapon "
            "downward, for preview. Still gated by real ADS/Movement/Fire/Water suppression. Synced "
            "with Simulate Max Upward Leveling above — turning either ON turns the other OFF.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
            SyncSimMaxPitch(self.value, /*a_isUp=*/false);
        },
    }};

    inline TunableRegistry::GAHTunable<float> kPitchWindowDeg{{
        .section = "Pitch Leveling", .group = "Core", .key = "PitchWindowDeg",
        .label = "Pitch Window",
        .description = "Deadzone in degrees; pitch stays fully locked within this window before "
            "leveling starts to engage",
        .defaultValue = 0.0f, .min = 0.0f, .max = 45.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kMaxPitchAngleDeg{{
        .section = "Pitch Leveling", .group = "Core", .key = "MaxPitchAngleDeg",
        .label = "Maximum Pitch Angle",
        .description = "Pitch angle at which engagement reaches full strength",
        .defaultValue = 80.0f, .min = 0.0f, .max = 80.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kMinFollowFrac{{
        .section = "Pitch Leveling", .group = "Core", .key = "MinFollowFrac",
        .label = "Minimum Follow Fraction",
        .description = "Percentage of the pitch angle on a given frame that is used to correct the "
            "angle on the weapon. 0 means full leveling, 1 means no leveling",
        .defaultValue = 0.35f, .min = 0.0f, .max = 1.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kProximityExcludeGroundRampThreshold{{
        .section = "Pitch Leveling", .group = "Core", .key = "ProximityExcludeGroundRampThreshold",
        .label = "Ground Exclusion Ramp Threshold",
        .description = "Threshold at which the leveling ramp here causes terrain and water to be "
            "excluded from Proximity-based Lowering's raycasting",
        .defaultValue = 0.30f, .min = 0.0f, .max = 1.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kSpringK{{
        .section = "Pitch Leveling", .group = "Core", .key = "SpringK",
        .label = "Spring Stiffness",
        .description = "Stiffness of the engagement-blend spring (how fast leveling ramps in/out)",
        .defaultValue = 200.0f, .min = 1.0f, .max = 1000.0f,
        .hardMin = 0.0f, // negative K feeds sqrt() in the damping-C formula — see ARCHITECTURE.md#TunableRegistry
    }};
    inline TunableRegistry::GAHTunable<float> kDampingRatio{{
        .section = "Pitch Leveling", .group = "Core", .key = "DampingRatio",
        .label = "Spring Damping Ratio",
        .description = "Damping ratio for the engagement-blend spring",
        .defaultValue = 1.2f, .min = 0.1f, .max = 2.0f,
        .hardMin = 0.0f, // negative zeta injects energy every step instead of removing it
    }};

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

        bool  simActive = false; // kSimMaxPitchUp || kSimMaxPitchDown
        bool  simIsUp    = false; // valid only while simActive

        float cameraPitchDeg = 0.f; // live, signed — positive = looking down; overridden while simActive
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
