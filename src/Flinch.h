#pragma once

#include "MathUtils.h"  // DegToRad (for kFlinchRotRadiansPerUnit / kExplosionRotRadiansPerUnit)
#include "TunableRegistry.h"

namespace Flinch
{
	// Forward-declared as the Simulate buttons' invoke targets; a_dirIndex indexes the 8-direction table in Flinch.cpp.
	void SimulateBallisticsDirection(int a_dirIndex);
	void SimulateExplosionDirection(int a_dirIndex);
	void SimulateGrenadeWhooshDirection(int a_dirIndex);
	void SimulateAccumulationDirection(int a_dirIndex);
	void SimulateVignettePulse();
	void SimulateSprintInterruptBlock(float a_duration, bool a_isMax);

	// Re-applies the Stiffness/Damping/Offset-cap tunables to InertiaUpdate's springs; called from Install()
	// and from onChanged of the six tunables it reads, so the sliders are live.
	void RefreshSpringParams();

	// Degrees clockwise from North/up, for the compass direction-grid buttons' .arrowAngleDeg —
	// see TunableRegistry::Entry::arrowAngleDeg and ARCHITECTURE.md#Flinch.
	inline constexpr float kDirAngleN  = 0.0f;
	inline constexpr float kDirAngleNE = 45.0f;
	inline constexpr float kDirAngleE  = 90.0f;
	inline constexpr float kDirAngleSE = 135.0f;
	inline constexpr float kDirAngleS  = 180.0f;
	inline constexpr float kDirAngleSW = 225.0f;
	inline constexpr float kDirAngleW  = 270.0f;
	inline constexpr float kDirAngleNW = 315.0f;

	// Tuning: see ARCHITECTURE.md#Flinch.

	// Master enable switch. Also grays out every other entry on this page in the menu.
	inline TunableRegistry::GAHTunable<bool> kEnabled{{
		.section = "Combat Flinch", .group = "", .key = "Enabled", .label = "Enabled",
		.description = "Master switch. When off, bullet/beam/grenade/explosion flinch, the "
			"flinch vignette, and the sprint interrupt all produce no effect, and every other "
			"setting on this page (including every Simulate button and toggle) is grayed out.",
		.defaultValue = true,
	}};

	// Spring units/sec. See ARCHITECTURE.md#FidgetSound.
	inline TunableRegistry::GAHTunable<float> kFidgetSettleSpeedThreshold{{
		.section = "Combat Flinch", .group = "", .key = "FidgetSettleSpeedThreshold",
		.label = "Fidget Settle Threshold",
		.description = "Velocity threshold at which a fidget animation is triggered while "
			"recovering from a flinch",
		.defaultValue = 0.15f, .min = 0.01f, .max = 1.0f,
	}};

	// Convex weapon-weight response curve feeding both the Ballistics and Explosion stiffness
	// K-scale below (pow(weaponLerp, exp)) — one shared slider affects both.
	inline TunableRegistry::GAHTunable<float> kWeaponWeightCurveExp{{
		.section = "Combat Flinch", .group = "", .key = "WeaponWeightCurveExp",
		.label = "Weapon Weight Curve Exponent",
		.description = "Exponent to apply to the weight penalty. >1 means moderate weapon "
			"weights affect the stiffness more",
		.defaultValue = 1.50f, .min = 0.01f, .max = 2.0f,
		.hardMin = 0.0f, // pow(0, negative) = Inf — see ARCHITECTURE.md#TunableRegistry
	}};

	// ---- Bullet/beam near-miss flinch ("Ballistics") ----

	// 8-direction max-impulse preview grid, isolated from accumulation, vignette, combat pressure and sprint
	// interrupt. Laid out NW,N,NE / W,E / SW,S,SE. See ARCHITECTURE.md#Flinch.
	inline TunableRegistry::GAHActionButton kSimBallisticsDirNW{{
		.section = "Combat Flinch", .group = "Ballistics", .key = "SimBallisticsDirNW", .label = "NW",
		.description = "Simulates a maximum-intensity ballistic near-miss flying by from the NW "
			"direction, isolated from accumulation/vignette/combat pressure.",
		.invoke = [] { SimulateBallisticsDirection(7); }, .arrowAngleDeg = kDirAngleNW,
	}};
	inline TunableRegistry::GAHActionButton kSimBallisticsDirN{{
		.section = "Combat Flinch", .group = "Ballistics", .key = "SimBallisticsDirN", .label = "N",
		.description = "Simulates a maximum-intensity ballistic near-miss flying by from the N "
			"direction, isolated from accumulation/vignette/combat pressure.",
		.invoke = [] { SimulateBallisticsDirection(0); }, .inlineWithPrevious = true, .arrowAngleDeg = kDirAngleN,
	}};
	inline TunableRegistry::GAHActionButton kSimBallisticsDirNE{{
		.section = "Combat Flinch", .group = "Ballistics", .key = "SimBallisticsDirNE", .label = "NE",
		.description = "Simulates a maximum-intensity ballistic near-miss flying by from the NE "
			"direction, isolated from accumulation/vignette/combat pressure.",
		.invoke = [] { SimulateBallisticsDirection(1); }, .inlineWithPrevious = true, .arrowAngleDeg = kDirAngleNE,
	}};
	inline TunableRegistry::GAHActionButton kSimBallisticsDirW{{
		.section = "Combat Flinch", .group = "Ballistics", .key = "SimBallisticsDirW", .label = "W",
		.description = "Simulates a maximum-intensity ballistic near-miss flying by from the W "
			"direction, isolated from accumulation/vignette/combat pressure.",
		.invoke = [] { SimulateBallisticsDirection(6); }, .arrowAngleDeg = kDirAngleW,
	}};
	inline TunableRegistry::GAHActionButton kSimBallisticsDirE{{
		.section = "Combat Flinch", .group = "Ballistics", .key = "SimBallisticsDirE", .label = "E",
		.description = "Simulates a maximum-intensity ballistic near-miss flying by from the E "
			"direction, isolated from accumulation/vignette/combat pressure.",
		.invoke = [] { SimulateBallisticsDirection(2); }, .inlineWithPrevious = true, .arrowAngleDeg = kDirAngleE,
		.gridColumnsToSkip = 1,
	}};
	inline TunableRegistry::GAHActionButton kSimBallisticsDirSW{{
		.section = "Combat Flinch", .group = "Ballistics", .key = "SimBallisticsDirSW", .label = "SW",
		.description = "Simulates a maximum-intensity ballistic near-miss flying by from the SW "
			"direction, isolated from accumulation/vignette/combat pressure.",
		.invoke = [] { SimulateBallisticsDirection(5); }, .arrowAngleDeg = kDirAngleSW,
	}};
	inline TunableRegistry::GAHActionButton kSimBallisticsDirS{{
		.section = "Combat Flinch", .group = "Ballistics", .key = "SimBallisticsDirS", .label = "S",
		.description = "Simulates a maximum-intensity ballistic near-miss flying by from the S "
			"direction, isolated from accumulation/vignette/combat pressure.",
		.invoke = [] { SimulateBallisticsDirection(4); }, .inlineWithPrevious = true, .arrowAngleDeg = kDirAngleS,
	}};
	inline TunableRegistry::GAHActionButton kSimBallisticsDirSE{{
		.section = "Combat Flinch", .group = "Ballistics", .key = "SimBallisticsDirSE", .label = "SE",
		.description = "Simulates a maximum-intensity ballistic near-miss flying by from the SE "
			"direction, isolated from accumulation/vignette/combat pressure.",
		.invoke = [] { SimulateBallisticsDirection(3); }, .inlineWithPrevious = true, .arrowAngleDeg = kDirAngleSE,
	}};

	inline TunableRegistry::GAHTunable<bool> kFlinchOnDirectHit{{
		.section = "Combat Flinch", .group = "Ballistics", .key = "FlinchOnDirectHit",
		.label = "Flinch On Hit Too",
		.description = "Whether flinching should still occur when hit by a ballistic "
			"projectile. If enabled, may compound with camera shake effects from other mods "
			"when being hit by projectiles",
		.defaultValue = true,
	}};
	// ---- Spring-units -> degrees conversion for the rotation channels ----
	// Applied in InertiaUpdate::ComputeOrbitedRotationNoJitter.
	inline TunableRegistry::GAHTunable<float> kFlinchRotDegreesPerUnit{{
		.section = "Combat Flinch", .group = "Ballistics", .key = "FlinchRotDegreesPerUnit",
		.label = "Rotation Per Spring Unit",
		.description = "Degrees of rotation to apply per unit of spring offset for flinches "
			"involving ballistics",
		.defaultValue = 0.86f, .min = 0.01f, .max = 10.0f,
		.hardMin = 0.001f, // divisor for the Maximum Rotation (degrees) -> spring-offset cap in RefreshSpringParams
		.onChanged = [](TunableRegistry::GAHTunable<float>&) { RefreshSpringParams(); },
	}};
	inline TunableRegistry::GAHTunable<float> kMissileSpeedRef{{
		.section = "Combat Flinch", .group = "Ballistics", .key = "MissileSpeedRef",
		.label = "Projectile Reference Velocity",
		.description = "Reference velocity for missile-type projectiles so that flinch "
			"accumulation behaves reasonably compared to beam projectiles. Default value is "
			"tuned to the highest value that Munitions Ballistics uses",
		.defaultValue = 52500.0f, .min = 100.0f, .max = 100000.0f,
		.hardMin = 1.0f, // denominator in a speed ratio (ProcessProjectile) — 0 divides by zero
		.step = 100.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kBeamFlinchPenaltyFrac{{
		.section = "Combat Flinch", .group = "Ballistics", .key = "BeamFlinchPenaltyFrac",
		.label = "Hitscan Multiplier",
		.description = "Multiplier to apply on flinch accumulation for beam projectiles so "
			"they behave reasonably compared to \"realistic bullets\" mods. Only need to tune "
			"this if not using such a mod (i.e. Munitions Ballistics)",
		.defaultValue = 2.0f, .min = 0.1f, .max = 10.0f,
		.hardMin = -1.0f, // beamFlinchScale = 1+this; keep finite/non-negative-ish, avoid Inf via extreme typed value
	}};
	inline TunableRegistry::GAHTunable<float> kBeamWallBlockedMult{{
		.section = "Combat Flinch", .group = "Ballistics", .key = "BeamWallBlockedMult",
		.label = "Wall-Blocked Hitscan Multiplier",
		.description = "Multiplier on the flinch from a beam projectile that hits something short of "
			"the player instead of flying by. Any obstruction counts, not just walls (NPCs, "
			"floors, objects). Hits on the player itself are not affected",
		.defaultValue = 0.5f, .min = 0.0f, .max = 2.0f,
		.hardMin = 0.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kMissileWallImpactMult{{
		.section = "Combat Flinch", .group = "Ballistics", .key = "MissileWallImpactMult",
		.label = "Wall Impact Multiplier",
		.description = "Strength of the extra flinch applied from the point where a missile-type "
			"projectile hits something short of the player, making up for it never flying fully "
			"by. Any obstruction counts, not just walls (NPCs, floors, objects). 0 disables it. "
			"Hits on the player itself are not affected",
		.defaultValue = 6.0f, .min = 0.0f, .max = 10.0f,
		.hardMin = 0.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kFlinchMaxDistance{{
		.section = "Combat Flinch", .group = "Ballistics", .key = "FlinchMaxDistance",
		.label = "Maximum Detection Distance",
		.description = "Maximum distance that a ballistic-type projectile can be detected. "
			"For reference, the character's height is ~128 units",
		.defaultValue = 600.0f, .min = 100.0f, .max = 10000.0f,
		.step = 100.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kFlinchStiffness{{
		.section = "Combat Flinch", .group = "Ballistics", .key = "FlinchStiffness",
		.label = "Spring Stiffness",
		.description = "Base stiffness to use on the spring for flinches involving ballistics",
		.defaultValue = 40.0f, .min = 1.0f, .max = 1000.0f,
		.hardMin = 0.0f, // negative K feeds sqrt() in the damping-C formula — see ARCHITECTURE.md#TunableRegistry
		.onChanged = [](TunableRegistry::GAHTunable<float>&) { RefreshSpringParams(); },
	}};
	inline TunableRegistry::GAHTunable<float> kFlinchDamping{{
		.section = "Combat Flinch", .group = "Ballistics", .key = "FlinchDamping",
		.label = "Spring Damping Zeta",
		.description = "Fixed damping ratio for the spring for flinches involving ballistics",
		.defaultValue = 1.4f, .min = 0.01f, .max = 2.0f,
		.hardMin = 0.0f,
		.onChanged = [](TunableRegistry::GAHTunable<float>&) { RefreshSpringParams(); },
	}};
	// Impulse rates: spring-velocity gained per second spent in detection range (framerate-independent).
	// See ARCHITECTURE.md#Flinch.
	inline TunableRegistry::GAHTunable<float> kFlinchTransImpulseRate{{
		.section = "Combat Flinch", .group = "Ballistics", .key = "FlinchTransImpulseRate",
		.label = "Translation Impulse Rate",
		.description = "How hard a ballistic near-miss kicks the translation spring for every second "
			"it is within detection range. Sets how sharp the flinch is, not how far it can go "
			"(see Maximum Translation)",
		.defaultValue = 750.0f, .min = 10.0f, .max = 10000.0f,
		.hardMin = 0.0f,
		.step = 10.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kFlinchRotImpulseRate{{
		.section = "Combat Flinch", .group = "Ballistics", .key = "FlinchRotImpulseRate",
		.label = "Rotation Impulse Rate",
		.description = "How hard a ballistic near-miss kicks the rotation spring for every second "
			"it is within detection range. Sets how sharp the flinch is, not how far it can go "
			"(see Maximum Rotation)",
		.defaultValue = 6600.0f, .min = 100.0f, .max = 10000.0f,
		.hardMin = 0.0f,
		.step = 100.0f,
	}};
	// Displacement limits: the spring's own offset ceiling, regardless of how many impulses stack.
	inline TunableRegistry::GAHTunable<float> kFlinchMaxTransOffset{{
		.section = "Combat Flinch", .group = "Ballistics", .key = "FlinchMaxTransOffset",
		.label = "Maximum Translation",
		.description = "Maximum translation in units that flinches involving ballistics can displace the view by",
		.defaultValue = 4.0f, .min = 1.0f, .max = 100.0f,
		.hardMin = 0.0f, // also this spring's own clamp lo/hi bound — negative would invert it (UB)
		.onChanged = [](TunableRegistry::GAHTunable<float>&) { RefreshSpringParams(); },
	}};
	inline TunableRegistry::GAHTunable<float> kFlinchMaxRotDegrees{{
		.section = "Combat Flinch", .group = "Ballistics", .key = "FlinchMaxRotDegrees",
		.label = "Maximum Rotation",
		.description = "Maximum rotation in degrees that flinches involving ballistics can turn the view by",
		.defaultValue = 20.0f, .min = 0.1f, .max = 90.0f,
		.hardMin = 0.0f,
		.onChanged = [](TunableRegistry::GAHTunable<float>&) { RefreshSpringParams(); },
	}};

	inline float GetFlinchRotRadiansPerUnit() { return MathUtils::DegToRad(kFlinchRotDegreesPerUnit); }

	// Ballistics Scaling: bullet/beam stiffness K multiplier (see InertiaUpdate.cpp's GetEffectiveKScale).
	// Each simulate toggle forces one factor to max and the rest to neutral. See ARCHITECTURE.md#Flinch.
	inline TunableRegistry::GAHTunable<bool> kSimFlinchWeightPenalty{{
		.section = "Combat Flinch", .group = "Ballistics Scaling", .key = "SimFlinchWeightPenalty",
		.label = "Simulate Weapon Weight Penalty",
		.description = "Simulates maximum equipped weapon weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kFlinch_WeightPenaltyFrac{{
		.section = "Combat Flinch", .group = "Ballistics Scaling", .key = "Flinch_WeightPenaltyFrac",
		.label = "Weapon Weight Penalty",
		.description = "Percentage of stiffness reduction at maximum equipped weapon weight",
		.defaultValue = 0.45f, .min = 0.01f, .max = 1.00f,
		.hardMax = 1.0f, // unguarded (1-frac*x) K-multiplier — see ARCHITECTURE.md#TunableRegistry
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimFlinchArmArmorWeightPenalty{{
		.section = "Combat Flinch", .group = "Ballistics Scaling", .key = "SimFlinchArmArmorWeightPenalty",
		.label = "Simulate Arm Armor Weight Penalty",
		.description = "Simulates maximum equipped arm armor weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kFlinch_ArmArmorWeightPenaltyFrac{{
		.section = "Combat Flinch", .group = "Ballistics Scaling", .key = "Flinch_ArmArmorWeightPenaltyFrac",
		.label = "Arm Armor Weight Penalty",
		.description = "Percentage of stiffness reduction at maximum equipped arm armor weight",
		.defaultValue = 0.12f, .min = 0.01f, .max = 1.00f,
		.hardMax = 1.0f, // unguarded Lerp(1, 1-frac, x) K-multiplier
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimFlinchFatiguePenalty{{
		.section = "Combat Flinch", .group = "Ballistics Scaling", .key = "SimFlinchFatiguePenalty",
		.label = "Simulate Fatigue Penalty",
		.description = "Simulates 0 AP for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kFlinch_FatiguePenaltyFrac{{
		.section = "Combat Flinch", .group = "Ballistics Scaling", .key = "Flinch_FatiguePenaltyFrac",
		.label = "Fatigue Penalty",
		.description = "Percentage of stiffness reduction at 0 AP",
		.defaultValue = 0.40f, .min = 0.01f, .max = 1.00f,
		.hardMax = 1.0f, // unguarded (1-frac*x) K-multiplier
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimFlinchPerceptionBonus{{
		.section = "Combat Flinch", .group = "Ballistics Scaling", .key = "SimFlinchPerceptionBonus",
		.label = "Simulate Perception Bonus",
		.description = "Simulates 10 Perception for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kFlinch_PerceptionBonusFrac_Max{{
		.section = "Combat Flinch", .group = "Ballistics Scaling", .key = "Flinch_PerceptionBonusFrac_Max",
		.label = "Perception Bonus",
		.description = "Percentage of stiffness increase at 10 perception",
		.defaultValue = 0.50f, .min = 0.01f, .max = 1.00f,
		.hardMin = -1.0f, // unguarded (1+frac*x) K-multiplier
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimFlinchMovePenalty{{
		.section = "Combat Flinch", .group = "Ballistics Scaling", .key = "SimFlinchMovePenalty",
		.label = "Simulate Movement Speed Penalty",
		.description = "Simulates maximum move speed for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kFlinch_MovePenaltyFrac{{
		.section = "Combat Flinch", .group = "Ballistics Scaling", .key = "Flinch_MovePenaltyFrac",
		.label = "Movement Speed Penalty",
		.description = "Percentage of stiffness reduction at maximum move speed",
		.defaultValue = 0.25f, .min = 0.01f, .max = 1.00f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimFlinchCrouchBonus{{
		.section = "Combat Flinch", .group = "Ballistics Scaling", .key = "SimFlinchCrouchBonus",
		.label = "Simulate Crouch Bonus",
		.description = "Simulates fully crouched for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kFlinch_CrouchBonusFrac{{
		.section = "Combat Flinch", .group = "Ballistics Scaling", .key = "Flinch_CrouchBonusFrac",
		.label = "Crouch Bonus",
		.description = "Percentage of stiffness increase when crouched",
		.defaultValue = 0.30f, .min = 0.01f, .max = 1.00f,
		.hardMin = -1.0f, // unguarded (1+frac*x) K-multiplier
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimFlinchPowerArmorBonus{{
		.section = "Combat Flinch", .group = "Ballistics Scaling", .key = "SimFlinchPowerArmorBonus",
		.label = "Simulate Power Armor Bonus",
		.description = "Simulates power armor for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kFlinch_PowerArmorBonusFrac{{
		.section = "Combat Flinch", .group = "Ballistics Scaling", .key = "Flinch_PowerArmorBonusFrac",
		.label = "Power Armor Bonus",
		.description = "Percentage of stiffness increase while using power armor",
		.defaultValue = 0.50f, .min = 0.01f, .max = 1.00f,
		.hardMin = -1.0f, // unguarded (1+frac) K-multiplier
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimFlinchArmConditionPenalty{{
		.section = "Combat Flinch", .group = "Ballistics Scaling", .key = "SimFlinchArmConditionPenalty",
		.label = "Simulate Arm Limb Condition Penalty",
		.description = "Simulates both arms fully crippled for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kFlinch_ArmConditionPenaltyFrac{{
		.section = "Combat Flinch", .group = "Ballistics Scaling", .key = "Flinch_ArmConditionPenaltyFrac",
		.label = "Arm Limb Condition Penalty",
		.description = "Percentage of stiffness reduction when both arms are crippled",
		.defaultValue = 0.80f, .min = 0.01f, .max = 1.00f,
		.hardMax = 1.0f, // unguarded (1-frac*x) K-multiplier
		.inlineWithPrevious = true,
	}};

	// ---- Explosion flinch ----

	// Same layout as the Ballistics grid; explosions are one instantaneous event, so this fires one impulse, not a flyby.
	inline TunableRegistry::GAHActionButton kSimExplosionDirNW{{
		.section = "Combat Flinch", .group = "Explosions", .key = "SimExplosionDirNW", .label = "NW",
		.description = "Simulates a maximum-intensity explosion from the NW direction, isolated "
			"from accumulation/vignette/combat pressure.",
		.invoke = [] { SimulateExplosionDirection(7); }, .arrowAngleDeg = kDirAngleNW,
	}};
	inline TunableRegistry::GAHActionButton kSimExplosionDirN{{
		.section = "Combat Flinch", .group = "Explosions", .key = "SimExplosionDirN", .label = "N",
		.description = "Simulates a maximum-intensity explosion from the N direction, isolated "
			"from accumulation/vignette/combat pressure.",
		.invoke = [] { SimulateExplosionDirection(0); }, .inlineWithPrevious = true, .arrowAngleDeg = kDirAngleN,
	}};
	inline TunableRegistry::GAHActionButton kSimExplosionDirNE{{
		.section = "Combat Flinch", .group = "Explosions", .key = "SimExplosionDirNE", .label = "NE",
		.description = "Simulates a maximum-intensity explosion from the NE direction, isolated "
			"from accumulation/vignette/combat pressure.",
		.invoke = [] { SimulateExplosionDirection(1); }, .inlineWithPrevious = true, .arrowAngleDeg = kDirAngleNE,
	}};
	inline TunableRegistry::GAHActionButton kSimExplosionDirW{{
		.section = "Combat Flinch", .group = "Explosions", .key = "SimExplosionDirW", .label = "W",
		.description = "Simulates a maximum-intensity explosion from the W direction, isolated "
			"from accumulation/vignette/combat pressure.",
		.invoke = [] { SimulateExplosionDirection(6); }, .arrowAngleDeg = kDirAngleW,
	}};
	inline TunableRegistry::GAHActionButton kSimExplosionDirE{{
		.section = "Combat Flinch", .group = "Explosions", .key = "SimExplosionDirE", .label = "E",
		.description = "Simulates a maximum-intensity explosion from the E direction, isolated "
			"from accumulation/vignette/combat pressure.",
		.invoke = [] { SimulateExplosionDirection(2); }, .inlineWithPrevious = true, .arrowAngleDeg = kDirAngleE,
		.gridColumnsToSkip = 1,
	}};
	inline TunableRegistry::GAHActionButton kSimExplosionDirSW{{
		.section = "Combat Flinch", .group = "Explosions", .key = "SimExplosionDirSW", .label = "SW",
		.description = "Simulates a maximum-intensity explosion from the SW direction, isolated "
			"from accumulation/vignette/combat pressure.",
		.invoke = [] { SimulateExplosionDirection(5); }, .arrowAngleDeg = kDirAngleSW,
	}};
	inline TunableRegistry::GAHActionButton kSimExplosionDirS{{
		.section = "Combat Flinch", .group = "Explosions", .key = "SimExplosionDirS", .label = "S",
		.description = "Simulates a maximum-intensity explosion from the S direction, isolated "
			"from accumulation/vignette/combat pressure.",
		.invoke = [] { SimulateExplosionDirection(4); }, .inlineWithPrevious = true, .arrowAngleDeg = kDirAngleS,
	}};
	inline TunableRegistry::GAHActionButton kSimExplosionDirSE{{
		.section = "Combat Flinch", .group = "Explosions", .key = "SimExplosionDirSE", .label = "SE",
		.description = "Simulates a maximum-intensity explosion from the SE direction, isolated "
			"from accumulation/vignette/combat pressure.",
		.invoke = [] { SimulateExplosionDirection(3); }, .inlineWithPrevious = true, .arrowAngleDeg = kDirAngleSE,
	}};

	inline TunableRegistry::GAHTunable<float> kExplosionRotDegreesPerUnit{{
		.section = "Combat Flinch", .group = "Explosions", .key = "ExplosionRotDegreesPerUnit",
		.label = "Rotation Per Spring Unit",
		.description = "Degrees of rotation to apply per unit of spring offset for flinches "
			"involving explosions",
		.defaultValue = 5.73f, .min = 0.01f, .max = 10.0f,
		.hardMin = 0.001f, // divisor for the Maximum Rotation (degrees) -> spring-offset cap in RefreshSpringParams
		.onChanged = [](TunableRegistry::GAHTunable<float>&) { RefreshSpringParams(); },
	}};
	inline TunableRegistry::GAHTunable<float> kExplosionForceReference{{
		.section = "Combat Flinch", .group = "Explosions", .key = "ExplosionForceReference",
		.label = "Reference Force",
		.description = "Reference force to use for what gives 1.0 intensity. Default value is "
			"tuned to the force value fragmentation grenades have in vanilla",
		.defaultValue = 2000.0f, .min = 100.0f, .max = 10000.0f,
		.hardMin = 1.0f, // denominator (actualForce/this) in ProcessExplosion — 0 divides by zero
		.step = 100.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kExplosionFlinchRadiusMult{{
		.section = "Combat Flinch", .group = "Explosions", .key = "ExplosionFlinchRadiusMult",
		.label = "Detection Radius Multiplier",
		.description = "Multiplier to apply to the blast radius of a given explosion to use "
			"for detection of flinches involving explosions",
		.defaultValue = 3.0f, .min = 0.01f, .max = 10.0f,
		.hardMin = 0.0f, // std::max(outerR*this, MinRadius) feeds a (1-dist/maxDist) division below
	}};
	inline TunableRegistry::GAHTunable<float> kExplosionFlinchMinRadius{{
		.section = "Combat Flinch", .group = "Explosions", .key = "ExplosionFlinchMinRadius",
		.label = "Minimum Detection Radius",
		.description = "Absolute minimum radius from which explosions can be detected. "
			"Explosions whose detection radius ends up smaller than this value will still be detected",
		.defaultValue = 1600.0f, .min = 100.0f, .max = 10000.0f,
		.hardMin = 0.01f, // floors maxDist above 0 — maxDist is a division denominator (ProcessExplosion)
		.step = 100.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kOcclusionThicknessScale{{
		.section = "Combat Flinch", .group = "Explosions", .key = "OcclusionThicknessScale",
		.label = "Occlusion Scale",
		.description = "Larger value means explosions contribute less flinch behind walls/obstructions",
		.defaultValue = 15.0f, .min = 0.01f, .max = 100.0f,
		.hardMin = 0.01f, // denominator in exp(-coveredDist/this) — 0 with coveredDist 0 is 0/0 = NaN
	}};
	inline TunableRegistry::GAHTunable<float> kOcclusionMinTransmission{{
		.section = "Combat Flinch", .group = "Explosions", .key = "OcclusionMinTransmission",
		.label = "Occlusion Floor",
		.description = "Percentage of the normal flinch magnitude that can still occur behind "
			"even very thick obstructions",
		.defaultValue = 0.10f, .min = 0.01f, .max = 1.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kExplosionStiffness{{
		.section = "Combat Flinch", .group = "Explosions", .key = "ExplosionStiffness",
		.label = "Spring Stiffness",
		.description = "Base stiffness to use on the spring for flinches involving explosions",
		.defaultValue = 30.0f, .min = 1.0f, .max = 1000.0f,
		.hardMin = 0.0f, // negative K feeds sqrt() in the damping-C formula — see ARCHITECTURE.md#TunableRegistry
		.onChanged = [](TunableRegistry::GAHTunable<float>&) { RefreshSpringParams(); },
	}};
	inline TunableRegistry::GAHTunable<float> kExplosionDamping{{
		.section = "Combat Flinch", .group = "Explosions", .key = "ExplosionDamping",
		.label = "Spring Damping Zeta",
		.description = "Fixed damping ratio for the spring for flinches involving explosions",
		.defaultValue = 1.2f, .min = 0.01f, .max = 2.0f,
		.hardMin = 0.0f,
		.onChanged = [](TunableRegistry::GAHTunable<float>&) { RefreshSpringParams(); },
	}};
	inline TunableRegistry::GAHTunable<float> kExplosionMaxTrans{{
		.section = "Combat Flinch", .group = "Explosions", .key = "ExplosionMaxTrans",
		.label = "Translation Impulse Multiplier",
		.description = "Multiplier for how much an individual explosion can kick the translation spring",
		.defaultValue = 1000.0f, .min = 100.0f, .max = 10000.0f,
		.step = 100.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kExplosionMaxRot{{
		.section = "Combat Flinch", .group = "Explosions", .key = "ExplosionMaxRot",
		.label = "Rotation Impulse Multiplier",
		.description = "Multiplier for how much an individual explosion can kick the rotation spring",
		.defaultValue = 2000.0f, .min = 100.0f, .max = 10000.0f,
		.step = 100.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kExplosionMaxTransOffset{{
		.section = "Combat Flinch", .group = "Explosions", .key = "ExplosionMaxTransOffset",
		.label = "Maximum Translation",
		.description = "Maximum translation in units that flinches involving explosions can displace the view by",
		.defaultValue = 10.0f, .min = 1.0f, .max = 100.0f,
		.hardMin = 0.0f, // also this spring's own clamp lo/hi bound — negative would invert it (UB)
		.onChanged = [](TunableRegistry::GAHTunable<float>&) { RefreshSpringParams(); },
	}};
	inline TunableRegistry::GAHTunable<float> kExplosionMaxRotDegrees{{
		.section = "Combat Flinch", .group = "Explosions", .key = "ExplosionMaxRotDegrees",
		.label = "Maximum Rotation",
		.description = "Maximum rotation in degrees that flinches involving explosions can turn the view by",
		.defaultValue = 30.0f, .min = 0.1f, .max = 180.0f,
		.hardMin = 0.0f,
		.onChanged = [](TunableRegistry::GAHTunable<float>&) { RefreshSpringParams(); },
	}};

	inline float GetExplosionRotRadiansPerUnit() { return MathUtils::DegToRad(kExplosionRotDegreesPerUnit); }

	// ---- Explosion Scaling: mirror of Ballistics Scaling, applied to kExplosion_Trans/Rot ----
	inline TunableRegistry::GAHTunable<bool> kSimExplosionWeightPenalty{{
		.section = "Combat Flinch", .group = "Explosion Scaling", .key = "SimExplosionWeightPenalty",
		.label = "Simulate Weapon Weight Penalty",
		.description = "Simulates maximum equipped weapon weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kExplosion_WeightPenaltyFrac{{
		.section = "Combat Flinch", .group = "Explosion Scaling", .key = "Explosion_WeightPenaltyFrac",
		.label = "Weapon Weight Penalty",
		.description = "Percentage of stiffness reduction at maximum equipped weapon weight",
		.defaultValue = 0.45f, .min = 0.01f, .max = 1.00f,
		.hardMax = 1.0f, // unguarded (1-frac*x) K-multiplier
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimExplosionArmArmorWeightPenalty{{
		.section = "Combat Flinch", .group = "Explosion Scaling", .key = "SimExplosionArmArmorWeightPenalty",
		.label = "Simulate Arm Armor Weight Penalty",
		.description = "Simulates maximum equipped arm armor weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kExplosion_ArmArmorWeightPenaltyFrac{{
		.section = "Combat Flinch", .group = "Explosion Scaling", .key = "Explosion_ArmArmorWeightPenaltyFrac",
		.label = "Arm Armor Weight Penalty",
		.description = "Percentage of stiffness reduction at maximum equipped arm armor weight",
		.defaultValue = 0.12f, .min = 0.01f, .max = 1.00f,
		.hardMax = 1.0f, // unguarded Lerp(1, 1-frac, x) K-multiplier
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimExplosionFatiguePenalty{{
		.section = "Combat Flinch", .group = "Explosion Scaling", .key = "SimExplosionFatiguePenalty",
		.label = "Simulate Fatigue Penalty",
		.description = "Simulates 0 AP for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kExplosion_FatiguePenaltyFrac{{
		.section = "Combat Flinch", .group = "Explosion Scaling", .key = "Explosion_FatiguePenaltyFrac",
		.label = "Fatigue Penalty",
		.description = "Percentage of stiffness reduction at 0 AP",
		.defaultValue = 0.40f, .min = 0.01f, .max = 1.00f,
		.hardMax = 1.0f, // unguarded (1-frac*x) K-multiplier
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimExplosionPerceptionBonus{{
		.section = "Combat Flinch", .group = "Explosion Scaling", .key = "SimExplosionPerceptionBonus",
		.label = "Simulate Perception Bonus",
		.description = "Simulates 10 Perception for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kExplosion_PerceptionBonusFrac_Max{{
		.section = "Combat Flinch", .group = "Explosion Scaling", .key = "Explosion_PerceptionBonusFrac_Max",
		.label = "Perception Bonus",
		.description = "Percentage of stiffness increase at 10 perception",
		.defaultValue = 0.50f, .min = 0.01f, .max = 1.00f,
		.hardMin = -1.0f, // unguarded (1+frac*x) K-multiplier
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimExplosionMovePenalty{{
		.section = "Combat Flinch", .group = "Explosion Scaling", .key = "SimExplosionMovePenalty",
		.label = "Simulate Movement Speed Penalty",
		.description = "Simulates maximum move speed for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kExplosion_MovePenaltyFrac{{
		.section = "Combat Flinch", .group = "Explosion Scaling", .key = "Explosion_MovePenaltyFrac",
		.label = "Movement Speed Penalty",
		.description = "Percentage of stiffness reduction at maximum move speed",
		.defaultValue = 0.25f, .min = 0.01f, .max = 1.00f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimExplosionCrouchBonus{{
		.section = "Combat Flinch", .group = "Explosion Scaling", .key = "SimExplosionCrouchBonus",
		.label = "Simulate Crouch Bonus",
		.description = "Simulates fully crouched for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kExplosion_CrouchBonusFrac{{
		.section = "Combat Flinch", .group = "Explosion Scaling", .key = "Explosion_CrouchBonusFrac",
		.label = "Crouch Bonus",
		.description = "Percentage of stiffness increase when crouched",
		.defaultValue = 0.30f, .min = 0.01f, .max = 1.00f,
		.hardMin = -1.0f, // unguarded (1+frac*x) K-multiplier
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimExplosionPowerArmorBonus{{
		.section = "Combat Flinch", .group = "Explosion Scaling", .key = "SimExplosionPowerArmorBonus",
		.label = "Simulate Power Armor Bonus",
		.description = "Simulates power armor for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kExplosion_PowerArmorBonusFrac{{
		.section = "Combat Flinch", .group = "Explosion Scaling", .key = "Explosion_PowerArmorBonusFrac",
		.label = "Power Armor Bonus",
		.description = "Percentage of stiffness increase while using power armor",
		.defaultValue = 0.50f, .min = 0.01f, .max = 1.00f,
		.hardMin = -1.0f, // unguarded (1+frac) K-multiplier
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimExplosionArmConditionPenalty{{
		.section = "Combat Flinch", .group = "Explosion Scaling", .key = "SimExplosionArmConditionPenalty",
		.label = "Simulate Arm Limb Condition Penalty",
		.description = "Simulates both arms fully crippled for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kExplosion_ArmConditionPenaltyFrac{{
		.section = "Combat Flinch", .group = "Explosion Scaling", .key = "Explosion_ArmConditionPenaltyFrac",
		.label = "Arm Limb Condition Penalty",
		.description = "Percentage of stiffness reduction when both arms are crippled",
		.defaultValue = 0.80f, .min = 0.01f, .max = 1.00f,
		.hardMax = 1.0f, // unguarded (1-frac*x) K-multiplier
		.inlineWithPrevious = true,
	}};

	// ---- Flinch accumulation (bullets/beams escalate per-second while sustained; explosions add a
	//      flat one-shot rise per detonation; grenade whoosh does not participate — see TriggerFlinch) ----

	// The one exception to the isolation convention: these do raise the real accumulation, combat pressure
	// and sprint interrupt, to preview the escalation curve. Only the vignette IMOD is suppressed.
	inline TunableRegistry::GAHActionButton kSimAccumDirNW{{
		.section = "Combat Flinch", .group = "Flinch Accumulation", .key = "SimAccumDirNW", .label = "NW",
		.description = "Triggers a real ballistic flinch flying by from the NW direction — "
			"rises real flinch accumulation and combat pressure. Vignette is not simulated here.",
		.invoke = [] { SimulateAccumulationDirection(7); }, .arrowAngleDeg = kDirAngleNW,
	}};
	inline TunableRegistry::GAHActionButton kSimAccumDirN{{
		.section = "Combat Flinch", .group = "Flinch Accumulation", .key = "SimAccumDirN", .label = "N",
		.description = "Triggers a real ballistic flinch flying by from the N direction — "
			"rises real flinch accumulation and combat pressure. Vignette is not simulated here.",
		.invoke = [] { SimulateAccumulationDirection(0); }, .inlineWithPrevious = true, .arrowAngleDeg = kDirAngleN,
	}};
	inline TunableRegistry::GAHActionButton kSimAccumDirNE{{
		.section = "Combat Flinch", .group = "Flinch Accumulation", .key = "SimAccumDirNE", .label = "NE",
		.description = "Triggers a real ballistic flinch flying by from the NE direction — "
			"rises real flinch accumulation and combat pressure. Vignette is not simulated here.",
		.invoke = [] { SimulateAccumulationDirection(1); }, .inlineWithPrevious = true, .arrowAngleDeg = kDirAngleNE,
	}};
	inline TunableRegistry::GAHActionButton kSimAccumDirW{{
		.section = "Combat Flinch", .group = "Flinch Accumulation", .key = "SimAccumDirW", .label = "W",
		.description = "Triggers a real ballistic flinch flying by from the W direction — "
			"rises real flinch accumulation and combat pressure. Vignette is not simulated here.",
		.invoke = [] { SimulateAccumulationDirection(6); }, .arrowAngleDeg = kDirAngleW,
	}};
	inline TunableRegistry::GAHActionButton kSimAccumDirE{{
		.section = "Combat Flinch", .group = "Flinch Accumulation", .key = "SimAccumDirE", .label = "E",
		.description = "Triggers a real ballistic flinch flying by from the E direction — "
			"rises real flinch accumulation and combat pressure. Vignette is not simulated here.",
		.invoke = [] { SimulateAccumulationDirection(2); }, .inlineWithPrevious = true, .arrowAngleDeg = kDirAngleE,
		.gridColumnsToSkip = 1,
	}};
	inline TunableRegistry::GAHActionButton kSimAccumDirSW{{
		.section = "Combat Flinch", .group = "Flinch Accumulation", .key = "SimAccumDirSW", .label = "SW",
		.description = "Triggers a real ballistic flinch flying by from the SW direction — "
			"rises real flinch accumulation and combat pressure. Vignette is not simulated here.",
		.invoke = [] { SimulateAccumulationDirection(5); }, .arrowAngleDeg = kDirAngleSW,
	}};
	inline TunableRegistry::GAHActionButton kSimAccumDirS{{
		.section = "Combat Flinch", .group = "Flinch Accumulation", .key = "SimAccumDirS", .label = "S",
		.description = "Triggers a real ballistic flinch flying by from the S direction — "
			"rises real flinch accumulation and combat pressure. Vignette is not simulated here.",
		.invoke = [] { SimulateAccumulationDirection(4); }, .inlineWithPrevious = true, .arrowAngleDeg = kDirAngleS,
	}};
	inline TunableRegistry::GAHActionButton kSimAccumDirSE{{
		.section = "Combat Flinch", .group = "Flinch Accumulation", .key = "SimAccumDirSE", .label = "SE",
		.description = "Triggers a real ballistic flinch flying by from the SE direction — "
			"rises real flinch accumulation and combat pressure. Vignette is not simulated here.",
		.invoke = [] { SimulateAccumulationDirection(3); }, .inlineWithPrevious = true, .arrowAngleDeg = kDirAngleSE,
	}};

	inline TunableRegistry::GAHTunable<float> kFlinchAccumRisePerEvent{{
		.section = "Combat Flinch", .group = "Flinch Accumulation", .key = "FlinchAccumRisePerEvent",
		.label = "Ballistic Rise Rate",
		.description = "Nominal rise that can occur per second when a ballistic projectile flies by the player",
		.defaultValue = 22.5f, .min = 1.0f, .max = 100.0f,
		.hardMin = 0.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kExplosionFlinchAccumRise{{
		.section = "Combat Flinch", .group = "Flinch Accumulation", .key = "ExplosionFlinchAccumRise",
		.label = "Rise Per Explosion",
		.description = "Nominal rise that can occur each time an explosion occurs in range of "
			"the player. Can be tuned above 1 so that weaker/distant explosions affect flinch "
			"accumulation more",
		.defaultValue = 3.0f, .min = 0.01f, .max = 10.0f,
		.hardMin = 0.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kFlinchAccumDecayRate{{
		.section = "Combat Flinch", .group = "Flinch Accumulation", .key = "FlinchAccumDecayRate",
		.label = "Decay Rate",
		.description = "Constant decay rate per second for accumulation to go back to 0 when "
			"not being shot at",
		.defaultValue = 0.16f, .min = 0.01f, .max = 1.00f,
		.hardMin = 0.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kFlinchAccumMinScale{{
		.section = "Combat Flinch", .group = "Flinch Accumulation", .key = "FlinchAccumMinScale",
		.label = "Flinch Floor",
		.description = "Percentage of the normal flinch magnitude that can still occur at 0 accumulation",
		.defaultValue = 0.35f, .min = 0.01f, .max = 1.00f,
	}};
	inline TunableRegistry::GAHTunable<float> kFlinchAccumCurve{{
		.section = "Combat Flinch", .group = "Flinch Accumulation", .key = "FlinchAccumCurve",
		.label = "Curve Exponent",
		.description = "Exponent to use on flinch accumulation so that magnitude is more "
			"forgiving at moderate accumulation ranges",
		.defaultValue = 1.2f, .min = 0.01f, .max = 10.0f,
		.hardMin = 0.0f, // pow(0, negative) = Inf — see ARCHITECTURE.md#TunableRegistry
	}};
	inline TunableRegistry::GAHTunable<float> kFlinchAccum_FatiguePenaltyFrac{{
		.section = "Combat Flinch", .group = "Flinch Accumulation", .key = "FlinchAccum_FatiguePenaltyFrac",
		.label = "Fatigue Penalty",
		.description = "Percentage of \"Rise Per Event\" increase at 0 AP",
		.defaultValue = 0.30f, .min = 0.01f, .max = 1.00f,
	}};
	inline TunableRegistry::GAHTunable<float> kFlinchAccum_PerceptionBonusFrac_Max{{
		.section = "Combat Flinch", .group = "Flinch Accumulation", .key = "FlinchAccum_PerceptionBonusFrac_Max",
		.label = "Perception Bonus",
		.description = "Percentage of \"Rise Per Event\" reduction at 10 perception",
		.defaultValue = 0.25f, .min = 0.01f, .max = 1.00f,
	}};
	inline TunableRegistry::GAHTunable<float> kFlinchAccum_CrouchBonusFrac{{
		.section = "Combat Flinch", .group = "Flinch Accumulation", .key = "FlinchAccum_CrouchBonusFrac",
		.label = "Crouch Bonus",
		.description = "Percentage of \"Rise Per Event\" reduction when crouching",
		.defaultValue = 0.20f, .min = 0.01f, .max = 1.00f,
	}};
	inline TunableRegistry::GAHTunable<float> kFlinchAccum_PowerArmorBonusFrac{{
		.section = "Combat Flinch", .group = "Flinch Accumulation", .key = "FlinchAccum_PowerArmorBonusFrac",
		.label = "Power Armor Bonus",
		.description = "Percentage of \"Rise Per Event\" reduction while using power armor",
		.defaultValue = 0.20f, .min = 0.01f, .max = 1.00f,
	}};

	// ---- Grenade whoosh ----

	// Simulates a grenade whoosh as a straight flyby at reference velocity over the flyby duration.
	// Isolated like the Ballistics and Explosions grids.
	inline TunableRegistry::GAHActionButton kSimGrenadeDirNW{{
		.section = "Combat Flinch", .group = "Grenade Whoosh", .key = "SimGrenadeDirNW", .label = "NW",
		.description = "Simulates a grenade whoosh at reference velocity from the NW direction, "
			"isolated from accumulation/vignette/combat pressure.",
		.invoke = [] { SimulateGrenadeWhooshDirection(7); }, .arrowAngleDeg = kDirAngleNW,
	}};
	inline TunableRegistry::GAHActionButton kSimGrenadeDirN{{
		.section = "Combat Flinch", .group = "Grenade Whoosh", .key = "SimGrenadeDirN", .label = "N",
		.description = "Simulates a grenade whoosh at reference velocity from the N direction, "
			"isolated from accumulation/vignette/combat pressure.",
		.invoke = [] { SimulateGrenadeWhooshDirection(0); }, .inlineWithPrevious = true, .arrowAngleDeg = kDirAngleN,
	}};
	inline TunableRegistry::GAHActionButton kSimGrenadeDirNE{{
		.section = "Combat Flinch", .group = "Grenade Whoosh", .key = "SimGrenadeDirNE", .label = "NE",
		.description = "Simulates a grenade whoosh at reference velocity from the NE direction, "
			"isolated from accumulation/vignette/combat pressure.",
		.invoke = [] { SimulateGrenadeWhooshDirection(1); }, .inlineWithPrevious = true, .arrowAngleDeg = kDirAngleNE,
	}};
	inline TunableRegistry::GAHActionButton kSimGrenadeDirW{{
		.section = "Combat Flinch", .group = "Grenade Whoosh", .key = "SimGrenadeDirW", .label = "W",
		.description = "Simulates a grenade whoosh at reference velocity from the W direction, "
			"isolated from accumulation/vignette/combat pressure.",
		.invoke = [] { SimulateGrenadeWhooshDirection(6); }, .arrowAngleDeg = kDirAngleW,
	}};
	inline TunableRegistry::GAHActionButton kSimGrenadeDirE{{
		.section = "Combat Flinch", .group = "Grenade Whoosh", .key = "SimGrenadeDirE", .label = "E",
		.description = "Simulates a grenade whoosh at reference velocity from the E direction, "
			"isolated from accumulation/vignette/combat pressure.",
		.invoke = [] { SimulateGrenadeWhooshDirection(2); }, .inlineWithPrevious = true, .arrowAngleDeg = kDirAngleE,
		.gridColumnsToSkip = 1,
	}};
	inline TunableRegistry::GAHActionButton kSimGrenadeDirSW{{
		.section = "Combat Flinch", .group = "Grenade Whoosh", .key = "SimGrenadeDirSW", .label = "SW",
		.description = "Simulates a grenade whoosh at reference velocity from the SW direction, "
			"isolated from accumulation/vignette/combat pressure.",
		.invoke = [] { SimulateGrenadeWhooshDirection(5); }, .arrowAngleDeg = kDirAngleSW,
	}};
	inline TunableRegistry::GAHActionButton kSimGrenadeDirS{{
		.section = "Combat Flinch", .group = "Grenade Whoosh", .key = "SimGrenadeDirS", .label = "S",
		.description = "Simulates a grenade whoosh at reference velocity from the S direction, "
			"isolated from accumulation/vignette/combat pressure.",
		.invoke = [] { SimulateGrenadeWhooshDirection(4); }, .inlineWithPrevious = true, .arrowAngleDeg = kDirAngleS,
	}};
	inline TunableRegistry::GAHActionButton kSimGrenadeDirSE{{
		.section = "Combat Flinch", .group = "Grenade Whoosh", .key = "SimGrenadeDirSE", .label = "SE",
		.description = "Simulates a grenade whoosh at reference velocity from the SE direction, "
			"isolated from accumulation/vignette/combat pressure.",
		.invoke = [] { SimulateGrenadeWhooshDirection(3); }, .inlineWithPrevious = true, .arrowAngleDeg = kDirAngleSE,
	}};

	inline TunableRegistry::GAHTunable<float> kGrenadeWhooshRefSpeed{{
		.section = "Combat Flinch", .group = "Grenade Whoosh", .key = "GrenadeWhooshRefSpeed",
		.label = "Reference Velocity",
		.description = "Velocity in units/s that should be taken as maximum whoosh intensity. "
			"Default value is tuned to the initial velocity that NPCs and the player throw "
			"grenades with",
		.defaultValue = 1400.0f, .min = 100.0f, .max = 10000.0f,
		.hardMin = 1.0f, // denominator in a speed ratio (ProcessProjectile) — 0 divides by zero
		.step = 100.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kGrenadeWhooshBonusFrac{{
		.section = "Combat Flinch", .group = "Grenade Whoosh", .key = "GrenadeWhooshBonusFrac",
		.label = "Extra Whoosh Intensity",
		.description = "Percentage of additional impulse strength to apply to grenade whoosh "
			"compared to ballistic flinch impulses. Grenades move much slower, so the typical "
			"impulses from ballistics won't be as noticeable without a boost",
		.defaultValue = 1.2f, .min = 0.1f, .max = 10.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kFlinchMaxDistance_Grenade{{
		.section = "Combat Flinch", .group = "Grenade Whoosh", .key = "FlinchMaxDistance_Grenade",
		.label = "Maximum Detection Distance",
		.description = "Maximum distance that a grenade projectile can be detected. For "
			"reference, the character's height is ~128 units",
		.defaultValue = 1200.0f, .min = 100.0f, .max = 10000.0f,
		.step = 100.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kGrenadeWhooshADSBonusFrac{{
		.section = "Combat Flinch", .group = "Grenade Whoosh", .key = "GrenadeWhooshADSBonusFrac",
		.label = "ADS Bonus",
		.description = "Percentage of whoosh magnitude reduction while in ADS",
		.defaultValue = 0.80f, .min = 0.01f, .max = 2.00f,
	}};
	inline TunableRegistry::GAHTunable<float> kGrenadeWhooshADSBlendSpringK{{
		.section = "Combat Flinch", .group = "Grenade Whoosh", .key = "GrenadeWhooshADSBlendSpringK",
		.label = "ADS Spring Stiffness",
		.description = "Spring stiffness to use only while in ADS. Ballistic spring stiffness "
			"is reused in hipfire",
		.defaultValue = 180.0f, .min = 10.0f, .max = 1000.0f,
		.hardMin = 0.0f, // negative K feeds sqrt() in the damping-C formula — see ARCHITECTURE.md#TunableRegistry
	}};

	// ---- Flinch scale factors (impulse magnitude — GetFlinchImpulseScale/Mult/VignetteMult) ----
	inline TunableRegistry::GAHTunable<bool> kSimImpulseWeaponBonus{{
		.section = "Combat Flinch", .group = "Flinch Scaling", .key = "SimImpulseWeaponBonus",
		.label = "Simulate Weapon Weight Bonus",
		.description = "Simulates maximum equipped weapon weight for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kFlinchWeaponBonusFrac_Heavy{{
		.section = "Combat Flinch", .group = "Flinch Scaling", .key = "FlinchWeaponBonusFrac_Heavy",
		.label = "Weapon Weight Bonus",
		.description = "Percentage of flinch magnitude reduction at maximum equipped weapon weight",
		.defaultValue = 0.25f, .min = 0.01f, .max = 1.00f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimImpulseArmorBonus{{
		.section = "Combat Flinch", .group = "Flinch Scaling", .key = "SimImpulseArmorBonus",
		.label = "Simulate Arm Armor Weight Bonus",
		.description = "Simulates maximum equipped arm armor weight for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kFlinchArmorBonusFrac_Heavy{{
		.section = "Combat Flinch", .group = "Flinch Scaling", .key = "FlinchArmorBonusFrac_Heavy",
		.label = "Arm Armor Weight Bonus",
		.description = "Percentage of flinch magnitude reduction at maximum equipped arm armor weight",
		.defaultValue = 0.10f, .min = 0.01f, .max = 1.00f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimImpulsePerBonus{{
		.section = "Combat Flinch", .group = "Flinch Scaling", .key = "SimImpulsePerBonus",
		.label = "Simulate Perception Bonus",
		.description = "Simulates 10 Perception for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kPerFlinchBonusFrac_Max{{
		.section = "Combat Flinch", .group = "Flinch Scaling", .key = "PerFlinchBonusFrac_Max",
		.label = "Perception Bonus",
		.description = "Percentage of flinch magnitude reduction at 10 perception",
		.defaultValue = 0.80f, .min = 0.01f, .max = 1.00f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimImpulseVignettePerBonus{{
		.section = "Combat Flinch", .group = "Flinch Scaling", .key = "SimImpulseVignettePerBonus",
		.label = "Simulate Vignette Perception Bonus",
		.description = "Simulates 10 Perception for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kPerVignetteBonusFrac_Max{{
		.section = "Combat Flinch", .group = "Flinch Scaling", .key = "PerVignetteBonusFrac_Max",
		.label = "Vignette Perception Bonus",
		.description = "Percentage of vignette magnitude reduction at 10 perception",
		.defaultValue = 0.60f, .min = 0.01f, .max = 1.00f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimImpulseCrouchBonus{{
		.section = "Combat Flinch", .group = "Flinch Scaling", .key = "SimImpulseCrouchBonus",
		.label = "Simulate Crouch Bonus",
		.description = "Simulates fully crouched for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kFlinchCrouchBonusFrac{{
		.section = "Combat Flinch", .group = "Flinch Scaling", .key = "FlinchCrouchBonusFrac",
		.label = "Crouch Bonus",
		.description = "Percentage of flinch magnitude reduction when crouching",
		.defaultValue = 0.50f, .min = 0.01f, .max = 1.00f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimImpulsePowerArmorBonus{{
		.section = "Combat Flinch", .group = "Flinch Scaling", .key = "SimImpulsePowerArmorBonus",
		.label = "Simulate Power Armor Bonus",
		.description = "Simulates power armor for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kPowerArmorFlinchBonusFrac{{
		.section = "Combat Flinch", .group = "Flinch Scaling", .key = "PowerArmorFlinchBonusFrac",
		.label = "Power Armor Bonus",
		.description = "Percentage of flinch magnitude reduction while using power armor",
		.defaultValue = 0.75f, .min = 0.01f, .max = 1.00f,
		.inlineWithPrevious = true,
	}};

	float GetFlinchImpulseScale();  // weight-based: heavier weapon/armor damps flinch
	float GetFlinchImpulseMult();   // PER-based (+power armor): higher PER reduces flinch impulse
	float GetFlinchVignetteMult();  // PER-based (+power armor): higher PER reduces flinch vignette

	// ---- Combat pressure (all flinch sources) — no simulate toggles: nothing in Flinch itself
	// is driven by combat pressure, it is a write-only signal for other systems to consume. ----
	inline TunableRegistry::GAHTunable<float> kCombatPressureRisePerEvent{{
		.section = "Combat Flinch", .group = "Combat Pressure", .key = "CombatPressureRisePerEvent",
		.label = "Ballistic Rise Rate",
		.description = "Nominal rise that can occur per second each time a ballistic "
			"projectile flies by the player",
		.defaultValue = 18.0f, .min = 1.0f, .max = 100.0f,
		.hardMin = 0.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kCombatPressureLargeRise{{
		.section = "Combat Flinch", .group = "Combat Pressure", .key = "CombatPressureLargeRise",
		.label = "Rise Per Explosion",
		.description = "Nominal rise that can occur each time an explosion occurs in range of "
			"the player. Can be tuned above 1 so that weaker/distant explosions affect combat "
			"pressure more",
		.defaultValue = 3.0f, .min = 0.01f, .max = 10.0f,
		.hardMin = 0.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kGrenadeCombatPressureRisePerEvent{{
		.section = "Combat Flinch", .group = "Combat Pressure", .key = "GrenadeCombatPressureRisePerEvent",
		.label = "Grenade Whoosh Rise Rate",
		.description = "Nominal rise that can occur per second when a grenade projectile "
			"flies by the player",
		.defaultValue = 13.5f, .min = 1.0f, .max = 100.0f,
		.hardMin = 0.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kCombatPressureDecayRate{{
		.section = "Combat Flinch", .group = "Combat Pressure", .key = "CombatPressureDecayRate",
		.label = "Decay Rate",
		.description = "Constant decay rate per second for accumulation to go back to 0 when "
			"not being shot at",
		.defaultValue = 0.12f, .min = 0.01f, .max = 1.00f,
		.hardMin = 0.0f,
	}};

	// Vignette and Radial Blur. >1.0 lets a maxed vignette render past [0,1] before clamping (headroom);
	// consumed by VignetteOverlay::UpdateAlpha.
	inline TunableRegistry::GAHTunable<float> kVignetteOverdriveAlpha{{
		.section = "Combat Flinch", .group = "Vignette and Radial Blur", .key = "VignetteOverdriveAlpha",
		.label = "Vignette Max Alpha",
		.description = "Maximum alpha value that the vignette can be at before decaying",
		.defaultValue = 1.15f, .min = 0.01f, .max = 2.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kFlinchVignetteStrength{{
		.section = "Combat Flinch", .group = "Vignette and Radial Blur", .key = "FlinchVignetteStrength",
		.label = "Maximum Radial Blur Strength",
		.description = "Maximum strength on the radial blur effect that accompanies the vignette",
		.defaultValue = 0.60f, .min = 0.01f, .max = 1.00f,
	}};
	// Forces GetVignetteLevel() to 1.0 so the overdrive peak can be tuned without taking damage.
	// Works in release, unlike VignetteOverlay::kDebugForceMaxVisible.
	inline TunableRegistry::GAHTunable<bool> kSimMaxVignetteAlpha{{
		.section = "Combat Flinch", .group = "Vignette and Radial Blur", .key = "SimMaxVignetteAlpha",
		.label = "Simulate Maximum Vignette Alpha",
		.description = "Forces the vignette overlay to its maximum alpha so Vignette Max Alpha "
			"can be tuned live.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHActionButton kSimVignettePulse{{
		.section = "Combat Flinch", .group = "Vignette and Radial Blur", .key = "SimVignettePulse",
		.label = "Simulate Vignette Pulse",
		.description = "Triggers one instance of the vignette radial blur IMOD at the "
			"configured Maximum Radial Blur Strength.",
		.invoke = [] { SimulateVignettePulse(); },
	}};

	// ---- Sprint interrupt ----
	inline TunableRegistry::GAHTunable<float> kSprintInterruptThreshold{{
		.section = "Combat Flinch", .group = "Sprint Interrupt", .key = "SprintInterruptThreshold",
		.label = "Interrupt Threshold",
		.description = "Threshold after flinch scaling for a sprint interruption to occur",
		.defaultValue = 0.65f, .min = 0.01f, .max = 1.00f,
	}};
	inline TunableRegistry::GAHTunable<float> kSprintInterruptMinDuration{{
		.section = "Combat Flinch", .group = "Sprint Interrupt", .key = "SprintInterruptMinDuration",
		.label = "Minimum Duration",
		.description = "Minimum duration in seconds that sprinting is forbidden after the "
			"threshold is crossed",
		.defaultValue = 0.25f, .min = 0.01f, .max = 10.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kSprintInterruptMaxDuration{{
		.section = "Combat Flinch", .group = "Sprint Interrupt", .key = "SprintInterruptMaxDuration",
		.label = "Maximum Duration",
		.description = "Maximum duration in seconds that sprinting is forbidden after the "
			"threshold is crossed",
		.defaultValue = 1.25f, .min = 0.01f, .max = 10.0f,
	}};
	// Fires a real sprint block after 5 seconds, so you can close the menu and sprint; a countdown
	// notice shows on the pressed button (see Flinch::Tick).
	inline TunableRegistry::GAHActionButton kSimSprintInterruptMin{{
		.section = "Combat Flinch", .group = "Sprint Interrupt", .key = "SimSprintInterruptMin",
		.label = "Simulate Minimum Duration Block",
		.description = "Applies a real sprint block at the Minimum Duration, 5 seconds after "
			"pressing this button.",
		.invoke = [] { SimulateSprintInterruptBlock(kSprintInterruptMinDuration, false); },
	}};
	inline TunableRegistry::GAHActionButton kSimSprintInterruptMax{{
		.section = "Combat Flinch", .group = "Sprint Interrupt", .key = "SimSprintInterruptMax",
		.label = "Simulate Maximum Duration Block",
		.description = "Applies a real sprint block at the Maximum Duration, 5 seconds after "
			"pressing this button.",
		.invoke = [] { SimulateSprintInterruptBlock(kSprintInterruptMaxDuration, true); },
		.inlineWithPrevious = true,
	}};

	void  Install();
	void  Tick(float a_dt);
	float GetCombatPressure();  // [0, 1]; all flinch sources; decays at 0.25/s
	float GetVignetteLevel();   // [0, 1] — same value as the flinch accumulation (or 1.0 while
	                             // kSimMaxVignetteAlpha is active); > 0 while radial blur IMOD is active

#ifdef GUNSAREHEAVY_OVERLAY
	struct ActiveProjectile {
		std::uint32_t formID = 0;
		RE::NiPoint3 pos;
		float distanceToPlayer = 0.f;
		bool inRange = false;
		bool isBeam = false;
		bool isMissile = false;
		bool isGrenade = false;
		float speed = 0.f;  // grenades only; units/s — for tuning kGrenadeWhooshRefSpeed
	};

	struct ActiveExplosion {
		std::uint32_t formID = 0;
		RE::NiPoint3 pos;
		float radius = 0.f;
		float maxDist = 0.f;
		float force = 0.f;
		float distanceToPlayer = 0.f;
		float occlusion = 1.0f;
		float coveredDist = 0.f;
		float groundZ = 0.f;
	};

	struct DebugData {
		float combatPressure = 0.f;
		float vignetteLevel = 0.f;
		float flinchAccumulation = 0.f;
		float sprintBlockTimer = 0.f;
		float accumRiseMult = 1.f; // last bullet/beam near-miss event's accum-rise multiplier
		float grenadeADSBlend = 0.f; // 0 = full grenade whoosh, 1 = fully ADS-attenuated
		float fidgetSpeed = 0.f;
		bool  fidgetWasMoving = false;

		// Last flinch parameters
		bool hasLastFlinch = false;
		RE::NiPoint3 lastFlinchVector; // direction relative to camera
		float lastFlinchIntensity = 0.f;
		float lastFlinchDist = 0.f;
		bool lastFlinchIsGrenade = false;

		// Projectiles and explosions
		std::vector<ActiveProjectile> projectiles;
		std::vector<ActiveExplosion> explosions;

		// Settings config
		float maxDistBullet = 400.f;
		float maxDistGrenade = 1200.f;
		bool flinchOnDirectHit = true;
	};

	DebugData GetDebugData();
#endif
}
