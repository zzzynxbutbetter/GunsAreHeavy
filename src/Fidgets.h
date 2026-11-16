#pragma once

#include "MathUtils.h"  // DegToRad
#include "TunableRegistry.h"

namespace Fidgets
{
	// Defined in Fidgets.cpp so the entries below can name them.
	void ClampIntervals(bool a_minChanged);
	void SimulateSequence();
	void SimulateBlip();

	// Tuning: see ARCHITECTURE.md#Fidgets.

	// ---- Core ----

	// Master enable switch. When false, nothing here fires or oscillates. Also grays out every other entry on this page.
	inline TunableRegistry::GAHTunable<bool> kEnabled{{
		.section = "Fidgets", .group = "Core", .key = "Enabled", .label = "Enabled",
		.description = "Master switch. When off, no fidgets play after firing and no ADS blips are "
			"simulated, and every other setting on this page is grayed out.",
		.defaultValue = true,
	}};

	// Runs the real sequence path (roll, intervals, hip animation or ADS blip), skipping only the grace period.
	inline TunableRegistry::GAHActionButton kSimFidget{{
		.section = "Fidgets", .group = "Core", .key = "SimFidget",
		.label = "Simulate Fidget",
		.description = "Starts a fidget sequence now as if firing had just ended: the real animation "
			"in hipfire, simulated blips while aiming. Uses current stress.",
		.invoke = [] { SimulateSequence(); },
	}};
	inline TunableRegistry::GAHActionButton kSimBlip{{
		.section = "Fidgets", .group = "Core", .key = "SimBlip",
		.label = "Simulate ADS Blip",
		.description = "Plays one simulated blip right now regardless of aiming, to tune the ADS Blip "
			"and scaling settings without having to aim.",
		.invoke = [] { SimulateBlip(); },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimMaxStress{{
		.section = "Fidgets", .group = "Core", .key = "SimMaxStress",
		.label = "Simulate Maximum Stress",
		.description = "Forces stress to 100% when rolling how many fidgets play, so the most fidgets "
			"a sequence can produce can be previewed.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kHipAnimEnabled{{
		.section = "Fidgets", .group = "Core", .key = "HipAnimEnabled",
		.label = "Hipfire Animation Fidgets",
		.description = "Plays the weapon's real fidget animation after firing while not aiming.",
		.defaultValue = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kAdsBlipEnabled{{
		.section = "Fidgets", .group = "Core", .key = "AdsBlipEnabled",
		.label = "ADS Simulated Fidgets",
		.description = "While aiming the game has no fidget animation, so simulate one with a short "
			"procedural sway blip.",
		.defaultValue = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kPlaySound{{
		.section = "Fidgets", .group = "Core", .key = "PlaySound",
		.label = "Fidget Sound",
		.description = "Plays the weapon-shift sound with each fidget.",
		.defaultValue = true,
	}};

	// ---- Timing ----

	inline TunableRegistry::GAHTunable<float> kGracePeriod{{
		.section = "Fidgets", .group = "Timing", .key = "GracePeriod",
		.label = "Grace Period",
		.description = "Seconds without a shot before firing counts as over and fidgets can start. "
			"Shots closer together than this count as one continuous burst for stress.",
		.defaultValue = 0.60f, .min = 0.1f, .max = 5.0f,
		.hardMin = 0.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kFidgetIntervalMin{{
		.section = "Fidgets", .group = "Timing", .key = "FidgetIntervalMin",
		.label = "Minimum Fidget Interval",
		.description = "Shortest random gap in seconds between fidgets in a sequence. Can't exceed "
			"Maximum Fidget Interval",
		.defaultValue = 0.75f, .min = 0.1f, .max = 5.0f,
		.hardMin = 0.01f, // timer period
		.onChanged = [](TunableRegistry::GAHTunable<float>&) { ClampIntervals(true); },
	}};
	inline TunableRegistry::GAHTunable<float> kFidgetIntervalMax{{
		.section = "Fidgets", .group = "Timing", .key = "FidgetIntervalMax",
		.label = "Maximum Fidget Interval",
		.description = "Longest random gap in seconds between fidgets in a sequence. Can't go below "
			"Minimum Fidget Interval",
		.defaultValue = 1.20f, .min = 0.1f, .max = 5.0f,
		.hardMin = 0.01f,
		.onChanged = [](TunableRegistry::GAHTunable<float>&) { ClampIntervals(false); },
	}};
	inline TunableRegistry::GAHTunable<int> kMaxFidgets{{
		.section = "Fidgets", .group = "Timing", .key = "MaxFidgets",
		.label = "Maximum Fidgets",
		.description = "Hard cap on fidgets in one sequence, however high stress is.",
		.defaultValue = 3, .min = 1, .max = 6,
		.hardMin = 1, // the roll always yields at least one
	}};

	// ---- Stress ----

	// stress = clamp(pressure*w + fireTime/max*w + (1-AP ratio)*w, 0, 1)
	inline TunableRegistry::GAHTunable<float> kMaxContinuousFireTimeForMaxStress{{
		.section = "Fidgets", .group = "Stress", .key = "MaxContinuousFireTimeForMaxStress",
		.label = "Max Continuous Fire Time",
		.description = "Seconds of unbroken firing (shots closer than the Grace Period) that give "
			"full firing-time stress.",
		.defaultValue = 2.50f, .min = 0.5f, .max = 15.0f,
		.hardMin = 0.01f, // denominator
	}};
	inline TunableRegistry::GAHTunable<float> kCombatPressureStressWeight{{
		.section = "Fidgets", .group = "Stress", .key = "CombatPressureStressWeight",
		.label = "Combat Pressure Weight",
		.description = "How much combat pressure adds to stress. Stress is the sum of its weighted "
			"sources, capped at 100%.",
		.defaultValue = 1.00f, .min = 0.0f, .max = 2.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kFiringTimeStressWeight{{
		.section = "Fidgets", .group = "Stress", .key = "FiringTimeStressWeight",
		.label = "Firing Time Weight",
		.description = "How much continuous firing time adds to stress. Stress is the sum of its "
			"weighted sources, capped at 100%.",
		.defaultValue = 1.00f, .min = 0.0f, .max = 2.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kFatigueStressWeight{{
		.section = "Fidgets", .group = "Stress", .key = "FatigueStressWeight",
		.label = "Fatigue Weight",
		.description = "How much fatigue (missing AP) adds to stress. Stress is the sum of its "
			"weighted sources, capped at 100%.",
		.defaultValue = 0.50f, .min = 0.0f, .max = 2.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kP2ChanceAtMaxStress{{
		.section = "Fidgets", .group = "Stress", .key = "P2ChanceAtMaxStress",
		.label = "2nd Fidget Chance at Max Stress",
		.description = "Chance of a second fidget at 100% stress. Scaled down by the Stress Curve "
			"Exponent at lower stress; at 0% stress a sequence is always exactly one fidget.",
		.defaultValue = 0.85f, .min = 0.0f, .max = 1.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kP3GivenP2ChanceAtMaxStress{{
		.section = "Fidgets", .group = "Stress", .key = "P3GivenP2ChanceAtMaxStress",
		.label = "3rd Fidget Chance at Max Stress",
		.description = "Chance of a third fidget, and of each further one, once the previous one "
			"succeeded, at 100% stress. Scaled down at lower stress the same way.",
		.defaultValue = 0.60f, .min = 0.0f, .max = 1.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kStressCurveExp{{
		.section = "Fidgets", .group = "Stress", .key = "StressCurveExp",
		.label = "Stress Curve Exponent",
		.description = "Shapes how stress raises the extra-fidget chances. Above 1 makes low stress "
			"trail off faster instead of granting easy extra fidgets.",
		.defaultValue = 1.50f, .min = 0.1f, .max = 5.0f,
		.hardMin = 0.0f, // pow(0, negative) = Inf
	}};

	// ---- ADS Blip: own oscillator, separate from Instability Layer ----

	inline TunableRegistry::GAHTunable<float> kBlipFreqRoll{{
		.section = "Fidgets", .group = "ADS Blip", .key = "BlipFreqRoll",
		.label = "Roll Frequency",
		.description = "Frequency for the blip's roll oscillator",
		.defaultValue = 2.20f, .min = 0.01f, .max = 10.0f,
		.hardMin = -1000.0f, .hardMax = 1000.0f, // std::fmod(Inf, kTwoPi) = NaN — keep finite
	}};
	inline TunableRegistry::GAHTunable<float> kBlipFreqPitch{{
		.section = "Fidgets", .group = "ADS Blip", .key = "BlipFreqPitch",
		.label = "Pitch Frequency",
		.description = "Frequency for the blip's pitch oscillator",
		.defaultValue = 1.90f, .min = 0.01f, .max = 10.0f,
		.hardMin = -1000.0f, .hardMax = 1000.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kBlipFreqYaw{{
		.section = "Fidgets", .group = "ADS Blip", .key = "BlipFreqYaw",
		.label = "Yaw Frequency",
		.description = "Frequency for the blip's yaw oscillator",
		.defaultValue = 1.60f, .min = 0.01f, .max = 10.0f,
		.hardMin = -1000.0f, .hardMax = 1000.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kBlipMaxRollDeg{{
		.section = "Fidgets", .group = "ADS Blip", .key = "BlipMaxRollDeg",
		.label = "Maximum Roll",
		.description = "Maximum roll angle in degrees a blip can sway the weapon while aiming",
		.defaultValue = 1.60f, .min = 0.01f, .max = 20.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kBlipMaxPitchDeg{{
		.section = "Fidgets", .group = "ADS Blip", .key = "BlipMaxPitchDeg",
		.label = "Maximum Pitch",
		.description = "Maximum pitch angle in degrees a blip can sway the weapon while aiming",
		.defaultValue = 1.30f, .min = 0.01f, .max = 20.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kBlipMaxYawDeg{{
		.section = "Fidgets", .group = "ADS Blip", .key = "BlipMaxYawDeg",
		.label = "Maximum Yaw",
		.description = "Maximum yaw angle in degrees a blip can sway the weapon while aiming",
		.defaultValue = 1.20f, .min = 0.01f, .max = 20.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kBlipHoldTime{{
		.section = "Fidgets", .group = "ADS Blip", .key = "BlipHoldTime",
		.label = "Blip Hold Time",
		.description = "Seconds each blip keeps driving the sway before it starts decaying. A blip "
			"always reaches its maximum angles by the end of this, however high the tau is",
		.defaultValue = 0.25f, .min = 0.02f, .max = 2.0f,
		.hardMin = 0.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kBlipTau{{
		.section = "Fidgets", .group = "ADS Blip", .key = "BlipTau",
		.label = "Blip Amplitude Tau",
		.description = "Eases the blip's amplitude up and back down. Higher values make a blip "
			"build slower and linger longer",
		.defaultValue = 0.15f, .min = 0.01f, .max = 10.0f,
		.hardMin = 0.0f, // this*tauMult is a denominator floor-guarded elsewhere — keep non-negative
	}};
	inline TunableRegistry::GAHTunable<float> kBlipVariation{{
		.section = "Fidgets", .group = "ADS Blip", .key = "BlipVariation",
		.label = "Blip Variation",
		.description = "Random variation per blip: how much its overall strength and each axis's "
			"share of it can differ, and (above 0) a random direction on each axis. 0 repeats the "
			"same blip every time",
		.defaultValue = 0.30f, .min = 0.0f, .max = 1.0f,
		.hardMin = 0.0f, .hardMax = 1.0f,
	}};

	// ---- Scaling (Amplitude): multiplies the blip's max angles; own isolation pool separate from the other group ----

	inline TunableRegistry::GAHTunable<bool> kSimAmpWeaponWeightPenalty{{
		.section = "Fidgets", .group = "Scaling (Amplitude)", .key = "SimAmpWeaponWeightPenalty",
		.label = "Simulate Weapon Weight Penalty",
		.description = "Simulates maximum equipped weapon weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kAmpWeaponWeightPenalty{{
		.section = "Fidgets", .group = "Scaling (Amplitude)", .key = "AmpWeaponWeightPenalty",
		.label = "Weapon Weight Penalty",
		.description = "How much stronger blips are at maximum equipped weapon weight",
		.defaultValue = 0.70f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimAmpArmWeightPenalty{{
		.section = "Fidgets", .group = "Scaling (Amplitude)", .key = "SimAmpArmWeightPenalty",
		.label = "Simulate Arm Armor Weight Penalty",
		.description = "Simulates maximum equipped arm armor weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kAmpArmWeightPenalty{{
		.section = "Fidgets", .group = "Scaling (Amplitude)", .key = "AmpArmWeightPenalty",
		.label = "Arm Armor Weight Penalty",
		.description = "How much stronger blips are at maximum equipped arm armor weight",
		.defaultValue = 0.30f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimAmpFatiguePenalty{{
		.section = "Fidgets", .group = "Scaling (Amplitude)", .key = "SimAmpFatiguePenalty",
		.label = "Simulate Fatigue Penalty",
		.description = "Simulates 0 AP for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kAmpFatiguePenalty{{
		.section = "Fidgets", .group = "Scaling (Amplitude)", .key = "AmpFatiguePenalty",
		.label = "Fatigue Penalty",
		.description = "How much stronger blips are at 0 AP",
		.defaultValue = 0.75f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimAmpMoveSpeedPenalty{{
		.section = "Fidgets", .group = "Scaling (Amplitude)", .key = "SimAmpMoveSpeedPenalty",
		.label = "Simulate Movement Speed Penalty",
		.description = "Simulates full movement speed for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kAmpMoveSpeedPenalty{{
		.section = "Fidgets", .group = "Scaling (Amplitude)", .key = "AmpMoveSpeedPenalty",
		.label = "Movement Speed Penalty",
		.description = "How much stronger blips are at full movement speed",
		.defaultValue = 0.40f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimAmpArmConditionPenalty{{
		.section = "Fidgets", .group = "Scaling (Amplitude)", .key = "SimAmpArmConditionPenalty",
		.label = "Simulate Arm Limb Condition Penalty",
		.description = "Simulates fully crippled arms for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kAmpArmConditionPenalty{{
		.section = "Fidgets", .group = "Scaling (Amplitude)", .key = "AmpArmConditionPenalty",
		.label = "Arm Limb Condition Penalty",
		.description = "How much stronger blips are with fully crippled arms",
		.defaultValue = 0.60f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimAmpAgilityBonus{{
		.section = "Fidgets", .group = "Scaling (Amplitude)", .key = "SimAmpAgilityBonus",
		.label = "Simulate Agility Bonus",
		.description = "Simulates maximum Agility for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kAmpAgilityBonus{{
		.section = "Fidgets", .group = "Scaling (Amplitude)", .key = "AmpAgilityBonus",
		.label = "Agility Bonus",
		.description = "How much weaker blips are at maximum Agility",
		.defaultValue = 0.30f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimAmpCrouchBonus{{
		.section = "Fidgets", .group = "Scaling (Amplitude)", .key = "SimAmpCrouchBonus",
		.label = "Simulate Crouch Bonus",
		.description = "Simulates crouching for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kAmpCrouchBonus{{
		.section = "Fidgets", .group = "Scaling (Amplitude)", .key = "AmpCrouchBonus",
		.label = "Crouch Bonus",
		.description = "How much weaker blips are while crouching",
		.defaultValue = 0.20f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimAmpPowerArmorBonus{{
		.section = "Fidgets", .group = "Scaling (Amplitude)", .key = "SimAmpPowerArmorBonus",
		.label = "Simulate Power Armor Bonus",
		.description = "Simulates wearing power armor for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kAmpPowerArmorBonus{{
		.section = "Fidgets", .group = "Scaling (Amplitude)", .key = "AmpPowerArmorBonus",
		.label = "Power Armor Bonus",
		.description = "How much weaker blips are in power armor",
		.defaultValue = 0.35f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	// ---- Scaling (Tau): multiplies the blip's Amplitude Tau; own isolation pool separate from the other group ----

	inline TunableRegistry::GAHTunable<bool> kSimTauWeaponWeightPenalty{{
		.section = "Fidgets", .group = "Scaling (Tau)", .key = "SimTauWeaponWeightPenalty",
		.label = "Simulate Weapon Weight Penalty",
		.description = "Simulates maximum equipped weapon weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kTauWeaponWeightPenalty{{
		.section = "Fidgets", .group = "Scaling (Tau)", .key = "TauWeaponWeightPenalty",
		.label = "Weapon Weight Penalty",
		.description = "How much longer blips linger at maximum equipped weapon weight",
		.defaultValue = 0.60f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimTauArmWeightPenalty{{
		.section = "Fidgets", .group = "Scaling (Tau)", .key = "SimTauArmWeightPenalty",
		.label = "Simulate Arm Armor Weight Penalty",
		.description = "Simulates maximum equipped arm armor weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kTauArmWeightPenalty{{
		.section = "Fidgets", .group = "Scaling (Tau)", .key = "TauArmWeightPenalty",
		.label = "Arm Armor Weight Penalty",
		.description = "How much longer blips linger at maximum equipped arm armor weight",
		.defaultValue = 0.25f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimTauFatiguePenalty{{
		.section = "Fidgets", .group = "Scaling (Tau)", .key = "SimTauFatiguePenalty",
		.label = "Simulate Fatigue Penalty",
		.description = "Simulates 0 AP for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kTauFatiguePenalty{{
		.section = "Fidgets", .group = "Scaling (Tau)", .key = "TauFatiguePenalty",
		.label = "Fatigue Penalty",
		.description = "How much longer blips linger at 0 AP",
		.defaultValue = 0.65f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimTauMoveSpeedPenalty{{
		.section = "Fidgets", .group = "Scaling (Tau)", .key = "SimTauMoveSpeedPenalty",
		.label = "Simulate Movement Speed Penalty",
		.description = "Simulates full movement speed for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kTauMoveSpeedPenalty{{
		.section = "Fidgets", .group = "Scaling (Tau)", .key = "TauMoveSpeedPenalty",
		.label = "Movement Speed Penalty",
		.description = "How much longer blips linger at full movement speed",
		.defaultValue = 0.70f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimTauArmConditionPenalty{{
		.section = "Fidgets", .group = "Scaling (Tau)", .key = "SimTauArmConditionPenalty",
		.label = "Simulate Arm Limb Condition Penalty",
		.description = "Simulates fully crippled arms for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kTauArmConditionPenalty{{
		.section = "Fidgets", .group = "Scaling (Tau)", .key = "TauArmConditionPenalty",
		.label = "Arm Limb Condition Penalty",
		.description = "How much longer blips linger with fully crippled arms",
		.defaultValue = 1.25f, .min = 0.01f, .max = 2.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimTauAgilityBonus{{
		.section = "Fidgets", .group = "Scaling (Tau)", .key = "SimTauAgilityBonus",
		.label = "Simulate Agility Bonus",
		.description = "Simulates maximum Agility for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kTauAgilityBonus{{
		.section = "Fidgets", .group = "Scaling (Tau)", .key = "TauAgilityBonus",
		.label = "Agility Bonus",
		.description = "How much shorter blips linger at maximum Agility",
		.defaultValue = 0.15f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimTauCrouchBonus{{
		.section = "Fidgets", .group = "Scaling (Tau)", .key = "SimTauCrouchBonus",
		.label = "Simulate Crouch Bonus",
		.description = "Simulates crouching for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kTauCrouchBonus{{
		.section = "Fidgets", .group = "Scaling (Tau)", .key = "TauCrouchBonus",
		.label = "Crouch Bonus",
		.description = "How much shorter blips linger while crouching",
		.defaultValue = 0.10f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimTauPowerArmorBonus{{
		.section = "Fidgets", .group = "Scaling (Tau)", .key = "SimTauPowerArmorBonus",
		.label = "Simulate Power Armor Bonus",
		.description = "Simulates wearing power armor for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kTauPowerArmorBonus{{
		.section = "Fidgets", .group = "Scaling (Tau)", .key = "TauPowerArmorBonus",
		.label = "Power Armor Bonus",
		.description = "How much shorter blips linger in power armor",
		.defaultValue = 0.20f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	void Install();
	void Tick(float a_dt);
	void Reset();

	// Called once per shot from FireDeviationHook: restarts the grace timer and cancels any pending sequence.
	void OnFire();

	// Rotation of the current ADS blip (identity when none). Composed in InertiaUpdate's orbited chain.
	void GetBlipRotation(RE::NiMatrix3& outRot);

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		float timeSinceLastShot = 0.f;
		float continuousFireTime = 0.f;
		float combatPressure = 0.f;
		float fatigue = 0.f; // 1 - AP ratio
		float stress = 0.f;

		bool paused = false;          // a chamber/reload/draw/sheathe/sprint state is postponing everything
		bool sequenceActive = false;  // fidgets remain in the current sequence
		int  fidgetsRemaining = 0;
		int  lastRolledCount = 0;
		float fidgetTimer = 0.f;
		float currentInterval = 0.f;
		bool idleFidgetAvailable = false; // hip idle graph can play the fidget animation right now
		bool adsActive = false;

		float blipAmp = 0.f;          // smoothed
		float blipDrive = 0.f;        // 1 while holding, else 0
		float blipRoll = 0.f;         // radians
		float blipPitch = 0.f;
		float blipYaw = 0.f;
		float magnitudeMult = 1.f;
		float tauMult = 1.f;
	};

	DebugData GetDebugData();
#endif
}
