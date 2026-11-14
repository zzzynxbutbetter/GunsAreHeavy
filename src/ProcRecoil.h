#pragma once

#include "MathUtils.h"  // DegToRad (for GetRotRadiansPerUnit)
#include "TunableRegistry.h"

namespace ProcRecoil
{
	// Forward-declared (defined in ProcRecoil.cpp) so the entries below can name them.
	void ApplyRecoilSpringParams();
	void FireSimulated(bool a_automatic);
	void ResetAccumulation();
	void SyncRandomnessToSway();
	void SyncSwayToRandomness();

	// Tuning: see ARCHITECTURE.md#ProcRecoil. Simulate toggles isolate: while one in a pool is on, the rest of that
	// pool reads neutral.

	// ---- Core ----

	// Master switch. Also grays out every other entry on this page (RenderPage auto-detects it).
	inline TunableRegistry::GAHTunable<bool> kEnabled{{
		.section = "Procedural Recoil", .group = "Core", .key = "Enabled", .label = "Enabled",
		.description = "Master switch. When off, shots produce no procedural recoil, and every "
			"other setting on this page (including Simulate controls) is grayed out.",
		.defaultValue = true,
	}};

	// One-shot previews: run the real per-shot path without a projectile, ammo, or a weapon.
	inline TunableRegistry::GAHActionButton kSimFireSemiAuto{{
		.section = "Procedural Recoil", .group = "Core", .key = "SimFireSemiAuto",
		.label = "Simulate Semi-Auto Shot",
		.description = "Applies one semi-automatic recoil impulse exactly as a real shot would, "
			"without firing the weapon or using ammo.",
		.invoke = [] { FireSimulated(false); },
	}};
	inline TunableRegistry::GAHActionButton kSimFireAutomatic{{
		.section = "Procedural Recoil", .group = "Core", .key = "SimFireAutomatic",
		.label = "Simulate Automatic Shot",
		.description = "Applies one automatic recoil impulse (including the translation kick and "
			"accumulation rise) exactly as a real shot would, without firing the weapon or using ammo.",
		.invoke = [] { FireSimulated(true); },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimSustainedAuto{{
		.section = "Procedural Recoil", .group = "Core", .key = "SimSustainedAuto",
		.label = "Simulate Sustained Automatic Fire",
		.description = "Repeatedly applies automatic shots (10 per second) so accumulation can be "
			"felt building and decaying. Does not fire the weapon or use ammo.",
		.defaultValue = false, .transient = true,
	}};

	inline TunableRegistry::GAHTunable<float> kMaxKickYaw{{
		.section = "Procedural Recoil", .group = "Core", .key = "MaxKickYaw",
		.label = "Maximum Yaw Kick",
		.description = "Horizontal impulse strength applied to the recoil spring per shot, before scaling",
		.defaultValue = 80.0f, .min = 1.0f, .max = 500.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kMaxKickPitch{{
		.section = "Procedural Recoil", .group = "Core", .key = "MaxKickPitch",
		.label = "Maximum Pitch Kick",
		.description = "Vertical impulse strength (muzzle rise) applied to the recoil spring per "
			"shot, before scaling",
		.defaultValue = 125.0f, .min = 1.0f, .max = 500.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kMaxKickTransX{{
		.section = "Procedural Recoil", .group = "Core", .key = "MaxKickTransX",
		.label = "Maximum Translation Kick X",
		.description = "Horizontal screen-space translation kick applied per shot. Automatic fire only",
		.defaultValue = 12.0f, .min = 0.0f, .max = 100.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kMaxKickTransZ{{
		.section = "Procedural Recoil", .group = "Core", .key = "MaxKickTransZ",
		.label = "Maximum Translation Kick Z",
		.description = "Vertical screen-space translation kick applied per shot. Automatic fire only",
		.defaultValue = 21.0f, .min = 0.0f, .max = 100.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kSemiAutoRecoilScale{{
		.section = "Procedural Recoil", .group = "Core", .key = "SemiAutoRecoilScale",
		.label = "Semi-Auto Recoil Multiplier",
		.description = "Flat multiplier applied to the impulse of semi-automatic shots, since they "
			"don't benefit from accumulation",
		.defaultValue = 1.30f, .min = 0.1f, .max = 5.0f,
	}};

	// Negative: recoil pitches the muzzle up.
	inline TunableRegistry::GAHTunable<float> kRotDegreesPerUnit{{
		.section = "Procedural Recoil", .group = "Core", .key = "RotDegreesPerUnit",
		.label = "Rotation Per Spring Unit",
		.description = "Degrees of rotation to apply per unit of recoil spring offset. Negative so "
			"that recoil pitches the muzzle up",
		.defaultValue = -0.86f, .min = -10.0f, .max = -0.01f,
	}};
	inline float GetRotRadiansPerUnit() { return MathUtils::DegToRad(kRotDegreesPerUnit.value); }

	// Sway Influence + Randomness always sum to 1.0 — editing one moves the other to match.
	inline TunableRegistry::GAHTunable<float> kSwayInfluence{{
		.section = "Procedural Recoil", .group = "Core", .key = "SwayInfluence",
		.label = "Sway Influence",
		.description = "How much each shot's direction follows the current Fatigue Sway direction "
			"rather than randomness. Never changes the kick's size. Sway Influence + Randomness "
			"always total 1.0, so changing this moves Randomness",
		.defaultValue = 0.55f, .min = 0.0f, .max = 1.0f,
		.onChanged = [](TunableRegistry::GAHTunable<float>&) { SyncRandomnessToSway(); },
	}};
	inline TunableRegistry::GAHTunable<float> kRecoilVariance{{
		.section = "Procedural Recoil", .group = "Core", .key = "RecoilVariance",
		.label = "Randomness",
		.description = "How much each shot's direction is random rather than following Fatigue Sway. "
			"Never changes the kick's size. Sway Influence + Randomness always total 1.0, so "
			"changing this moves Sway Influence",
		.defaultValue = 0.45f, .min = 0.0f, .max = 1.0f,
		.onChanged = [](TunableRegistry::GAHTunable<float>&) { SyncSwayToRandomness(); },
	}};

	// ---- Spring: pushed into kRecoil_Rot / kRecoil_Trans via ApplyRecoilSpringParams() ----

	inline TunableRegistry::GAHActionButton kSimFireSemiAutoSpring{{
		.section = "Procedural Recoil", .group = "Spring", .key = "SimFireSemiAutoSpring",
		.label = "Simulate Semi-Auto Shot",
		.description = "Applies one semi-automatic recoil impulse exactly as a real shot would, "
			"without firing the weapon or using ammo.",
		.invoke = [] { FireSimulated(false); },
	}};
	inline TunableRegistry::GAHActionButton kSimFireAutomaticSpring{{
		.section = "Procedural Recoil", .group = "Spring", .key = "SimFireAutomaticSpring",
		.label = "Simulate Automatic Shot",
		.description = "Applies one automatic recoil impulse (including the translation kick and "
			"accumulation rise) exactly as a real shot would, without firing the weapon or using ammo.",
		.invoke = [] { FireSimulated(true); },
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<float> kRecoilStiffness{{
		.section = "Procedural Recoil", .group = "Spring", .key = "RecoilStiffness",
		.label = "Spring Stiffness",
		.description = "Base stiffness K for the recoil spring before scaling. Higher values "
			"return the weapon to rest faster",
		.defaultValue = 100.0f, .min = 1.0f, .max = 1000.0f,
		.hardMin = 0.0f, // negative K feeds sqrt() in the damping-C formula — see ARCHITECTURE.md#TunableRegistry
		.onChanged = [](TunableRegistry::GAHTunable<float>&) { ApplyRecoilSpringParams(); },
	}};
	inline TunableRegistry::GAHTunable<float> kRecoilDamping{{
		.section = "Procedural Recoil", .group = "Spring", .key = "RecoilDamping",
		.label = "Spring Damping Zeta",
		.description = "Damping ratio zeta for the recoil spring. >1.0 ensures zero bounce",
		.defaultValue = 1.2f, .min = 0.01f, .max = 2.0f,
		.hardMin = 0.0f, // negative zeta injects energy every step instead of removing it
		.onChanged = [](TunableRegistry::GAHTunable<float>&) { ApplyRecoilSpringParams(); },
	}};
	inline TunableRegistry::GAHTunable<float> kRecoilMaxOffset{{
		.section = "Procedural Recoil", .group = "Spring", .key = "RecoilMaxOffset",
		.label = "Spring Maximum Offset",
		.description = "Maximum offset before the recoil spring saturates",
		.defaultValue = 10.0f, .min = 1.0f, .max = 100.0f,
		.hardMin = 0.0f, // clamp bound — a negative value inverts ClampLen's limit
		.onChanged = [](TunableRegistry::GAHTunable<float>&) { ApplyRecoilSpringParams(); },
	}};
	inline TunableRegistry::GAHTunable<float> kRecoilMaxSpeed{{
		.section = "Procedural Recoil", .group = "Spring", .key = "RecoilMaxSpeed",
		.label = "Spring Maximum Speed",
		.description = "Maximum speed that the recoil spring may release at",
		.defaultValue = 1000.0f, .min = 1.0f, .max = 5000.0f,
		.hardMin = 0.0f, // clamp bound — a negative value inverts ClampLen's limit
		.onChanged = [](TunableRegistry::GAHTunable<float>&) { ApplyRecoilSpringParams(); },
		.step = 50.0f,
	}};

	// ---- Impulse Scaling: feeds Fire()'s controlScale. Each frac applies directly to a raw lerp
	// read at the point of use — see ARCHITECTURE.md#ProcRecoil. ----

	inline TunableRegistry::GAHTunable<bool> kSimImpulseWeaponWeight{{
		.section = "Procedural Recoil", .group = "Impulse Scaling", .key = "SimImpulseWeaponWeight",
		.label = "Simulate Weapon Weight Penalty",
		.description = "Simulates maximum equipped weapon weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kWeaponWeightRecoilPenaltyFrac{{
		.section = "Procedural Recoil", .group = "Impulse Scaling", .key = "WeaponWeightRecoilPenaltyFrac",
		.label = "Weapon Weight Penalty",
		.description = "Percentage of kick increase at maximum equipped weapon weight",
		.defaultValue = 0.20f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimImpulseArmArmorWeight{{
		.section = "Procedural Recoil", .group = "Impulse Scaling", .key = "SimImpulseArmArmorWeight",
		.label = "Simulate Arm Armor Weight Penalty",
		.description = "Simulates maximum equipped arm armor weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kArmArmorWeightRecoilPenaltyFrac{{
		.section = "Procedural Recoil", .group = "Impulse Scaling", .key = "ArmArmorWeightRecoilPenaltyFrac",
		.label = "Arm Armor Weight Penalty",
		.description = "Percentage of kick increase at maximum equipped arm armor weight",
		.defaultValue = 0.15f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimImpulseFatigue{{
		.section = "Procedural Recoil", .group = "Impulse Scaling", .key = "SimImpulseFatigue",
		.label = "Simulate Fatigue Penalty",
		.description = "Simulates 0 AP for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kFatigueRecoilPenaltyFrac{{
		.section = "Procedural Recoil", .group = "Impulse Scaling", .key = "FatigueRecoilPenaltyFrac",
		.label = "Fatigue Penalty",
		.description = "Percentage of kick increase at 0 AP",
		.defaultValue = 0.75f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimImpulseStr{{
		.section = "Procedural Recoil", .group = "Impulse Scaling", .key = "SimImpulseStr",
		.label = "Simulate Strength Bonus",
		.description = "Simulates 10 Strength for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kStrRecoilBonusFrac{{
		.section = "Procedural Recoil", .group = "Impulse Scaling", .key = "StrRecoilBonusFrac",
		.label = "Strength Bonus",
		.description = "Percentage of kick reduction at 10 Strength",
		.defaultValue = 0.50f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimImpulseMove{{
		.section = "Procedural Recoil", .group = "Impulse Scaling", .key = "SimImpulseMove",
		.label = "Simulate Movement Speed Penalty",
		.description = "Simulates maximum move speed for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kRecoilSpeedPenaltyFrac{{
		.section = "Procedural Recoil", .group = "Impulse Scaling", .key = "RecoilSpeedPenaltyFrac",
		.label = "Movement Speed Penalty",
		.description = "Percentage of kick increase at maximum move speed",
		.defaultValue = 0.80f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimImpulseCrouch{{
		.section = "Procedural Recoil", .group = "Impulse Scaling", .key = "SimImpulseCrouch",
		.label = "Simulate Crouch Bonus",
		.description = "Simulates fully crouched for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kCrouchRecoilBonusFrac{{
		.section = "Procedural Recoil", .group = "Impulse Scaling", .key = "CrouchRecoilBonusFrac",
		.label = "Crouch Bonus",
		.description = "Percentage of kick reduction while crouched",
		.defaultValue = 0.50f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimImpulsePowerArmor{{
		.section = "Procedural Recoil", .group = "Impulse Scaling", .key = "SimImpulsePowerArmor",
		.label = "Simulate Power Armor Bonus",
		.description = "Simulates power armor for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kPowerArmorRecoilBonusFrac{{
		.section = "Procedural Recoil", .group = "Impulse Scaling", .key = "PowerArmorRecoilBonusFrac",
		.label = "Power Armor Bonus",
		.description = "Percentage of kick reduction while using power armor",
		.defaultValue = 0.50f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimImpulseArmCondition{{
		.section = "Procedural Recoil", .group = "Impulse Scaling", .key = "SimImpulseArmCondition",
		.label = "Simulate Arm Limb Condition Penalty",
		.description = "Simulates both arms fully crippled for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kArmConditionRecoilPenaltyFrac{{
		.section = "Procedural Recoil", .group = "Impulse Scaling", .key = "ArmConditionRecoilPenaltyFrac",
		.label = "Arm Limb Condition Penalty",
		.description = "Percentage of kick increase when both arms are crippled",
		.defaultValue = 0.80f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimImpulseCombatPressure{{
		.section = "Procedural Recoil", .group = "Impulse Scaling", .key = "SimImpulseCombatPressure",
		.label = "Simulate Combat Pressure Penalty",
		.description = "Simulates 100% Combat Pressure for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kCombatPressureRecoilPenaltyFrac{{
		.section = "Procedural Recoil", .group = "Impulse Scaling", .key = "CombatPressureRecoilPenaltyFrac",
		.label = "Combat Pressure Penalty",
		.description = "Percentage of kick increase at 100% Combat Pressure",
		.defaultValue = 0.60f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	// ---- Spring Stiffness Scaling: per-frame recoil-spring K-scale (GetStiffnessMults below).
	// Independent isolation pool from Impulse Scaling above. ----

	inline TunableRegistry::GAHTunable<float> kWeaponWeightCurveExp{{
		.section = "Procedural Recoil", .group = "Spring Stiffness Scaling", .key = "WeaponWeightCurveExp",
		.label = "Weapon Weight Curve Exponent",
		.description = "Exponent to apply to the weapon weight penalty. >1 means moderate weapon "
			"weights affect the stiffness more",
		.defaultValue = 1.5f, .min = 0.01f, .max = 2.0f,
		.hardMin = 0.0f, // pow(0, negative) = Inf when the weapon lerp is 0
	}};

	inline TunableRegistry::GAHTunable<bool> kSimStiffWeaponWeight{{
		.section = "Procedural Recoil", .group = "Spring Stiffness Scaling", .key = "SimStiffWeaponWeight",
		.label = "Simulate Weapon Weight Penalty",
		.description = "Simulates maximum equipped weapon weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kRecoil_WeightPenaltyFrac{{
		.section = "Procedural Recoil", .group = "Spring Stiffness Scaling", .key = "RecoilWeightPenaltyFrac",
		.label = "Weapon Weight Penalty",
		.description = "Percentage of stiffness reduction at maximum equipped weapon weight",
		.defaultValue = 0.40f, .min = 0.01f, .max = 1.0f,
		.hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimStiffArmArmorWeight{{
		.section = "Procedural Recoil", .group = "Spring Stiffness Scaling", .key = "SimStiffArmArmorWeight",
		.label = "Simulate Arm Armor Weight Penalty",
		.description = "Simulates maximum equipped arm armor weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kRecoil_ArmArmorWeightPenaltyFrac{{
		.section = "Procedural Recoil", .group = "Spring Stiffness Scaling", .key = "RecoilArmArmorWeightPenaltyFrac",
		.label = "Arm Armor Weight Penalty",
		.description = "Percentage of stiffness reduction at maximum equipped arm armor weight",
		.defaultValue = 0.40f, .min = 0.01f, .max = 1.0f,
		.hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimStiffFatigue{{
		.section = "Procedural Recoil", .group = "Spring Stiffness Scaling", .key = "SimStiffFatigue",
		.label = "Simulate Fatigue Penalty",
		.description = "Simulates 0 AP for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kRecoil_FatiguePenaltyFrac{{
		.section = "Procedural Recoil", .group = "Spring Stiffness Scaling", .key = "RecoilFatiguePenaltyFrac",
		.label = "Fatigue Penalty",
		.description = "Percentage of stiffness reduction at 0 AP",
		.defaultValue = 0.60f, .min = 0.01f, .max = 1.0f,
		.hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimStiffStr{{
		.section = "Procedural Recoil", .group = "Spring Stiffness Scaling", .key = "SimStiffStr",
		.label = "Simulate Strength Bonus",
		.description = "Simulates 10 Strength for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kRecoil_StrBonusFrac{{
		.section = "Procedural Recoil", .group = "Spring Stiffness Scaling", .key = "RecoilStrBonusFrac",
		.label = "Strength Bonus",
		.description = "Percentage of stiffness increase at 10 Strength",
		.defaultValue = 0.50f, .min = 0.01f, .max = 1.0f,
		.hardMin = -1.0f, // feeds an unguarded (1 + frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimStiffMove{{
		.section = "Procedural Recoil", .group = "Spring Stiffness Scaling", .key = "SimStiffMove",
		.label = "Simulate Movement Speed Penalty",
		.description = "Simulates maximum move speed for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kRecoil_MovePenaltyFrac{{
		.section = "Procedural Recoil", .group = "Spring Stiffness Scaling", .key = "RecoilMovePenaltyFrac",
		.label = "Movement Speed Penalty",
		.description = "Percentage of stiffness reduction at maximum move speed",
		.defaultValue = 0.25f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimStiffCrouch{{
		.section = "Procedural Recoil", .group = "Spring Stiffness Scaling", .key = "SimStiffCrouch",
		.label = "Simulate Crouch Bonus",
		.description = "Simulates fully crouched for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kRecoil_CrouchBonusFrac{{
		.section = "Procedural Recoil", .group = "Spring Stiffness Scaling", .key = "RecoilCrouchBonusFrac",
		.label = "Crouch Bonus",
		.description = "Percentage of stiffness increase while crouched",
		.defaultValue = 0.50f, .min = 0.01f, .max = 1.0f,
		.hardMin = -1.0f, // feeds an unguarded (1 + frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimStiffPowerArmor{{
		.section = "Procedural Recoil", .group = "Spring Stiffness Scaling", .key = "SimStiffPowerArmor",
		.label = "Simulate Power Armor Bonus",
		.description = "Simulates power armor for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kRecoil_PowerArmorBonusFrac{{
		.section = "Procedural Recoil", .group = "Spring Stiffness Scaling", .key = "RecoilPowerArmorBonusFrac",
		.label = "Power Armor Bonus",
		.description = "Percentage of stiffness increase while using power armor",
		.defaultValue = 0.50f, .min = 0.01f, .max = 1.0f,
		.hardMin = -1.0f, // feeds an unguarded (1 + frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimStiffArmCondition{{
		.section = "Procedural Recoil", .group = "Spring Stiffness Scaling", .key = "SimStiffArmCondition",
		.label = "Simulate Arm Limb Condition Penalty",
		.description = "Simulates both arms fully crippled for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kRecoil_ArmConditionPenaltyFrac{{
		.section = "Procedural Recoil", .group = "Spring Stiffness Scaling", .key = "RecoilArmConditionPenaltyFrac",
		.label = "Arm Limb Condition Penalty",
		.description = "Percentage of stiffness reduction when both arms are crippled",
		.defaultValue = 0.80f, .min = 0.01f, .max = 1.0f,
		.hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimStiffCombatPressure{{
		.section = "Procedural Recoil", .group = "Spring Stiffness Scaling", .key = "SimStiffCombatPressure",
		.label = "Simulate Combat Pressure Penalty",
		.description = "Simulates 100% Combat Pressure for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kRecoil_CombatPressurePenaltyFrac{{
		.section = "Procedural Recoil", .group = "Spring Stiffness Scaling", .key = "RecoilCombatPressurePenaltyFrac",
		.label = "Combat Pressure Penalty",
		.description = "Percentage of stiffness reduction at 100% Combat Pressure",
		.defaultValue = 0.60f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	// ---- Recoil Accumulation (automatic weapons only) ----

	// Pins accumulation instead of letting it rise/decay, so any point on the curve can be felt
	// with the simulated shots above. Applies to real automatic shots too.
	inline TunableRegistry::GAHTunable<bool> kSimAccumulation{{
		.section = "Procedural Recoil", .group = "Recoil Accumulation", .key = "SimAccumulation",
		.label = "Simulate Pinned Accumulation",
		.description = "Holds recoil accumulation at the simulated level below instead of letting "
			"it rise and decay. Only affects automatic shots.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kSimAccumulationLevel{{
		.section = "Procedural Recoil", .group = "Recoil Accumulation", .key = "SimAccumulationLevel",
		.label = "Simulated Accumulation",
		.description = "The accumulation level to hold, from 0% (first shot of a burst) to 100% (fully built up).",
		.defaultValue = 1.0f, .min = 0.0f, .max = 1.0f,
		.hardMin = 0.0f, .hardMax = 1.0f, // feeds pow(accumulation, curveExp) — must stay within [0,1]
		.transient = true,
		.isEnabled = [] { return kSimAccumulation.value; },
	}};
	inline TunableRegistry::GAHActionButton kSimResetAccumulation{{
		.section = "Procedural Recoil", .group = "Recoil Accumulation", .key = "SimResetAccumulation",
		.label = "Reset Accumulation",
		.description = "Resets recoil accumulation to 0, as if no automatic shots had been fired recently.",
		.invoke = [] { ResetAccumulation(); },
	}};

	inline TunableRegistry::GAHTunable<float> kRecoilAccumRisePerShot{{
		.section = "Procedural Recoil", .group = "Recoil Accumulation", .key = "RecoilAccumRisePerShot",
		.label = "Rise Per Shot",
		.description = "Nominal accumulation gained per automatic shot, before scaling",
		.defaultValue = 0.35f, .min = 0.01f, .max = 1.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kRecoilAccumDecayRate{{
		.section = "Procedural Recoil", .group = "Recoil Accumulation", .key = "RecoilAccumDecayRate",
		.label = "Decay Rate",
		.description = "Constant decay rate per second for accumulation to return to 0 when not firing",
		.defaultValue = 0.50f, .min = 0.01f, .max = 5.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kRecoilAccumMinScale{{
		.section = "Procedural Recoil", .group = "Recoil Accumulation", .key = "RecoilAccumMinScale",
		.label = "Accumulation Floor",
		.description = "Percentage of the full impulse that is still applied at 0 accumulation "
			"(i.e. the first shot of a burst)",
		.defaultValue = 0.10f, .min = 0.01f, .max = 1.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kRecoilAccumCurveExp{{
		.section = "Procedural Recoil", .group = "Recoil Accumulation", .key = "RecoilAccumCurveExp",
		.label = "Curve Exponent",
		.description = "Exponent to apply to accumulation. >1 means a slow start and a fast finish",
		.defaultValue = 3.0f, .min = 0.01f, .max = 10.0f,
		.hardMin = 0.0f, // pow(0, negative) = Inf at 0 accumulation
	}};

	// Narrower factor set than Impulse Scaling (no weight/movement/brace/attachment) — see
	// ARCHITECTURE.md#ProcRecoil. Own isolation pool.
	inline TunableRegistry::GAHTunable<bool> kSimAccumFatigue{{
		.section = "Procedural Recoil", .group = "Recoil Accumulation", .key = "SimAccumFatigue",
		.label = "Simulate Fatigue Penalty",
		.description = "Simulates 0 AP for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kRecoilAccum_FatiguePenaltyFrac{{
		.section = "Procedural Recoil", .group = "Recoil Accumulation", .key = "RecoilAccumFatiguePenaltyFrac",
		.label = "Fatigue Penalty",
		.description = "Percentage of \"Rise Per Shot\" increase at 0 AP",
		.defaultValue = 0.40f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimAccumStr{{
		.section = "Procedural Recoil", .group = "Recoil Accumulation", .key = "SimAccumStr",
		.label = "Simulate Strength Bonus",
		.description = "Simulates 10 Strength for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kRecoilAccum_StrBonusFrac{{
		.section = "Procedural Recoil", .group = "Recoil Accumulation", .key = "RecoilAccumStrBonusFrac",
		.label = "Strength Bonus",
		.description = "Percentage of \"Rise Per Shot\" reduction at 10 Strength",
		.defaultValue = 0.25f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimAccumCrouch{{
		.section = "Procedural Recoil", .group = "Recoil Accumulation", .key = "SimAccumCrouch",
		.label = "Simulate Crouch Bonus",
		.description = "Simulates fully crouched for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kRecoilAccum_CrouchBonusFrac{{
		.section = "Procedural Recoil", .group = "Recoil Accumulation", .key = "RecoilAccumCrouchBonusFrac",
		.label = "Crouch Bonus",
		.description = "Percentage of \"Rise Per Shot\" reduction while crouched",
		.defaultValue = 0.20f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimAccumPowerArmor{{
		.section = "Procedural Recoil", .group = "Recoil Accumulation", .key = "SimAccumPowerArmor",
		.label = "Simulate Power Armor Bonus",
		.description = "Simulates power armor for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kRecoilAccum_PowerArmorBonusFrac{{
		.section = "Procedural Recoil", .group = "Recoil Accumulation", .key = "RecoilAccumPowerArmorBonusFrac",
		.label = "Power Armor Bonus",
		.description = "Percentage of \"Rise Per Shot\" reduction while using power armor",
		.defaultValue = 0.30f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	void Install();
	void Fire(); // called exactly when the projectile is spawned
	void Tick(float a_dt);

	// Per-term recoil-spring K multipliers, with Spring Stiffness Scaling's isolation applied.
	// Single source of truth for InertiaUpdate::GetEffectiveKScale and the debug breakdown.
	struct StiffnessMults
	{
		float weight = 1.f;
		float stat = 1.f;
		float fatigue = 1.f;
		float cond = 1.f;
		float move = 1.f;
		float crouch = 1.f;
		float combatPressure = 1.f;
		float powerArmor = 1.f;

		float Total() const { return weight * stat * fatigue * cond * move * crouch * combatPressure * powerArmor; }
	};
	StiffnessMults GetStiffnessMults();

#ifdef GUNSAREHEAVY_OVERLAY
	struct ShotImpulse
	{
		float yaw = 0.f;
		float pitch = 0.f;
	};

	struct DebugData
	{
		// Real-time parameters
		float recoilAccumulation = 0.f;
		bool  isAutomatic = false;

		// Configured constants (for curve drawing)
		float accumRise = 0.f;
		float accumDecay = 0.f;
		float accumMinScale = 0.f;
		float accumCurve = 0.f;
		float semiAutoRecoilScale = 0.f;

		float accumFatigueMult = 1.f;
		float accumStrMult = 1.f;
		float accumCrouchMult = 1.f;
		float accumPowerArmorMult = 1.f;
		float accumRiseMult = 1.f;

		float lastAccumScale = 1.f; // multiplier actually applied to accumRise (1.0 when not automatic)

		float lastYawImpulse = 0.f;
		float lastPitchImpulse = 0.f;
		float lastTransX = 0.f; // automatic fire only; 0 on semi-auto shots
		float lastTransZ = 0.f;
		float lastRecoilScale = 0.f;

		float weightRecoilScale = 1.f;
		float strRecoilMult = 1.f; // Strength-only sub-component of weightRecoilScale, for the SPECIAL overlay's curve grid
		float speedRecoilPenalty = 1.f;
		float stanceMult = 1.f;
		float stabilityMult = 1.f; // fatigue only — arm condition tracked separately below
		float armCondMult = 1.f; // kArmConditionRecoilPenaltyFrac
		float combatPressureMult = 1.f; // kCombatPressureRecoilPenaltyFrac
		float powerArmorMult = 1.f; // kPowerArmorRecoilBonusFrac
		float fireModeMult = 1.f;
		float braceMult = 1.f;
		float controlScale = 1.f; // product of everything above; does not scale accumRiseMult
		float attachmentImpulseScale = 1.f; // already folded into controlScale
		float attachmentAccumScale = 1.f;   // applies separately to accumulation rise (auto only)

		float lastSwayYaw = 0.f;
		float lastRngYaw = 0.f;
		float lastSwayPitch = 0.f;
		float lastRngPitch = 0.f;

		// Configured constants, exposed for the overlay to show applied values in context.
		float maxKickYaw = 0.f;      // kMaxKickYaw
		float maxKickPitch = 0.f;    // kMaxKickPitch
		float maxKickTransX = 0.f;   // kMaxKickTransX
		float maxKickTransZ = 0.f;   // kMaxKickTransZ
		float swayInfluence = 0.f;   // kSwayInfluence
		float recoilVariance = 0.f;  // kRecoilVariance
		float fatiguePenaltyFrac = 0.f;      // kFatigueRecoilPenaltyFrac
		float armConditionPenaltyFrac = 0.f; // kArmConditionRecoilPenaltyFrac

		ShotImpulse shotHistory[10]{}; // last 10 shots, index 0 most recent
	};

	DebugData GetDebugData();
#endif
}
