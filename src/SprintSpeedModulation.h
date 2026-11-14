#pragma once
#include "TunableRegistry.h"

namespace SprintSpeedModulation
{
	// Tuning: see ARCHITECTURE.md#SprintSpeedModulation. This changes real movement speed, so Base Ramp Time shows a
	// live info message and the Scaling toggles isolate one term (they also apply to real sprints).

	// ---- Core ----

	// Master switch. When false, Update() removes any outstanding speedMult modifier and returns,
	// leaving vanilla sprint speed unmodified. Also grays out every other entry on this page.
	inline TunableRegistry::GAHTunable<bool> kEnabled{{
		.section = "Sprint Speed Modulation", .group = "Core", .key = "Enabled", .label = "Enabled",
		.description = "Master switch. While off, any speed modifier is removed and sprinting uses "
			"the vanilla speed with no ramp, and every other setting on this page (including "
			"Simulate toggles) is grayed out.",
		.defaultValue = true,
	}};

	// Observed FO4 player sprint multiplier the ramp is built around — deliberately not tunable.
	inline constexpr float kSprintSpeedMult = 1.8f;

	// pow(progress, exp) and pow(preBlend, 1/exp): a non-positive exponent divides by zero.
	inline TunableRegistry::GAHTunable<float> kRampCurveExp{{
		.section = "Sprint Speed Modulation", .group = "Core", .key = "RampCurveExp",
		.label = "Ramp Curve Exponent",
		.description = "Exponent to apply to the sprint speed ramp. >1 means a slow start and a fast finish",
		.defaultValue = 2.0f, .min = 0.1f, .max = 5.0f,
		.hardMin = 0.01f, // 1/exp in the pre-warm — see ARCHITECTURE.md#TunableRegistry
	}};
	// Carries a live info Notice with the current ramp time, refreshed from Update().
	inline TunableRegistry::GAHTunable<float> kBaseRampTime{{
		.section = "Sprint Speed Modulation", .group = "Core", .key = "BaseRampTime",
		.label = "Base Ramp Time",
		.description = "Seconds a sprint takes to ramp from your running speed up to full sprint "
			"speed, before scaling",
		.defaultValue = 0.80f, .min = 0.01f, .max = 5.0f,
	}};
	// Hard floor on the ramp time; Update() divides by the result, so it must stay positive.
	inline TunableRegistry::GAHTunable<float> kMinRampTime{{
		.section = "Sprint Speed Modulation", .group = "Core", .key = "MinRampTime",
		.label = "Minimum Ramp Time",
		.description = "Shortest the ramp can ever be after scaling is applied",
		.defaultValue = 0.50f, .min = 0.01f, .max = 5.0f,
		.hardMin = 0.01f, // dt / rampTime — a zero floor lets a fully-bonused ramp divide by zero
	}};
	inline TunableRegistry::GAHTunable<float> kDecayWindow{{
		.section = "Sprint Speed Modulation", .group = "Core", .key = "DecayWindow",
		.label = "Decay Window",
		.description = "Seconds the ramp takes to decay from full back to zero after you stop "
			"sprinting. Sprinting again before it finishes decaying resumes from where it left off",
		.defaultValue = 1.25f, .min = 0.05f, .max = 5.0f,
	}};

	// ---- Scaling: seconds added to (penalty) or removed from (bonus) the ramp. Each simulate toggle
	// forces its term to the maximum while every other term reads neutral (one isolation pool). ----

	inline TunableRegistry::GAHTunable<bool> kSimWeaponWeightPenalty{{
		.section = "Sprint Speed Modulation", .group = "Scaling", .key = "SimWeaponWeightPenalty",
		.label = "Simulate Weapon Weight Penalty",
		.description = "Simulates maximum equipped weapon weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kWeightRampPenalty_Seconds{{
		.section = "Sprint Speed Modulation", .group = "Scaling", .key = "WeightRampPenalty_Seconds",
		.label = "Weapon Weight Penalty",
		.description = "Seconds added to the ramp at maximum equipped weapon weight",
		.defaultValue = 0.35f, .min = 0.0f, .max = 5.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimArmorWeightPenalty{{
		.section = "Sprint Speed Modulation", .group = "Scaling", .key = "SimArmorWeightPenalty",
		.label = "Simulate Full Armor Weight Penalty",
		.description = "Simulates maximum equipped full-body armor weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kArmorRampPenalty_Seconds{{
		.section = "Sprint Speed Modulation", .group = "Scaling", .key = "ArmorRampPenalty_Seconds",
		.label = "Full Armor Weight Penalty",
		.description = "Seconds added to the ramp at maximum equipped full-body armor weight",
		.defaultValue = 0.60f, .min = 0.0f, .max = 5.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimFatiguePenalty{{
		.section = "Sprint Speed Modulation", .group = "Scaling", .key = "SimFatiguePenalty",
		.label = "Simulate Fatigue Penalty",
		.description = "Simulates 0 AP for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kFatigueRampPenalty_Seconds{{
		.section = "Sprint Speed Modulation", .group = "Scaling", .key = "FatigueRampPenalty_Seconds",
		.label = "Fatigue Penalty",
		.description = "Seconds added to the ramp at 0 AP",
		.defaultValue = 0.80f, .min = 0.0f, .max = 5.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimAgilityBonus{{
		.section = "Sprint Speed Modulation", .group = "Scaling", .key = "SimAgilityBonus",
		.label = "Simulate Agility Bonus",
		.description = "Simulates 10 Agility for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kAgilityRampBonus_Seconds{{
		.section = "Sprint Speed Modulation", .group = "Scaling", .key = "AgilityRampBonus_Seconds",
		.label = "Agility Bonus",
		.description = "Seconds removed from the ramp at 10 Agility",
		.defaultValue = 0.60f, .min = 0.0f, .max = 5.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimCrouchPenalty{{
		.section = "Sprint Speed Modulation", .group = "Scaling", .key = "SimCrouchPenalty",
		.label = "Simulate Crouch Penalty",
		.description = "Simulates fully crouched for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kCrouchRampPenalty_Seconds{{
		.section = "Sprint Speed Modulation", .group = "Scaling", .key = "CrouchRampPenalty_Seconds",
		.label = "Crouch Penalty",
		.description = "Seconds added to the ramp while crouched",
		.defaultValue = 0.60f, .min = 0.0f, .max = 5.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimPowerArmorBonus{{
		.section = "Sprint Speed Modulation", .group = "Scaling", .key = "SimPowerArmorBonus",
		.label = "Simulate Power Armor Bonus",
		.description = "Simulates power armor for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kPowerArmorRampBonus_Seconds{{
		.section = "Sprint Speed Modulation", .group = "Scaling", .key = "PowerArmorRampBonus_Seconds",
		.label = "Power Armor Bonus",
		.description = "Seconds removed from the ramp while using power armor",
		.defaultValue = 0.50f, .min = 0.0f, .max = 5.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimLegConditionPenalty{{
		.section = "Sprint Speed Modulation", .group = "Scaling", .key = "SimLegConditionPenalty",
		.label = "Simulate Leg Limb Condition Penalty",
		.description = "Simulates both legs fully crippled for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kLegConditionRampPenalty_Seconds{{
		.section = "Sprint Speed Modulation", .group = "Scaling", .key = "LegConditionRampPenalty_Seconds",
		.label = "Leg Limb Condition Penalty",
		.description = "Seconds added to the ramp when both legs are crippled",
		.defaultValue = 1.50f, .min = 0.0f, .max = 5.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimCombatPressurePenalty{{
		.section = "Sprint Speed Modulation", .group = "Scaling", .key = "SimCombatPressurePenalty",
		.label = "Simulate Combat Pressure Penalty",
		.description = "Simulates 100% Combat Pressure for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kCombatPressureRampPenalty_Seconds{{
		.section = "Sprint Speed Modulation", .group = "Scaling", .key = "CombatPressureRampPenalty_Seconds",
		.label = "Combat Pressure Penalty",
		.description = "Seconds added to the ramp at 100% Combat Pressure",
		.defaultValue = 0.40f, .min = 0.0f, .max = 5.0f, .inlineWithPrevious = true,
	}};

	void Install();
	void Update(float dt);
	void Reset();

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		float linearProgress = 0.f;
		float appliedModifier = 0.f;
		float preSprintSpeedMult = 0.f;
		bool  prevSprinting = false;

		float weaponLerp = 0.f;
		float armorLerp = 0.f;
		float agiLerp = 0.f;
		float apRatio = 0.f;
		float legCond = 0.f;
		float crouchBlend = 0.f;
		float combatPressure = 0.f;
		bool  inPowerArmor = false;

		float rampTime = 0.f;
		float currentBlend = 0.f;

		// Tuning constants
		float baseRampTime = 0.f;
		float weightRampPenalty_Seconds = 0.f;
		float armorRampPenalty_Seconds = 0.f;
		float fatigueRampPenalty_Seconds = 0.f;
		float agilityRampBonus_Seconds = 0.f;
		float legConditionRampPenalty_Seconds = 0.f;
		float crouchRampPenalty_Seconds = 0.f;
		float combatPressureRampPenalty_Seconds = 0.f;
		float powerArmorRampBonus_Seconds = 0.f;
		float minRampTime = 0.f;
	};

	DebugData GetDebugData();
#endif
}
