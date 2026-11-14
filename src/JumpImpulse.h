#pragma once

#include "TunableRegistry.h"
#include "FatigueSystem.h"  // FatigueSystem::TriggerSyntheticJump, reused for this page's own Trigger Jump button

namespace JumpImpulse
{
	// Master switch. While off, Tick()/UpdateCameraInfo() do nothing and the spring reads at rest;
	// also grays out every other entry on this page.
	inline TunableRegistry::GAHTunable<bool> kEnabled{{
		.section = "Jump Impulses", .group = "Core", .key = "Enabled", .label = "Enabled",
		.description = "Master switch. When off, the jump impulse spring below produces no "
			"effect, and every other setting on this page is grayed out.",
		.defaultValue = true,
	}};

	// Injects a real synthetic Jump press (via FatigueSystem's wrapper) to preview the impulse and spring
	// without needing a reason to jump.
	inline TunableRegistry::GAHActionButton kSimTriggerJump{{
		.section = "Jump Impulses", .group = "Core", .key = "SimTriggerJump",
		.label = "Trigger Jump",
		.description = "Injects a real jump input to preview the impulse/spring below.",
		.invoke = [] { FatigueSystem::TriggerSyntheticJump(); },
	}};

	// ---- Tuning constants ----
	inline TunableRegistry::GAHTunable<float> kBaseImpulse{{
		.section = "Jump Impulses", .group = "Core", .key = "BaseImpulse",
		.label = "Translation Impulse",
		.description = "Vertical impulse strength to apply downward when jumping",
		.defaultValue = -120.0f, .min = -1000.0f, .max = -1.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kBaseRotImpulse{{
		.section = "Jump Impulses", .group = "Core", .key = "BaseRotImpulse",
		.label = "Rotation Impulse",
		.description = "Pitch impulse strength to apply downward when jumping",
		.defaultValue = 3.5f, .min = 0.01f, .max = 10.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kBaseK{{
		.section = "Jump Impulses", .group = "Core", .key = "BaseK",
		.label = "Spring Stiffness",
		.description = "Base stiffness to use on the spring for impulses from jumping",
		.defaultValue = 40.0f, .min = 1.0f, .max = 1000.0f,
		.hardMin = 0.0f, // negative K feeds sqrt() in the damping-C formula — see ARCHITECTURE.md#TunableRegistry
	}};
	inline TunableRegistry::GAHTunable<float> kDamping{{
		.section = "Jump Impulses", .group = "Core", .key = "Damping",
		.label = "Spring Damping Zeta",
		.description = "Damping ratio zeta to use on the spring for impulses from jumping",
		.defaultValue = 1.2f, .min = 0.01f, .max = 2.0f,
		.hardMin = 0.0f, // negative zeta injects energy every step instead of removing it
	}};

	// Safety caps, also used as clamp bounds in Tick(): a negative value gives lo > hi, which is undefined.
	// See ARCHITECTURE.md#TunableRegistry.
	inline TunableRegistry::GAHTunable<float> kMaxTransZ{{
		.section = "Jump Impulses", .group = "Core", .key = "MaxTransZ",
		.label = "Maximum Translation",
		.description = "Maximum units of translation allowed for impulses from jumping",
		.defaultValue = 12.0f, .min = 1.0f, .max = 100.0f,
		.hardMin = 0.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kMaxRotDeg{{
		.section = "Jump Impulses", .group = "Core", .key = "MaxRotDeg",
		.label = "Maximum Rotation",
		.description = "Maximum degrees of rotation allowed for impulses from jumping",
		.defaultValue = 28.6f, .min = 0.01f, .max = 100.0f,
		.hardMin = 0.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kMaxSpeed{{
		.section = "Jump Impulses", .group = "Core", .key = "MaxSpeed",
		.label = "Maximum Translation Speed",
		.description = "Maximum speed the spring's offset may change at for translation from "
			"impulses from jumping",
		.defaultValue = 300.0f, .min = 1.0f, .max = 1000.0f,
		.hardMin = 0.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kMaxRotSpeed{{
		.section = "Jump Impulses", .group = "Core", .key = "MaxRotSpeed",
		.label = "Maximum Rotation Speed",
		.description = "Maximum speed the spring's offset may change at for rotation from "
			"impulses from jumping",
		.defaultValue = 100.0f, .min = 1.0f, .max = 1000.0f,
		.hardMin = 0.0f,
	}};

	// Scaling (Magnitude): impulse magnitude, with its own isolation pool separate from Stiffness.
	// Crouch is excluded. See ARCHITECTURE.md#JumpImpulse.

	inline TunableRegistry::GAHTunable<bool> kSimMagWeightImpulsePenalty{{
		.section = "Jump Impulses", .group = "Scaling (Magnitude)", .key = "SimMagWeightImpulsePenalty",
		.label = "Simulate Weapon Weight Penalty",
		.description = "Simulates maximum equipped weapon weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kWeightImpulsePenaltyFrac{{
		.section = "Jump Impulses", .group = "Scaling (Magnitude)", .key = "WeightImpulsePenaltyFrac",
		.label = "Weapon Weight Penalty",
		.description = "Percentage of impulse magnitude increase at maximum equipped weapon weight",
		.defaultValue = 0.50f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimMagArmArmorWeightImpulsePenalty{{
		.section = "Jump Impulses", .group = "Scaling (Magnitude)", .key = "SimMagArmArmorWeightImpulsePenalty",
		.label = "Simulate Arm Armor Weight Penalty",
		.description = "Simulates maximum equipped arm armor weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kArmArmorWeightImpulsePenaltyFrac{{
		.section = "Jump Impulses", .group = "Scaling (Magnitude)", .key = "ArmArmorWeightImpulsePenaltyFrac",
		.label = "Arm Armor Weight Penalty",
		.description = "Percentage of impulse magnitude increase at maximum equipped arm armor weight",
		.defaultValue = 0.30f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimMagFatiguePenalty{{
		.section = "Jump Impulses", .group = "Scaling (Magnitude)", .key = "SimMagFatiguePenalty",
		.label = "Simulate Fatigue Penalty",
		.description = "Simulates 0 AP for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kFatigueImpulsePenaltyFrac{{
		.section = "Jump Impulses", .group = "Scaling (Magnitude)", .key = "FatigueImpulsePenaltyFrac",
		.label = "Fatigue Penalty",
		.description = "Percentage of impulse magnitude increase at 0 AP",
		.defaultValue = 0.50f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimMagStrengthBonus{{
		.section = "Jump Impulses", .group = "Scaling (Magnitude)", .key = "SimMagStrengthBonus",
		.label = "Simulate Strength Bonus",
		.description = "Simulates 10 Strength for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kStrImpulseBonusFrac{{
		.section = "Jump Impulses", .group = "Scaling (Magnitude)", .key = "StrImpulseBonusFrac",
		.label = "Strength Bonus",
		.description = "Percentage of impulse magnitude reduction at 10 Strength",
		.defaultValue = 0.50f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimMagMoveSpeedPenalty{{
		.section = "Jump Impulses", .group = "Scaling (Magnitude)", .key = "SimMagMoveSpeedPenalty",
		.label = "Simulate Movement Speed Penalty",
		.description = "Simulates maximum movement speed for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kMoveImpulsePenaltyFrac{{
		.section = "Jump Impulses", .group = "Scaling (Magnitude)", .key = "MoveImpulsePenaltyFrac",
		.label = "Movement Speed Penalty",
		.description = "Percentage of impulse magnitude increase at maximum move speed",
		.defaultValue = 0.25f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimMagPowerArmorBonus{{
		.section = "Jump Impulses", .group = "Scaling (Magnitude)", .key = "SimMagPowerArmorBonus",
		.label = "Simulate Power Armor Bonus",
		.description = "Simulates power armor for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kPowerArmorImpulseBonusFrac{{
		.section = "Jump Impulses", .group = "Scaling (Magnitude)", .key = "PowerArmorImpulseBonusFrac",
		.label = "Power Armor Bonus",
		.description = "Percentage of impulse magnitude reduction while using power armor",
		.defaultValue = 0.75f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimMagArmConditionPenalty{{
		.section = "Jump Impulses", .group = "Scaling (Magnitude)", .key = "SimMagArmConditionPenalty",
		.label = "Simulate Arm Limb Condition Penalty",
		.description = "Simulates both arms crippled for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kArmConditionImpulsePenaltyFrac{{
		.section = "Jump Impulses", .group = "Scaling (Magnitude)", .key = "ArmConditionImpulsePenaltyFrac",
		.label = "Arm Limb Condition Penalty",
		.description = "Percentage of impulse magnitude increase when both arms are crippled",
		.defaultValue = 1.00f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimMagCombatPressurePenalty{{
		.section = "Jump Impulses", .group = "Scaling (Magnitude)", .key = "SimMagCombatPressurePenalty",
		.label = "Simulate Combat Pressure Penalty",
		.description = "Simulates 100% Combat Pressure for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kCombatPressureImpulsePenaltyFrac{{
		.section = "Jump Impulses", .group = "Scaling (Magnitude)", .key = "CombatPressureImpulsePenaltyFrac",
		.label = "Combat Pressure Penalty",
		.description = "Percentage of impulse magnitude increase at 100% Combat Pressure",
		.defaultValue = 1.00f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	// Scaling (Stiffness): spring K, with its own isolation pool. Its Fatigue term uses GetControlFactor(),
	// not GetAPRatio() as Magnitude does. See ARCHITECTURE.md#JumpImpulse.

	inline TunableRegistry::GAHTunable<bool> kSimStiffWeightKPenalty{{
		.section = "Jump Impulses", .group = "Scaling (Stiffness)", .key = "SimStiffWeightKPenalty",
		.label = "Simulate Weapon Weight Penalty",
		.description = "Simulates maximum equipped weapon weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kWeightKPenaltyFrac{{
		.section = "Jump Impulses", .group = "Scaling (Stiffness)", .key = "WeightKPenaltyFrac",
		.label = "Weapon Weight Penalty",
		.description = "Percentage of stiffness reduction at maximum equipped weapon weight",
		.defaultValue = 0.40f, .min = 0.01f, .max = 1.0f,
		.hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimStiffArmArmorWeightKPenalty{{
		.section = "Jump Impulses", .group = "Scaling (Stiffness)", .key = "SimStiffArmArmorWeightKPenalty",
		.label = "Simulate Arm Armor Weight Penalty",
		.description = "Simulates maximum equipped arm armor weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kArmArmorWeightKPenaltyFrac{{
		.section = "Jump Impulses", .group = "Scaling (Stiffness)", .key = "ArmArmorWeightKPenaltyFrac",
		.label = "Arm Armor Weight Penalty",
		.description = "Percentage of stiffness reduction at maximum equipped arm armor weight",
		.defaultValue = 0.15f, .min = 0.01f, .max = 1.0f,
		.hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimStiffFatiguePenalty{{
		.section = "Jump Impulses", .group = "Scaling (Stiffness)", .key = "SimStiffFatiguePenalty",
		.label = "Simulate Fatigue Penalty",
		.description = "Simulates 0 AP for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kFatigueKPenaltyFrac{{
		.section = "Jump Impulses", .group = "Scaling (Stiffness)", .key = "FatigueKPenaltyFrac",
		.label = "Fatigue Penalty",
		.description = "Percentage of stiffness reduction at 0 AP",
		.defaultValue = 0.60f, .min = 0.01f, .max = 1.0f,
		.hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimStiffStrengthBonus{{
		.section = "Jump Impulses", .group = "Scaling (Stiffness)", .key = "SimStiffStrengthBonus",
		.label = "Simulate Strength Bonus",
		.description = "Simulates 10 Strength for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kStrKBonusFrac{{
		.section = "Jump Impulses", .group = "Scaling (Stiffness)", .key = "StrKBonusFrac",
		.label = "Strength Bonus",
		.description = "Percentage of stiffness increase at 10 Strength",
		.defaultValue = 0.50f, .min = 0.01f, .max = 1.0f,
		.hardMin = -1.0f, // feeds an unguarded (1 + frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimStiffMoveSpeedPenalty{{
		.section = "Jump Impulses", .group = "Scaling (Stiffness)", .key = "SimStiffMoveSpeedPenalty",
		.label = "Simulate Movement Speed Penalty",
		.description = "Simulates maximum movement speed for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kMoveKPenaltyFrac{{
		.section = "Jump Impulses", .group = "Scaling (Stiffness)", .key = "MoveKPenaltyFrac",
		.label = "Movement Speed Penalty",
		.description = "Percentage of stiffness reduction at maximum move speed",
		.defaultValue = 0.25f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimStiffPowerArmorBonus{{
		.section = "Jump Impulses", .group = "Scaling (Stiffness)", .key = "SimStiffPowerArmorBonus",
		.label = "Simulate Power Armor Bonus",
		.description = "Simulates power armor for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kPowerArmorKBonusFrac{{
		.section = "Jump Impulses", .group = "Scaling (Stiffness)", .key = "PowerArmorKBonusFrac",
		.label = "Power Armor Bonus",
		.description = "Percentage of stiffness increase while using power armor",
		.defaultValue = 0.50f, .min = 0.01f, .max = 1.0f,
		.hardMin = -1.0f, // feeds an unguarded (1 + frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimStiffArmConditionPenalty{{
		.section = "Jump Impulses", .group = "Scaling (Stiffness)", .key = "SimStiffArmConditionPenalty",
		.label = "Simulate Arm Limb Condition Penalty",
		.description = "Simulates both arms crippled for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kArmConditionKPenaltyFrac{{
		.section = "Jump Impulses", .group = "Scaling (Stiffness)", .key = "ArmConditionKPenaltyFrac",
		.label = "Arm Limb Condition Penalty",
		.description = "Percentage of stiffness reduction when both arms are crippled",
		.defaultValue = 0.80f, .min = 0.01f, .max = 1.0f,
		.hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimStiffCombatPressurePenalty{{
		.section = "Jump Impulses", .group = "Scaling (Stiffness)", .key = "SimStiffCombatPressurePenalty",
		.label = "Simulate Combat Pressure Penalty",
		.description = "Simulates 100% Combat Pressure for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kCombatPressureKPenaltyFrac{{
		.section = "Jump Impulses", .group = "Scaling (Stiffness)", .key = "CombatPressureKPenaltyFrac",
		.label = "Combat Pressure Penalty",
		.description = "Percentage of stiffness reduction at 100% Combat Pressure",
		.defaultValue = 0.60f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	void Install();
	void Tick(float dt);
	void Reset();
	void UpdateCameraInfo(float weaponForwardDepth, float weaponVerticalOffset, const RE::NiPoint3& worldDownInScreen);
	void GetNodeContribution(RE::NiPoint3& outTrans, RE::NiMatrix3& outRot);

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		float transOffset = 0.f;
		float transVelocity = 0.f;
		float rotOffset = 0.f;
		float rotVelocity = 0.f;
		bool  prevJumping = false;

		// Live clamp bounds (kMaxTransZ/kMaxRotRad) — exposed so the overlay's deflection bars
		// scale against the real tuning constants instead of a hardcoded duplicate.
		float maxTransZ = 0.f;
		float maxRotRad = 0.f;

		float pivotForwardDepth = 0.f;
		float pivotVertOffset = 0.f;
		RE::NiPoint3 worldDownInScreen{ 0.f, 0.f, -1.f };

		// Computed live parameters
		float effectiveK = 0.f;
		float effectiveC = 0.f;
		float impulseMult = 0.f;
		float pitchScale = 0.f;
		float appliedPitch = 0.f;
		RE::NiPoint3 appliedTrans{ 0.f, 0.f, 0.f };

		// Scaling components — spring K
		float baseK = 0.f;
		float weightKMult = 1.f;
		float strKMult = 1.f;
		float armCondKMult = 1.f;
		float moveKMult = 1.f;
		float fatigueKMult = 1.f;
		float powerArmorKMult = 1.f;
		float combatPressureKMult = 1.f;

		// Scaling components — impulse magnitude
		float weightImpulseMult = 1.f;
		float moveImpulseMult = 1.f;
		float fatigueImpulseMult = 1.f;
		float armCondImpulseMult = 1.f;
		float strImpulseMult = 1.f;
		float powerArmorImpulseMult = 1.f;
		float combatPressureImpulseMult = 1.f;
	};

	DebugData GetDebugData();
#endif
}
