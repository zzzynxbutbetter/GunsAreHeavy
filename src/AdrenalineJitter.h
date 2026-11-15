#pragma once

#include "TunableRegistry.h"

namespace AdrenalineJitter
{
	// Forward-declared here (full declaration is with the rest of the public API, further down)
	// so kSimFireSuppress's invoke callback below can reference it by name.
	void OnFire();

	// Forward-declared for kFireSuppressMin/Max's onChanged (each references the other); keeps the pair from
	// visually crossing. See ARCHITECTURE.md#AttachmentScaling.
	void KeepFireSuppressMaxAboveMin();
	void KeepFireSuppressMinBelowMax();

	// Tuning: see ARCHITECTURE.md#AdrenalineJitter for the simulate-toggle design and the Core/Scaling split.

	// ---- Core: raw jitter waveform (frequency/amplitude), independent of adrenaline scaling ----

	// Master switch. While off, only the adrenaline amplitude is zeroed (WetShiver's shiver still runs through this
	// oscillator); also grays out every other entry, including the Simulate toggles. See ARCHITECTURE.md#AdrenalineJitter.
	inline TunableRegistry::GAHTunable<bool> kEnabled{{
		.section = "Adrenaline Jitter", .group = "Core", .key = "Enabled", .label = "Enabled",
		.description = "Master switch. When off, adrenaline jitter produces no effect, and every "
			"other setting on this page (including Simulate toggles) is grayed out.",
		.defaultValue = true,
	}};

	// Forces bell=1.0 (peak amplitude) regardless of adrenaline rank or esp presence, to preview the waveform.
	// Every Scaling simulate toggle also enables it.
	inline TunableRegistry::GAHTunable<bool> kSimMaxJitter{{
		.section = "Adrenaline Jitter", .group = "Core", .key = "SimMaxJitter",
		.label = "Simulate Maximum Jitter",
		.description = "Simulates peak-rank amplitude so the waveform below is visible without "
			"needing AdrenalineRedone.esp or actual peak adrenaline in-game.",
		.defaultValue = false, .transient = true,
	}};

	// Simulates any rank 1-10 (not just peak) to preview the BellCurve() dropoff/ramp shape below.
	// No effect while kSimMaxJitter is on (that forces bell=1.0 unconditionally).
	inline TunableRegistry::GAHTunable<bool> kSimRank{{
		.section = "Adrenaline Jitter", .group = "Core", .key = "SimRank",
		.label = "Simulate Adrenaline Rank",
		.description = "Previews the amplitude curve at a specific rank instead of your real "
			"adrenaline level. No effect while Simulate Maximum Jitter is on.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<int> kSimRankValue{{
		.section = "Adrenaline Jitter", .group = "Core", .key = "SimRankValue",
		.label = "Simulated Rank",
		.description = "The rank to preview, 1-10.",
		.defaultValue = 5, .min = 1, .max = 10,
		// BellCurve takes pow() of a value that goes negative above kMaxRank=10, giving NaN: hardMax stays 10.
		// See ARCHITECTURE.md#TunableRegistry.
		.hardMax = 10,
		.transient = true,
		.isEnabled = [] { return kSimRank.value; },
	}};

	inline TunableRegistry::GAHTunable<int> kPeakRank{{
		.section = "Adrenaline Jitter", .group = "Core", .key = "PeakRank",
		.label = "Peak Rank",
		.description = "Rank of adrenaline at which maximum roll/pitch/yaw applies",
		.defaultValue = 3, .min = 1, .max = 10,
		// BellCurve divides by this directly (rank/peakRank) — 0 is a divide-by-zero/Inf, and
		// above kMaxRank=10 risks the same pow(negative,...) NaN as kSimRankValue above.
		.hardMin = 1, .hardMax = 10,
	}};
	inline TunableRegistry::GAHTunable<float> kFallCurveExp{{
		.section = "Adrenaline Jitter", .group = "Core", .key = "FallCurveExp",
		.label = "Dropoff Exponent",
		.description = "Exponent to apply to dropoff after passing peak rank. >1 makes jitter "
			"drop off after peak rank quicker",
		.defaultValue = 1.25f, .min = 0.01f, .max = 10.0f,
	}};

	// Shared Oscillator: waveform, fire-suppression sims and times, mirrored on the Wet Shiver page.
	// See ARCHITECTURE.md#WetShiver.

	inline TunableRegistry::GAHGroupNote kSharedOscillatorNote{{
		.section = "Adrenaline Jitter", .group = "Shared Oscillator",
		.text = "These settings shake both Adrenaline Jitter and Wet Shiver together, and are the "
			"same on both pages.",
	}};

	inline TunableRegistry::GAHTunable<float> kRollFreq{{
		.section = "Adrenaline Jitter", .group = "Shared Oscillator", .key = "RollFreq",
		.label = "Roll Base Frequency",
		.description = "Base frequency applied in the roll direction",
		.defaultValue = 6.1f, .min = 1.0f, .max = 10.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kPitchFreq{{
		.section = "Adrenaline Jitter", .group = "Shared Oscillator", .key = "PitchFreq",
		.label = "Pitch Base Frequency",
		.description = "Base frequency applied in the pitch direction",
		.defaultValue = 7.3f, .min = 1.0f, .max = 10.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kYawFreq{{
		.section = "Adrenaline Jitter", .group = "Shared Oscillator", .key = "YawFreq",
		.label = "Yaw Base Frequency",
		.description = "Base frequency applied in the yaw direction",
		.defaultValue = 8.7f, .min = 1.0f, .max = 10.0f,
	}};

	inline TunableRegistry::GAHTunable<float> kRollModRate{{
		.section = "Adrenaline Jitter", .group = "Shared Oscillator", .key = "RollModRate",
		.label = "Roll Modulation Rate",
		.description = "Rate at which the base frequency is modulated in the roll direction. "
			"Gives variance to the jitter",
		.defaultValue = 0.13f, .min = 0.01f, .max = 1.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kPitchModRate{{
		.section = "Adrenaline Jitter", .group = "Shared Oscillator", .key = "PitchModRate",
		.label = "Pitch Modulation Rate",
		.description = "Rate at which the base frequency is modulated in the pitch direction. "
			"Gives variance to the jitter",
		.defaultValue = 0.19f, .min = 0.01f, .max = 1.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kYawModRate{{
		.section = "Adrenaline Jitter", .group = "Shared Oscillator", .key = "YawModRate",
		.label = "Yaw Modulation Rate",
		.description = "Rate at which the base frequency is modulated in the yaw direction. "
			"Gives variance to the jitter",
		.defaultValue = 0.23f, .min = 0.01f, .max = 1.0f,
	}};

	inline TunableRegistry::GAHTunable<float> kFreqModDepth{{
		.section = "Adrenaline Jitter", .group = "Shared Oscillator", .key = "FreqModDepth",
		.label = "Frequency Modulation Depth",
		.description = "Maximum +/- range (in %) where modulation rates can vary. Gives "
			"additional variance to the jitter",
		.defaultValue = 0.20f, .min = 0.01f, .max = 1.0f,
	}};

	inline TunableRegistry::GAHTunable<float> kMaxRollDeg{{
		.section = "Adrenaline Jitter", .group = "Shared Oscillator", .key = "MaxRollDeg",
		.label = "Maximum Roll",
		.description = "Maximum roll in degrees possible when adrenaline reaches peak rank",
		.defaultValue = 0.13f, .min = 0.01f, .max = 1.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kMaxPitchDeg{{
		.section = "Adrenaline Jitter", .group = "Shared Oscillator", .key = "MaxPitchDeg",
		.label = "Maximum Pitch",
		.description = "Maximum pitch in degrees possible when adrenaline reaches peak rank",
		.defaultValue = 0.15f, .min = 0.01f, .max = 1.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kMaxYawDeg{{
		.section = "Adrenaline Jitter", .group = "Shared Oscillator", .key = "MaxYawDeg",
		.label = "Maximum Yaw",
		.description = "Maximum yaw in degrees possible when adrenaline reaches peak rank",
		.defaultValue = 0.16f, .min = 0.01f, .max = 1.0f,
	}};

	// Starts the fire-suppression timer without actually firing a shot — see
	// AdrenalineJitter::OnFire(), called directly by this button's invoke.
	inline TunableRegistry::GAHActionButton kSimFireSuppress{{
		.section = "Adrenaline Jitter", .group = "Shared Oscillator", .key = "SimFireSuppress",
		.label = "Simulate Fire Suppression",
		.description = "Starts the post-fire suppression window without firing a shot.",
		.invoke = [] { OnFire(); },
	}};

	// Simulates a Perception level to preview fire suppression duration at the Min/Max extremes, like kSimRank.
	// Feeds both OnFire()'s duration and Tick()'s suppression depth.
	inline TunableRegistry::GAHTunable<bool> kSimPerceptionRank{{
		.section = "Adrenaline Jitter", .group = "Shared Oscillator", .key = "SimPerceptionRank",
		.label = "Simulate Perception Rank",
		.description = "Previews fire suppression duration at a specific Perception level instead "
			"of your real Perception stat.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<int> kSimPerceptionRankValue{{
		.section = "Adrenaline Jitter", .group = "Shared Oscillator", .key = "SimPerceptionRankValue",
		.label = "Simulated Perception",
		.description = "The Perception level to preview, 1-10.",
		.defaultValue = 5, .min = 1, .max = 10, .transient = true,
		.isEnabled = [] { return kSimPerceptionRank.value; },
	}};

	inline TunableRegistry::GAHTunable<float> kFireSuppressMin{{
		.section = "Adrenaline Jitter", .group = "Shared Oscillator", .key = "FireSuppressMin",
		.label = "Minimum Fire Suppression Time",
		.description = "Seconds jitter is suppressed after firing at 1 perception",
		.defaultValue = 1.0f, .min = 0.01f, .max = 10.0f,
		.onChanged = [](TunableRegistry::GAHTunable<float>&) { KeepFireSuppressMaxAboveMin(); },
	}};
	inline TunableRegistry::GAHTunable<float> kFireSuppressMax{{
		.section = "Adrenaline Jitter", .group = "Shared Oscillator", .key = "FireSuppressMax",
		.label = "Maximum Fire Suppression Time",
		.description = "Seconds jitter is suppressed after firing at 10 perception",
		.defaultValue = 8.0f, .min = 0.01f, .max = 10.0f,
		.onChanged = [](TunableRegistry::GAHTunable<float>&) { KeepFireSuppressMinBelowMax(); },
	}};

	// Scaling: adrenaline-amplitude bonuses/penalties. Each simulate toggle forces one factor to max and enables Simulate
	// Maximum Jitter. See ARCHITECTURE.md#AdrenalineJitter.

	inline TunableRegistry::GAHTunable<bool> kSimWeaponWeightBonus{{
		.section = "Adrenaline Jitter", .group = "Scaling", .key = "SimWeaponWeightBonus",
		.label = "Simulate Weapon Weight Bonus",
		.description = "Simulates maximum equipped weapon weight for this bonus's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			if (self.value) kSimMaxJitter.value = true;
		},
	}};
	inline TunableRegistry::GAHTunable<float> kWeaponWeightBonusFrac{{
		.section = "Adrenaline Jitter", .group = "Scaling", .key = "WeaponWeightBonusFrac",
		.label = "Weapon Weight Bonus",
		.description = "Percentage of amplitude reduction at maximum equipped weapon weight",
		.defaultValue = 0.55f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimArmArmorWeightBonus{{
		.section = "Adrenaline Jitter", .group = "Scaling", .key = "SimArmArmorWeightBonus",
		.label = "Simulate Arm Armor Weight Bonus",
		.description = "Simulates maximum equipped arm armor weight for this bonus's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			if (self.value) kSimMaxJitter.value = true;
		},
	}};
	inline TunableRegistry::GAHTunable<float> kArmArmorWeightBonusFrac{{
		.section = "Adrenaline Jitter", .group = "Scaling", .key = "ArmArmorWeightBonusFrac",
		.label = "Arm Armor Weight Bonus",
		.description = "Percentage of amplitude reduction at maximum equipped arm armor weight",
		.defaultValue = 0.12f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimFatiguePenalty{{
		.section = "Adrenaline Jitter", .group = "Scaling", .key = "SimFatiguePenalty",
		.label = "Simulate Fatigue Penalty",
		.description = "Simulates 0 AP for this penalty's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			if (self.value) kSimMaxJitter.value = true;
		},
	}};
	inline TunableRegistry::GAHTunable<float> kFatiguePenaltyFrac_Max{{
		.section = "Adrenaline Jitter", .group = "Scaling", .key = "FatiguePenaltyFrac_Max",
		.label = "Fatigue Penalty",
		.description = "Percentage of amplitude increase at 0 AP",
		.defaultValue = 0.60f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimPerceptionBonus{{
		.section = "Adrenaline Jitter", .group = "Scaling", .key = "SimPerceptionBonus",
		.label = "Simulate Perception Bonus",
		.description = "Simulates 10 Perception for this bonus's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			if (self.value) kSimMaxJitter.value = true;
		},
	}};
	inline TunableRegistry::GAHTunable<float> kPerceptionBonusFrac_Max{{
		.section = "Adrenaline Jitter", .group = "Scaling", .key = "PerceptionBonusFrac_Max",
		.label = "Perception Bonus",
		.description = "Percentage of amplitude reduction at 10 Perception",
		.defaultValue = 1.00f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<float> kPercCurveExp{{
		.section = "Adrenaline Jitter", .group = "Scaling", .key = "PercCurveExp",
		.label = "Perception Curve Exponent",
		.description = "Exponent to apply to the perception bonus. <1 means the bonus is more pronounced at lower levels",
		.defaultValue = 0.60f, .min = 0.01f, .max = 1.0f,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimMovementSpeedPenalty{{
		.section = "Adrenaline Jitter", .group = "Scaling", .key = "SimMovementSpeedPenalty",
		.label = "Simulate Movement Speed Penalty",
		.description = "Simulates maximum move speed for this penalty's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			if (self.value) kSimMaxJitter.value = true;
		},
	}};
	inline TunableRegistry::GAHTunable<float> kMovementSpeedPenaltyFrac{{
		.section = "Adrenaline Jitter", .group = "Scaling", .key = "MovementSpeedPenaltyFrac",
		.label = "Movement Speed Penalty",
		.description = "Percentage of amplitude increase at maximum move speed",
		.defaultValue = 0.30f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimCrouchBonus{{
		.section = "Adrenaline Jitter", .group = "Scaling", .key = "SimCrouchBonus",
		.label = "Simulate Crouch Bonus",
		.description = "Simulates fully crouched for this bonus's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			if (self.value) kSimMaxJitter.value = true;
		},
	}};
	inline TunableRegistry::GAHTunable<float> kCrouchBonusFrac{{
		.section = "Adrenaline Jitter", .group = "Scaling", .key = "CrouchBonusFrac",
		.label = "Crouch Bonus",
		.description = "Percentage of amplitude reduction when crouched",
		.defaultValue = 0.65f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimPowerArmorBonus{{
		.section = "Adrenaline Jitter", .group = "Scaling", .key = "SimPowerArmorBonus",
		.label = "Simulate Power Armor Bonus",
		.description = "Simulates power armor for this bonus's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			if (self.value) kSimMaxJitter.value = true;
		},
	}};
	inline TunableRegistry::GAHTunable<float> kPowerArmorBonusFrac{{
		.section = "Adrenaline Jitter", .group = "Scaling", .key = "PowerArmorBonusFrac",
		.label = "Power Armor Bonus",
		.description = "Percentage of amplitude reduction while using power armor",
		.defaultValue = 0.75f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimArmConditionPenalty{{
		.section = "Adrenaline Jitter", .group = "Scaling", .key = "SimArmConditionPenalty",
		.label = "Simulate Arm Limb Condition Penalty",
		.description = "Simulates both arms fully crippled for this penalty's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			if (self.value) kSimMaxJitter.value = true;
		},
	}};
	inline TunableRegistry::GAHTunable<float> kArmConditionPenaltyFrac_Max{{
		.section = "Adrenaline Jitter", .group = "Scaling", .key = "ArmConditionPenaltyFrac_Max",
		.label = "Arm Limb Condition Penalty",
		.description = "Percentage of amplitude increase when both arms are crippled",
		.defaultValue = 0.60f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimCombatPressureSuppressionBonus{{
		.section = "Adrenaline Jitter", .group = "Scaling", .key = "SimCombatPressureSuppressionBonus",
		.label = "Simulate Combat Pressure Bonus",
		.description = "Simulates 100% Combat Pressure for this bonus's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			if (self.value) kSimMaxJitter.value = true;
		},
	}};
	inline TunableRegistry::GAHTunable<float> kCombatPressureSuppressionFrac_Max{{
		.section = "Adrenaline Jitter", .group = "Scaling", .key = "CombatPressureSuppressionFrac_Max",
		.label = "Combat Pressure Bonus",
		.description = "Percentage of amplitude reduction at 100% Combat Pressure",
		.defaultValue = 1.00f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	void Install();
	void Tick(float a_dt);
	void Reset();
	void OnFire();
	void GetContribution(RE::NiPoint3& a_outTrans, RE::NiMatrix3& a_outRot);

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		bool  espFound = false;
		int   adrenalineRank = 0;
		float bellFactor = 0.f;
		float weightFactor = 1.f;
		float movementFactor = 1.f;
		float percFactor = 1.f;
		float crouchFactor = 1.f;
		float braceFactor = 1.f;
		float armConditionFactor = 1.f;
		float combatPressureFactor = 0.f;
		float fatigueFactor = 1.f;
		float ampScale = 0.f;
		float freqScale = 1.f;

		float suppressTimer = 0.f;
		float suppressDuration = 0.1f;
		float suppressMult = 1.f;

		float roll = 0.f;
		float pitch = 0.f;
		float yaw = 0.f;

		float rollFreq = 0.f;
		float pitchFreq = 0.f;
		float yawFreq = 0.f;

		// kMaxRoll/Pitch/Yaw (radians), so overlay plot bounds track the real constants. Actual
		// per-frame displacement is further scaled by ampScale.
		float maxRoll  = 0.f;
		float maxPitch = 0.f;
		float maxYaw   = 0.f;
	};

	DebugData GetDebugData();
#endif
}
