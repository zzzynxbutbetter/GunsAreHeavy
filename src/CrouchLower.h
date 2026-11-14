#pragma once

#include "TunableRegistry.h"

namespace CrouchLower
{
	// Forward-declared for the Core simulate toggles' onChanged, like CQBAiming::SetSimulatedActive.
	void SyncSimCrouchPose(bool a_value, bool a_fromFast);

	// Tuning: see ARCHITECTURE.md#CrouchLower.

	// Master switch. While off, Tick()/GetNodeContribution() are inert; also grays out every other entry
	// on this page, including the Simulate toggles.
	inline TunableRegistry::GAHTunable<bool> kEnabled{{
		.section = "Crouch-based Lowering", .group = "Core", .key = "Enabled", .label = "Enabled",
		.description = "Master switch. When off, the crouch lowering pose produces no effect, and "
			"every other setting on this page (including Simulate toggles) is grayed out.",
		.defaultValue = true,
	}};

	// Simulate pair: force the crouch pose on/off without crouching. Both always show the same state; the
	// one clicked picks the Normal or Fast spring. See ARCHITECTURE.md#CrouchLower.
	inline TunableRegistry::GAHTunable<bool> kSimCrouchPoseNormal{{
		.section = "Crouch-based Lowering", .group = "Core", .key = "SimCrouchPoseNormal",
		.label = "Simulate Normal Crouch Pose",
		.description = "Forces the crouch lowering pose fully on/off for preview using the Normal "
			"spring. Synced with Simulate Fast Crouch Pose below — toggling either one drives both.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			SyncSimCrouchPose(self.value, /*a_fromFast=*/false);
		},
	}};
	inline TunableRegistry::GAHTunable<bool> kSimCrouchPoseFast{{
		.section = "Crouch-based Lowering", .group = "Core", .key = "SimCrouchPoseFast",
		.label = "Simulate Fast Crouch Pose",
		.description = "Forces the crouch lowering pose fully on/off for preview using the Fast "
			"(firing-suppression-recovery) spring. Synced with Simulate Normal Crouch Pose above — "
			"toggling either one drives both.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			SyncSimCrouchPose(self.value, /*a_fromFast=*/true);
		},
	}};

	// ---- Core: pose spring, translate/rotate offsets ----

	// Key kept as kIgnoreRaiseSuppression but the meaning is flipped from the old constant:
	// true = firing suppression neutralizes the pose, false = only ADS does.
	inline TunableRegistry::GAHTunable<bool> kIgnoreRaiseSuppression{{
		.section = "Crouch-based Lowering", .group = "Core", .key = "IgnoreRaiseSuppression",
		.label = "Use Firing Suppression",
		.description = "Firing the weapon causes the pose from this system to temporarily neutralize.",
		.defaultValue = false,
	}};

	inline TunableRegistry::GAHTunable<float> kSpringK_Normal{{
		.section = "Crouch-based Lowering", .group = "Core", .key = "SpringK_Normal",
		.label = "Normal Spring Stiffness",
		.description = "Spring stiffness used in normal transitions",
		.defaultValue = 40.0f, .min = 1.0f, .max = 1000.0f,
		.hardMin = 0.0f, // negative K feeds sqrt() in the damping-C formula — see ARCHITECTURE.md#TunableRegistry
	}};
	inline TunableRegistry::GAHTunable<float> kSpringK_Fast{{
		.section = "Crouch-based Lowering", .group = "Core", .key = "SpringK_Fast",
		.label = "Fast Spring Stiffness",
		.description = "Spring stiffness used by firing suppression",
		.defaultValue = 400.0f, .min = 1.0f, .max = 1000.0f,
		.hardMin = 0.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kDampingRatio{{
		.section = "Crouch-based Lowering", .group = "Core", .key = "DampingRatio",
		.label = "Spring Damping Zeta",
		.description = "Fixed damping ratio for the spring that smooths pose transitions",
		.defaultValue = 1.2f, .min = 0.01f, .max = 2.0f,
		.hardMin = 0.0f, // negative zeta injects energy every step instead of removing it
	}};

	inline TunableRegistry::GAHTunable<float> kFidgetSettleSpeedThreshold{{
		.section = "Crouch-based Lowering", .group = "Core", .key = "FidgetSettleSpeedThreshold",
		.label = "Fidget Threshold",
		.description = "Velocity threshold at which a fidget animation is triggered while the pose "
			"transition is underway",
		.defaultValue = 0.15f, .min = 0.01f, .max = 1.0f,
	}};

	inline TunableRegistry::GAHTunable<float> kCrouchTranslateX{{
		.section = "Crouch-based Lowering", .group = "Core", .key = "CrouchTranslateX",
		.label = "X Translation",
		.description = "Units along the X direction the weapon should translate when crouching",
		.defaultValue = -1.5f, .min = -10.0f, .max = 10.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kCrouchTranslateY{{
		.section = "Crouch-based Lowering", .group = "Core", .key = "CrouchTranslateY",
		.label = "Y Translation",
		.description = "Units along the Y direction the weapon should translate when crouching",
		.defaultValue = 0.00f, .min = -10.0f, .max = 10.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kCrouchTranslateVert{{
		.section = "Crouch-based Lowering", .group = "Core", .key = "CrouchTranslateVert",
		.label = "Z Translation",
		.description = "Units along the Z direction the weapon should translate when crouching",
		.defaultValue = -3.0f, .min = -10.0f, .max = 10.0f,
	}};

	inline TunableRegistry::GAHTunable<float> kCrouchRollAngleDeg{{
		.section = "Crouch-based Lowering", .group = "Core", .key = "CrouchRollAngleDeg",
		.label = "Roll Angle",
		.description = "Roll angle to be applied to the weapon when crouching",
		.defaultValue = -12.0f, .min = -180.0f, .max = 180.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kCrouchPitchAngleDeg{{
		.section = "Crouch-based Lowering", .group = "Core", .key = "CrouchPitchAngleDeg",
		.label = "Pitch Angle",
		.description = "Pitch angle to be applied to the weapon when crouching",
		.defaultValue = 0.0f, .min = -180.0f, .max = 180.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kCrouchYawAngleDeg{{
		.section = "Crouch-based Lowering", .group = "Core", .key = "CrouchYawAngleDeg",
		.label = "Yaw Angle",
		.description = "Yaw angle to be applied to the weapon when crouching",
		.defaultValue = 0.0f, .min = -180.0f, .max = 180.0f,
	}};

	// Scaling: pose spring stiffness (K multiplier), see ComputeEffectiveSpringK. Each simulate toggle forces one
	// factor to max, the rest to neutral, and engages the crouch pose pair. See ARCHITECTURE.md#CrouchLower.

	inline TunableRegistry::GAHTunable<bool> kSimWeightPenalty{{
		.section = "Crouch-based Lowering", .group = "Scaling", .key = "SimWeightPenalty",
		.label = "Simulate Weapon Weight Penalty",
		.description = "Simulates maximum equipped weapon weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			if (self.value) { SyncSimCrouchPose(true, /*a_fromFast=*/false); }
		},
	}};
	inline TunableRegistry::GAHTunable<float> kWeightPenaltyFrac{{
		.section = "Crouch-based Lowering", .group = "Scaling", .key = "WeightPenaltyFrac",
		.label = "Weapon Weight Penalty",
		.description = "Percentage of stiffness reduction at maximum equipped weapon weight",
		.defaultValue = 0.40f, .min = 0.01f, .max = 1.0f,
		.hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimArmArmorWeightPenalty{{
		.section = "Crouch-based Lowering", .group = "Scaling", .key = "SimArmArmorWeightPenalty",
		.label = "Simulate Arm Armor Weight Penalty",
		.description = "Simulates maximum equipped arm armor weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			if (self.value) { SyncSimCrouchPose(true, /*a_fromFast=*/false); }
		},
	}};
	inline TunableRegistry::GAHTunable<float> kArmArmorWeightPenaltyFrac{{
		.section = "Crouch-based Lowering", .group = "Scaling", .key = "ArmArmorWeightPenaltyFrac",
		.label = "Arm Armor Weight Penalty",
		.description = "Percentage of stiffness reduction at maximum equipped arm armor weight",
		.defaultValue = 0.15f, .min = 0.01f, .max = 1.0f,
		.hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimFatiguePenalty{{
		.section = "Crouch-based Lowering", .group = "Scaling", .key = "SimFatiguePenalty",
		.label = "Simulate Fatigue Penalty",
		.description = "Simulates 0 AP for this penalty's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			if (self.value) { SyncSimCrouchPose(true, /*a_fromFast=*/false); }
		},
	}};
	inline TunableRegistry::GAHTunable<float> kFatiguePenaltyFrac{{
		.section = "Crouch-based Lowering", .group = "Scaling", .key = "FatiguePenaltyFrac",
		.label = "Fatigue Penalty",
		.description = "Percentage of stiffness reduction at 0 AP",
		.defaultValue = 0.50f, .min = 0.01f, .max = 1.0f,
		.hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimStrBonus{{
		.section = "Crouch-based Lowering", .group = "Scaling", .key = "SimStrBonus",
		.label = "Simulate Strength Bonus",
		.description = "Simulates 10 Strength for this bonus's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			if (self.value) { SyncSimCrouchPose(true, /*a_fromFast=*/false); }
		},
	}};
	inline TunableRegistry::GAHTunable<float> kStrBonusFrac{{
		.section = "Crouch-based Lowering", .group = "Scaling", .key = "StrBonusFrac",
		.label = "Strength Bonus",
		.description = "Percentage of stiffness increase at 10 strength",
		.defaultValue = 0.40f, .min = 0.01f, .max = 1.0f,
		.hardMin = -1.0f, // feeds an unguarded (1 + frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimMovePenalty{{
		.section = "Crouch-based Lowering", .group = "Scaling", .key = "SimMovePenalty",
		.label = "Simulate Movement Speed Penalty",
		.description = "Simulates maximum move speed for this penalty's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			if (self.value) { SyncSimCrouchPose(true, /*a_fromFast=*/false); }
		},
	}};
	inline TunableRegistry::GAHTunable<float> kMovePenaltyFrac{{
		.section = "Crouch-based Lowering", .group = "Scaling", .key = "MovePenaltyFrac",
		.label = "Movement Speed Penalty",
		.description = "Percentage of stiffness reduction at maximum move speed",
		.defaultValue = 0.30f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimPowerArmorBonus{{
		.section = "Crouch-based Lowering", .group = "Scaling", .key = "SimPowerArmorBonus",
		.label = "Simulate Power Armor Bonus",
		.description = "Simulates power armor for this bonus's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			if (self.value) { SyncSimCrouchPose(true, /*a_fromFast=*/false); }
		},
	}};
	inline TunableRegistry::GAHTunable<float> kPowerArmorBonusFrac{{
		.section = "Crouch-based Lowering", .group = "Scaling", .key = "PowerArmorBonusFrac",
		.label = "Power Armor Bonus",
		.description = "Percentage of stiffness increase while using power armor",
		.defaultValue = 0.60f, .min = 0.01f, .max = 1.0f,
		.hardMin = -1.0f, // feeds an unguarded (1 + frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimArmConditionPenalty{{
		.section = "Crouch-based Lowering", .group = "Scaling", .key = "SimArmConditionPenalty",
		.label = "Simulate Arm Limb Condition Penalty",
		.description = "Simulates both arms fully crippled for this penalty's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			if (self.value) { SyncSimCrouchPose(true, /*a_fromFast=*/false); }
		},
	}};
	inline TunableRegistry::GAHTunable<float> kArmConditionPenaltyFrac{{
		.section = "Crouch-based Lowering", .group = "Scaling", .key = "ArmConditionPenaltyFrac",
		.label = "Arm Limb Condition Penalty",
		.description = "Percentage of stiffness reduction when both arms are crippled",
		.defaultValue = 0.70f, .min = 0.01f, .max = 1.0f,
		.hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimCombatPressurePenalty{{
		.section = "Crouch-based Lowering", .group = "Scaling", .key = "SimCombatPressurePenalty",
		.label = "Simulate Combat Pressure Penalty",
		.description = "Simulates 100% Combat Pressure for this penalty's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			if (self.value) { SyncSimCrouchPose(true, /*a_fromFast=*/false); }
		},
	}};
	inline TunableRegistry::GAHTunable<float> kCombatPressurePenaltyFrac{{
		.section = "Crouch-based Lowering", .group = "Scaling", .key = "CombatPressurePenaltyFrac",
		.label = "Combat Pressure Penalty",
		.description = "Percentage of stiffness reduction at 100% Combat Pressure",
		.defaultValue = 0.50f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	void Install();
	void Tick(float dt);

	void Reset();
	bool IsFastRaise();

	void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate);

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		float crouchFactor = 0.f;
		float crouchVelocity = 0.f;
		bool  fastRaiseActive = false;

		// Dynamic terms
		float target = 0.f;
		bool  isCrouching = false;
		float magMult = 1.f;

		// Active spring physics
		float stiffnessK = 0.f;
		float dampingC = 0.f;

		// Spring-K multiplier breakdown (see CrouchLower.cpp's ComputeEffectiveSpringK)
		float weightMult = 1.f;
		float statMult = 1.f;
		float fatigueMult = 1.f;
		float armCondMult = 1.f;
		float moveMult = 1.f;
		float combatPressureMult = 1.f;
		float powerArmorMult = 1.f;

		// Real applied value = crouchFactor * maxXxx (see GetNodeContribution).
		float maxRollAngle     = 0.f;
		float maxPitchAngle    = 0.f;
		float maxYawAngle      = 0.f;
		float maxTranslateX    = 0.f;
		float maxTranslateY    = 0.f;
		float maxTranslateVert = 0.f;
	};

	DebugData GetDebugData();
#endif
}
