#pragma once
// Frame-by-frame weapon draw/sheathe/chamber/reload speed control via direct Havok clip
// manipulation. See ARCHITECTURE.md#ClipSpeed for RE'd offsets and the self-start bug history.

#include "TunableRegistry.h"

#include <vector>

namespace ClipSpeed
{
	// Forward-declared (defined in ClipSpeed.cpp) so the onChanged/invoke callbacks below can name them.
	// See ARCHITECTURE.md#ClipSpeed.
	struct TuningParams;
	TuningParams BuildChamberTuning();
	TuningParams BuildDrawTuning();
	void SimulateChamberFiring();
	void SimulateDraw();
	void SimulateSheathe();

	// Sigmoid (Hill) ramp: speed = minSpeed + (1-minSpeed) * p^3/(K^3+p^3), K = window. Also grays out every other
	// entry on this page, including the Simulate buttons and toggles.
	inline TunableRegistry::GAHTunable<bool> kEnabled{{
		.section = "Animation Speed Modulation", .group = "", .key = "Enabled", .label = "Enabled",
		.description = "Master switch. When off, weapon draw/sheathe/chamber animations play at "
			"normal, unmodified speed, and every other setting on this page (including every "
			"Simulate button and toggle) is grayed out.",
		.defaultValue = true,
	}};

	// Chambering

	// Plays the real chambering animation: fires a real shot, then refunds the round and restores the ammo count.
	// Errors if the weapon has no chambering animation. See ARCHITECTURE.md#ClipSpeed.
	inline TunableRegistry::GAHActionButton kSimChamberFiring{{
		.section = "Animation Speed Modulation", .group = "Chambering", .key = "SimChamberFiring",
		.label = "Simulate Chambering",
		.description = "Fires a real shot to play the chambering animation, then refunds the "
			"round so no ammo is lost and no reload is needed. Errors if the equipped weapon has "
			"no chambering animation.",
		.invoke = [] { SimulateChamberFiring(); },
	}};

	inline TunableRegistry::GAHTunable<float> kChamberMinSpeed{{
		.section = "Animation Speed Modulation", .group = "Chambering", .key = "ChamberMinSpeed",
		.label = "Initial Playback Speed",
		.description = "Animation playback will always start from this initial rate relative to "
			"the normal (1.0) playback speed.",
		.defaultValue = 0.25f, .min = 0.01f, .max = 1.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kChamberBaseWindow{{
		.section = "Animation Speed Modulation", .group = "Chambering", .key = "ChamberBaseWindow",
		.label = "Base Ramp Window",
		.description = "Base window duration for the ramp before scaling is factored in.",
		.defaultValue = 0.01f, .min = 0.01f, .max = 1.0f,
	}};

	// Scaling: window bonuses/penalties. Each simulate toggle forces its input to the worst or best extreme, with every
	// other Scaling term neutral while one is on. See ARCHITECTURE.md#ClipSpeed.

	inline TunableRegistry::GAHTunable<bool> kSimChamberWeightPenalty{{
		.section = "Animation Speed Modulation", .group = "Chambering", .key = "SimChamberWeightPenalty",
		.label = "Simulate Weapon Weight Penalty",
		.description = "Simulates maximum equipped weapon weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kChamberWeightWindowPenalty{{
		.section = "Animation Speed Modulation", .group = "Chambering", .key = "ChamberWeightWindowPenalty",
		.label = "Weapon Weight Penalty",
		.description = "Seconds to add to the window at maximum equipped weapon weight",
		.defaultValue = 0.35f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimChamberArmWeightPenalty{{
		.section = "Animation Speed Modulation", .group = "Chambering", .key = "SimChamberArmWeightPenalty",
		.label = "Simulate Arm Armor Weight Penalty",
		.description = "Simulates maximum equipped arm armor weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kChamberArmWeightWindowPenalty{{
		.section = "Animation Speed Modulation", .group = "Chambering", .key = "ChamberArmWeightWindowPenalty",
		.label = "Arm Armor Weight Penalty",
		.description = "Seconds to add to the window at maximum equipped arm armor weight",
		.defaultValue = 0.10f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimChamberFatiguePenalty{{
		.section = "Animation Speed Modulation", .group = "Chambering", .key = "SimChamberFatiguePenalty",
		.label = "Simulate Fatigue Penalty",
		.description = "Simulates 0 AP for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kChamberFatigueWindowPenalty{{
		.section = "Animation Speed Modulation", .group = "Chambering", .key = "ChamberFatigueWindowPenalty",
		.label = "Fatigue Penalty",
		.description = "Seconds to add to the window at 0 AP",
		.defaultValue = 0.30f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimChamberStrengthBonus{{
		.section = "Animation Speed Modulation", .group = "Chambering", .key = "SimChamberStrengthBonus",
		.label = "Simulate Strength Bonus",
		.description = "Simulates 10 Strength for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kChamberStrengthWindowBonus{{
		.section = "Animation Speed Modulation", .group = "Chambering", .key = "ChamberStrengthWindowBonus",
		.label = "Strength Bonus",
		.description = "Seconds to remove from the window at 10 Strength",
		.defaultValue = 0.20f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimChamberMoveSpeedPenalty{{
		.section = "Animation Speed Modulation", .group = "Chambering", .key = "SimChamberMoveSpeedPenalty",
		.label = "Simulate Movement Speed Penalty",
		.description = "Simulates maximum movement speed for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kChamberMoveWindowPenalty{{
		.section = "Animation Speed Modulation", .group = "Chambering", .key = "ChamberMoveWindowPenalty",
		.label = "Movement Speed Penalty",
		.description = "Seconds to add to the window at maximum move speed",
		.defaultValue = 0.20f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimChamberCrouchBonus{{
		.section = "Animation Speed Modulation", .group = "Chambering", .key = "SimChamberCrouchBonus",
		.label = "Simulate Crouch Bonus",
		.description = "Simulates fully crouched for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kChamberCrouchWindowBonus{{
		.section = "Animation Speed Modulation", .group = "Chambering", .key = "ChamberCrouchWindowBonus",
		.label = "Crouch Bonus",
		.description = "Seconds to remove from the window when crouched",
		.defaultValue = 0.20f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimChamberPowerArmorBonus{{
		.section = "Animation Speed Modulation", .group = "Chambering", .key = "SimChamberPowerArmorBonus",
		.label = "Simulate Power Armor Bonus",
		.description = "Simulates power armor for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kChamberPowerArmorWindowBonus{{
		.section = "Animation Speed Modulation", .group = "Chambering", .key = "ChamberPowerArmorWindowBonus",
		.label = "Power Armor Bonus",
		.description = "Seconds to remove from the window while using power armor",
		.defaultValue = 0.25f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimChamberArmConditionPenalty{{
		.section = "Animation Speed Modulation", .group = "Chambering", .key = "SimChamberArmConditionPenalty",
		.label = "Simulate Arm Limb Condition Penalty",
		.description = "Simulates both arms crippled for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kChamberArmConditionWindowPenalty{{
		.section = "Animation Speed Modulation", .group = "Chambering", .key = "ChamberArmConditionWindowPenalty",
		.label = "Arm Limb Condition Penalty",
		.description = "Seconds to add to the window when both arms are crippled",
		.defaultValue = 0.45f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimChamberCombatPressurePenalty{{
		.section = "Animation Speed Modulation", .group = "Chambering", .key = "SimChamberCombatPressurePenalty",
		.label = "Simulate Combat Pressure Bonus",
		.description = "Simulates 100% Combat Pressure for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kChamberCombatPressureWindowPenalty{{
		.section = "Animation Speed Modulation", .group = "Chambering", .key = "ChamberCombatPressureWindowPenalty",
		.label = "Combat Pressure Bonus",
		.description = "Seconds to add to the window at 100% Combat Pressure",
		.defaultValue = 0.30f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	// Drawing/Sheathing

	// Plays the real animation: draw via a synthetic ReadyWeapon press, sheathe via the engine's Unequip event
	// (see ARCHITECTURE.md#ClipSpeed). Errors if the weapon is already in the target state.
	inline TunableRegistry::GAHActionButton kSimPlayDraw{{
		.section = "Animation Speed Modulation", .group = "Drawing/Sheathing", .key = "SimPlayDraw",
		.label = "Play Drawing Animation",
		.description = "Plays the real weapon-draw animation. Errors if already drawn.",
		.invoke = [] { SimulateDraw(); },
	}};
	inline TunableRegistry::GAHActionButton kSimPlaySheathe{{
		.section = "Animation Speed Modulation", .group = "Drawing/Sheathing", .key = "SimPlaySheathe",
		.label = "Play Sheathing Animation",
		.description = "Plays the real weapon-sheathe animation. Errors if already sheathed.",
		.invoke = [] { SimulateSheathe(); },
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<float> kDrawMinSpeed{{
		.section = "Animation Speed Modulation", .group = "Drawing/Sheathing", .key = "DrawMinSpeed",
		.label = "Initial Playback Speed",
		.description = "Animation playback will always start from this initial rate relative to "
			"the normal (1.0) playback speed.",
		.defaultValue = 0.30f, .min = 0.01f, .max = 1.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kDrawBaseWindow{{
		.section = "Animation Speed Modulation", .group = "Drawing/Sheathing", .key = "DrawBaseWindow",
		.label = "Base Ramp Window",
		.description = "Base window duration for the ramp before scaling is factored in.",
		.defaultValue = 0.01f, .min = 0.01f, .max = 1.0f,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimDrawWeightPenalty{{
		.section = "Animation Speed Modulation", .group = "Drawing/Sheathing", .key = "SimDrawWeightPenalty",
		.label = "Simulate Weapon Weight Penalty",
		.description = "Simulates maximum equipped weapon weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kDrawWeightWindowPenalty{{
		.section = "Animation Speed Modulation", .group = "Drawing/Sheathing", .key = "DrawWeightWindowPenalty",
		.label = "Weapon Weight Penalty",
		.description = "Seconds to add to the window at maximum equipped weapon weight",
		.defaultValue = 0.15f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimDrawArmWeightPenalty{{
		.section = "Animation Speed Modulation", .group = "Drawing/Sheathing", .key = "SimDrawArmWeightPenalty",
		.label = "Simulate Arm Armor Weight Penalty",
		.description = "Simulates maximum equipped arm armor weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kDrawArmWeightWindowPenalty{{
		.section = "Animation Speed Modulation", .group = "Drawing/Sheathing", .key = "DrawArmWeightWindowPenalty",
		.label = "Arm Armor Weight Penalty",
		.description = "Seconds to add to the window at maximum equipped arm armor weight",
		.defaultValue = 0.05f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimDrawFatiguePenalty{{
		.section = "Animation Speed Modulation", .group = "Drawing/Sheathing", .key = "SimDrawFatiguePenalty",
		.label = "Simulate Fatigue Penalty",
		.description = "Simulates 0 AP for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kDrawFatigueWindowPenalty{{
		.section = "Animation Speed Modulation", .group = "Drawing/Sheathing", .key = "DrawFatigueWindowPenalty",
		.label = "Fatigue Penalty",
		.description = "Seconds to add to the window at 0 AP",
		.defaultValue = 0.35f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimDrawStrengthBonus{{
		.section = "Animation Speed Modulation", .group = "Drawing/Sheathing", .key = "SimDrawStrengthBonus",
		.label = "Simulate Strength Bonus",
		.description = "Simulates 10 Strength for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kDrawStrengthWindowBonus{{
		.section = "Animation Speed Modulation", .group = "Drawing/Sheathing", .key = "DrawStrengthWindowBonus",
		.label = "Strength Bonus",
		.description = "Seconds to remove from the window at 10 Strength",
		.defaultValue = 0.15f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimDrawMoveSpeedPenalty{{
		.section = "Animation Speed Modulation", .group = "Drawing/Sheathing", .key = "SimDrawMoveSpeedPenalty",
		.label = "Simulate Movement Speed Penalty",
		.description = "Simulates maximum movement speed for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kDrawMoveWindowPenalty{{
		.section = "Animation Speed Modulation", .group = "Drawing/Sheathing", .key = "DrawMoveWindowPenalty",
		.label = "Movement Speed Penalty",
		.description = "Seconds to add to the window at maximum move speed",
		.defaultValue = 0.20f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimDrawCrouchBonus{{
		.section = "Animation Speed Modulation", .group = "Drawing/Sheathing", .key = "SimDrawCrouchBonus",
		.label = "Simulate Crouch Bonus",
		.description = "Simulates fully crouched for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kDrawCrouchWindowBonus{{
		.section = "Animation Speed Modulation", .group = "Drawing/Sheathing", .key = "DrawCrouchWindowBonus",
		.label = "Crouch Bonus",
		.description = "Seconds to remove from the window when crouched",
		.defaultValue = 0.10f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimDrawPowerArmorBonus{{
		.section = "Animation Speed Modulation", .group = "Drawing/Sheathing", .key = "SimDrawPowerArmorBonus",
		.label = "Simulate Power Armor Bonus",
		.description = "Simulates power armor for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kDrawPowerArmorWindowBonus{{
		.section = "Animation Speed Modulation", .group = "Drawing/Sheathing", .key = "DrawPowerArmorWindowBonus",
		.label = "Power Armor Bonus",
		.description = "Seconds to remove from the window while using power armor",
		.defaultValue = 0.15f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimDrawArmConditionPenalty{{
		.section = "Animation Speed Modulation", .group = "Drawing/Sheathing", .key = "SimDrawArmConditionPenalty",
		.label = "Simulate Arm Limb Condition Penalty",
		.description = "Simulates both arms crippled for this penalty's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kDrawArmConditionWindowPenalty{{
		.section = "Animation Speed Modulation", .group = "Drawing/Sheathing", .key = "DrawArmConditionWindowPenalty",
		.label = "Arm Limb Condition Penalty",
		.description = "Seconds to add to the window when both arms are crippled",
		.defaultValue = 0.30f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimDrawCombatPressurePenalty{{
		.section = "Animation Speed Modulation", .group = "Drawing/Sheathing", .key = "SimDrawCombatPressurePenalty",
		.label = "Simulate Combat Pressure Bonus",
		.description = "Simulates 100% Combat Pressure for this bonus's preview.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kDrawCombatPressureWindowPenalty{{
		.section = "Animation Speed Modulation", .group = "Drawing/Sheathing", .key = "DrawCombatPressureWindowPenalty",
		.label = "Combat Pressure Bonus",
		.description = "Seconds to add to the window at 100% Combat Pressure",
		.defaultValue = 0.20f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	// Dips and Reversals. Fixed array capacities: the dip-count tunables are live (1-10), but the arrays need a
	// compile-time bound. See ARCHITECTURE.md#ClipSpeed.
	inline constexpr int kChamberDipCapacity = 10;
	inline constexpr int kDrawDipCapacity = 10;

	// Hardcoded: a dip stack can slow playback to this fraction of the ramp speed but never freeze it (a zero-speed
	// spot can't be left). Not exposed. See ARCHITECTURE.md#ClipSpeed.
	inline constexpr float kDipSpeedFloor = 0.05f;

	inline TunableRegistry::GAHTunable<bool> kChamberDipEnabled{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "ChamberDipEnabled",
		.label = "Enable Dips and Reversals",
		.description = "Enable the dips and reversals system, making each round chambered feel "
			"more dynamic and realistic (disabling this grays out the tunables below).",
		.defaultValue = true,
	}};

	// Same action as the Chambering section's own button above — duplicated here so testing dip/
	// reversal tuning doesn't require scrolling back and forth between sections.
	inline TunableRegistry::GAHActionButton kSimChamberFiringDips{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "SimChamberFiringDips",
		.label = "Simulate Chambering",
		.description = "Fires a real shot to play the chambering animation, then refunds the "
			"round so no ammo is lost and no reload is needed. Errors if the equipped weapon has "
			"no chambering animation.",
		.invoke = [] { SimulateChamberFiring(); },
	}};

	inline TunableRegistry::GAHTunable<float> kChamberDipBaseChance{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "ChamberDipBaseChance",
		.label = "Chambering Dip Base Probability",
		.description = "Base probability for a dip in playback speed to occur when chambering at "
			"no combat pressure",
		.defaultValue = 0.40f, .min = 0.01f, .max = 1.0f,
		.isEnabled = [] { return kChamberDipEnabled.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kChamberDipMaxChance{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "ChamberDipMaxChance",
		.label = "Chambering Dip Maximum Probability",
		.description = "Maximum probability for a dip in playback speed to occur when chambering "
			"at maximum combat pressure",
		.defaultValue = 0.90f, .min = 0.01f, .max = 1.0f,
		.isEnabled = [] { return kChamberDipEnabled.value; },
	}};
	inline TunableRegistry::GAHTunable<int> kChamberDipMaxCount{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "ChamberDipMaxCount",
		.label = "Maximum Chambering Dips",
		.description = "Maximum possible dips per chambering cycle. Each subsequent dip has half "
			"as much probability to occur",
		.defaultValue = 2, .min = 1, .max = kChamberDipCapacity,
		// hardMax must stay at the array capacity: RollDips writes into a fixed-size array, so more is a buffer overflow.
		// See ARCHITECTURE.md#TunableRegistry.
		.hardMin = 0, .hardMax = kChamberDipCapacity,
		.isEnabled = [] { return kChamberDipEnabled.value; },
	}};

	inline TunableRegistry::GAHTunable<bool> kSimChamberDipCalmWidth{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "SimChamberDipCalmWidth",
		.label = "Simulate Calm Width",
		.description = "Simulates 0% Combat Pressure for this term's preview.",
		.defaultValue = false, .transient = true,
		.isEnabled = [] { return kChamberDipEnabled.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kChamberDipMinWidth{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "ChamberDipMinWidth",
		.label = "Calm Chambering Dip Width",
		.description = "Minimum possible dip width, at no combat pressure",
		.defaultValue = 0.015f, .min = 0.001f, .max = 0.100f,
		.isEnabled = [] { return kChamberDipEnabled.value; }, .inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimChamberDipStressedWidth{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "SimChamberDipStressedWidth",
		.label = "Simulate Stressed Width",
		.description = "Simulates 100% Combat Pressure for this term's preview.",
		.defaultValue = false, .transient = true,
		.isEnabled = [] { return kChamberDipEnabled.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kChamberDipMaxWidth{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "ChamberDipMaxWidth",
		.label = "Stressed Chambering Dip Width",
		.description = "Maximum possible dip width, at maximum combat pressure",
		.defaultValue = 0.120f, .min = 0.001f, .max = 0.200f,
		.isEnabled = [] { return kChamberDipEnabled.value; }, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimChamberDipCalmDepth{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "SimChamberDipCalmDepth",
		.label = "Simulate Calm Depth",
		.description = "Simulates 0% Combat Pressure for this term's preview.",
		.defaultValue = false, .transient = true,
		.isEnabled = [] { return kChamberDipEnabled.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kChamberDipMinDepth{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "ChamberDipMinDepth",
		.label = "Calm Chambering Dip Depth",
		.description = "Minimum possible dip depth, at no combat pressure",
		.defaultValue = 0.75f, .min = 0.01f, .max = 1.00f,
		.isEnabled = [] { return kChamberDipEnabled.value; }, .inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimChamberDipStressedDepth{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "SimChamberDipStressedDepth",
		.label = "Simulate Stressed Depth",
		.description = "Simulates 100% Combat Pressure for this term's preview.",
		.defaultValue = false, .transient = true,
		.isEnabled = [] { return kChamberDipEnabled.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kChamberDipMaxDepth{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "ChamberDipMaxDepth",
		.label = "Stressed Chambering Dip Depth",
		.description = "Maximum possible dip depth, at maximum combat pressure",
		.defaultValue = 0.60f, .min = 0.01f, .max = 1.00f,
		.isEnabled = [] { return kChamberDipEnabled.value; }, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimChamberDipEdgePlacement{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "SimChamberDipEdgePlacement",
		.label = "Simulate Edge Placement",
		.description = "Instead of the normal random roll, forces a dip to sit exactly at the "
			"margin boundary, to demonstrate it.",
		.defaultValue = false, .transient = true,
		.isEnabled = [] { return kChamberDipEnabled.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kChamberDipEdgeMargin{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "ChamberDipEdgeMargin",
		.label = "Chambering Dip Margin",
		.description = "Keeps dips from occurring at the first and last x% of the animation's duration",
		// Max stays below 0.5: RollDips uses it as a uniform_real_distribution(margin, 1.0-margin) bound, which inverts
		// at >= 0.5. See ARCHITECTURE.md#ClipSpeed.
		.defaultValue = 0.10f, .min = 0.01f, .max = 0.49f,
		.isEnabled = [] { return kChamberDipEnabled.value; }, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<float> kChamberReversalBaseChance{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "ChamberReversalBaseChance",
		.label = "Chambering Reversal Base Probability",
		.description = "Base probability for a reversal to occur when chambering at no combat pressure",
		.defaultValue = 0.20f, .min = 0.01f, .max = 1.0f,
		.isEnabled = [] { return kChamberDipEnabled.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kChamberReversalMaxChance{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "ChamberReversalMaxChance",
		.label = "Chambering Reversal Maximum Probability",
		.description = "Maximum probability for a reversal to occur when chambering at maximum combat pressure",
		.defaultValue = 0.65f, .min = 0.01f, .max = 1.0f,
		.isEnabled = [] { return kChamberDipEnabled.value; },
	}};

	inline TunableRegistry::GAHTunable<bool> kSimChamberReversalCalmDuration{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "SimChamberReversalCalmDuration",
		.label = "Simulate Calm Duration",
		.description = "Simulates 0% Combat Pressure for this term's preview.",
		.defaultValue = false, .transient = true,
		.isEnabled = [] { return kChamberDipEnabled.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kChamberReversalMinDuration{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "ChamberReversalMinDuration",
		.label = "Calm Chambering Reversal Duration",
		.description = "Minimum duration in seconds a reversal can last when chambering at no combat pressure",
		.defaultValue = 0.35f, .min = 0.01f, .max = 1.0f,
		.isEnabled = [] { return kChamberDipEnabled.value; }, .inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimChamberReversalStressedDuration{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "SimChamberReversalStressedDuration",
		.label = "Simulate Stressed Duration",
		.description = "Simulates 100% Combat Pressure for this term's preview.",
		.defaultValue = false, .transient = true,
		.isEnabled = [] { return kChamberDipEnabled.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kChamberReversalMaxDuration{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "ChamberReversalMaxDuration",
		.label = "Stressed Chambering Reversal Duration",
		.description = "Maximum duration in seconds a reversal can last when chambering at maximum combat pressure",
		.defaultValue = 0.80f, .min = 0.01f, .max = 1.0f,
		.isEnabled = [] { return kChamberDipEnabled.value; }, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimChamberReversalCalmSpeed{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "SimChamberReversalCalmSpeed",
		.label = "Simulate Calm Speed",
		.description = "Simulates 0% Combat Pressure for this term's preview.",
		.defaultValue = false, .transient = true,
		.isEnabled = [] { return kChamberDipEnabled.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kChamberReversalMinSpeedMult{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "ChamberReversalMinSpeedMult",
		.label = "Calm Chambering Reversal Playback Speed",
		.description = "Playback speed of the reversal at no combat pressure",
		.defaultValue = -0.80f, .min = -2.0f, .max = -0.1f,
		.isEnabled = [] { return kChamberDipEnabled.value; }, .inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimChamberReversalStressedSpeed{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "SimChamberReversalStressedSpeed",
		.label = "Simulate Stressed Speed",
		.description = "Simulates 100% Combat Pressure for this term's preview.",
		.defaultValue = false, .transient = true,
		.isEnabled = [] { return kChamberDipEnabled.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kChamberReversalMaxSpeedMult{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "ChamberReversalMaxSpeedMult",
		.label = "Stressed Chambering Reversal Playback Speed",
		.description = "Playback speed of the reversal at maximum combat pressure",
		.defaultValue = -0.6f, .min = -2.0f, .max = -0.1f,
		.isEnabled = [] { return kChamberDipEnabled.value; }, .inlineWithPrevious = true,
	}};

	// Reversal dip: a "stuck" slowdown on the approach to an armed reversal point, just before it reverses.
	inline TunableRegistry::GAHTunable<bool> kSimChamberReversalDipCalmWidth{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "SimChamberReversalDipCalmWidth",
		.label = "Simulate Calm Width",
		.description = "Simulates 0% Combat Pressure for this term's preview.",
		.defaultValue = false, .transient = true,
		.isEnabled = [] { return kChamberDipEnabled.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kChamberReversalDipMinWidth{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "ChamberReversalDipMinWidth",
		.label = "Calm Chambering Reversal Dip Width",
		.description = "Minimum width of the slowdown leading into a reversal, at no combat pressure",
		.defaultValue = 0.010f, .min = 0.001f, .max = 0.100f,
		.isEnabled = [] { return kChamberDipEnabled.value; }, .inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimChamberReversalDipStressedWidth{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "SimChamberReversalDipStressedWidth",
		.label = "Simulate Stressed Width",
		.description = "Simulates 100% Combat Pressure for this term's preview.",
		.defaultValue = false, .transient = true,
		.isEnabled = [] { return kChamberDipEnabled.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kChamberReversalDipMaxWidth{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "ChamberReversalDipMaxWidth",
		.label = "Stressed Chambering Reversal Dip Width",
		.description = "Maximum width of the slowdown leading into a reversal, at maximum combat pressure",
		.defaultValue = 0.120f, .min = 0.001f, .max = 0.200f,
		.isEnabled = [] { return kChamberDipEnabled.value; }, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimChamberReversalDipCalmDepth{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "SimChamberReversalDipCalmDepth",
		.label = "Simulate Calm Depth",
		.description = "Simulates 0% Combat Pressure for this term's preview.",
		.defaultValue = false, .transient = true,
		.isEnabled = [] { return kChamberDipEnabled.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kChamberReversalDipMinDepth{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "ChamberReversalDipMinDepth",
		.label = "Calm Chambering Reversal Dip Depth",
		.description = "Minimum depth of the slowdown leading into a reversal, at no combat pressure",
		.defaultValue = 0.80f, .min = 0.01f, .max = 1.00f,
		.isEnabled = [] { return kChamberDipEnabled.value; }, .inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimChamberReversalDipStressedDepth{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "SimChamberReversalDipStressedDepth",
		.label = "Simulate Stressed Depth",
		.description = "Simulates 100% Combat Pressure for this term's preview.",
		.defaultValue = false, .transient = true,
		.isEnabled = [] { return kChamberDipEnabled.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kChamberReversalDipMaxDepth{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "ChamberReversalDipMaxDepth",
		.label = "Stressed Chambering Reversal Dip Depth",
		.description = "Maximum depth of the slowdown leading into a reversal, at maximum combat pressure",
		.defaultValue = 0.65f, .min = 0.01f, .max = 1.00f,
		.isEnabled = [] { return kChamberDipEnabled.value; }, .inlineWithPrevious = true,
	}};

	// Draw/Sheathe dips: same shape as Chamber dips, no reversals, sharing kChamberDipEnabled as the master gate.
	// See ARCHITECTURE.md#ClipSpeed.

	// Same actions as the Drawing/Sheathing buttons above, duplicated so dip tuning doesn't need scrolling.
	inline TunableRegistry::GAHActionButton kSimPlayDrawDips{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "SimPlayDrawDips",
		.label = "Play Drawing Animation",
		.description = "Plays the real weapon-draw animation. Errors if already drawn.",
		.invoke = [] { SimulateDraw(); },
	}};
	inline TunableRegistry::GAHActionButton kSimPlaySheatheDips{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "SimPlaySheatheDips",
		.label = "Play Sheathing Animation",
		.description = "Plays the real weapon-sheathe animation. Errors if already sheathed.",
		.invoke = [] { SimulateSheathe(); },
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<float> kDrawDipBaseChance{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "DrawDipBaseChance",
		.label = "Draw/Sheathe Dip Base Probability",
		.description = "Base probability for a dip in playback speed to occur when drawing/sheathing at no combat pressure",
		.defaultValue = 0.50f, .min = 0.01f, .max = 1.0f,
		.isEnabled = [] { return kChamberDipEnabled.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kDrawDipMaxChance{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "DrawDipMaxChance",
		.label = "Draw/Sheathe Dip Maximum Probability",
		.description = "Maximum probability for a dip in playback speed to occur when drawing/sheathing at maximum combat pressure",
		.defaultValue = 0.90f, .min = 0.01f, .max = 1.0f,
		.isEnabled = [] { return kChamberDipEnabled.value; },
	}};
	inline TunableRegistry::GAHTunable<int> kDrawDipMaxCount{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "DrawDipMaxCount",
		.label = "Maximum Draw/Sheathe Dips",
		.description = "Maximum possible dips per drawing/sheathing cycle. Each subsequent dip has half as much probability to occur",
		.defaultValue = 2, .min = 1, .max = kDrawDipCapacity,
		// hardMax must stay at the array capacity: RollDips writes into a fixed-size array, so more is a buffer overflow.
		// See ARCHITECTURE.md#TunableRegistry.
		.hardMin = 0, .hardMax = kDrawDipCapacity,
		.isEnabled = [] { return kChamberDipEnabled.value; },
	}};

	inline TunableRegistry::GAHTunable<bool> kSimDrawDipCalmWidth{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "SimDrawDipCalmWidth",
		.label = "Simulate Calm Width",
		.description = "Simulates 0% Combat Pressure for this term's preview.",
		.defaultValue = false, .transient = true,
		.isEnabled = [] { return kChamberDipEnabled.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kDrawDipMinWidth{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "DrawDipMinWidth",
		.label = "Calm Draw/Sheathe Dip Width",
		.description = "Minimum possible dip width, at no combat pressure",
		.defaultValue = 0.015f, .min = 0.001f, .max = 0.100f,
		.isEnabled = [] { return kChamberDipEnabled.value; }, .inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimDrawDipStressedWidth{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "SimDrawDipStressedWidth",
		.label = "Simulate Stressed Width",
		.description = "Simulates 100% Combat Pressure for this term's preview.",
		.defaultValue = false, .transient = true,
		.isEnabled = [] { return kChamberDipEnabled.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kDrawDipMaxWidth{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "DrawDipMaxWidth",
		.label = "Stressed Draw/Sheathe Dip Width",
		.description = "Maximum possible dip width, at maximum combat pressure",
		.defaultValue = 0.045f, .min = 0.001f, .max = 0.100f,
		.isEnabled = [] { return kChamberDipEnabled.value; }, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimDrawDipCalmDepth{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "SimDrawDipCalmDepth",
		.label = "Simulate Calm Depth",
		.description = "Simulates 0% Combat Pressure for this term's preview.",
		.defaultValue = false, .transient = true,
		.isEnabled = [] { return kChamberDipEnabled.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kDrawDipMinDepth{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "DrawDipMinDepth",
		.label = "Calm Draw/Sheathe Dip Depth",
		.description = "Minimum possible dip depth, at no combat pressure",
		.defaultValue = 0.65f, .min = 0.01f, .max = 1.00f,
		.isEnabled = [] { return kChamberDipEnabled.value; }, .inlineWithPrevious = true,
	}};
	inline TunableRegistry::GAHTunable<bool> kSimDrawDipStressedDepth{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "SimDrawDipStressedDepth",
		.label = "Simulate Stressed Depth",
		.description = "Simulates 100% Combat Pressure for this term's preview.",
		.defaultValue = false, .transient = true,
		.isEnabled = [] { return kChamberDipEnabled.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kDrawDipMaxDepth{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "DrawDipMaxDepth",
		.label = "Stressed Draw/Sheathe Dip Depth",
		.description = "Maximum possible dip depth, at maximum combat pressure",
		.defaultValue = 0.65f, .min = 0.01f, .max = 1.00f,
		.isEnabled = [] { return kChamberDipEnabled.value; }, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimDrawDipEdgePlacement{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "SimDrawDipEdgePlacement",
		.label = "Simulate Edge Placement",
		.description = "Instead of the normal random roll, forces a dip to sit exactly at the "
			"margin boundary, to demonstrate it.",
		.defaultValue = false, .transient = true,
		.isEnabled = [] { return kChamberDipEnabled.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kDrawDipEdgeMargin{{
		.section = "Animation Speed Modulation", .group = "Dips and Reversals", .key = "DrawDipEdgeMargin",
		.label = "Draw/Sheathe Dip Margin",
		.description = "Keeps dips from occurring at the first and last x% of the animation's duration",
		// Max capped below 0.5 — see kChamberDipEdgeMargin's comment above; same
		// std::uniform_real_distribution(margin, 1.0-margin) call in RollDips.
		.defaultValue = 0.25f, .min = 0.01f, .max = 0.49f,
		.isEnabled = [] { return kChamberDipEnabled.value; }, .inlineWithPrevious = true,
	}};

	// Magazine reload: flat penalty, not the sigmoid ramp — see ARCHITECTURE.md#ClipSpeed. Out of
	// scope for this menu tab (not in the template) — left as plain compile-time constants.
	inline constexpr float kADSReloadSpeedPenalty = 0.25f;
	inline constexpr float kADSReloadZoomSpeedPenalty = 0.30f; // extra penalty, ramps to full at max zoom

	struct TuningParams {
		float minSpeed;
		float baseWindow;
		float weightWindowPenalty;
		float armWeightWindowPenalty;
		float moveWindowPenalty;
		float fatigueWindowPenalty;
		float armConditionWindowPenalty;
		float strengthWindowBonus;
		float crouchWindowBonus;
		float combatPressureWindowPenalty;
		float powerArmorWindowBonus;
	};

	// --- Driver ---
	void OnBeginDraw();      // AnimEventHook: BeginWeaponDraw
	void OnDrawInterrupt();  // AnimEventHook: sheathe / cancel — restore speed
	void OnBeginSheathe();   // AnimEventHook: BeginWeaponSheathe
	void OnSheatheInterrupt(); // AnimEventHook: cancel / draw — restore speed
	// Called by Tick()'s self-start detection, not event-driven — see ARCHITECTURE.md#ClipSpeed.
	void OnBeginChamber();
	void OnChamberInterrupt(); // AnimEventHook: ReloadEnd / cancel — restore speed
	bool IsChamberActive();  // AnimEventHook: guard against double-trigger

	// CasingEjectGuard: true if a casing eject should be suppressed this call — see ARCHITECTURE.md#ClipSpeed.
	bool ShouldSuppressCasingEject();

	void OnBeginReload();    // AnimEventHook: reloadStateEnter (magazine reload) — distinct from chamber
	void OnReloadInterrupt(); // AnimEventHook: ReloadEnd / cancel — restore speed
	bool IsReloadActive();   // AnimEventHook: guard against double-trigger

	void Shutdown();
	void Tick(float a_dt);   // InertiaUpdate::DoUpdate, every frame

	bool IsDrawActive();    // true while the draw Havok clip is confirmed active
	bool IsSheatheActive(); // same, for the sheathe clip

	// True while a hip idle state machine that handles "fidgetStart" is active (false in ADS and while lowered).
	// See ARCHITECTURE.md#Fidgets.
	bool IsIdleFidgetAvailable();
	// Resets the idle round-robin to a stop that has a fidgetStart transition; false if it isn't active.
	bool ResetIdleRoundRobin();

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		bool  drawActive = false;
		bool  drawFound = false;
		float drawTimer = 0.f;
		float drawDuration = -1.f;
		float drawProgress = 0.f;
		float drawSpeedMult = 1.f;

		bool  sheatheActive = false;
		bool  sheatheFound = false;
		float sheatheTimer = 0.f;
		float sheatheDuration = -1.f;
		float sheatheProgress = 0.f;
		float sheatheSpeedMult = 1.f;

		// Shared by draw and sheathe (mutually exclusive, one dip pool).
		int   drawDipCount = 0;
		float drawDipCenter[kDrawDipCapacity] = {};
		float drawDipWidth[kDrawDipCapacity]  = {};
		float drawDipDepth[kDrawDipCapacity]  = {};

		bool  chamberActive = false;
		bool  chamberFound = false;
		float chamberTimer = 0.f;
		float chamberDuration = -1.f;
		float chamberProgress = 0.f;
		float chamberSpeedMult = 1.f;
		int   chamberDipCount = 0;
		float chamberDipCenter[kChamberDipCapacity] = {};
		float chamberDipWidth[kChamberDipCapacity]  = {};
		float chamberDipDepth[kChamberDipCapacity]  = {};
		bool  chamberReversalActive = false;
		std::vector<float> chamberReversalPointProgress; // one entry per interior annotation found this cycle
		std::vector<bool>  chamberReversalPointArmed;    // parallel to the above

		bool  reloadActive = false;
		bool  reloadFound = false;
		float reloadTimer = 0.f;
		float reloadDuration = -1.f;
		float reloadProgress = 0.f;
		float reloadSpeedMult = 1.f;

		// Emerging Window bounds
		float rampWindowK = 0.1f;
		float rampMinSpeed = 0.3f; // chamber floor while chambering, else draw/sheathe floor

		// Real-time scaling variables
		float weaponWeightLerp = 0.f;
		float armArmorWeightLerp = 0.f;
		float strengthBonus = 0.f;
		float apRatio = 1.f;
		float armCondition = 1.f;
		float speedFactor = 0.f;
		bool  crouchActive = false;
		float combatPressure = 0.f;
		bool  inPowerArmor = false;

		bool  adsReloadActive = false; // ReloadADSHold::IsActive() while a reload clip is tracked
		float adsReloadSpeedMult = 1.f;
	};

	DebugData GetDebugData();
#endif
}
