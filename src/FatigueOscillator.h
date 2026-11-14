#pragma once

#include "TunableRegistry.h"

namespace FatigueOscillator
{
	// Forward-declared for the simulate toggles' onChanged; keeps Calm/Exhausted mutually exclusive.
	void SyncSimApRatio(bool a_calmValue, bool a_exhaustedValue);

	// Tuning: see ARCHITECTURE.md#FatigueOscillator.

	// Master switch. While off, Tick() does nothing and the velocity getters return 0; also grays out
	// every other entry on this page.
	inline TunableRegistry::GAHTunable<bool> kEnabled{{
		.section = "Fatigue Sway", .group = "Core", .key = "Enabled", .label = "Enabled",
		.description = "Master switch. When off, the idle sway oscillator produces no effect, and "
			"every other setting on this page (including Simulate toggles) is grayed out.",
		.defaultValue = true,
	}};

	// Simulate toggle pair: force the AP ratio to one extreme to preview breathing and sway.
	// Mutually exclusive via SyncSimApRatio. See ARCHITECTURE.md#FatigueOscillator.
	inline TunableRegistry::GAHTunable<bool> kSimCalmState{{
		.section = "Fatigue Sway", .group = "Core", .key = "SimCalmState",
		.label = "Simulate Calm State",
		.description = "Simulates full AP (calm, box-style breathing) for preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			SyncSimApRatio(self.value, false);
		},
	}};
	inline TunableRegistry::GAHTunable<bool> kSimExhaustedState{{
		.section = "Fatigue Sway", .group = "Core", .key = "SimExhaustedState",
		.label = "Simulate Exhausted State",
		.description = "Simulates 0 AP (exhausted, panting-style breathing) for preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			SyncSimApRatio(false, self.value);
		},
	}};

	// ---- Core: oscillator shape/speed and blend-in ----

	// Three independent oscillators (own frequency, cycle and phase), not a two-frequency Lissajous.
	// See ARCHITECTURE.md#FatigueOscillator's "Third independent oscillator" entry.
	inline TunableRegistry::GAHTunable<float> kFreqRoll{{
		.section = "Fatigue Sway", .group = "Core", .key = "FreqRoll",
		.label = "Roll Frequency",
		.description = "Frequency for the roll oscillator",
		.defaultValue = 0.52f, .min = 0.01f, .max = 2.00f,
		.hardMin = -1000.0f, .hardMax = 1000.0f, // std::fmod(Inf, 1.0f) = NaN — keep finite
	}};
	inline TunableRegistry::GAHTunable<float> kFreqPitch{{
		.section = "Fatigue Sway", .group = "Core", .key = "FreqPitch",
		.label = "Pitch Frequency",
		.description = "Frequency for the pitch oscillator",
		.defaultValue = 0.31f, .min = 0.01f, .max = 2.00f,
		.hardMin = -1000.0f, .hardMax = 1000.0f, // std::fmod(Inf, 1.0f) = NaN — keep finite
	}};
	inline TunableRegistry::GAHTunable<float> kFreqYaw{{
		.section = "Fatigue Sway", .group = "Core", .key = "FreqYaw",
		.label = "Yaw Frequency",
		.description = "Frequency for the yaw oscillator",
		.defaultValue = 0.40f, .min = 0.01f, .max = 2.00f,
		.hardMin = -1000.0f, .hardMax = 1000.0f, // std::fmod(Inf, 1.0f) = NaN — keep finite
	}};
	inline TunableRegistry::GAHTunable<float> kBreathSpeedCalm{{
		.section = "Fatigue Sway", .group = "Core", .key = "BreathSpeedCalm",
		.label = "Calm Breathing Rate",
		.description = "Breathing rate at full AP. Box-style breathing that simulates inhale, "
			"hold, exhale, hold",
		.defaultValue = 0.48f, .min = 0.01f, .max = 2.00f,
		.hardMin = -1000.0f, .hardMax = 1000.0f, // feeds freq*speedMult into std::fmod — keep finite
	}};
	inline TunableRegistry::GAHTunable<float> kBreathSpeedExhausted{{
		.section = "Fatigue Sway", .group = "Core", .key = "BreathSpeedExhausted",
		.label = "Exhausted Breathing Rate",
		.description = "Breathing rate at 0 AP. Sine-like breathing that simulates panting",
		.defaultValue = 1.53f, .min = 0.01f, .max = 2.00f,
		.hardMin = -1000.0f, .hardMax = 1000.0f, // feeds freq*speedMult into std::fmod — keep finite
	}};

	inline TunableRegistry::GAHTunable<float> kMaxSwayRollDeg{{
		.section = "Fatigue Sway", .group = "Core", .key = "MaxSwayRollDeg",
		.label = "Maximum Roll",
		.description = "Maximum roll angle in degrees that the weapon can sway in",
		.defaultValue = 0.69f, .min = 0.01f, .max = 10.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kMaxSwayPitchDeg{{
		.section = "Fatigue Sway", .group = "Core", .key = "MaxSwayPitchDeg",
		.label = "Maximum Pitch",
		.description = "Maximum pitch angle in degrees that the weapon can sway in",
		.defaultValue = 0.98f, .min = 0.01f, .max = 10.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kMaxSwayYawDeg{{
		.section = "Fatigue Sway", .group = "Core", .key = "MaxSwayYawDeg",
		.label = "Maximum Yaw",
		.description = "Maximum yaw angle in degrees that the weapon can sway in",
		.defaultValue = 0.86f, .min = 0.01f, .max = 10.0f,
	}};

	inline TunableRegistry::GAHTunable<float> kSwayFloor{{
		.section = "Fatigue Sway", .group = "Core", .key = "SwayFloor",
		.label = "Sway Amplitude Floor",
		.description = "Minimum possible sway magnitude",
		.defaultValue = 0.25f, .min = 0.01f, .max = 1.00f,
	}};
	inline TunableRegistry::GAHTunable<float> kBlendInSpeed{{
		.section = "Fatigue Sway", .group = "Core", .key = "BlendInSpeed",
		.label = "Blend-in Rate",
		.description = "1/x. Denominator to use to determine how many seconds the sway should "
			"blend in for when drawing a weapon or changing it",
		.defaultValue = 3.0f, .min = 0.1f, .max = 10.0f,
	}};

	// Scaling: sway amplitude bonuses/penalties and sway-floor bumps. Each simulate toggle forces that one
	// factor to max and the rest to neutral. See ARCHITECTURE.md#FatigueOscillator.

	inline TunableRegistry::GAHTunable<bool> kSimStrBonus{{
		.section = "Fatigue Sway", .group = "Scaling", .key = "SimStrBonus",
		.label = "Simulate Strength Bonus",
		.description = "Simulates 10 Strength for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kStrSwayBonusFrac_Max{{
		.section = "Fatigue Sway", .group = "Scaling", .key = "StrSwayBonusFrac_Max",
		.label = "Strength Bonus",
		.description = "Percentage of amplitude reduction at 10 strength",
		.defaultValue = 0.60f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimMovePenalty{{
		.section = "Fatigue Sway", .group = "Scaling", .key = "SimMovePenalty",
		.label = "Simulate Movement Penalty",
		.description = "Simulates maximum movement speed for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kSwaySpeedPenaltyFrac{{
		.section = "Fatigue Sway", .group = "Scaling", .key = "SwaySpeedPenaltyFrac",
		.label = "Movement Penalty",
		.description = "Percentage of amplitude increase at maximum movement speed",
		.defaultValue = 2.00f, .min = 0.01f, .max = 2.00f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimCrouchBonus{{
		.section = "Fatigue Sway", .group = "Scaling", .key = "SimCrouchBonus",
		.label = "Simulate Crouch Bonus",
		.description = "Simulates fully crouched for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kCrouchSwayBonusFrac{{
		.section = "Fatigue Sway", .group = "Scaling", .key = "CrouchSwayBonusFrac",
		.label = "Crouch Bonus",
		.description = "Percentage of amplitude reduction when crouching",
		.defaultValue = 0.50f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimPowerArmorBonus{{
		.section = "Fatigue Sway", .group = "Scaling", .key = "SimPowerArmorBonus",
		.label = "Simulate Power Armor Bonus",
		.description = "Simulates power armor for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kPowerArmorSwayBonusFrac{{
		.section = "Fatigue Sway", .group = "Scaling", .key = "PowerArmorSwayBonusFrac",
		.label = "Power Armor Bonus",
		.description = "Percentage of amplitude reduction while using power armor",
		.defaultValue = 0.50f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimCombatPressureBonus{{
		.section = "Fatigue Sway", .group = "Scaling", .key = "SimCombatPressureBonus",
		.label = "Simulate Combat Pressure Bonus",
		.description = "Simulates 100% Combat Pressure for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kCombatPressureSuppressionFrac_Max{{
		.section = "Fatigue Sway", .group = "Scaling", .key = "CombatPressureSuppressionFrac_Max",
		.label = "Combat Pressure Bonus",
		.description = "Percentage of amplitude reduction at 100% combat pressure. Simulates focus",
		.defaultValue = 1.00f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimFloorWeaponWeightPenalty{{
		.section = "Fatigue Sway", .group = "Scaling", .key = "SimFloorWeaponWeightPenalty",
		.label = "Simulate Weapon Weight Floor Penalty",
		.description = "Simulates maximum equipped weapon weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kFloorWeaponWeightPenaltyFrac{{
		.section = "Fatigue Sway", .group = "Scaling", .key = "FloorWeaponWeightPenaltyFrac",
		.label = "Weapon Weight Floor Penalty",
		.description = "Maximum value to add to the sway floor at maximum equipped weapon weight",
		.defaultValue = 0.40f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimFloorArmArmorWeightPenalty{{
		.section = "Fatigue Sway", .group = "Scaling", .key = "SimFloorArmArmorWeightPenalty",
		.label = "Simulate Arm Armor Weight Floor Penalty",
		.description = "Simulates maximum equipped arm armor weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kFloorArmArmorWeightPenaltyFrac{{
		.section = "Fatigue Sway", .group = "Scaling", .key = "FloorArmArmorWeightPenaltyFrac",
		.label = "Arm Armor Weight Floor Penalty",
		.description = "Maximum value to add to the sway floor at maximum equipped arm armor weight",
		.defaultValue = 0.20f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimFloorArmConditionPenalty{{
		.section = "Fatigue Sway", .group = "Scaling", .key = "SimFloorArmConditionPenalty",
		.label = "Simulate Arm Limb Condition Floor Penalty",
		.description = "Simulates both arms fully crippled for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kFloorArmConditionPenaltyFrac{{
		.section = "Fatigue Sway", .group = "Scaling", .key = "FloorArmConditionPenaltyFrac",
		.label = "Arm Limb Condition Floor Penalty",
		.description = "Maximum value to add to the sway floor when both arms are crippled",
		.defaultValue = 0.65f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	// Sniper perk rank curve; rank 3 removes sway. Mutually exclusive with each other and every other
	// Scaling term (the "anySim" pool in Tick()).
	inline TunableRegistry::GAHTunable<bool> kSimSniperRank1{{
		.section = "Fatigue Sway", .group = "Scaling", .key = "SimSniperRank1",
		.label = "Simulate Sniper Perk Rank 1 Bonus",
		.description = "Simulates Sniper perk rank 1 for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kSniperSwayReductionFrac_Rank1{{
		.section = "Fatigue Sway", .group = "Scaling", .key = "SniperSwayReductionFrac_Rank1",
		.label = "Sniper Perk Rank 1 Bonus",
		.description = "Percentage of amplitude reduction with the first rank of the Sniper perk",
		.defaultValue = 0.33f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimSniperRank2{{
		.section = "Fatigue Sway", .group = "Scaling", .key = "SimSniperRank2",
		.label = "Simulate Sniper Perk Rank 2 Bonus",
		.description = "Simulates Sniper perk rank 2 for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kSniperSwayReductionFrac_Rank2{{
		.section = "Fatigue Sway", .group = "Scaling", .key = "SniperSwayReductionFrac_Rank2",
		.label = "Sniper Perk Rank 2 Bonus",
		.description = "Percentage of amplitude reduction with the second rank of the Sniper perk",
		.defaultValue = 0.66f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimSniperRank3{{
		.section = "Fatigue Sway", .group = "Scaling", .key = "SimSniperRank3",
		.label = "Simulate Sniper Perk Rank 3 Bonus",
		.description = "Simulates Sniper perk rank 3 for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kSniperSwayReductionFrac_Rank3{{
		.section = "Fatigue Sway", .group = "Scaling", .key = "SniperSwayReductionFrac_Rank3",
		.label = "Sniper Perk Rank 3 Bonus",
		.description = "Percentage of amplitude reduction with the third rank of the Sniper perk",
		.defaultValue = 1.00f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	float GetStrengthSwayMult();

	void Install();
	void Tick(float a_dt, RE::NiPoint3& a_outTranslate, RE::NiMatrix3& a_outRotate);
	void Reset();

	// Normalized [-amplitude,+amplitude] sway velocity, pre-divided by the theoretical max
	// (kMaxSway * kFreq * 2π) so it's directly usable as a recoil spring impulse.
	[[nodiscard]] float GetCurrentRollVelocity();
	[[nodiscard]] float GetCurrentPitchVelocity();

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		float currentRoll = 0.f;
		float currentPitch = 0.f;
		float currentYaw = 0.f;
		float rollVelocity = 0.f;
		float pitchVelocity = 0.f;

		float rollCycle = 0.f;
		float pitchCycle = 0.f;
		float yawCycle = 0.f;
		float rollPhase = 0.f;
		float pitchPhase = 0.f;
		float yawPhase = 0.f;

		float freqRoll = 0.f;
		float freqPitch = 0.f;
		float freqYaw = 0.f;
		float ampScale = 0.f;
		float blendFactor = 0.f;
		float amplitude = 0.f;

		// Input factors (external systems)
		float inputApRatio = 0.f;

		// Local scaling components
		float speedPenalty = 0.f;
		float stanceMult = 0.f;
		float braceMult = 0.f;
		float armCondition = 0.f;
		float floorWeightBonus = 0.f;
		float floorArmCondBonus = 0.f;
		float effectiveSwayFloor = 0.f;
		float combatPressureMult = 1.f;
		float powerArmorMult = 1.f;
		float sniperMult = 1.f;

		bool enabled = false;
	};

	DebugData GetDebugData();
#endif
}
