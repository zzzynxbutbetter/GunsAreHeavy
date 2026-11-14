#pragma once
#include "TunableRegistry.h"

namespace SprintTransition
{
	// Tuning: see ARCHITECTURE.md#SprintTransition. Tested by sprinting with the menu closed; Entry and Exit Scaling
	// each have their own isolation pool, and no simulation moves the character.

	// Master switch. While off, Update() clears the sprint follower and the tracking getters read false/0;
	// also grays out the rest of the page.
	inline TunableRegistry::GAHTunable<bool> kEnabled{{
		.section = "Sprint Transitions", .group = "Entry", .key = "Enabled", .label = "Enabled",
		.description = "Master switch. While off, the sprint follower is cleared and sprinting "
			"behaves as in the base game, and every other setting on this page (including Simulate "
			"toggles) is grayed out.",
		.defaultValue = true,
	}};

	// Entry (when a sprint begins). Each window is where the Hill curve (t^n / (K^n + t^n)) is half done, not where
	// it ends; K is clamped to the Minimum Window after scaling.

	// Entry only: initial blend at t=0 (the cancelled share is 1 - this).
	inline TunableRegistry::GAHTunable<float> kSprint_MinBlend{{
		.section = "Sprint Transitions", .group = "Entry", .key = "Sprint_MinBlend",
		.label = "Initial Blend",
		.description = "Percentage of the sprint animation's weapon motion that is let through at the "
			"instant a sprint begins. The rest is cancelled to keep the weapon steady, and that "
			"cancelled part fades out over the entry window",
		.defaultValue = 0.15f, .min = 0.0f, .max = 1.0f,
		.hardMin = 0.0f, .hardMax = 1.0f, // clamp(blend, MinBlend, 1.0) — a value above 1 inverts the bounds
	}};
	inline TunableRegistry::GAHTunable<float> kSprint_BaseWindow{{
		.section = "Sprint Transitions", .group = "Entry", .key = "Sprint_BaseWindow",
		.label = "Base Window",
		.description = "Seconds into a sprint at which the cancellation is half faded out, before scaling. Longer values hold the weapon steady for longer into the sprint",
		.defaultValue = 0.65f, .min = 0.01f, .max = 5.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kSprintEntry_Steepness{{
		.section = "Sprint Transitions", .group = "Entry", .key = "SprintEntry_Steepness",
		.label = "Entry Steepness",
		.description = "How sharply the cancellation fades out around the middle of the entry window. Low values fade out gradually, high values hold the weapon steady for longer and then release it quickly",
		.defaultValue = 4.25f, .min = 0.5f, .max = 15.0f,
		.hardMin = 0.01f, // the curve exponent — non-positive flattens or inverts the fade
	}};
	inline TunableRegistry::GAHTunable<float> kSprintEntry_MinWindow{{
		.section = "Sprint Transitions", .group = "Entry", .key = "SprintEntry_MinWindow",
		.label = "Minimum Entry Window",
		.description = "Shortest the entry window can ever be after scaling is applied",
		.defaultValue = 0.10f, .min = 0.01f, .max = 5.0f,
		.hardMin = 0.01f, // pow(negative K, n) is NaN — the floor keeps K positive
	}};

	// ---- Entry Scaling: seconds added to (penalty) or removed from (bonus) the entry window. Each
	// simulate toggle forces its term to the maximum while every other term reads neutral. ----

	inline TunableRegistry::GAHTunable<bool> kSimEntryWeightPenalty{{
		.section = "Sprint Transitions", .group = "Entry Scaling", .key = "SimEntryWeightPenalty",
		.label = "Simulate Weapon Weight Penalty",
		.description = "Simulates maximum equipped weapon weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kSprint_WeightPenalty_Seconds{{
		.section = "Sprint Transitions", .group = "Entry Scaling", .key = "Sprint_WeightPenalty_Seconds",
		.label = "Weapon Weight Penalty",
		.description = "Seconds added to the entry window at maximum equipped weapon weight",
		.defaultValue = 0.50f, .min = 0.0f, .max = 5.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimEntryArmPenalty{{
		.section = "Sprint Transitions", .group = "Entry Scaling", .key = "SimEntryArmPenalty",
		.label = "Simulate Arm Armor Weight Penalty",
		.description = "Simulates maximum equipped arm armor weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kSprint_ArmPenalty_Seconds{{
		.section = "Sprint Transitions", .group = "Entry Scaling", .key = "Sprint_ArmPenalty_Seconds",
		.label = "Arm Armor Weight Penalty",
		.description = "Seconds added to the entry window at maximum equipped arm armor weight",
		.defaultValue = 0.20f, .min = 0.0f, .max = 5.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimEntryFatiguePenalty{{
		.section = "Sprint Transitions", .group = "Entry Scaling", .key = "SimEntryFatiguePenalty",
		.label = "Simulate Fatigue Penalty",
		.description = "Simulates 0 AP for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kSprint_FatiguePenalty_Seconds{{
		.section = "Sprint Transitions", .group = "Entry Scaling", .key = "Sprint_FatiguePenalty_Seconds",
		.label = "Fatigue Penalty",
		.description = "Seconds added to the entry window at 0 AP",
		.defaultValue = 0.40f, .min = 0.0f, .max = 5.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimEntryStrBonus{{
		.section = "Sprint Transitions", .group = "Entry Scaling", .key = "SimEntryStrBonus",
		.label = "Simulate Strength Bonus",
		.description = "Simulates 10 Strength for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kSprint_StrBonus_Seconds{{
		.section = "Sprint Transitions", .group = "Entry Scaling", .key = "Sprint_StrBonus_Seconds",
		.label = "Strength Bonus",
		.description = "Seconds removed from the entry window at 10 Strength. Disabled by default",
		.defaultValue = 0.00f, .min = 0.0f, .max = 5.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimEntryMoveBonus{{
		.section = "Sprint Transitions", .group = "Entry Scaling", .key = "SimEntryMoveBonus",
		.label = "Simulate Movement Speed Bonus",
		.description = "Simulates maximum move speed for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kSprint_MoveBonus_Seconds{{
		.section = "Sprint Transitions", .group = "Entry Scaling", .key = "Sprint_MoveBonus_Seconds",
		.label = "Movement Speed Bonus",
		.description = "Seconds removed from the entry window at maximum move speed",
		.defaultValue = 0.15f, .min = 0.0f, .max = 5.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimEntryCrouchPenalty{{
		.section = "Sprint Transitions", .group = "Entry Scaling", .key = "SimEntryCrouchPenalty",
		.label = "Simulate Crouch Penalty",
		.description = "Simulates fully crouched for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kSprint_CrouchPenalty_Seconds{{
		.section = "Sprint Transitions", .group = "Entry Scaling", .key = "Sprint_CrouchPenalty_Seconds",
		.label = "Crouch Penalty",
		.description = "Seconds added to the entry window while crouched",
		.defaultValue = 0.25f, .min = 0.0f, .max = 5.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimEntryPowerArmorBonus{{
		.section = "Sprint Transitions", .group = "Entry Scaling", .key = "SimEntryPowerArmorBonus",
		.label = "Simulate Power Armor Bonus",
		.description = "Simulates power armor for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kSprint_PowerArmorBonus_Seconds{{
		.section = "Sprint Transitions", .group = "Entry Scaling", .key = "Sprint_PowerArmorBonus_Seconds",
		.label = "Power Armor Bonus",
		.description = "Seconds removed from the entry window while using power armor",
		.defaultValue = 0.25f, .min = 0.0f, .max = 5.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimEntryArmConditionPenalty{{
		.section = "Sprint Transitions", .group = "Entry Scaling", .key = "SimEntryArmConditionPenalty",
		.label = "Simulate Arm Limb Condition Penalty",
		.description = "Simulates both arms fully crippled for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kSprint_ArmConditionPenalty_Seconds{{
		.section = "Sprint Transitions", .group = "Entry Scaling", .key = "Sprint_ArmConditionPenalty_Seconds",
		.label = "Arm Limb Condition Penalty",
		.description = "Seconds added to the entry window when both arms are crippled",
		.defaultValue = 0.30f, .min = 0.0f, .max = 5.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimEntryCombatPressure{{
		.section = "Sprint Transitions", .group = "Entry Scaling", .key = "SimEntryCombatPressure",
		.label = "Simulate Combat Pressure Penalty",
		.description = "Simulates 100% Combat Pressure for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kSprint_CombatPressurePenalty_Seconds{{
		.section = "Sprint Transitions", .group = "Entry Scaling", .key = "Sprint_CombatPressurePenalty_Seconds",
		.label = "Combat Pressure Penalty",
		.description = "Seconds added to the entry window at 100% Combat Pressure",
		.defaultValue = 0.40f, .min = 0.0f, .max = 5.0f,
		.inlineWithPrevious = true,
	}};

	// Exit (sprint ends, or you jump while sprinting). No MinBlend floor: exit must start at exactly 1.0 to match the entry
	// curve's handoff; see ComputeSprintExitSigmoidBlend.

	inline TunableRegistry::GAHTunable<float> kSprintExit_BaseWindow{{
		.section = "Sprint Transitions", .group = "Exit", .key = "SprintExit_BaseWindow",
		.label = "Base Window",
		.description = "Seconds into the exit at which the weapon is half settled, before scaling. Always starts from the full cancellation the entry transition ended with",
		.defaultValue = 0.20f, .min = 0.01f, .max = 5.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kSprintExit_Steepness{{
		.section = "Sprint Transitions", .group = "Exit", .key = "SprintExit_Steepness",
		.label = "Exit Steepness",
		.description = "How sharply the weapon settles around the middle of the exit window. Low values settle gradually, high values hold and then settle quickly",
		.defaultValue = 2.0f, .min = 0.5f, .max = 15.0f,
		.hardMin = 0.01f, // the curve exponent — non-positive flattens or inverts the settle
	}};
	inline TunableRegistry::GAHTunable<float> kSprintExit_MinWindow{{
		.section = "Sprint Transitions", .group = "Exit", .key = "SprintExit_MinWindow",
		.label = "Minimum Exit Window",
		.description = "Shortest the exit window can ever be after scaling is applied. Strength, Power Armor and Combat Pressure bonuses together can reach it with the default values",
		.defaultValue = 0.10f, .min = 0.01f, .max = 5.0f,
		.hardMin = 0.01f, // pow(negative K, n) is NaN — the floor keeps K positive
	}};
	inline TunableRegistry::GAHTunable<float> kSprintExit_FastSettleRate{{
		.section = "Sprint Transitions", .group = "Exit", .key = "SprintExit_FastSettleRate",
		.label = "Crouch Settle Rate",
		.description = "How much faster the exit transition plays when you are crouching, as a multiplier on time. 1 means no speedup",
		.defaultValue = 1.5f, .min = 0.1f, .max = 10.0f,
		.hardMin = 0.0f, // exitDt = dt * rate — a negative rate runs the exit timer backwards
	}};

	// ---- Exit Scaling: seconds added to (penalty) or removed from (bonus) the exit window. Each
	// simulate toggle forces its term to the maximum while every other term reads neutral. ----

	inline TunableRegistry::GAHTunable<bool> kSimExitWeightPenalty{{
		.section = "Sprint Transitions", .group = "Exit Scaling", .key = "SimExitWeightPenalty",
		.label = "Simulate Weapon Weight Penalty",
		.description = "Simulates maximum equipped weapon weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kSprintExit_WeightPenalty_Seconds{{
		.section = "Sprint Transitions", .group = "Exit Scaling", .key = "SprintExit_WeightPenalty_Seconds",
		.label = "Weapon Weight Penalty",
		.description = "Seconds added to the exit window at maximum equipped weapon weight",
		.defaultValue = 0.35f, .min = 0.0f, .max = 5.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimExitArmPenalty{{
		.section = "Sprint Transitions", .group = "Exit Scaling", .key = "SimExitArmPenalty",
		.label = "Simulate Arm Armor Weight Penalty",
		.description = "Simulates maximum equipped arm armor weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kSprintExit_ArmPenalty_Seconds{{
		.section = "Sprint Transitions", .group = "Exit Scaling", .key = "SprintExit_ArmPenalty_Seconds",
		.label = "Arm Armor Weight Penalty",
		.description = "Seconds added to the exit window at maximum equipped arm armor weight",
		.defaultValue = 0.20f, .min = 0.0f, .max = 5.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimExitFatiguePenalty{{
		.section = "Sprint Transitions", .group = "Exit Scaling", .key = "SimExitFatiguePenalty",
		.label = "Simulate Fatigue Penalty",
		.description = "Simulates 0 AP for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kSprintExit_FatiguePenalty_Seconds{{
		.section = "Sprint Transitions", .group = "Exit Scaling", .key = "SprintExit_FatiguePenalty_Seconds",
		.label = "Fatigue Penalty",
		.description = "Seconds added to the exit window at 0 AP",
		.defaultValue = 0.35f, .min = 0.0f, .max = 5.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimExitStrBonus{{
		.section = "Sprint Transitions", .group = "Exit Scaling", .key = "SimExitStrBonus",
		.label = "Simulate Strength Bonus",
		.description = "Simulates 10 Strength for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kSprintExit_StrBonus_Seconds{{
		.section = "Sprint Transitions", .group = "Exit Scaling", .key = "SprintExit_StrBonus_Seconds",
		.label = "Strength Bonus",
		.description = "Seconds removed from the exit window at 10 Strength",
		.defaultValue = 0.15f, .min = 0.0f, .max = 5.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimExitMoveBonus{{
		.section = "Sprint Transitions", .group = "Exit Scaling", .key = "SimExitMoveBonus",
		.label = "Simulate Movement Speed Bonus",
		.description = "Simulates maximum move speed for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kSprintExit_MoveBonus_Seconds{{
		.section = "Sprint Transitions", .group = "Exit Scaling", .key = "SprintExit_MoveBonus_Seconds",
		.label = "Movement Speed Bonus",
		.description = "Seconds removed from the exit window at maximum move speed. Inactive by default",
		.defaultValue = 0.00f, .min = 0.0f, .max = 5.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimExitCrouchPenalty{{
		.section = "Sprint Transitions", .group = "Exit Scaling", .key = "SimExitCrouchPenalty",
		.label = "Simulate Crouch Penalty",
		.description = "Simulates fully crouched for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kSprintExit_CrouchPenalty_Seconds{{
		.section = "Sprint Transitions", .group = "Exit Scaling", .key = "SprintExit_CrouchPenalty_Seconds",
		.label = "Crouch Penalty",
		.description = "Seconds added to the exit window while crouched. Inactive by default",
		.defaultValue = 0.00f, .min = 0.0f, .max = 5.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimExitPowerArmorBonus{{
		.section = "Sprint Transitions", .group = "Exit Scaling", .key = "SimExitPowerArmorBonus",
		.label = "Simulate Power Armor Bonus",
		.description = "Simulates power armor for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kSprintExit_PowerArmorBonus_Seconds{{
		.section = "Sprint Transitions", .group = "Exit Scaling", .key = "SprintExit_PowerArmorBonus_Seconds",
		.label = "Power Armor Bonus",
		.description = "Seconds removed from the exit window while using power armor",
		.defaultValue = 0.20f, .min = 0.0f, .max = 5.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimExitArmConditionPenalty{{
		.section = "Sprint Transitions", .group = "Exit Scaling", .key = "SimExitArmConditionPenalty",
		.label = "Simulate Arm Limb Condition Penalty",
		.description = "Simulates both arms fully crippled for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kSprintExit_ArmConditionPenalty_Seconds{{
		.section = "Sprint Transitions", .group = "Exit Scaling", .key = "SprintExit_ArmConditionPenalty_Seconds",
		.label = "Arm Limb Condition Penalty",
		.description = "Seconds added to the exit window when both arms are crippled",
		.defaultValue = 0.35f, .min = 0.0f, .max = 5.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimExitCombatPressure{{
		.section = "Sprint Transitions", .group = "Exit Scaling", .key = "SimExitCombatPressure",
		.label = "Simulate Combat Pressure Bonus",
		.description = "Simulates 100% Combat Pressure for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kSprintExit_CombatPressureBonus_Seconds{{
		.section = "Sprint Transitions", .group = "Exit Scaling", .key = "SprintExit_CombatPressureBonus_Seconds",
		.label = "Combat Pressure Bonus",
		.description = "Seconds removed from the exit window at 100% Combat Pressure",
		.defaultValue = 0.15f, .min = 0.0f, .max = 5.0f,
		.inlineWithPrevious = true,
	}};


	// Reset all state — call on skeleton rebuild or weapon swap.
	void Reset();

	// Called every frame from HookedRunActorUpdates with a weapon node: relPosScreen/relRotMatrix, sprinting, isAirborne, dt,
	// and a_stanceDeltaScreen (the mod's stance displacement, ignored by jump rejection; see MotionLimits.h).
	void Update(const RE::NiPoint3& relPosScreen, const RE::NiMatrix3& relRotMatrix,
	            bool sprinting, bool isAirborne, float dt, const RE::NiPoint3& a_stanceDeltaScreen);

	bool  IsTracking();     // true while sprint entry curve is active
	bool  IsExiting();      // true while sprint exit residual is fading
	float GetCurveTimer();  // elapsed sprint entry curve time (seconds)

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		bool  sprintTracking = false;
		float sprintCurveTimer = 0.f;
		bool  sprintExiting = false;
		float sprintExitCurveTimer = 0.f;
		bool  sprintExitFastSettle = false;
		bool  isAirborne = false;

		// Blend values
		float sigmoidBlend = 0.f;
		float exitBlend = 0.f;

		// Entry Sigmoid Window K components
		float entryBaseWindow = 0.f;
		float entryWeightPenalty = 0.f;
		float entryArmPenalty = 0.f;
		float entrySpeedBonus = 0.f;
		float entryFatiguePenalty = 0.f;
		float entryArmConditionPenalty = 0.f;
		float entryStrBonus = 0.f;
		float entryCrouchPenalty = 0.f;
		float entryCombatPressurePenalty = 0.f;
		float entryPowerArmorBonus = 0.f;
		float entryTotalK = 0.f;

		// Exit Sigmoid Window K components
		float exitBaseWindow = 0.f;
		float exitWeightPenalty = 0.f;
		float exitArmPenalty = 0.f;
		float exitSpeedBonus = 0.f;
		float exitFatiguePenalty = 0.f;
		float exitArmConditionPenalty = 0.f;
		float exitStrBonus = 0.f;
		float exitCrouchPenalty = 0.f;
		float exitCombatPressureBonus = 0.f;
		float exitPowerArmorBonus = 0.f;
		float exitTotalK = 0.f;

		// Captured offsets
		RE::NiPoint3 exitCapturedOffset{ 0.f, 0.f, 0.f };
		RE::NiPoint3 exitCapturedRotOffset{ 0.f, 0.f, 0.f };

		// Raw weapon deviation (camera-relative) the entry sigmoid is negating this frame — see
		// SprintTransition.cpp's Update(), debug-overlay-only readback (not used for any logic).
		RE::NiPoint3 lastTransDev{ 0.f, 0.f, 0.f };
	};

	DebugData GetDebugData();
#endif
}
