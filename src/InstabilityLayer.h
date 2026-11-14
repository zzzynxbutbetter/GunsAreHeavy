#pragma once

#include "MathUtils.h"  // DegToRad
#include "TunableRegistry.h"

namespace InstabilityLayer
{
	// ---- Core: enable, persistent-max preview, oscillator shape ----

	// Master enable switch. When false, Tick() produces no oscillation contribution. Also grays
	// out every other entry on this page in the menu.
	inline TunableRegistry::GAHTunable<bool> kEnabled{{
		.section = "Instability Layer", .group = "Core", .key = "Enabled", .label = "Enabled",
		.description = "Master switch. When off, the instability oscillation below produces no "
			"effect, and every other setting on this page is grayed out.",
		.defaultValue = true,
	}};

	// Forces the amplitude target to 1.0 every frame, bypassing the external-motion signal, to preview the
	// oscillator's shape at persistent full amplitude.
	inline TunableRegistry::GAHTunable<bool> kSimMaxOscillation{{
		.section = "Instability Layer", .group = "Core", .key = "SimMaxOscillation",
		.label = "Simulate Maximum Oscillation",
		.description = "Forces persistent maximum oscillation amplitude, independent of any "
			"external motion speed, so the oscillator shape below can be previewed on its own.",
		.defaultValue = false, .transient = true,
	}};

	// External speed at which oscillation amplitude reaches 1.0 (via SmoothStep01).
	inline TunableRegistry::GAHTunable<float> kExternalRefSpeedTrans{{
		.section = "Instability Layer", .group = "Core", .key = "ExternalRefSpeedTrans",
		.label = "Reference Translation Speed",
		.description = "Speed of translation in units/s that should apply instability sway of "
			"nominal amplitude",
		.defaultValue = 30.0f, .min = 1.0f, .max = 100.0f,
		.hardMin = 0.01f, // denominator (externalSpeedTrans/this) in Tick() — 0 divides by zero
	}};
	// Authored/stored in degrees — converted at each read site via MathUtils::DegToRad.
	inline TunableRegistry::GAHTunable<float> kExternalRefSpeedRotDeg{{
		.section = "Instability Layer", .group = "Core", .key = "ExternalRefSpeedRotDeg",
		.label = "Reference Rotation Speed",
		.description = "Speed of rotation in deg/s that should apply instability sway of nominal "
			"amplitude",
		.defaultValue = 80.0f, .min = 1.0f, .max = 100.0f,
		.hardMin = 0.01f, // denominator (externalSpeedRot/DegToRad(this)) in Tick() — 0 divides by zero
	}};
	inline TunableRegistry::GAHTunable<float> kAmpSmoothingTau{{
		.section = "Instability Layer", .group = "Core", .key = "AmpSmoothingTau",
		.label = "Amplitude Smoothing Tau",
		.description = "Eases amplitude toward the target to prevent visual snaps",
		.defaultValue = 0.20f, .min = 0.01f, .max = 10.0f,
		.hardMin = 0.0f, // this*tauMult is a denominator floor-guarded with the floor as the
		                 // SECOND std::max arg (not NaN-safe) — keep this itself non-negative
	}};

	// Three independent oscillators, one frequency and phase per axis. Does not port FatigueOscillator's
	// breathing warp or drift-jitter. See ARCHITECTURE.md#InstabilityLayer.
	inline TunableRegistry::GAHTunable<float> kOscFreqRoll{{
		.section = "Instability Layer", .group = "Core", .key = "OscFreqRoll",
		.label = "Roll Frequency",
		.description = "Frequency for the roll oscillator",
		.defaultValue = 1.18f, .min = 0.01f, .max = 10.0f,
		.hardMin = -1000.0f, .hardMax = 1000.0f, // std::fmod(Inf, kTwoPi) = NaN — keep finite
	}};
	inline TunableRegistry::GAHTunable<float> kOscFreqPitch{{
		.section = "Instability Layer", .group = "Core", .key = "OscFreqPitch",
		.label = "Pitch Frequency",
		.description = "Frequency for the pitch oscillator",
		.defaultValue = 0.87f, .min = 0.01f, .max = 10.0f,
		.hardMin = -1000.0f, .hardMax = 1000.0f, // std::fmod(Inf, kTwoPi) = NaN — keep finite
	}};
	inline TunableRegistry::GAHTunable<float> kOscFreqYaw{{
		.section = "Instability Layer", .group = "Core", .key = "OscFreqYaw",
		.label = "Yaw Frequency",
		.description = "Frequency for the yaw oscillator",
		.defaultValue = 1.02f, .min = 0.01f, .max = 10.0f,
		.hardMin = -1000.0f, .hardMax = 1000.0f, // std::fmod(Inf, kTwoPi) = NaN — keep finite
	}};

	inline TunableRegistry::GAHTunable<float> kMaxOscRollDeg{{
		.section = "Instability Layer", .group = "Core", .key = "MaxOscRollDeg",
		.label = "Maximum Roll",
		.description = "Maximum roll angle in degrees that the weapon can sway in while it moves",
		.defaultValue = 3.0f, .min = 0.01f, .max = 100.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kMaxOscPitchDeg{{
		.section = "Instability Layer", .group = "Core", .key = "MaxOscPitchDeg",
		.label = "Maximum Pitch",
		.description = "Maximum pitch angle in degrees that the weapon can sway in while it moves",
		.defaultValue = 2.5f, .min = 0.01f, .max = 100.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kMaxOscYawDeg{{
		.section = "Instability Layer", .group = "Core", .key = "MaxOscYawDeg",
		.label = "Maximum Yaw",
		.description = "Maximum yaw angle in degrees that the weapon can sway in while it moves",
		.defaultValue = 3.0f, .min = 0.01f, .max = 100.0f,
	}};

	// Weighting: per-system weight applied before combining (1.0 = unchanged, >1 exaggerates, <1 damps). While Simulate
	// Maximum Oscillation is on, a toggle previews that weight. See ARCHITECTURE.md#InstabilityLayer.

	inline TunableRegistry::GAHTunable<bool> kSimWeightReloadADSHold{{
		.section = "Instability Layer", .group = "Weighting", .key = "SimWeightReloadADSHold",
		.label = "Simulate ADS Reloading",
		.description = "Previews this weight applied to Simulate Maximum Oscillation.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kWeightReloadADSHold{{
		.section = "Instability Layer", .group = "Weighting", .key = "WeightReloadADSHold",
		.label = "ADS Reloading",
		.description = "Weighting multiplier for ADS Reloading. 1 is equivalent to nominal sway",
		.defaultValue = 1.0f, .min = 0.01f, .max = 10.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimWeightADSFollower{{
		.section = "Instability Layer", .group = "Weighting", .key = "SimWeightADSFollower",
		.label = "Simulate ADS Transitions",
		.description = "Previews this weight applied to Simulate Maximum Oscillation.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kWeightADSFollower{{
		.section = "Instability Layer", .group = "Weighting", .key = "WeightADSFollower",
		.label = "ADS Transitions",
		.description = "Weighting multiplier for ADS Transitions. 1 is equivalent to nominal sway",
		.defaultValue = 0.6f, .min = 0.01f, .max = 10.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimWeightClipSpeedDraw{{
		.section = "Instability Layer", .group = "Weighting", .key = "SimWeightClipSpeedDraw",
		.label = "Simulate Animation Modulation (Draw/Sheathe)",
		.description = "Previews this weight applied to Simulate Maximum Oscillation.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kWeightClipSpeedDraw{{
		.section = "Instability Layer", .group = "Weighting", .key = "WeightClipSpeedDraw",
		.label = "Animation Modulation (Draw/Sheathe)",
		.description = "Weighting multiplier for drawing and sheathing animations in Animation "
			"Speed Modulation. >1 is stronger than nominal sway",
		.defaultValue = 2.0f, .min = 0.01f, .max = 10.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimWeightClipSpeedChamber{{
		.section = "Instability Layer", .group = "Weighting", .key = "SimWeightClipSpeedChamber",
		.label = "Simulate Animation Modulation (Chambering)",
		.description = "Previews this weight applied to Simulate Maximum Oscillation.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kWeightClipSpeedChamber{{
		.section = "Instability Layer", .group = "Weighting", .key = "WeightClipSpeedChamber",
		.label = "Animation Modulation (Chambering)",
		.description = "Weighting multiplier for chambering animations in Animation Speed "
			"Modulation. 1 is equivalent to nominal sway",
		.defaultValue = 1.0f, .min = 0.01f, .max = 10.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimWeightClipSpeedReload{{
		.section = "Instability Layer", .group = "Weighting", .key = "SimWeightClipSpeedReload",
		.label = "Simulate Animation Modulation (Reloading)",
		.description = "Previews this weight applied to Simulate Maximum Oscillation.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kWeightClipSpeedReload{{
		.section = "Instability Layer", .group = "Weighting", .key = "WeightClipSpeedReload",
		.label = "Animation Modulation (Reloading)",
		.description = "Weighting multiplier for reloading animations in Animation Speed "
			"Modulation. 1 is equivalent to nominal sway",
		.defaultValue = 1.0f, .min = 0.01f, .max = 10.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimWeightRelaxedLower{{
		.section = "Instability Layer", .group = "Weighting", .key = "SimWeightRelaxedLower",
		.label = "Simulate Button-Toggled Lowering",
		.description = "Previews this weight applied to Simulate Maximum Oscillation.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kWeightRelaxedLower{{
		.section = "Instability Layer", .group = "Weighting", .key = "WeightRelaxedLower",
		.label = "Button-Toggled Lowering",
		.description = "Weighting multiplier for the Button-Toggled Lowering. 1 is equivalent to "
			"nominal sway",
		.defaultValue = 1.0f, .min = 0.01f, .max = 10.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimWeightCQBAiming{{
		.section = "Instability Layer", .group = "Weighting", .key = "SimWeightCQBAiming",
		.label = "Simulate CQB Aiming",
		.description = "Previews this weight applied to Simulate Maximum Oscillation.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kWeightCQBAiming{{
		.section = "Instability Layer", .group = "Weighting", .key = "WeightCQBAiming",
		.label = "CQB Aiming",
		.description = "Weighting multiplier for CQB Aiming. <1 is weaker than nominal sway",
		.defaultValue = 0.5f, .min = 0.01f, .max = 10.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimWeightCrouchLower{{
		.section = "Instability Layer", .group = "Weighting", .key = "SimWeightCrouchLower",
		.label = "Simulate Crouch-based Lowering",
		.description = "Previews this weight applied to Simulate Maximum Oscillation.",
		.defaultValue = false, .transient = true,
	}};
	// Tick() compensates crouchBonus separately at runtime — don't bake it in here.
	inline TunableRegistry::GAHTunable<float> kWeightCrouchLower{{
		.section = "Instability Layer", .group = "Weighting", .key = "WeightCrouchLower",
		.label = "Crouch-based Lowering",
		.description = "Weighting multiplier for Crouch-based Lowering. >1 is stronger than "
			"nominal sway",
		.defaultValue = 2.5f, .min = 0.01f, .max = 10.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimWeightFlinch{{
		.section = "Instability Layer", .group = "Weighting", .key = "SimWeightFlinch",
		.label = "Simulate Combat Flinch",
		.description = "Previews this weight applied to Simulate Maximum Oscillation.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kWeightFlinch{{
		.section = "Instability Layer", .group = "Weighting", .key = "WeightFlinch",
		.label = "Combat Flinch",
		.description = "Weighting multiplier for Combat Flinch. >1 is stronger than nominal sway",
		.defaultValue = 2.5f, .min = 0.01f, .max = 10.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimWeightFlinchExplosion{{
		.section = "Instability Layer", .group = "Weighting", .key = "SimWeightFlinchExplosion",
		.label = "Simulate Combat Flinch Explosions",
		.description = "Previews this weight applied to Simulate Maximum Oscillation.",
		.defaultValue = false, .transient = true,
	}};
	// Grenade/explosion detonation flinch (kExplosion_Rot/Trans) — separate spring channel from
	// Flinch above (kFlinch_Rot/Trans).
	inline TunableRegistry::GAHTunable<float> kWeightFlinchExplosion{{
		.section = "Instability Layer", .group = "Weighting", .key = "WeightFlinchExplosion",
		.label = "Combat Flinch Explosions",
		.description = "Weighting multiplier for Combat Flinch from explosions. >1 is stronger "
			"than nominal sway",
		.defaultValue = 1.5f, .min = 0.01f, .max = 10.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimWeightJumpImpulse{{
		.section = "Instability Layer", .group = "Weighting", .key = "SimWeightJumpImpulse",
		.label = "Simulate Jump Impulses",
		.description = "Previews this weight applied to Simulate Maximum Oscillation.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kWeightJumpImpulse{{
		.section = "Instability Layer", .group = "Weighting", .key = "WeightJumpImpulse",
		.label = "Jump Impulses",
		.description = "Weighting multiplier for Jump Impulses. >1 is stronger than nominal sway",
		.defaultValue = 3.5f, .min = 0.01f, .max = 10.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimWeightLeanPositioning{{
		.section = "Instability Layer", .group = "Weighting", .key = "SimWeightLeanPositioning",
		.label = "Simulate Lean Repositioning",
		.description = "Previews this weight applied to Simulate Maximum Oscillation.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kWeightLeanPositioning{{
		.section = "Instability Layer", .group = "Weighting", .key = "WeightLeanPositioning",
		.label = "Lean Repositioning",
		.description = "Weighting multiplier for Lean Repositioning. >1 is stronger than nominal "
			"sway",
		.defaultValue = 2.0f, .min = 0.01f, .max = 10.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimWeightLookInertia{{
		.section = "Instability Layer", .group = "Weighting", .key = "SimWeightLookInertia",
		.label = "Simulate Look Inertia",
		.description = "Previews this weight applied to Simulate Maximum Oscillation.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kWeightLookInertia{{
		.section = "Instability Layer", .group = "Weighting", .key = "WeightLookInertia",
		.label = "Look Inertia",
		.description = "Weighting multiplier for Reimagined/Look Inertia. >1 is stronger than "
			"nominal sway",
		.defaultValue = 1.25f, .min = 0.01f, .max = 10.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimWeightPitchLeveling{{
		.section = "Instability Layer", .group = "Weighting", .key = "SimWeightPitchLeveling",
		.label = "Simulate Pitch-based Leveling",
		.description = "Previews this weight applied to Simulate Maximum Oscillation.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kWeightPitchLeveling{{
		.section = "Instability Layer", .group = "Weighting", .key = "WeightPitchLeveling",
		.label = "Pitch-based Leveling",
		.description = "Weighting multiplier for Pitch-based Leveling. <1 is weaker than nominal "
			"sway",
		.defaultValue = 0.6f, .min = 0.01f, .max = 10.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimWeightProximityLower{{
		.section = "Instability Layer", .group = "Weighting", .key = "SimWeightProximityLower",
		.label = "Simulate Proximity-based Lowering",
		.description = "Previews this weight applied to Simulate Maximum Oscillation.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kWeightProximityLower{{
		.section = "Instability Layer", .group = "Weighting", .key = "WeightProximityLower",
		.label = "Proximity-based Lowering",
		.description = "Weighting multiplier for Overhauled Proximity-based Lowering. >1 is "
			"stronger than nominal sway",
		.defaultValue = 3.0f, .min = 0.01f, .max = 10.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimWeightSpeedLower{{
		.section = "Instability Layer", .group = "Weighting", .key = "SimWeightSpeedLower",
		.label = "Simulate Speed-based Lowering",
		.description = "Previews this weight applied to Simulate Maximum Oscillation.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kWeightSpeedLower{{
		.section = "Instability Layer", .group = "Weighting", .key = "WeightSpeedLower",
		.label = "Speed-based Lowering",
		.description = "Weighting multiplier for Movement Speed-based Lowering. >1 is stronger "
			"than nominal sway",
		.defaultValue = 2.0f, .min = 0.01f, .max = 10.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimWeightSprintTransition{{
		.section = "Instability Layer", .group = "Weighting", .key = "SimWeightSprintTransition",
		.label = "Simulate Sprint Transitions",
		.description = "Previews this weight applied to Simulate Maximum Oscillation.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kWeightSprintTransition{{
		.section = "Instability Layer", .group = "Weighting", .key = "WeightSprintTransition",
		.label = "Sprint Transitions",
		.description = "Weighting multiplier for the Sprint Transitions. 1 is equivalent to "
			"nominal sway",
		.defaultValue = 1.0f, .min = 0.01f, .max = 10.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimWeightStrafeRoll{{
		.section = "Instability Layer", .group = "Weighting", .key = "SimWeightStrafeRoll",
		.label = "Simulate Strafing Tilt",
		.description = "Previews this weight applied to Simulate Maximum Oscillation.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kWeightStrafeRoll{{
		.section = "Instability Layer", .group = "Weighting", .key = "WeightStrafeRoll",
		.label = "Strafing Tilt",
		.description = "Weighting multiplier for the \"tilting when strafing\" component of "
			"Speed-based Lowering. 1 is equivalent to nominal sway",
		.defaultValue = 1.0f, .min = 0.01f, .max = 10.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimWeightWaterRaise{{
		.section = "Instability Layer", .group = "Weighting", .key = "SimWeightWaterRaise",
		.label = "Simulate Water-based Raise/Level",
		.description = "Previews this weight applied to Simulate Maximum Oscillation.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kWeightWaterRaise{{
		.section = "Instability Layer", .group = "Weighting", .key = "WeightWaterRaise",
		.label = "Water-based Raise/Level",
		.description = "Weighting multiplier for Water-based Raising and Leveling. 1 is "
			"equivalent to nominal sway",
		.defaultValue = 1.0f, .min = 0.01f, .max = 10.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimWeightWeaponDrift{{
		.section = "Instability Layer", .group = "Weighting", .key = "SimWeightWeaponDrift",
		.label = "Simulate Idle Weapon Drift",
		.description = "Previews this weight applied to Simulate Maximum Oscillation.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kWeightWeaponDrift{{
		.section = "Instability Layer", .group = "Weighting", .key = "WeightWeaponDrift",
		.label = "Idle Weapon Drift",
		.description = "Weighting multiplier for Idle Weapon Drift. >1 is stronger than nominal "
			"sway",
		.defaultValue = 2.5f, .min = 0.01f, .max = 10.0f, .inlineWithPrevious = true,
	}};

	// Scaling (Magnitude): multiplies the max roll/pitch/yaw, with its own isolation pool separate from Tau.
	// See ARCHITECTURE.md#InstabilityLayer.

	inline TunableRegistry::GAHTunable<bool> kSimMagWeaponWeightPenalty{{
		.section = "Instability Layer", .group = "Scaling (Magnitude)", .key = "SimMagWeaponWeightPenalty",
		.label = "Simulate Weapon Weight Penalty",
		.description = "Simulates maximum equipped weapon weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kMagWeaponWeightPenalty{{
		.section = "Instability Layer", .group = "Scaling (Magnitude)", .key = "MagWeaponWeightPenalty",
		.label = "Weapon Weight Penalty",
		.description = "How much more visible sway occurs during weapon motion at maximum "
			"equipped weapon weight",
		.defaultValue = 0.30f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimMagArmWeightPenalty{{
		.section = "Instability Layer", .group = "Scaling (Magnitude)", .key = "SimMagArmWeightPenalty",
		.label = "Simulate Arm Armor Weight Penalty",
		.description = "Simulates maximum equipped arm armor weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kMagArmWeightPenalty{{
		.section = "Instability Layer", .group = "Scaling (Magnitude)", .key = "MagArmWeightPenalty",
		.label = "Arm Armor Weight Penalty",
		.description = "How much more visible sway occurs during weapon motion at maximum "
			"equipped arm armor weight",
		.defaultValue = 0.12f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimMagFatiguePenalty{{
		.section = "Instability Layer", .group = "Scaling (Magnitude)", .key = "SimMagFatiguePenalty",
		.label = "Simulate Fatigue Penalty",
		.description = "Simulates 0 AP for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kMagFatiguePenalty{{
		.section = "Instability Layer", .group = "Scaling (Magnitude)", .key = "MagFatiguePenalty",
		.label = "Fatigue Penalty",
		.description = "How much more visible sway occurs during weapon motion at 0 AP",
		.defaultValue = 0.30f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimMagStrengthBonus{{
		.section = "Instability Layer", .group = "Scaling (Magnitude)", .key = "SimMagStrengthBonus",
		.label = "Simulate Strength Bonus",
		.description = "Simulates 10 Strength for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kMagStrengthBonus{{
		.section = "Instability Layer", .group = "Scaling (Magnitude)", .key = "MagStrengthBonus",
		.label = "Strength Bonus",
		.description = "How much less visible sway occurs during weapon motion at 10 Strength",
		.defaultValue = 0.25f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimMagMoveSpeedPenalty{{
		.section = "Instability Layer", .group = "Scaling (Magnitude)", .key = "SimMagMoveSpeedPenalty",
		.label = "Simulate Movement Speed Penalty",
		.description = "Simulates maximum movement speed for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kMagMoveSpeedPenalty{{
		.section = "Instability Layer", .group = "Scaling (Magnitude)", .key = "MagMoveSpeedPenalty",
		.label = "Movement Speed Penalty",
		.description = "How much more visible sway occurs during weapon motion at maximum move "
			"speed",
		.defaultValue = 0.10f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimMagCrouchBonus{{
		.section = "Instability Layer", .group = "Scaling (Magnitude)", .key = "SimMagCrouchBonus",
		.label = "Simulate Crouch Bonus",
		.description = "Simulates fully crouched for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kMagCrouchBonus{{
		.section = "Instability Layer", .group = "Scaling (Magnitude)", .key = "MagCrouchBonus",
		.label = "Crouch Bonus",
		.description = "How much less visible sway occurs during weapon motion when crouched",
		.defaultValue = 0.25f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimMagPowerArmorBonus{{
		.section = "Instability Layer", .group = "Scaling (Magnitude)", .key = "SimMagPowerArmorBonus",
		.label = "Simulate Power Armor Bonus",
		.description = "Simulates power armor for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kMagPowerArmorBonus{{
		.section = "Instability Layer", .group = "Scaling (Magnitude)", .key = "MagPowerArmorBonus",
		.label = "Power Armor Bonus",
		.description = "How much less visible sway occurs during weapon motion while using power "
			"armor",
		.defaultValue = 0.35f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimMagArmConditionPenalty{{
		.section = "Instability Layer", .group = "Scaling (Magnitude)", .key = "SimMagArmConditionPenalty",
		.label = "Simulate Arm Limb Condition Penalty",
		.description = "Simulates both arms crippled for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kMagArmConditionPenalty{{
		.section = "Instability Layer", .group = "Scaling (Magnitude)", .key = "MagArmConditionPenalty",
		.label = "Arm Limb Condition Penalty",
		.description = "How much more visible sway occurs during weapon motion when both arms "
			"are crippled",
		.defaultValue = 0.40f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimMagCombatPressurePenalty{{
		.section = "Instability Layer", .group = "Scaling (Magnitude)", .key = "SimMagCombatPressurePenalty",
		.label = "Simulate Combat Pressure Bonus",
		.description = "Simulates 100% Combat Pressure for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kMagCombatPressurePenalty{{
		.section = "Instability Layer", .group = "Scaling (Magnitude)", .key = "MagCombatPressurePenalty",
		.label = "Combat Pressure Bonus",
		.description = "How much less visible sway occurs during weapon motion at 100% Combat "
			"Pressure",
		.defaultValue = 0.40f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	// ---- Scaling (Tau): multiplies ampSmoothingTau. Own isolation pool, separate from Scaling
	// (Magnitude) above — see ARCHITECTURE.md#InstabilityLayer.

	inline TunableRegistry::GAHTunable<bool> kSimTauWeaponWeightPenalty{{
		.section = "Instability Layer", .group = "Scaling (Tau)", .key = "SimTauWeaponWeightPenalty",
		.label = "Simulate Weapon Weight Penalty",
		.description = "Simulates maximum equipped weapon weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kTauWeaponWeightPenalty{{
		.section = "Instability Layer", .group = "Scaling (Tau)", .key = "TauWeaponWeightPenalty",
		.label = "Weapon Weight Penalty",
		.description = "How much longer sway bending lasts during weapon motion at maximum "
			"equipped weapon weight",
		.defaultValue = 0.20f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimTauArmWeightPenalty{{
		.section = "Instability Layer", .group = "Scaling (Tau)", .key = "SimTauArmWeightPenalty",
		.label = "Simulate Arm Armor Weight Penalty",
		.description = "Simulates maximum equipped arm armor weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kTauArmWeightPenalty{{
		.section = "Instability Layer", .group = "Scaling (Tau)", .key = "TauArmWeightPenalty",
		.label = "Arm Armor Weight Penalty",
		.description = "How much longer sway bending lasts during weapon motion at maximum "
			"equipped arm armor weight",
		.defaultValue = 0.10f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimTauFatiguePenalty{{
		.section = "Instability Layer", .group = "Scaling (Tau)", .key = "SimTauFatiguePenalty",
		.label = "Simulate Fatigue Penalty",
		.description = "Simulates 0 AP for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kTauFatiguePenalty{{
		.section = "Instability Layer", .group = "Scaling (Tau)", .key = "TauFatiguePenalty",
		.label = "Fatigue Penalty",
		.description = "How much longer sway bending lasts during weapon motion at 0 AP",
		.defaultValue = 0.25f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimTauStrengthBonus{{
		.section = "Instability Layer", .group = "Scaling (Tau)", .key = "SimTauStrengthBonus",
		.label = "Simulate Strength Bonus",
		.description = "Simulates 10 Strength for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kTauStrengthBonus{{
		.section = "Instability Layer", .group = "Scaling (Tau)", .key = "TauStrengthBonus",
		.label = "Strength Bonus",
		.description = "How much shorter sway blending lasts during weapon motion at 10 Strength",
		.defaultValue = 0.15f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimTauMoveSpeedPenalty{{
		.section = "Instability Layer", .group = "Scaling (Tau)", .key = "SimTauMoveSpeedPenalty",
		.label = "Simulate Movement Speed Penalty",
		.description = "Simulates maximum movement speed for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kTauMoveSpeedPenalty{{
		.section = "Instability Layer", .group = "Scaling (Tau)", .key = "TauMoveSpeedPenalty",
		.label = "Movement Speed Penalty",
		.description = "How much longer sway bending lasts during weapon motion at maximum move "
			"speed",
		.defaultValue = 0.15f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimTauCrouchBonus{{
		.section = "Instability Layer", .group = "Scaling (Tau)", .key = "SimTauCrouchBonus",
		.label = "Simulate Crouch Bonus",
		.description = "Simulates fully crouched for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kTauCrouchBonus{{
		.section = "Instability Layer", .group = "Scaling (Tau)", .key = "TauCrouchBonus",
		.label = "Crouch Bonus",
		.description = "How much shorter sway blending lasts during weapon motion when crouched",
		.defaultValue = 0.15f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimTauPowerArmorBonus{{
		.section = "Instability Layer", .group = "Scaling (Tau)", .key = "SimTauPowerArmorBonus",
		.label = "Simulate Power Armor Bonus",
		.description = "Simulates power armor for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kTauPowerArmorBonus{{
		.section = "Instability Layer", .group = "Scaling (Tau)", .key = "TauPowerArmorBonus",
		.label = "Power Armor Bonus",
		.description = "How much shorter sway blending lasts during weapon motion while using "
			"power armor",
		.defaultValue = 0.25f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimTauArmConditionPenalty{{
		.section = "Instability Layer", .group = "Scaling (Tau)", .key = "SimTauArmConditionPenalty",
		.label = "Simulate Arm Limb Condition Penalty",
		.description = "Simulates both arms crippled for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kTauArmConditionPenalty{{
		.section = "Instability Layer", .group = "Scaling (Tau)", .key = "TauArmConditionPenalty",
		.label = "Arm Limb Condition Penalty",
		.description = "How much longer sway bending lasts during weapon motion when both arms "
			"are crippled",
		.defaultValue = 0.30f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimTauCombatPressurePenalty{{
		.section = "Instability Layer", .group = "Scaling (Tau)", .key = "SimTauCombatPressurePenalty",
		.label = "Simulate Combat Pressure Bonus",
		.description = "Simulates 100% Combat Pressure for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kTauCombatPressurePenalty{{
		.section = "Instability Layer", .group = "Scaling (Tau)", .key = "TauCombatPressurePenalty",
		.label = "Combat Pressure Bonus",
		.description = "How much shorter sway blending lasts during weapon motion at 100% Combat "
			"Pressure",
		.defaultValue = 0.30f, .min = 0.01f, .max = 1.0f,
		.inlineWithPrevious = true,
	}};

	void Install();
	void Tick(float a_dt);
	void Reset();

	void GetOscillationTransform(RE::NiPoint3& outTrans, RE::NiMatrix3& outRot);

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		bool enabled = false;

		// External speed this frame (see Tick's externalDeltaTrans/Rot) — genuine game-units/sec
		// and rad/sec, NOT a pre-normalized [0,1] fraction, so these are unbounded.
		float externalSpeedTrans = 0.f;
		float externalSpeedRot = 0.f;
		bool stanceTransitionGated = false; // true while CameraHooks::IsStanceTransitionActive() froze tracking this frame
		bool fireGated = false; // true while RaiseSuppression::IsFireSuppressActive() froze tracking this frame
		bool animGateOpen = false; // true while ClipSpeed/RelaxedLower/ReloadADSHold/SprintTransition/ADS-follower allow world-camera accumulation

		float oscPhaseRoll  = 0.f;
		float oscPhasePitch = 0.f;
		float oscPhaseYaw   = 0.f;
		float ampMultRaw = 0.f;
		float ampMult = 0.f; // smoothed — see kAmpSmoothingTau
		float currentRoll = 0.f;
		float currentPitch = 0.f;
		float currentYaw = 0.f;

		// Real, unisolated player-state contributors; magnitudeMult/tauMult are already isolated internally.
		float magnitudeMult = 1.f;
		float tauMult = 1.f;
		float weaponWeightLerp = 0.f;
		float armArmorWeightLerp = 0.f;
		float strengthBonus = 0.f;
		float apRatio = 1.f;
		float armCondition = 1.f;
		float speedFactor = 0.f;
		bool  crouchActive = false;
		float combatPressure = 0.f;
		bool  inPowerArmor = false;
	};

	DebugData GetDebugData();
#endif
}
