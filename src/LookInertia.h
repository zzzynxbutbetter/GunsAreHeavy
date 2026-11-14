#pragma once

#include "MathUtils.h"  // DegToRad (for degree-authored default literals below)
#include "TunableRegistry.h"

namespace LookInertia
{
	// Conventional lags the viewmodel only; Bodycam lags the world camera and cancels it on the viewmodel.
	// Backed by kUseBodycamMode; see ARCHITECTURE.md#LookInertia.
	enum class Mode
	{
		kConventional,
		kBodycam
	};

	// ---- Core ----

	inline TunableRegistry::GAHTunable<bool> kEnabled{{
		.section = "Look Inertia", .group = "Core", .key = "Enabled", .label = "Enabled",
		.description = "Master switch. When off, the look-lag contribution below produces no "
			"effect, and every other setting on this page is grayed out.",
		.defaultValue = true,
	}};

	// Two-button switch (Kind::kSwitch): false = Conventional, true = Bodycam-style. Each mode's tunables are
	// persisted separately, so switching keeps both. See ARCHITECTURE.md#LookInertia.
	inline TunableRegistry::GAHTunable<bool> kUseBodycamMode{{
		.section = "Look Inertia", .group = "Core", .key = "UseBodycamMode",
		.label = "Mode",
		.description = "Which mode for Look Inertia to use. Conventional resembles most FPS "
			"games while Bodycam-style resembles the camera system of the game \"Bodycam\"",
		.defaultValue = false,
		.isSwitch = true, .switchLabelOff = "Conventional", .switchLabelOn = "Bodycam-style",
	}};

	// Grayed out when Mode is already Bodycam-style (a real no-op there, per this entry's own
	// description) — see kUseBodycamMode above.
	inline TunableRegistry::GAHTunable<bool> kBodycamInADS{{
		.section = "Look Inertia", .group = "Core", .key = "BodycamInADS",
		.label = "Use Bodycam-style in ADS",
		.description = "When base mode is Conventional, blends to Bodycam-style inertia while "
			"ADS. No effect if base mode is already Bodycam",
		.defaultValue = false,
		.isEnabled = [] { return !kUseBodycamMode.value; },
	}};

	// The one genuinely mode-independent constant here — read regardless of which mode is active.
	inline TunableRegistry::GAHTunable<float> kFidgetSettleSpeedThreshold{{
		.section = "Look Inertia", .group = "Core", .key = "FidgetSettleSpeedThreshold",
		.label = "Fidget Threshold",
		.description = "Velocity threshold in rad/s at which a fidget animation is triggered "
			"while the lag settles",
		.defaultValue = 0.10f, .min = 0.01f, .max = 1.00f,
	}};
	inline TunableRegistry::GAHTunable<float> kAdsFadeSpringK{{
		.section = "Look Inertia", .group = "Core", .key = "AdsFadeSpringK",
		.label = "ADS Fade Spring Stiffness",
		.description = "Spring stiffness for easing the Conventional inertia magnitude in and out "
			"when aiming down sights, so it does not snap",
		.defaultValue = 180.0f, .min = 1.0f, .max = 1000.0f,
		.hardMin = 0.0f, // negative K feeds sqrt() in the damping-C formula — see ARCHITECTURE.md#TunableRegistry
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamBlendSpringK{{
		.section = "Look Inertia", .group = "Core", .key = "BodycamBlendSpringK",
		.label = "Bodycam ADS Blend Spring Stiffness",
		.description = "Spring stiffness for blending between Conventional and Bodycam-style "
			"inertia when aiming down sights",
		.defaultValue = 180.0f, .min = 1.0f, .max = 1000.0f,
		.hardMin = 0.0f, // negative K feeds sqrt() in the damping-C formula — see ARCHITECTURE.md#TunableRegistry
		.isEnabled = [] { return !kUseBodycamMode.value && kBodycamInADS.value; },
	}};

	// ---- Conventional Inertia — grayed out whenever Mode is Bodycam-style. See
	// ARCHITECTURE.md#LookInertia for the mode split.

	inline TunableRegistry::GAHTunable<float> kConventionalRotGainDeg{{
		.section = "Look Inertia", .group = "Conventional Inertia", .key = "ConventionalRotGainDeg",
		.label = "Rotation Gain",
		.description = "Degrees of rotational lag per rad/s of look speed",
		.defaultValue = 2.9f, .min = 0.0f, .max = 100.0f,
		.isEnabled = [] { return !kUseBodycamMode.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kConventionalMaxAngleDeg{{
		.section = "Look Inertia", .group = "Conventional Inertia", .key = "ConventionalMaxAngleDeg",
		.label = "Maximum Angle",
		.description = "Maximum lag angle in degrees, output clamp",
		.defaultValue = 16.0f, .min = 0.0f, .max = 45.0f,
		.hardMin = 0.0f, // this axis's own clamp lo/hi bound — negative would invert it (UB)
		.isEnabled = [] { return !kUseBodycamMode.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kConventionalSpringK{{
		.section = "Look Inertia", .group = "Conventional Inertia", .key = "ConventionalSpringK",
		.label = "Yaw Spring Stiffness",
		.description = "Spring stiffness for the yaw axis",
		.defaultValue = 250.0f, .min = 1.0f, .max = 1000.0f,
		.hardMin = 0.0f, // negative K feeds sqrt() in the damping-C formula
		.isEnabled = [] { return !kUseBodycamMode.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kConventionalDampingMult{{
		.section = "Look Inertia", .group = "Conventional Inertia", .key = "ConventionalDampingMult",
		.label = "Yaw Spring Damping Zeta",
		.description = "Damping ratio zeta for the yaw axis",
		.defaultValue = 1.2f, .min = 0.1f, .max = 4.0f,
		.hardMin = 0.0f, // negative zeta injects energy every step instead of removing it
		.isEnabled = [] { return !kUseBodycamMode.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kConventionalPitchSpringK{{
		.section = "Look Inertia", .group = "Conventional Inertia", .key = "ConventionalPitchSpringK",
		.label = "Pitch Spring Stiffness",
		.description = "Spring stiffness for the pitch axis",
		.defaultValue = 170.0f, .min = 1.0f, .max = 1000.0f,
		.hardMin = 0.0f,
		.isEnabled = [] { return !kUseBodycamMode.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kConventionalPitchDampingMult{{
		.section = "Look Inertia", .group = "Conventional Inertia", .key = "ConventionalPitchDampingMult",
		.label = "Pitch Spring Damping Zeta",
		.description = "Damping ratio zeta for the pitch axis",
		.defaultValue = 1.2f, .min = 0.1f, .max = 4.0f,
		.hardMin = 0.0f,
		.isEnabled = [] { return !kUseBodycamMode.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kConventionalMaxAngularVelocity{{
		.section = "Look Inertia", .group = "Conventional Inertia", .key = "ConventionalMaxAngularVelocity",
		.label = "Maximum Angular Velocity",
		.description = "Maximum rad/s of sampled look speed (anti-spike clamp)",
		.defaultValue = 50.0f, .min = 1.0f, .max = 60.0f,
		.hardMin = 0.0f, // this is a clamp lo/hi bound too — negative would invert it (UB)
		.isEnabled = [] { return !kUseBodycamMode.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kConventionalVelocitySmoothingTau{{
		.section = "Look Inertia", .group = "Conventional Inertia", .key = "ConventionalVelocitySmoothingTau",
		.label = "Velocity Smoothing Tau",
		.description = "Seconds; one-pole filter to kill mouse-poll jitter",
		.defaultValue = 0.001f, .min = 0.001f, .max = 0.5f,
		.isEnabled = [] { return !kUseBodycamMode.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kConventionalAdsMult{{
		.section = "Look Inertia", .group = "Conventional Inertia", .key = "ConventionalAdsMult",
		.label = "ADS Multiplier",
		.description = "Target-gain multiplier while ADS",
		.defaultValue = 0.75f, .min = 0.0f, .max = 1.0f,
		.isEnabled = [] { return !kUseBodycamMode.value; },
	}};

	// Conventional Scaling (Magnitude): scales the target magnitude (like adsMult), with its own isolation pool.
	// Grayed out in Bodycam mode. See ARCHITECTURE.md#LookInertia.

	inline TunableRegistry::GAHTunable<bool> kSimConvMagWeaponWeightPenalty{{
		.section = "Look Inertia", .group = "Conventional Scaling (Magnitude)", .key = "SimConvMagWeaponWeightPenalty",
		.label = "Simulate Weapon Weight Penalty",
		.description = "Simulates maximum equipped weapon weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kConventionalMagWeaponWeightPenaltyFrac{{
		.section = "Look Inertia", .group = "Conventional Scaling (Magnitude)", .key = "ConventionalMagWeaponWeightPenaltyFrac",
		.label = "Weapon Weight Penalty",
		.description = "Percentage of magnitude increase at maximum equipped weapon weight",
		.defaultValue = 1.00f, .min = 0.01f, .max = 10.00f,
		.hardMin = -1.0f, // feeds an unguarded (1 + frac*x) magnitude multiplier — see ARCHITECTURE.md#TunableRegistry
				.isEnabled = [] { return !kUseBodycamMode.value; },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimConvMagArmArmorWeightPenalty{{
		.section = "Look Inertia", .group = "Conventional Scaling (Magnitude)", .key = "SimConvMagArmArmorWeightPenalty",
		.label = "Simulate Arm Armor Weight Penalty",
		.description = "Simulates maximum equipped arm armor weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kConventionalMagArmArmorWeightPenaltyFrac{{
		.section = "Look Inertia", .group = "Conventional Scaling (Magnitude)", .key = "ConventionalMagArmArmorWeightPenaltyFrac",
		.label = "Arm Armor Weight Penalty",
		.description = "Percentage of magnitude increase at maximum equipped arm armor weight",
		.defaultValue = 0.30f, .min = 0.01f, .max = 10.00f,
		.hardMin = -1.0f,
				.isEnabled = [] { return !kUseBodycamMode.value; },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimConvMagFatiguePenalty{{
		.section = "Look Inertia", .group = "Conventional Scaling (Magnitude)", .key = "SimConvMagFatiguePenalty",
		.label = "Simulate Fatigue Penalty",
		.description = "Simulates 0 AP for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kConventionalMagFatiguePenaltyFrac{{
		.section = "Look Inertia", .group = "Conventional Scaling (Magnitude)", .key = "ConventionalMagFatiguePenaltyFrac",
		.label = "Fatigue Penalty",
		.description = "Percentage of magnitude increase at 0 AP",
		.defaultValue = 1.20f, .min = 0.01f, .max = 10.00f,
		.hardMin = -1.0f,
				.isEnabled = [] { return !kUseBodycamMode.value; },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimConvMagStrBonus{{
		.section = "Look Inertia", .group = "Conventional Scaling (Magnitude)", .key = "SimConvMagStrBonus",
		.label = "Simulate Strength Bonus",
		.description = "Simulates 10 Strength for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kConventionalMagStatBonusFrac{{
		.section = "Look Inertia", .group = "Conventional Scaling (Magnitude)", .key = "ConventionalMagStatBonusFrac",
		.label = "Strength Bonus",
		.description = "Percentage of magnitude reduction at 10 strength",
		.defaultValue = 0.80f, .min = 0.01f, .max = 1.00f,
				.isEnabled = [] { return !kUseBodycamMode.value; },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimConvMagMovePenalty{{
		.section = "Look Inertia", .group = "Conventional Scaling (Magnitude)", .key = "SimConvMagMovePenalty",
		.label = "Simulate Movement Speed Penalty",
		.description = "Simulates maximum movement speed for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kConventionalMagMovePenaltyFrac{{
		.section = "Look Inertia", .group = "Conventional Scaling (Magnitude)", .key = "ConventionalMagMovePenaltyFrac",
		.label = "Movement Speed Penalty",
		.description = "Percentage of magnitude increase at maximum move speed",
		.defaultValue = 0.40f, .min = 0.01f, .max = 1.00f,
		.hardMin = -1.0f,
				.isEnabled = [] { return !kUseBodycamMode.value; },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimConvMagCrouchBonus{{
		.section = "Look Inertia", .group = "Conventional Scaling (Magnitude)", .key = "SimConvMagCrouchBonus",
		.label = "Simulate Crouch Bonus",
		.description = "Simulates fully crouched for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kConventionalMagCrouchBonusFrac{{
		.section = "Look Inertia", .group = "Conventional Scaling (Magnitude)", .key = "ConventionalMagCrouchBonusFrac",
		.label = "Crouch Bonus",
		.description = "Percentage of magnitude reduction when crouched",
		.defaultValue = 0.20f, .min = 0.01f, .max = 1.00f,
				.isEnabled = [] { return !kUseBodycamMode.value; },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimConvMagPowerArmorBonus{{
		.section = "Look Inertia", .group = "Conventional Scaling (Magnitude)", .key = "SimConvMagPowerArmorBonus",
		.label = "Simulate Power Armor Bonus",
		.description = "Simulates power armor for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kConventionalMagPowerArmorBonusFrac{{
		.section = "Look Inertia", .group = "Conventional Scaling (Magnitude)", .key = "ConventionalMagPowerArmorBonusFrac",
		.label = "Power Armor Bonus",
		.description = "Percentage of magnitude reduction while using power armor",
		.defaultValue = 0.40f, .min = 0.01f, .max = 1.00f,
		.hardMax = 1.0f, // feeds an unguarded (1 - frac) magnitude multiplier — see ARCHITECTURE.md#TunableRegistry
				.isEnabled = [] { return !kUseBodycamMode.value; },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimConvMagArmConditionPenalty{{
		.section = "Look Inertia", .group = "Conventional Scaling (Magnitude)", .key = "SimConvMagArmConditionPenalty",
		.label = "Simulate Arm Limb Condition Penalty",
		.description = "Simulates both arms crippled for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kConventionalMagArmConditionPenaltyFrac{{
		.section = "Look Inertia", .group = "Conventional Scaling (Magnitude)", .key = "ConventionalMagArmConditionPenaltyFrac",
		.label = "Arm Limb Condition Penalty",
		.description = "Percentage of magnitude increase when both arms are crippled",
		.defaultValue = 1.20f, .min = 0.01f, .max = 10.00f,
		.hardMin = -1.0f,
				.isEnabled = [] { return !kUseBodycamMode.value; },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimConvMagCombatPressurePenalty{{
		.section = "Look Inertia", .group = "Conventional Scaling (Magnitude)", .key = "SimConvMagCombatPressurePenalty",
		.label = "Simulate Combat Pressure Penalty",
		.description = "Simulates 100% Combat Pressure for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kConventionalMagCombatPressureFrac{{
		.section = "Look Inertia", .group = "Conventional Scaling (Magnitude)", .key = "ConventionalMagCombatPressureFrac",
		.label = "Combat Pressure Penalty",
		.description = "Percentage of magnitude increase at 100% Combat Pressure",
		.defaultValue = 0.60f, .min = 0.01f, .max = 1.00f,
		.hardMin = -1.0f, // Conventional's own shape is the unguarded (1 + frac*x) one — see ARCHITECTURE.md#TunableRegistry
				.isEnabled = [] { return !kUseBodycamMode.value; },
		.inlineWithPrevious = true,
	}};

	// Conventional Scaling (Stiffness): own isolation pool, separate from Magnitude. Grayed out in Bodycam mode.

	inline TunableRegistry::GAHTunable<bool> kSimConvStiffWeaponWeightPenalty{{
		.section = "Look Inertia", .group = "Conventional Scaling (Stiffness)", .key = "SimConvStiffWeaponWeightPenalty",
		.label = "Simulate Weapon Weight Penalty",
		.description = "Simulates maximum equipped weapon weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kConventionalStiffWeaponWeightPenaltyFrac{{
		.section = "Look Inertia", .group = "Conventional Scaling (Stiffness)", .key = "ConventionalStiffWeaponWeightPenaltyFrac",
		.label = "Weapon Weight Penalty",
		.description = "Stiffness reduction fraction at maximum equipped weapon weight",
		.defaultValue = 0.32f, .min = 0.0f, .max = 1.0f,
				.isEnabled = [] { return !kUseBodycamMode.value; },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimConvStiffArmArmorWeightPenalty{{
		.section = "Look Inertia", .group = "Conventional Scaling (Stiffness)", .key = "SimConvStiffArmArmorWeightPenalty",
		.label = "Simulate Arm Armor Weight Penalty",
		.description = "Simulates maximum equipped arm armor weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kConventionalStiffArmArmorWeightPenaltyFrac{{
		.section = "Look Inertia", .group = "Conventional Scaling (Stiffness)", .key = "ConventionalStiffArmArmorWeightPenaltyFrac",
		.label = "Arm Armor Weight Penalty",
		.description = "Stiffness reduction fraction at maximum equipped arm armor weight",
		.defaultValue = 0.08f, .min = 0.01f, .max = 1.00f,
				.isEnabled = [] { return !kUseBodycamMode.value; },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimConvStiffFatiguePenalty{{
		.section = "Look Inertia", .group = "Conventional Scaling (Stiffness)", .key = "SimConvStiffFatiguePenalty",
		.label = "Simulate Fatigue Penalty",
		.description = "Simulates 0 AP for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kConventionalStiffFatiguePenaltyFrac{{
		.section = "Look Inertia", .group = "Conventional Scaling (Stiffness)", .key = "ConventionalStiffFatiguePenaltyFrac",
		.label = "Fatigue Penalty",
		.description = "Stiffness reduction fraction at 0 AP",
		.defaultValue = 0.60f, .min = 0.0f, .max = 1.0f,
				.isEnabled = [] { return !kUseBodycamMode.value; },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimConvStiffArmConditionPenalty{{
		.section = "Look Inertia", .group = "Conventional Scaling (Stiffness)", .key = "SimConvStiffArmConditionPenalty",
		.label = "Simulate Arm Limb Condition Penalty",
		.description = "Simulates both arms crippled for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kConventionalStiffArmConditionPenaltyFrac{{
		.section = "Look Inertia", .group = "Conventional Scaling (Stiffness)", .key = "ConventionalStiffArmConditionPenaltyFrac",
		.label = "Arm Limb Condition Penalty",
		.description = "Stiffness reduction fraction when both arms are crippled",
		.defaultValue = 0.80f, .min = 0.0f, .max = 1.0f,
				.isEnabled = [] { return !kUseBodycamMode.value; },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimConvStiffStrBonus{{
		.section = "Look Inertia", .group = "Conventional Scaling (Stiffness)", .key = "SimConvStiffStrBonus",
		.label = "Simulate Strength Bonus",
		.description = "Simulates 10 Strength for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kConventionalStiffStatBonusFrac{{
		.section = "Look Inertia", .group = "Conventional Scaling (Stiffness)", .key = "ConventionalStiffStatBonusFrac",
		.label = "Strength Bonus",
		.description = "Stiffness increase fraction at 10 strength",
		.defaultValue = 0.50f, .min = 0.0f, .max = 1.0f,
		.hardMin = -1.0f, // feeds an unguarded (1 + frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
				.isEnabled = [] { return !kUseBodycamMode.value; },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimConvStiffMovePenalty{{
		.section = "Look Inertia", .group = "Conventional Scaling (Stiffness)", .key = "SimConvStiffMovePenalty",
		.label = "Simulate Movement Speed Penalty",
		.description = "Simulates maximum movement speed for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kConventionalStiffMovePenaltyFrac{{
		.section = "Look Inertia", .group = "Conventional Scaling (Stiffness)", .key = "ConventionalStiffMovePenaltyFrac",
		.label = "Movement Speed Penalty",
		.description = "Stiffness reduction fraction at maximum move speed",
		.defaultValue = 0.30f, .min = 0.0f, .max = 1.0f,
				.isEnabled = [] { return !kUseBodycamMode.value; },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimConvStiffCrouchBonus{{
		.section = "Look Inertia", .group = "Conventional Scaling (Stiffness)", .key = "SimConvStiffCrouchBonus",
		.label = "Simulate Crouch Bonus",
		.description = "Simulates fully crouched for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kConventionalStiffCrouchBonusFrac{{
		.section = "Look Inertia", .group = "Conventional Scaling (Stiffness)", .key = "ConventionalStiffCrouchBonusFrac",
		.label = "Crouch Bonus",
		.description = "Stiffness increase fraction when crouched",
		.defaultValue = 0.50f, .min = 0.0f, .max = 1.0f,
		.hardMin = -1.0f,
				.isEnabled = [] { return !kUseBodycamMode.value; },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimConvStiffCombatPressurePenalty{{
		.section = "Look Inertia", .group = "Conventional Scaling (Stiffness)", .key = "SimConvStiffCombatPressurePenalty",
		.label = "Simulate Combat Pressure Penalty",
		.description = "Simulates 100% Combat Pressure for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kConventionalStiffCombatPressureFrac{{
		.section = "Look Inertia", .group = "Conventional Scaling (Stiffness)", .key = "ConventionalStiffCombatPressureFrac",
		.label = "Combat Pressure Penalty",
		.description = "Stiffness reduction fraction at 100% Combat Pressure",
		.defaultValue = 0.70f, .min = 0.0f, .max = 1.0f,
				.isEnabled = [] { return !kUseBodycamMode.value; },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimConvStiffPowerArmorBonus{{
		.section = "Look Inertia", .group = "Conventional Scaling (Stiffness)", .key = "SimConvStiffPowerArmorBonus",
		.label = "Simulate Power Armor Bonus",
		.description = "Simulates power armor for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kConventionalStiffPowerArmorBonusFrac{{
		.section = "Look Inertia", .group = "Conventional Scaling (Stiffness)", .key = "ConventionalStiffPowerArmorBonusFrac",
		.label = "Power Armor Bonus",
		.description = "Stiffness increase fraction while using power armor",
		.defaultValue = 0.50f, .min = 0.0f, .max = 1.0f,
		.hardMin = -1.0f,
				.isEnabled = [] { return !kUseBodycamMode.value; },
		.inlineWithPrevious = true,
	}};

	// Bodycam-style Inertia: grayed out unless Mode is Bodycam or the ADS blend (kBodycamInADS) is on.
	// kBodycamRotGainDeg is unused by Tick(); see ARCHITECTURE.md#LookInertia before changing it.

	inline TunableRegistry::GAHTunable<float> kBodycamRotGainDeg{{
		.section = "Look Inertia", .group = "Bodycam-style Inertia", .key = "BodycamRotGainDeg",
		.label = "Rotation Gain",
		.description = "Degrees of rotational lag per rad/s of look speed",
		.defaultValue = 11.5f, .min = 0.0f, .max = 100.0f,
		.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamMaxAngleDeg{{
		.section = "Look Inertia", .group = "Bodycam-style Inertia", .key = "BodycamMaxAngleDeg",
		.label = "Maximum Angle",
		.description = "Maximum lag angle in degrees, output clamp",
		.defaultValue = 25.0f, .min = 0.0f, .max = 45.0f,
		.hardMin = 0.0f,
		.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamSpringK{{
		.section = "Look Inertia", .group = "Bodycam-style Inertia", .key = "BodycamSpringK",
		.label = "Yaw Spring Stiffness",
		.description = "Spring stiffness for the yaw axis",
		.defaultValue = 800.0f, .min = 1.0f, .max = 1000.0f,
		.hardMin = 0.0f,
		.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamDampingMult{{
		.section = "Look Inertia", .group = "Bodycam-style Inertia", .key = "BodycamDampingMult",
		.label = "Yaw Spring Damping Zeta",
		.description = "Damping ratio zeta for the yaw axis",
		.defaultValue = 1.0f, .min = 0.1f, .max = 4.0f,
		.hardMin = 0.0f,
		.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamPitchSpringK{{
		.section = "Look Inertia", .group = "Bodycam-style Inertia", .key = "BodycamPitchSpringK",
		.label = "Pitch Spring Stiffness",
		.description = "Spring stiffness for the pitch axis",
		.defaultValue = 800.0f, .min = 1.0f, .max = 1000.0f,
		.hardMin = 0.0f,
		.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamPitchDampingMult{{
		.section = "Look Inertia", .group = "Bodycam-style Inertia", .key = "BodycamPitchDampingMult",
		.label = "Pitch Spring Damping Zeta",
		.description = "Damping ratio zeta for the pitch axis",
		.defaultValue = 1.6f, .min = 0.1f, .max = 4.0f,
		.hardMin = 0.0f,
		.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamMaxAngularVelocity{{
		.section = "Look Inertia", .group = "Bodycam-style Inertia", .key = "BodycamMaxAngularVelocity",
		.label = "Maximum Angular Velocity",
		.description = "Maximum rad/s of sampled look speed (anti-spike clamp)",
		.defaultValue = 50.0f, .min = 1.0f, .max = 100.0f,
		.hardMin = 0.0f,
		.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamVelocitySmoothingTau{{
		.section = "Look Inertia", .group = "Bodycam-style Inertia", .key = "BodycamVelocitySmoothingTau",
		.label = "Velocity Smoothing Tau",
		.description = "Seconds; one-pole filter to kill mouse-poll jitter",
		.defaultValue = 0.001f, .min = 0.001f, .max = 0.500f,
		.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamAdsMult{{
		.section = "Look Inertia", .group = "Bodycam-style Inertia", .key = "BodycamAdsMult",
		.label = "ADS Multiplier",
		.description = "Target-gain multiplier while ADS",
		.defaultValue = 1.0f, .min = 0.0f, .max = 1.0f,
		.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamRollSpringK{{
		.section = "Look Inertia", .group = "Bodycam-style Inertia", .key = "BodycamRollSpringK",
		.label = "Roll Spring Stiffness",
		.description = "Spring stiffness for the \"bank into the turn\" roll axis (Bodycam only)",
		.defaultValue = 150.0f, .min = 1.0f, .max = 1000.0f,
		.hardMin = 0.0f,
		.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamRollDampingMult{{
		.section = "Look Inertia", .group = "Bodycam-style Inertia", .key = "BodycamRollDampingMult",
		.label = "Roll Spring Damping Zeta",
		.description = "Damping ratio zeta for the roll axis",
		.defaultValue = 1.6f, .min = 0.1f, .max = 4.0f,
		.hardMin = 0.0f,
		.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamInputDelay{{
		.section = "Look Inertia", .group = "Bodycam-style Inertia", .key = "BodycamInputDelay",
		.label = "Input Delay",
		.description = "Seconds of simulated input latency for the viewing angle to respond to "
			"mouse movement",
		.defaultValue = 0.040f, .min = 0.0f, .max = 0.50f,
		.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamRollGainDeg{{
		.section = "Look Inertia", .group = "Bodycam-style Inertia", .key = "BodycamRollGainDeg",
		.label = "Roll Gain",
		.description = "Degrees of roll per rad/s of yaw look speed",
		.defaultValue = 1.6f, .min = 0.0f, .max = 100.0f,
		.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamMaxRollAngleDeg{{
		.section = "Look Inertia", .group = "Bodycam-style Inertia", .key = "BodycamMaxRollAngleDeg",
		.label = "Maximum Roll Angle",
		.description = "Maximum roll angle in degrees, output clamp",
		.defaultValue = 12.0f, .min = 0.0f, .max = 45.0f,
		.hardMin = 0.0f,
		.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamViewmodelSmoothingK{{
		.section = "Look Inertia", .group = "Bodycam-style Inertia", .key = "BodycamViewmodelSmoothingK",
		.label = "Viewmodel Smoothing Stiffness",
		.description = "Filter stiffness for the viewmodel/orbit-bound copy of the lag offset. "
			"Lower = smoother/more lag, higher = snappier/more jitter",
		.defaultValue = 1500.0f, .min = 100.0f, .max = 3000.0f,
		.hardMin = 0.0f,
		.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamStiffVelocityCurveExp{{
		.section = "Look Inertia", .group = "Bodycam-style Inertia", .key = "BodycamStiffVelocityCurveExp",
		.label = "Stiffness Velocity Curve Exponent",
		.description = "Yaw/pitch only. >1 eases in — stays low through slow/mid speed, ramps up "
			"approaching reference speed",
		.defaultValue = 2.0f, .min = 0.2f, .max = 6.0f,
		.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamVelocityStiffnessRefSpeed{{
		.section = "Look Inertia", .group = "Bodycam-style Inertia", .key = "BodycamVelocityStiffnessRefSpeed",
		.label = "Velocity Stiffness Reference Speed",
		.description = "rad/s of combined yaw/pitch look speed at/above which stiffness is "
			"un-penalized",
		.defaultValue = 10.0f, .min = 0.5f, .max = 20.0f,
		.hardMin = 0.01f, // feeds InverseLerp(0, this, x) as its own span denominator — 0 is a divide-by-zero/Inf
		.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamVelocityStiffnessFloor{{
		.section = "Look Inertia", .group = "Bodycam-style Inertia", .key = "BodycamVelocityStiffnessFloor",
		.label = "Velocity Stiffness Floor",
		.description = "Minimum stiffness multiplier at near-zero look speed",
		.defaultValue = 0.04f, .min = 0.001f, .max = 0.5f,
		.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamVelocityStiffnessAttackTau{{
		.section = "Look Inertia", .group = "Bodycam-style Inertia", .key = "BodycamVelocityStiffnessAttackTau",
		.label = "Velocity Stiffness Attack Tau",
		.description = "Seconds; how fast stiffness climbs as look speed increases",
		.defaultValue = 0.001f, .min = 0.005f, .max = 0.3f,
		.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamVelocityStiffnessReleaseTau{{
		.section = "Look Inertia", .group = "Bodycam-style Inertia", .key = "BodycamVelocityStiffnessReleaseTau",
		.label = "Velocity Stiffness Release Tau",
		.description = "Seconds; how fast stiffness decays as look speed decreases",
		.defaultValue = 0.10f, .min = 0.01f, .max = 0.5f,
		.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
	}};

	// ---- Bodycam-style Scaling (Magnitude): own isolation pool. Grayed out unless Mode is
	// Bodycam-style OR the ADS blend is active.

	inline TunableRegistry::GAHTunable<bool> kSimBodyMagWeaponWeightPenalty{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Magnitude)", .key = "SimBodyMagWeaponWeightPenalty",
		.label = "Simulate Weapon Weight Penalty",
		.description = "Simulates maximum equipped weapon weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamMagWeaponWeightPenaltyFrac{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Magnitude)", .key = "BodycamMagWeaponWeightPenaltyFrac",
		.label = "Weapon Weight Penalty",
		.description = "Percentage of magnitude increase at maximum equipped weapon weight",
		.defaultValue = 0.65f, .min = 0.01f, .max = 1.00f,
		.hardMin = -1.0f,
				.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimBodyMagArmArmorWeightPenalty{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Magnitude)", .key = "SimBodyMagArmArmorWeightPenalty",
		.label = "Simulate Arm Armor Weight Penalty",
		.description = "Simulates maximum equipped arm armor weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamMagArmArmorWeightPenaltyFrac{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Magnitude)", .key = "BodycamMagArmArmorWeightPenaltyFrac",
		.label = "Arm Armor Weight Penalty",
		.description = "Percentage of magnitude increase at maximum equipped arm armor weight",
		.defaultValue = 0.10f, .min = 0.01f, .max = 1.00f,
		.hardMin = -1.0f,
				.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimBodyMagFatiguePenalty{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Magnitude)", .key = "SimBodyMagFatiguePenalty",
		.label = "Simulate Fatigue Penalty",
		.description = "Simulates 0 AP for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamMagFatiguePenaltyFrac{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Magnitude)", .key = "BodycamMagFatiguePenaltyFrac",
		.label = "Fatigue Penalty",
		.description = "Percentage of magnitude increase at 0 AP",
		.defaultValue = 1.00f, .min = 0.01f, .max = 10.00f,
		.hardMin = -1.0f,
				.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimBodyMagAgiBonus{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Magnitude)", .key = "SimBodyMagAgiBonus",
		.label = "Simulate Agility Bonus",
		.description = "Simulates 10 Agility for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamMagStatBonusFrac{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Magnitude)", .key = "BodycamMagStatBonusFrac",
		.label = "Agility Bonus",
		.description = "Percentage of magnitude reduction at 10 agility",
		.defaultValue = 0.50f, .min = 0.01f, .max = 1.00f,
				.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimBodyMagMovePenalty{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Magnitude)", .key = "SimBodyMagMovePenalty",
		.label = "Simulate Movement Speed Penalty",
		.description = "Simulates maximum movement speed for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamMagMovePenaltyFrac{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Magnitude)", .key = "BodycamMagMovePenaltyFrac",
		.label = "Movement Speed Penalty",
		.description = "Percentage of magnitude increase at maximum move speed",
		.defaultValue = 0.25f, .min = 0.01f, .max = 1.00f,
		.hardMin = -1.0f,
				.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimBodyMagCrouchBonus{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Magnitude)", .key = "SimBodyMagCrouchBonus",
		.label = "Simulate Crouch Bonus",
		.description = "Simulates fully crouched for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamMagCrouchBonusFrac{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Magnitude)", .key = "BodycamMagCrouchBonusFrac",
		.label = "Crouch Bonus",
		.description = "Percentage of magnitude reduction when crouched",
		.defaultValue = 0.30f, .min = 0.01f, .max = 1.00f,
				.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimBodyMagPowerArmorBonus{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Magnitude)", .key = "SimBodyMagPowerArmorBonus",
		.label = "Simulate Power Armor Bonus",
		.description = "Simulates power armor for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamMagPowerArmorBonusFrac{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Magnitude)", .key = "BodycamMagPowerArmorBonusFrac",
		.label = "Power Armor Bonus",
		.description = "Percentage of magnitude reduction while using power armor",
		.defaultValue = 0.50f, .min = 0.01f, .max = 1.00f,
		.hardMax = 1.0f,
				.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimBodyMagArmConditionPenalty{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Magnitude)", .key = "SimBodyMagArmConditionPenalty",
		.label = "Simulate Arm Limb Condition Penalty",
		.description = "Simulates both arms crippled for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamMagArmConditionPenaltyFrac{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Magnitude)", .key = "BodycamMagArmConditionPenaltyFrac",
		.label = "Arm Limb Condition Penalty",
		.description = "Percentage of magnitude increase when both arms are crippled",
		.defaultValue = 0.00f, .min = 0.01f, .max = 1.00f,
		.hardMin = -1.0f,
				.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimBodyMagCombatPressureBonus{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Magnitude)", .key = "SimBodyMagCombatPressureBonus",
		.label = "Simulate Combat Pressure Bonus",
		.description = "Simulates 100% Combat Pressure for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamMagCombatPressureFrac{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Magnitude)", .key = "BodycamMagCombatPressureFrac",
		.label = "Combat Pressure Bonus",
		.description = "Percentage of magnitude increase at 100% Combat Pressure",
		.defaultValue = 0.50f, .min = 0.01f, .max = 1.00f,
				.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
		.inlineWithPrevious = true,
	}};

	// ---- Bodycam-style Scaling (Stiffness): own isolation pool. Grayed out unless Mode is
	// Bodycam-style OR the ADS blend is active.

	inline TunableRegistry::GAHTunable<bool> kSimBodyStiffWeaponWeightPenalty{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Stiffness)", .key = "SimBodyStiffWeaponWeightPenalty",
		.label = "Simulate Weapon Weight Penalty",
		.description = "Simulates maximum equipped weapon weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamStiffWeaponWeightPenaltyFrac{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Stiffness)", .key = "BodycamStiffWeaponWeightPenaltyFrac",
		.label = "Weapon Weight Penalty",
		.description = "Stiffness reduction fraction at maximum equipped weapon weight",
		.defaultValue = 0.32f, .min = 0.0f, .max = 1.0f,
				.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimBodyStiffArmArmorWeightPenalty{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Stiffness)", .key = "SimBodyStiffArmArmorWeightPenalty",
		.label = "Simulate Arm Armor Weight Penalty",
		.description = "Simulates maximum equipped arm armor weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamStiffArmArmorWeightPenaltyFrac{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Stiffness)", .key = "BodycamStiffArmArmorWeightPenaltyFrac",
		.label = "Arm Armor Weight Penalty",
		.description = "Percentage of magnitude increase at maximum equipped arm armor weight",
		.defaultValue = 0.08f, .min = 0.01f, .max = 1.00f,
				.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimBodyStiffFatiguePenalty{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Stiffness)", .key = "SimBodyStiffFatiguePenalty",
		.label = "Simulate Fatigue Penalty",
		.description = "Simulates 0 AP for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamStiffFatiguePenaltyFrac{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Stiffness)", .key = "BodycamStiffFatiguePenaltyFrac",
		.label = "Fatigue Penalty",
		.description = "Stiffness reduction fraction at 0 AP",
		.defaultValue = 0.60f, .min = 0.0f, .max = 1.0f,
				.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimBodyStiffArmConditionPenalty{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Stiffness)", .key = "SimBodyStiffArmConditionPenalty",
		.label = "Simulate Arm Limb Condition Penalty",
		.description = "Simulates both arms crippled for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamStiffArmConditionPenaltyFrac{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Stiffness)", .key = "BodycamStiffArmConditionPenaltyFrac",
		.label = "Arm Limb Condition Penalty",
		.description = "Stiffness reduction fraction when both arms are crippled",
		.defaultValue = 0.00f, .min = 0.0f, .max = 1.0f,
				.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimBodyStiffAgiBonus{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Stiffness)", .key = "SimBodyStiffAgiBonus",
		.label = "Simulate Agility Bonus",
		.description = "Simulates 10 Agility for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamStiffStatBonusFrac{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Stiffness)", .key = "BodycamStiffStatBonusFrac",
		.label = "Agility Bonus",
		.description = "Stiffness increase fraction at 10 agility",
		.defaultValue = 0.50f, .min = 0.0f, .max = 1.0f,
		.hardMin = -1.0f,
				.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimBodyStiffMovePenalty{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Stiffness)", .key = "SimBodyStiffMovePenalty",
		.label = "Simulate Movement Speed Penalty",
		.description = "Simulates maximum movement speed for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamStiffMovePenaltyFrac{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Stiffness)", .key = "BodycamStiffMovePenaltyFrac",
		.label = "Movement Speed Penalty",
		.description = "Stiffness reduction fraction at maximum move speed",
		.defaultValue = 0.25f, .min = 0.0f, .max = 1.0f,
				.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimBodyStiffCrouchBonus{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Stiffness)", .key = "SimBodyStiffCrouchBonus",
		.label = "Simulate Crouch Bonus",
		.description = "Simulates fully crouched for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamStiffCrouchBonusFrac{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Stiffness)", .key = "BodycamStiffCrouchBonusFrac",
		.label = "Crouch Bonus",
		.description = "Stiffness increase fraction when crouched",
		.defaultValue = 0.40f, .min = 0.0f, .max = 1.0f,
		.hardMin = -1.0f,
				.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimBodyStiffCombatPressureBonus{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Stiffness)", .key = "SimBodyStiffCombatPressureBonus",
		.label = "Simulate Combat Pressure Bonus",
		.description = "Simulates 100% Combat Pressure for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamStiffCombatPressureFrac{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Stiffness)", .key = "BodycamStiffCombatPressureFrac",
		.label = "Combat Pressure Bonus",
		.description = "Stiffness reduction fraction at 100% Combat Pressure",
		.defaultValue = 0.75f, .min = 0.0f, .max = 1.0f,
		.hardMin = -1.0f, // Bodycam's own shape is the unguarded (1 + frac*x) one — see ARCHITECTURE.md#TunableRegistry
				.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
		.inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimBodyStiffPowerArmorBonus{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Stiffness)", .key = "SimBodyStiffPowerArmorBonus",
		.label = "Simulate Power Armor Bonus",
		.description = "Simulates power armor for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kBodycamStiffPowerArmorBonusFrac{{
		.section = "Look Inertia", .group = "Bodycam-style Scaling (Stiffness)", .key = "BodycamStiffPowerArmorBonusFrac",
		.label = "Power Armor Bonus",
		.description = "Stiffness increase fraction while using power armor",
		.defaultValue = 0.80f, .min = 0.0f, .max = 1.0f,
		.hardMin = -1.0f,
				.isEnabled = [] { return kUseBodycamMode.value || kBodycamInADS.value; },
		.inlineWithPrevious = true,
	}};

	void Install();
	void Tick(float dt);
	void Reset();

	// Read-only convenience for DebugOverlay; Mode/BodycamInADS are menu tunables, and no SetMode()/SetParams()
	// exists. See ARCHITECTURE.md#LookInertia.
	Mode GetMode();
	bool GetBodycamInADS();

	// Pendulum-lag contribution for the viewmodel camera pass (rotation only, outTranslate always
	// zero). kConventional: yaw/pitch lag spring. kBodycam: inverse of GetStanceLagContribution's output.
	void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate);

	// World-camera-facing contribution via CameraHooks' stance proxy. Identity in kConventional mode.
	void GetStanceLagContribution(RE::NiMatrix3& outRotate);

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		Mode mode = Mode::kConventional;
		float yawVelRaw = 0.f;
		float yawVelSmoothed = 0.f;
		float pitchVelRaw = 0.f;
		float pitchVelSmoothed = 0.f;

		float yawRotOffset = 0.f;
		float yawRotVelocity = 0.f;
		float pitchRotOffset = 0.f;
		float pitchRotVelocity = 0.f;
		float rollRotOffset = 0.f;   // Bodycam only; identity/unused in Conventional
		float rollRotVelocity = 0.f;

		float stiffnessK = 0.f;   // yaw axis
		float dampingC = 0.f;     // yaw axis
		float pitchStiffnessK = 0.f;
		float pitchDampingC = 0.f;
		float rollStiffnessK = 0.f;   // Bodycam only; NOT scaled by stiffnessVelocityMult (see below)
		float rollDampingC = 0.f;
		float maxAngle = 0.f;

		float magnitudeMult = 1.f;
		float weightMult = 1.f;
		float statMult = 1.f;
		float fatigueMult = 1.f;
		float condMult = 1.f;
		float moveMult = 1.f;
		float crouchMult = 1.f;
		float combatPressureMult = 1.f;
		float powerArmorMult = 1.f;
		float adsMult = 1.f;

		// Spring-stiffness scaling breakdown — same drivers as above, penalty-shaped (see Params).
		float stiffnessScale = 1.f;
		float stiffnessWeightMult = 1.f;
		float stiffnessStatMult = 1.f;
		float stiffnessFatigueMult = 1.f;
		float stiffnessCondMult = 1.f;
		float stiffnessMoveMult = 1.f;
		float stiffnessCrouchMult = 1.f;
		float stiffnessCombatPressureMult = 1.f;
		float stiffnessPowerArmorMult = 1.f;
		float stiffnessVelocityMult = 1.f;   // Bodycam-only; stays 1 in Conventional
		float velocityLerp = 0.f;            // 0..1 fraction feeding stiffnessVelocityMult

		// ADS Bodycam-blend telemetry — see kBodycamInADS.
		bool  bodycamInADSEnabled = false;
		float bodycamBlendWeight  = 0.f;

		float blendedNodeRoll  = 0.f;
		float blendedNodePitch = 0.f;
		float blendedNodeYaw   = 0.f;
		float blendedStanceRoll  = 0.f;
		float blendedStancePitch = 0.f;
		float blendedStanceYaw   = 0.f;

		float adsBodycamYawOffset   = 0.f;
		float adsBodycamPitchOffset = 0.f;
		float adsBodycamRollOffset  = 0.f;

		float fidgetSpeed = 0.f;
		bool  fidgetWasMoving = false;
	};

	DebugData GetDebugData();
#endif
}
