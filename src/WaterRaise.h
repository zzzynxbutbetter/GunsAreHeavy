#pragma once
#include "TunableRegistry.h"

namespace WaterRaise
{
    // Tuning: see ARCHITECTURE.md#WaterRaise.

    // Master switch. While off, no raise is applied and it no longer blocks aiming/sprinting; also
    // grays out every other entry on this page.
    inline TunableRegistry::GAHTunable<bool> kEnabled{{
        .section = "Water Raise", .group = "Core", .key = "Enabled", .label = "Enabled",
        .description = "Master switch. While off, no water raise is applied and it no longer blocks "
            "aiming and sprinting, and every other setting on this page (including the Simulate "
            "toggle) is grayed out.",
        .defaultValue = true,
    }};

    // Forces the raise and level correction to max regardless of real water. Hold-style: the real raise blocks
    // ADS/sprint, so the menu releases it on close (ReleaseWaterRaiseSimIfActive).
    inline TunableRegistry::GAHTunable<bool> kSimWaterRaise{{
        .section = "Water Raise", .group = "Core", .key = "SimWaterRaise",
        .label = "Simulate Water Raise",
        .description = "Forces the raise and the level correction to their maximum, as if the muzzle "
            "were fully under the water surface, regardless of real water. Since the real raise "
            "blocks aiming and sprinting above the Input Block Threshold, this does so while it is "
            "on, and it is switched off again when the menu closes.",
        .defaultValue = false, .transient = true,
    }};

    // Game units of clearance kept above the water surface. See ARCHITECTURE.md#WaterRaise.
    inline TunableRegistry::GAHTunable<float> kMuzzleClearanceTarget{{
        .section = "Water Raise", .group = "Core", .key = "MuzzleClearanceTarget",
        .label = "Muzzle Clearance Target",
        .description = "Game units of clearance kept above the water surface. The weapon is raised "
            "until the muzzle is this far above the water",
        .defaultValue = 15.0f, .min = 0.0f, .max = 100.0f,
        .hardMin = 0.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kRaiseZFullPoseRange{{
        .section = "Water Raise", .group = "Core", .key = "RaiseZFullPoseRange",
        .label = "Raise Pose Z Range",
        .description = "How many game units the weapon has to be raised by for the raise pose below "
            "(roll, pitch, yaw and X/Y translation) to be fully applied",
        .defaultValue = 12.0f, .min = 1.0f, .max = 100.0f,
        .hardMin = 0.01f, // raiseZ / range — zero divides by zero
    }};
    inline TunableRegistry::GAHTunable<float> kLevelFactorGain{{
        .section = "Water Raise", .group = "Core", .key = "LevelFactorGain",
        .label = "Level Correction Gain",
        .description = "How quickly the counter-rotation that levels the weapon while looking down "
            "builds up per game unit the muzzle is under the clearance target",
        .defaultValue = 0.05f, .min = 0.0f, .max = 1.0f,
        .hardMin = 0.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kInputBlockThreshold{{
        .section = "Water Raise", .group = "Core", .key = "InputBlockThreshold",
        .label = "Input Block Threshold",
        .description = "Percentage of full raise above which aiming and sprinting are blocked and "
            "the button-toggled lowering is forced up",
        .defaultValue = 0.02f, .min = 0.01f, .max = 1.0f,
        .hardMin = 0.001f, // raiseFactor >= threshold — zero would block aiming permanently
    }};

    // ---- Raise Pose (applied at full raise) ----

    inline TunableRegistry::GAHTunable<float> kRaiseRollAngleDeg{{
        .section = "Water Raise", .group = "Raise Pose", .key = "RaiseRollAngleDeg",
        .label = "Roll",
        .description = "Degrees of roll at full raise",
        .defaultValue = -25.0f, .min = -90.0f, .max = 90.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kRaisePitchAngleDeg{{
        .section = "Water Raise", .group = "Raise Pose", .key = "RaisePitchAngleDeg",
        .label = "Pitch",
        .description = "Degrees of pitch at full raise",
        .defaultValue = 0.0f, .min = -90.0f, .max = 90.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kRaiseYawAngleDeg{{
        .section = "Water Raise", .group = "Raise Pose", .key = "RaiseYawAngleDeg",
        .label = "Yaw",
        .description = "Degrees of yaw at full raise",
        .defaultValue = 0.0f, .min = -90.0f, .max = 90.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kRaiseTranslateX{{
        .section = "Water Raise", .group = "Raise Pose", .key = "RaiseTranslateX",
        .label = "X Translation",
        .description = "Units along the X direction the weapon translates at full raise",
        .defaultValue = 1.5f, .min = -10.0f, .max = 10.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kRaiseTranslateY{{
        .section = "Water Raise", .group = "Raise Pose", .key = "RaiseTranslateY",
        .label = "Y Translation",
        .description = "Units along the Y direction the weapon translates at full raise",
        .defaultValue = 0.00f, .min = -10.0f, .max = 10.0f,
    }};

    // ---- Spring (shared by both channels — see ARCHITECTURE.md#WaterRaise) ----

    inline TunableRegistry::GAHTunable<float> kSpringK{{
        .section = "Water Raise", .group = "Spring", .key = "SpringK",
        .label = "Spring Stiffness",
        .description = "Stiffness of the spring that raises and levels the weapon. Both the raise and "
            "the level correction share it so they move with the same timing",
        .defaultValue = 80.0f, .min = 1.0f, .max = 1000.0f,
        .hardMin = 0.0f, // negative K feeds sqrt() in the damping-C formula — see ARCHITECTURE.md#TunableRegistry
    }};
    inline TunableRegistry::GAHTunable<float> kDampingRatio{{
        .section = "Water Raise", .group = "Spring", .key = "DampingRatio",
        .label = "Spring Damping Ratio",
        .description = "Damping ratio zeta of the raise spring. Above 1 settles without overshoot, "
            "below 1 overshoots",
        .defaultValue = 1.2f, .min = 0.1f, .max = 2.0f,
        .hardMin = 0.0f, // negative zeta injects energy every step instead of removing it
    }};

    void Install();
    void Tick(float dt);
    void Reset();

    void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate);

    bool IsActive();

    // Raw trigger, independent of spring catch-up (IsActive() lags this). ProximityLower reads
    // this every Tick() to suppress its own raycast hits.
    bool IsMuzzleUnderClearance();

    float GetRaiseFactor();

    // Active look-down counter-rotation magnitude (rad), isolated from the raise-pose tilt.
    float GetLevelCorrectionRad();

    // Used by InputBlockHooks to gate ADS, unlike Sprint blocking which uses GetRaiseFactor().
    float GetRaiseZ();

    float GetInputBlockThreshold();

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		float raiseFactor = 0.f;

		float raiseZ = 0.f;
		float raiseZVelocity = 0.f;
		float zTarget = 0.f;

		bool  haveMuzzle = false;
		bool  haveWater = false;
		float muzzleWorldZ = 0.f;
		float waterHeightGame = 0.f;
		float clearance = 0.f;

		bool  haveNode = false;
		float nodeWorldZ = 0.f;
		float nodeClearance = 0.f;
		float nodeMuzzleHorizDist = 0.f;

		float stiffnessK = 0.f;
		float dampingC = 0.f;

		float levelFactor         = 0.f;
		float levelFactorVelocity = 0.f;
		float levelFactorTarget   = 0.f;

		float maxRollAngle  = 0.f;
		float maxPitchAngle = 0.f;
		float maxYawAngle   = 0.f;
		float maxTranslateX = 0.f;
		float maxTranslateY = 0.f;

		float downPitch  = 0.f;
	};

	DebugData GetDebugData();
#endif
}
