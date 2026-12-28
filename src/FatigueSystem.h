#pragma once

#include "TunableRegistry.h"

// FatigueSystem: AP drain while ADS, sway input, per-shot/per-jump AP cost, SPECIAL scaling, arm-armor weight penalty.
// See ARCHITECTURE.md#FatigueSystem.

namespace FatigueSystem
{
	// Forward-declared for kSimTriggerJump's invoke; a thin wrapper over InputBlockHooks::RequestSyntheticJumpPress().
	void TriggerSyntheticJump();

	// Tuning: see ARCHITECTURE.md#FatigueSystem.

	// Master switch. Gates only the AP-cost side effects (ADS drain/regen, jump cost); the scaling factors keep
	// updating so other modules never read stale values. Also grays out the rest of the page.
	inline TunableRegistry::GAHTunable<bool> kEnabled{{
		.section = "Fatigue System", .group = "", .key = "Enabled", .label = "Enabled",
		.description = "Master switch. When off, ADS AP drain/regen and jump AP cost stop applying, "
			"and every other setting on this page (including Simulate toggles) is grayed out.",
		.defaultValue = true,
	}};

	// ADS: AP drain rate while aiming (behavior table in ARCHITECTURE.md#FatigueSystem). No standalone ADS
	// simulate, since exercising it needs movement; each bonus/penalty has its own simulate toggle.

	inline TunableRegistry::GAHTunable<float> kStationaryADSDrain{{
		.section = "Fatigue System", .group = "ADS", .key = "StationaryADSDrain",
		.label = "Stationary ADS AP Drain Rate",
		.description = "AP drain rate to apply when stationary while in ADS",
		.defaultValue = 0.0f, .min = 0.0f, .max = 10.0f,
		.hardMin = 0.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kMovementDrainRate{{
		.section = "Fatigue System", .group = "ADS", .key = "MovementDrainRate",
		.label = "Moving ADS AP Drain Rate",
		.description = "AP drain rate to apply when moving at maximum movement speed while in ADS",
		.defaultValue = 2.5f, .min = 0.0f, .max = 10.0f,
		.hardMin = 0.0f,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimDrainWeaponPenalty{{
		.section = "Fatigue System", .group = "ADS", .key = "SimDrainWeaponPenalty",
		.label = "Simulate Weapon Weight Penalty",
		.description = "Simulates maximum equipped weapon weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kDrainWeaponPenaltyFrac_Heavy{{
		.section = "Fatigue System", .group = "ADS", .key = "DrainWeaponPenaltyFrac_Heavy",
		.label = "Weapon Weight Penalty",
		.description = "Percentage of AP drain rate increase at maximum equipped weapon weight "
			"while in ADS",
		.defaultValue = 0.10f, .min = 0.01f, .max = 1.0f,
		.hardMin = -1.0f, // unguarded (1+frac*x) drain multiplier
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimDrainArmorPenalty{{
		.section = "Fatigue System", .group = "ADS", .key = "SimDrainArmorPenalty",
		.label = "Simulate Full Armor Weight Penalty",
		.description = "Simulates maximum equipped full-body armor weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kDrainArmorPenaltyFrac_Heavy{{
		.section = "Fatigue System", .group = "ADS", .key = "DrainArmorPenaltyFrac_Heavy",
		.label = "Full Armor Weight Penalty",
		.description = "Percentage of AP drain rate increase at maximum equipped full-body armor "
			"weight while in ADS",
		.defaultValue = 0.20f, .min = 0.01f, .max = 1.0f,
		.hardMin = -1.0f, // unguarded (1+frac*x) drain multiplier
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimDrainEnduranceBonus{{
		.section = "Fatigue System", .group = "ADS", .key = "SimDrainEnduranceBonus",
		.label = "Simulate Endurance Bonus",
		.description = "Simulates 10 Endurance for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kEndDrainBonusFrac_Max{{
		.section = "Fatigue System", .group = "ADS", .key = "EndDrainBonusFrac_Max",
		.label = "Endurance Bonus",
		.description = "Percentage of AP drain rate reduction at 10 endurance while in ADS",
		.defaultValue = 0.65f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimDrainCrouchBonus{{
		.section = "Fatigue System", .group = "ADS", .key = "SimDrainCrouchBonus",
		.label = "Simulate Crouch Bonus",
		.description = "Simulates being crouched for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	// Also applied to stationary-ADS regen (see ARCHITECTURE.md#FatigueSystem); the simulate toggle above
	// only isolates the drain formula.
	inline TunableRegistry::GAHTunable<float> kCrouchFatigueRateFrac{{
		.section = "Fatigue System", .group = "ADS", .key = "CrouchFatigueRateFrac",
		.label = "Crouch Bonus",
		.description = "Percentage of AP drain rate reduction while crouched and in ADS",
		.defaultValue = 0.50f, .min = 0.01f, .max = 1.0f,
		.hardMin = 0.0f, // used directly as a drain/regen multiplier, not a (1-frac) shape — keep non-negative
		.inlineWithPrevious = true,
	}};

	// Feeds the Endurance term of the fatigue onset curve (SpecialScaling), not the ADS drain above.
	inline TunableRegistry::GAHTunable<float> kEndCurveBonusFrac_Max{{
		.section = "Fatigue System", .group = "ADS", .key = "EndCurveBonusFrac_Max",
		.label = "Endurance Fatigue Onset Bonus",
		.description = "Percentage by which the onset of fatigue sway is delayed at 10 Endurance",
		.defaultValue = 0.35f, .min = 0.0f, .max = 1.0f,
	}};

	// ---- Jumping: per-jump AP cost + jump-height scaling ----

	// Injects a real synthetic Jump press (InputBlockHooks::RequestSyntheticJumpPress) to preview the AP cost
	// and jump height. See ARCHITECTURE.md#FatigueSystem.
	inline TunableRegistry::GAHActionButton kSimTriggerJump{{
		.section = "Fatigue System", .group = "Jumping", .key = "SimTriggerJump",
		.label = "Trigger Jump",
		.description = "Injects a real jump input to preview the AP cost and jump-height formula below.",
		.invoke = [] { TriggerSyntheticJump(); },
	}};

	inline TunableRegistry::GAHTunable<float> kBaseJumpAPCost{{
		.section = "Fatigue System", .group = "Jumping", .key = "BaseJumpAPCost",
		.label = "Base Jumping AP Cost",
		.description = "Base AP cost to apply on each jump",
		.defaultValue = 5.0f, .min = 1.0f, .max = 100.0f,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimJumpWeaponWeightPenalty{{
		.section = "Fatigue System", .group = "Jumping", .key = "SimJumpWeaponWeightPenalty",
		.label = "Simulate Weapon Weight Penalty",
		.description = "Simulates maximum equipped weapon weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kJumpHeightPenaltyFrac_Weapon{{
		.section = "Fatigue System", .group = "Jumping", .key = "JumpHeightPenaltyFrac_Weapon",
		.label = "Weapon Weight Jump Height Penalty",
		.description = "Percentage of jump height reduction at maximum equipped weapon weight",
		.defaultValue = 0.15f, .min = 0.01f, .max = 1.0f,
		.hardMax = 1.0f, // unguarded (1-frac*x) jump-height multiplier
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimJumpArmorWeightPenalty{{
		.section = "Fatigue System", .group = "Jumping", .key = "SimJumpArmorWeightPenalty",
		.label = "Simulate Full Armor Weight Penalty",
		.description = "Simulates maximum equipped full-body armor weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kJumpHeightPenaltyFrac_Armor{{
		.section = "Fatigue System", .group = "Jumping", .key = "JumpHeightPenaltyFrac_Armor",
		.label = "Full Armor Weight Penalty",
		.description = "Percentage of jump height reduction at maximum equipped full-body armor weight",
		.defaultValue = 0.40f, .min = 0.01f, .max = 1.0f,
		.hardMax = 1.0f, // unguarded (1-frac*x) jump-height multiplier
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimJumpFatiguePenalty{{
		.section = "Fatigue System", .group = "Jumping", .key = "SimJumpFatiguePenalty",
		.label = "Simulate Fatigue Penalty",
		.description = "Simulates 0 AP for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kJumpHeightPenaltyFrac_Fatigue{{
		.section = "Fatigue System", .group = "Jumping", .key = "JumpHeightPenaltyFrac_Fatigue",
		.label = "Fatigue Penalty",
		.description = "Percentage of jump height reduction at 0 AP",
		.defaultValue = 0.60f, .min = 0.01f, .max = 1.0f,
		.hardMax = 1.0f, // unguarded (1-frac*x) jump-height multiplier
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<float> kJumpHeightFatigueCurveExp{{
		.section = "Fatigue System", .group = "Jumping", .key = "JumpHeightFatigueCurveExp",
		.label = "Fatigue Curve Exponent",
		.description = "Exponent to use on the curve for jump height as AP depletes. >1 makes jump "
			"height more forgiving at moderate AP",
		.defaultValue = 3.00f, .min = 0.01f, .max = 10.0f,
		.hardMin = 0.0f, // pow(0, negative) = Inf — see ARCHITECTURE.md#TunableRegistry
	}};

	inline TunableRegistry::GAHTunable<bool> kSimJumpStrBonus{{
		.section = "Fatigue System", .group = "Jumping", .key = "SimJumpStrBonus",
		.label = "Simulate Strength Bonus",
		.description = "Simulates 10 Strength for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kJumpHeightBonusFrac_Str{{
		.section = "Fatigue System", .group = "Jumping", .key = "JumpHeightBonusFrac_Str",
		.label = "Strength Bonus",
		.description = "Percentage of jump height increase at 10 strength",
		.defaultValue = 0.20f, .min = 0.01f, .max = 1.0f,
		.hardMin = -1.0f, // unguarded (1+frac*x) jump-height multiplier
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimJumpSpeedBonus{{
		.section = "Fatigue System", .group = "Jumping", .key = "SimJumpSpeedBonus",
		.label = "Simulate Movement Speed Bonus",
		.description = "Simulates maximum movement speed for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kJumpHeightBonusFrac_Speed{{
		.section = "Fatigue System", .group = "Jumping", .key = "JumpHeightBonusFrac_Speed",
		.label = "Movement Speed Bonus",
		.description = "Percentage of jump height increase at maximum move speed",
		.defaultValue = 0.50f, .min = 0.01f, .max = 1.0f,
		.hardMin = -1.0f, // unguarded (1+frac*x) jump-height multiplier
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<float> kJumpHeightSpeedCurveExp{{
		.section = "Fatigue System", .group = "Jumping", .key = "JumpHeightSpeedCurveExp",
		.label = "Movement Speed Curve Exponent",
		.description = "Exponent to use on the curve for jump height as movement speed changes. "
			">1 makes jump height more forgiving at lower movement speeds",
		.defaultValue = 2.00f, .min = 0.01f, .max = 10.0f,
		.hardMin = 0.0f, // pow(0, negative) = Inf — see ARCHITECTURE.md#TunableRegistry
	}};

	inline TunableRegistry::GAHTunable<bool> kSimJumpPowerArmorBonus{{
		.section = "Fatigue System", .group = "Jumping", .key = "SimJumpPowerArmorBonus",
		.label = "Simulate Power Armor Bonus",
		.description = "Simulates wearing power armor for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kJumpHeightBonusFrac_PowerArmor{{
		.section = "Fatigue System", .group = "Jumping", .key = "JumpHeightBonusFrac_PowerArmor",
		.label = "Power Armor Bonus",
		.description = "Percentage of jump height increase while using power armor",
		.defaultValue = 0.40f, .min = 0.01f, .max = 1.0f,
		.hardMin = -1.0f, // unguarded bool-gated (1+frac) jump-height multiplier
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimJumpLegConditionPenalty{{
		.section = "Fatigue System", .group = "Jumping", .key = "SimJumpLegConditionPenalty",
		.label = "Simulate Leg Limb Condition Penalty",
		.description = "Simulates both legs fully crippled for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kJumpHeightPenaltyFrac_Leg{{
		.section = "Fatigue System", .group = "Jumping", .key = "JumpHeightPenaltyFrac_Leg",
		.label = "Leg Limb Condition Penalty",
		.description = "Percentage of jump height reduction when both legs are crippled",
		.defaultValue = 0.80f, .min = 0.01f, .max = 1.0f,
		.hardMax = 1.0f, // unguarded (1-frac*x) jump-height multiplier
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimJumpCombatPressurePenalty{{
		.section = "Fatigue System", .group = "Jumping", .key = "SimJumpCombatPressurePenalty",
		.label = "Simulate Combat Pressure Penalty",
		.description = "Simulates 100% Combat Pressure for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kJumpHeightPenaltyFrac_CombatPressure{{
		.section = "Fatigue System", .group = "Jumping", .key = "JumpHeightPenaltyFrac_CombatPressure",
		.label = "Combat Pressure Penalty",
		.description = "Percentage of jump height reduction at 100% Combat Pressure",
		.defaultValue = 0.20f, .min = 0.01f, .max = 1.0f,
		.hardMax = 1.0f, // unguarded (1-frac*x) jump-height multiplier
		.inlineWithPrevious = true,
	}};

	void Install(); // idempotent
	void SetADS(bool a_active);
	void Tick(float a_dt); // a_dt clamped to [0.001, 0.1]
	void Release();

	[[nodiscard]] float GetAPRatio(); // [0,1], 0 = empty

	// [1.0 Fresh, 0.0 Exhausted] raw AP-depletion curve; each consumer applies its own penalty constant.
	[[nodiscard]] float GetControlFactor();
	[[nodiscard]] float GetArmConditionFactor();  // [0,1]
	[[nodiscard]] float GetLegConditionFactor();  // [0,1]

	// Combined AP drain multiplier (weapon + armor weight, Endurance), isolated by the ADS simulate toggles.
	// Also feeds jump AP cost, so a simulated preview affects both. See ARCHITECTURE.md#FatigueSystem.
	[[nodiscard]] float GetDrainScale();

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		// ADS AP Usage
		bool  adsActive = false;
		float currentAP = 0.f;
		float maxAP = 0.f;
		float apRatio = 0.f;
		float frozenAP = -1.f;
		float effectiveDrainRate = 0.f;
		float vanillaRegenRate = 0.f;
		float activeCrouchRegen = 0.f;
		float drainScale = 1.f;      // GetDrainScale() — weapon/armor/Endurance, preview-able unconditionally
		float crouchDrainMult = 1.f; // Crouch Bonus term, preview-able unconditionally

		// Factors & Conditions
		float controlFactor = 1.f;
		float armCondition = 1.f;
		float legCondition = 1.f;

		// Jump Scaling
		bool  isJumping = false;
		float baseJumpHeight = -1.f;
		float currentJumpHeight = -1.f;
		float jumpCost = 0.f;
		float weaponMult = 1.f;
		float armorMult = 1.f;
		float fatigueMult = 1.f;
		float strMult = 1.f;
		float speedMult = 1.f;
		float powerArmorMult = 1.f;
		float legMult = 1.f;
		float combatPressureMult = 1.f;
	};

	DebugData GetDebugData();
#endif
}
