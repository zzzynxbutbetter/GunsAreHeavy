#pragma once
#include "TunableRegistry.h"

namespace SpeedLower
{
    // Forward-declared (defined in SpeedLower.cpp) so the entries below can name it.
    void SelectSimulatedStrafe(bool a_isRight, bool a_on);

    // Tuning: see ARCHITECTURE.md#SpeedLower. The Scaling group has its own isolation pool: while one of its
    // simulate toggles is on, the other terms read neutral.

    // ---- Core ----

    // Master switch. When false, Tick() short-circuits and GetNodeContribution() returns zero/identity.
    // Also grays out every other entry on this page.
    inline TunableRegistry::GAHTunable<bool> kEnabled{{
        .section = "Speed-based Lowering", .group = "Core", .key = "Enabled", .label = "Enabled",
        .description = "Master switch. While off, speed-based lowering and the strafe shift produce "
            "no effect, and every other setting on this page (including Simulate toggles) is grayed out.",
        .defaultValue = true,
    }};

    // Forces the speed factor to max in Tick(); still subject to suppression, so it also shows firing, reversal and
    // crouch raising. Raise Suppression's Simulate buttons key off this toggle.
    inline TunableRegistry::GAHTunable<bool> kSimSpeedLowering{{
        .section = "Speed-based Lowering", .group = "Core", .key = "SimSpeedLowering",
        .label = "Simulate Speed Lowering",
        .description = "Forces lowering to its maximum, as if moving at full speed.",
        .defaultValue = false, .transient = true,
    }};

    // Mutually exclusive: force the strafe shift to its maximum in that direction (still subject to
    // suppression).
    inline TunableRegistry::GAHTunable<bool> kSimStrafeLeft{{
        .section = "Speed-based Lowering", .group = "Core", .key = "SimStrafeLeft",
        .label = "Simulate Strafe Left",
        .description = "Forces the strafe shift to its maximum, as if strafing left at full speed. "
            "Turns off Simulate Strafe Right.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { SelectSimulatedStrafe(false, self.value); },
    }};
    inline TunableRegistry::GAHTunable<bool> kSimStrafeRight{{
        .section = "Speed-based Lowering", .group = "Core", .key = "SimStrafeRight",
        .label = "Simulate Strafe Right",
        .description = "Forces the strafe shift to its maximum, as if strafing right at full speed. "
            "Turns off Simulate Strafe Left.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { SelectSimulatedStrafe(true, self.value); },
    }};

    // See ARCHITECTURE.md#Pistol-pose-override. false = always use the rifle pose.
    inline TunableRegistry::GAHTunable<bool> kUsePistolPose{{
        .section = "Speed-based Lowering", .group = "Core", .key = "UsePistolPose",
        .label = "Use Pistol Pose",
        .description = "When a pistol is equipped, use the Pistol Pose below instead of the Rifle Pose",
        .defaultValue = true,
    }};

    // std::pow(t, exp): <1 = more sensitive to speed, >1 = less sensitive.
    inline TunableRegistry::GAHTunable<float> kLoweringCurveExp{{
        .section = "Speed-based Lowering", .group = "Core", .key = "LoweringCurveExp",
        .label = "Lowering Curve Exponent",
        .description = "Exponent to apply to how quickly lowering ramps up with movement speed. <1 "
            "makes the weapon lower more readily at low speeds, >1 makes it hold off until closer to "
            "full speed",
        .defaultValue = 1.0f, .min = 0.1f, .max = 5.0f,
        .hardMin = 0.0f, // pow(t, negative) blows up as t approaches 0 near the moving threshold
    }};

    // Was hardcoded as 8.0 in Tick().
    inline TunableRegistry::GAHTunable<float> kSpeedSmoothingRate{{
        .section = "Speed-based Lowering", .group = "Core", .key = "SpeedSmoothingRate",
        .label = "Speed Smoothing Rate",
        .description = "How quickly the speed used for lowering follows your actual movement speed. "
            "Higher values react faster, lower values smooth out sudden changes in speed",
        .defaultValue = 6.0f, .min = 0.1f, .max = 60.0f,
        .hardMin = 0.0f, // a negative rate makes the smoothed speed diverge instead of settling
    }};

    // Units at ref speed, ±sign tracks strafe direction (right = +).
    inline TunableRegistry::GAHTunable<float> kMaxStrafeLateral{{
        .section = "Speed-based Lowering", .group = "Core", .key = "MaxStrafeLateral",
        .label = "Maximum Strafe Shift",
        .description = "Units the weapon shifts sideways at full movement speed while strafing, in "
            "the direction of the strafe. Applies to both poses",
        .defaultValue = 4.0f, .min = 0.0f, .max = 20.0f,
        .hardMin = 0.0f, // symmetric clamp bound (±1.5x) — a negative value inverts it (std::clamp lo > hi)
    }};

    // Settle-fidget threshold, lowerFactor-units/sec. See ARCHITECTURE.md#FidgetSound.
    inline TunableRegistry::GAHTunable<float> kFidgetSettleSpeedThreshold{{
        .section = "Speed-based Lowering", .group = "Core", .key = "FidgetSettleSpeedThreshold",
        .label = "Fidget Threshold",
        .description = "Velocity threshold at which a fidget animation is triggered while the "
            "lowering settles",
        .defaultValue = 0.20f, .min = 0.01f, .max = 1.0f,
    }};

    // ---- Rifle Pose (reached at full lowering) ----

    inline TunableRegistry::GAHTunable<float> kMaxRollAngleDeg{{
        .section = "Speed-based Lowering", .group = "Rifle Pose", .key = "MaxRollAngleDeg",
        .label = "Roll Angle",
        .description = "Roll angle applied to the weapon at full lowering",
        .defaultValue = -18.0f, .min = -180.0f, .max = 180.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kMaxPitchAngleDeg{{
        .section = "Speed-based Lowering", .group = "Rifle Pose", .key = "MaxPitchAngleDeg",
        .label = "Pitch Angle",
        .description = "Pitch angle applied to the weapon at full lowering",
        .defaultValue = -6.0f, .min = -180.0f, .max = 180.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kMaxYawAngleDeg{{
        .section = "Speed-based Lowering", .group = "Rifle Pose", .key = "MaxYawAngleDeg",
        .label = "Yaw Angle",
        .description = "Yaw angle applied to the weapon at full lowering",
        .defaultValue = 2.0f, .min = -180.0f, .max = 180.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kMaxTranslateY{{
        .section = "Speed-based Lowering", .group = "Rifle Pose", .key = "MaxTranslateY",
        .label = "Y Translation",
        .description = "Units along the Y direction the weapon translates at full lowering",
        .defaultValue = -1.25f, .min = -10.0f, .max = 10.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kMaxTranslateVert{{
        .section = "Speed-based Lowering", .group = "Rifle Pose", .key = "MaxTranslateVert",
        .label = "Vertical Translation",
        .description = "Units up or down the weapon translates at full lowering",
        .defaultValue = -0.80f, .min = -10.0f, .max = 10.0f,
    }};

    // ---- Pistol Pose. See ARCHITECTURE.md#Pistol-pose-override. ----

    // Forces the pistol pose even with no pistol equipped (and even with Use Pistol Pose off).
    inline TunableRegistry::GAHTunable<bool> kSimPistolPose{{
        .section = "Speed-based Lowering", .group = "Pistol Pose", .key = "SimPistolPose",
        .label = "Simulate Pistol Pose",
        .description = "Forces the Pistol Pose regardless of the equipped weapon, so it can be "
            "tuned without a pistol equipped. Also starts a simulated speed lowering if none is running.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { if (self.value) kSimSpeedLowering.value = true; },
    }};
    inline TunableRegistry::GAHTunable<float> kPistolRollAngleDeg{{
        .section = "Speed-based Lowering", .group = "Pistol Pose", .key = "PistolRollAngleDeg",
        .label = "Roll Angle",
        .description = "Roll angle applied to a pistol at full lowering",
        .defaultValue = -8.0f, .min = -180.0f, .max = 180.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kPistolPitchAngleDeg{{
        .section = "Speed-based Lowering", .group = "Pistol Pose", .key = "PistolPitchAngleDeg",
        .label = "Pitch Angle",
        .description = "Pitch angle applied to a pistol at full lowering",
        .defaultValue = -4.0f, .min = -180.0f, .max = 180.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kPistolYawAngleDeg{{
        .section = "Speed-based Lowering", .group = "Pistol Pose", .key = "PistolYawAngleDeg",
        .label = "Yaw Angle",
        .description = "Yaw angle applied to a pistol at full lowering",
        .defaultValue = 1.5f, .min = -180.0f, .max = 180.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kPistolTranslateY{{
        .section = "Speed-based Lowering", .group = "Pistol Pose", .key = "PistolTranslateY",
        .label = "Y Translation",
        .description = "Units along the Y direction a pistol translates at full lowering",
        .defaultValue = -8.0f, .min = -10.0f, .max = 10.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kPistolTranslateVert{{
        .section = "Speed-based Lowering", .group = "Pistol Pose", .key = "PistolTranslateVert",
        .label = "Vertical Translation",
        .description = "Units up or down a pistol translates at full lowering",
        .defaultValue = -1.0f, .min = -10.0f, .max = 10.0f,
    }};

    // ---- Spring ----

    inline TunableRegistry::GAHTunable<float> kSpringK_Normal{{
        .section = "Speed-based Lowering", .group = "Spring", .key = "SpringK_Normal",
        .label = "Normal Spring Stiffness",
        .description = "Spring stiffness used for lowering and raising in normal circumstances, before scaling",
        .defaultValue = 20.0f, .min = 1.0f, .max = 1000.0f,
        .hardMin = 0.0f, // negative K feeds sqrt() in the damping-C formula — see ARCHITECTURE.md#TunableRegistry
    }};
    inline TunableRegistry::GAHTunable<float> kSpringK_Fast{{
        .section = "Speed-based Lowering", .group = "Spring", .key = "SpringK_Fast",
        .label = "Fast Spring Stiffness",
        .description = "Spring stiffness used to raise the weapon quickly after firing, a movement "
            "reversal or beginning to crouch, before scaling",
        .defaultValue = 400.0f, .min = 1.0f, .max = 1000.0f, .hardMin = 0.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kSpringK_Strafe{{
        .section = "Speed-based Lowering", .group = "Spring", .key = "SpringK_Strafe",
        .label = "Strafe Spring Stiffness",
        .description = "Spring stiffness for the sideways strafe shift, before scaling",
        .defaultValue = 20.0f, .min = 1.0f, .max = 1000.0f, .hardMin = 0.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kDampingRatio{{
        .section = "Speed-based Lowering", .group = "Spring", .key = "DampingRatio",
        .label = "Spring Damping Zeta",
        .description = "Damping ratio zeta for the springs that smooth lowering, raising and the strafe shift",
        .defaultValue = 1.1f, .min = 0.01f, .max = 2.0f,
        .hardMin = 0.0f, // negative zeta injects energy every step instead of removing it
    }};

    // ---- Scaling: spring stiffness (K multiplier); no movement penalty (redundant, already
    // speed-driven). Each simulate toggle also starts a simulated speed lowering. ----

    inline TunableRegistry::GAHTunable<bool> kSimWeaponWeightPenalty{{
        .section = "Speed-based Lowering", .group = "Scaling", .key = "SimWeaponWeightPenalty",
        .label = "Simulate Weapon Weight Penalty",
        .description = "Simulates maximum equipped weapon weight for this penalty's preview.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { if (self.value) kSimSpeedLowering.value = true; },
    }};
    inline TunableRegistry::GAHTunable<float> kWeightPenaltyFrac{{
        .section = "Speed-based Lowering", .group = "Scaling", .key = "WeightPenaltyFrac",
        .label = "Weapon Weight Penalty",
        .description = "Percentage of stiffness reduction at maximum equipped weapon weight",
        .defaultValue = 0.50f, .min = 0.01f, .max = 1.0f,
        .hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
        .inlineWithPrevious = true,
    }};

    inline TunableRegistry::GAHTunable<bool> kSimArmArmorWeightPenalty{{
        .section = "Speed-based Lowering", .group = "Scaling", .key = "SimArmArmorWeightPenalty",
        .label = "Simulate Arm Armor Weight Penalty",
        .description = "Simulates maximum equipped arm armor weight for this penalty's preview.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { if (self.value) kSimSpeedLowering.value = true; },
    }};
    inline TunableRegistry::GAHTunable<float> kArmArmorWeightPenaltyFrac{{
        .section = "Speed-based Lowering", .group = "Scaling", .key = "ArmArmorWeightPenaltyFrac",
        .label = "Arm Armor Weight Penalty",
        .description = "Percentage of stiffness reduction at maximum equipped arm armor weight",
        .defaultValue = 0.20f, .min = 0.01f, .max = 1.0f,
        .hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier
        .inlineWithPrevious = true,
    }};

    inline TunableRegistry::GAHTunable<bool> kSimFatiguePenalty{{
        .section = "Speed-based Lowering", .group = "Scaling", .key = "SimFatiguePenalty",
        .label = "Simulate Fatigue Penalty",
        .description = "Simulates 0 AP for this penalty's preview.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { if (self.value) kSimSpeedLowering.value = true; },
    }};
    inline TunableRegistry::GAHTunable<float> kFatiguePenaltyFrac{{
        .section = "Speed-based Lowering", .group = "Scaling", .key = "FatiguePenaltyFrac",
        .label = "Fatigue Penalty",
        .description = "Percentage of stiffness reduction at 0 AP",
        .defaultValue = 0.65f, .min = 0.01f, .max = 1.0f,
        .hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier
        .inlineWithPrevious = true,
    }};

    inline TunableRegistry::GAHTunable<bool> kSimStrBonus{{
        .section = "Speed-based Lowering", .group = "Scaling", .key = "SimStrBonus",
        .label = "Simulate Strength Bonus",
        .description = "Simulates 10 Strength for this bonus's preview.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { if (self.value) kSimSpeedLowering.value = true; },
    }};
    inline TunableRegistry::GAHTunable<float> kStrBonusFrac{{
        .section = "Speed-based Lowering", .group = "Scaling", .key = "StrBonusFrac",
        .label = "Strength Bonus",
        .description = "Percentage of stiffness increase at 10 Strength",
        .defaultValue = 0.55f, .min = 0.01f, .max = 1.0f,
        .hardMin = -1.0f, // feeds an unguarded (1 + frac*x) K multiplier
        .inlineWithPrevious = true,
    }};

    inline TunableRegistry::GAHTunable<bool> kSimCrouchBonus{{
        .section = "Speed-based Lowering", .group = "Scaling", .key = "SimCrouchBonus",
        .label = "Simulate Crouch Bonus",
        .description = "Simulates fully crouched for this bonus's preview.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { if (self.value) kSimSpeedLowering.value = true; },
    }};
    inline TunableRegistry::GAHTunable<float> kCrouchBonusFrac{{
        .section = "Speed-based Lowering", .group = "Scaling", .key = "CrouchBonusFrac",
        .label = "Crouch Bonus",
        .description = "Percentage of stiffness increase while crouched",
        .defaultValue = 0.25f, .min = 0.01f, .max = 1.0f,
        .hardMin = -1.0f, // feeds an unguarded (1 + frac*x) K multiplier
        .inlineWithPrevious = true,
    }};

    inline TunableRegistry::GAHTunable<bool> kSimPowerArmorBonus{{
        .section = "Speed-based Lowering", .group = "Scaling", .key = "SimPowerArmorBonus",
        .label = "Simulate Power Armor Bonus",
        .description = "Simulates power armor for this bonus's preview.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { if (self.value) kSimSpeedLowering.value = true; },
    }};
    inline TunableRegistry::GAHTunable<float> kPowerArmorBonusFrac{{
        .section = "Speed-based Lowering", .group = "Scaling", .key = "PowerArmorBonusFrac",
        .label = "Power Armor Bonus",
        .description = "Percentage of stiffness increase while using power armor",
        .defaultValue = 0.40f, .min = 0.01f, .max = 1.0f,
        .hardMin = -1.0f, // feeds an unguarded (1 + frac*x) K multiplier
        .inlineWithPrevious = true,
    }};

    inline TunableRegistry::GAHTunable<bool> kSimArmConditionPenalty{{
        .section = "Speed-based Lowering", .group = "Scaling", .key = "SimArmConditionPenalty",
        .label = "Simulate Arm Limb Condition Penalty",
        .description = "Simulates both arms fully crippled for this penalty's preview.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { if (self.value) kSimSpeedLowering.value = true; },
    }};
    inline TunableRegistry::GAHTunable<float> kArmConditionPenaltyFrac{{
        .section = "Speed-based Lowering", .group = "Scaling", .key = "ArmConditionPenaltyFrac",
        .label = "Arm Limb Condition Penalty",
        .description = "Percentage of stiffness reduction when both arms are crippled",
        .defaultValue = 0.70f, .min = 0.01f, .max = 1.0f,
        .hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier
        .inlineWithPrevious = true,
    }};

    inline TunableRegistry::GAHTunable<bool> kSimCombatPressureBonus{{
        .section = "Speed-based Lowering", .group = "Scaling", .key = "SimCombatPressureBonus",
        .label = "Simulate Combat Pressure Bonus",
        .description = "Simulates 100% Combat Pressure for this bonus's preview.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { if (self.value) kSimSpeedLowering.value = true; },
    }};
    inline TunableRegistry::GAHTunable<float> kCombatPressureBonusFrac{{
        .section = "Speed-based Lowering", .group = "Scaling", .key = "CombatPressureBonusFrac",
        .label = "Combat Pressure Bonus",
        .description = "Percentage of stiffness increase at 100% Combat Pressure, so the weapon "
            "follows movement more tightly under fire",
        .defaultValue = 0.65f, .min = 0.01f, .max = 1.0f,
        .hardMin = -1.0f, // feeds an unguarded (1 + frac*x) K multiplier
        .inlineWithPrevious = true,
    }};

    void Install();
    void Tick(float dt);

    void Reset();
    bool IsFastRaise();

    void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate);

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		float lowerFactor = 0.f;
		float lowerVelocity = 0.f;
		bool  fastRaiseActive = false;
		float strafeLateralFactor = 0.f;
		float strafeLateralVelocity = 0.f;
		float smoothedSpeed = 0.f;

		// Dynamic terms
		float target = 0.f;
		float speedFactor = 0.f;
		float magMult = 1.f;

		// Active spring physics
		float stiffnessK = 0.f;
		float dampingC = 0.f;

		// Spring-K multiplier breakdown (see SpeedLower.cpp's ComputeEffectiveSpringK)
		float weightMult = 1.f;
		float statMult = 1.f;
		float fatigueMult = 1.f;
		float armCondMult = 1.f;
		float crouchMult = 1.f;
		float combatPressureMult = 1.f;
		float powerArmorMult = 1.f;

		// Real applied value = lowerFactor * maxXxx (see GetNodeContribution).
		float maxStrafeLateral = 0.f;
		float maxTranslateY    = 0.f;
		float maxTranslateVert = 0.f;
		float maxRollAngle     = 0.f; // radians
		float maxPitchAngle    = 0.f; // radians
		float maxYawAngle      = 0.f; // radians

		bool  isPistolEquipped = false;
	};

	DebugData GetDebugData();
#endif
}
