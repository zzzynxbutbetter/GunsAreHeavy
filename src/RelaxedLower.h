#pragma once

#include "MathUtils.h"
#include "TunableRegistry.h"

namespace RelaxedLower
{
    // Forward-declared (defined in RelaxedLower.cpp) so the entries below can name them.
    void SetSimulatedLowered(bool a_on);
    void EngageSimLoweringIfIdle();

    // Tuning: see ARCHITECTURE.md#RelaxedLower. Each Scaling group has its own isolation pool: while one of its
    // simulate toggles is on, the other terms in that group read neutral.

    // ---- Core ----

    // Master switch. IsGatingADS() stays hard-gated false when disabled — CameraHooks reads it to close the
    // ADS-follower tracking gate, so it must never get stuck true. Also grays out every other entry here.
    inline TunableRegistry::GAHTunable<bool> kEnabled{{
        .section = "Button-Toggled Lowering", .group = "Core", .key = "Enabled", .label = "Enabled",
        .description = "Master switch. While off the lowering never engages, and every other setting on this page (including Simulate toggles) is grayed out.",
        .defaultValue = true,
    }};

    // Acts exactly like pressing the hotkey; ends on its own when a gate (fire suppression, sprint,
    // ADS, water) clears the lowering. Raise Suppression's Simulate buttons key off this toggle.
    inline TunableRegistry::GAHTunable<bool> kSimToggleLowering{{
        .section = "Button-Toggled Lowering", .group = "Core", .key = "SimToggleLowering",
        .label = "Simulate Button-Toggled Lowering",
        .description = "Lowers or raises the weapon exactly as if pressing the bound key. Ends on "
            "its own if firing, sprinting or aiming raises the weapon.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { SetSimulatedLowered(self.value); },
    }};

    // Keyboard or mouse-button hotkey with an optional paired modifier; see HotkeyBinding.h and
    // ARCHITECTURE.md#CQBAiming. Unbound by default so a fresh install never claims a key in use.
    inline TunableRegistry::GAHTunable<int> kHotkeyCode{{
        .section = "Button-Toggled Lowering", .group = "Core", .key = "HotkeyCode",
        .label = "Toggle Lowering",
        .description = "Key or mouse button (optionally with Shift/Ctrl/Alt held) that lowers and "
            "raises the weapon. Unbound by default. Left/Right mouse cannot be bound (fire/ADS).",
        .defaultValue = -1, .min = -1,
        .max = TunableRegistry::kMouseButtonCodeBase + 4, .isKey = true,
        .pairedModifierKey = "HotkeyModifierCode",
    }};
    // Never rendered as its own row; folded into kHotkeyCode's capture button.
    inline TunableRegistry::GAHTunable<int> kHotkeyModifierCode{{
        .section = "Button-Toggled Lowering", .group = "Core", .key = "HotkeyModifierCode",
        .label = "Toggle Lowering Modifier",
        .description = "Optional modifier held together with the toggle key/button above (e.g. "
            "Ctrl+T instead of just T). Either physical side (Left or Right Shift/Ctrl/Alt) counts.",
        .defaultValue = TunableRegistry::kModifierNone,
        .min = TunableRegistry::kModifierNone, .max = TunableRegistry::kModifierAltVk,
        .isModifier = true,
    }};

    // Was hardcoded as 1.5 inside GetStiffnessAndDamping().
    inline TunableRegistry::GAHTunable<float> kWeaponWeightCurveExp{{
        .section = "Button-Toggled Lowering", .group = "Core", .key = "WeaponWeightCurveExp",
        .label = "Weapon Weight Curve Exponent",
        .description = "Exponent to apply to the weapon weight penalty on the springs below. >1 "
            "means moderate weapon weights affect the stiffness more",
        .defaultValue = 1.5f, .min = 0.01f, .max = 5.0f,
        .hardMin = 0.0f, // pow(0, negative) = Inf when the weapon lerp is 0
    }};

    // Pose-lock spring's combined trans+rot speed, NOT s_lowerVelocity — do NOT re-merge with
    // CrouchLower/SpeedLower's own knob. See ARCHITECTURE.md#FidgetSound.
    inline TunableRegistry::GAHTunable<float> kFidgetSettleSpeedThreshold{{
        .section = "Button-Toggled Lowering", .group = "Core", .key = "FidgetSettleSpeedThreshold",
        .label = "Fidget Threshold",
        .description = "Speed threshold of the pose-locking spring at which a fidget animation is "
            "triggered while the weapon settles",
        .defaultValue = 0.15f, .min = 0.01f, .max = 1.0f,
    }};

    // ---- Lowering Spring (GunDown) ----

    inline TunableRegistry::GAHTunable<float> kLower_BaseK{{
        .section = "Button-Toggled Lowering", .group = "Lowering Spring", .key = "Lower_BaseK",
        .label = "Spring Stiffness",
        .description = "Base stiffness K for the spring used while lowering the weapon, before scaling",
        .defaultValue = 90.0f, .min = 1.0f, .max = 1000.0f,
        .hardMin = 0.0f, // negative K feeds sqrt() in the damping-C formula — see ARCHITECTURE.md#TunableRegistry
    }};
    inline TunableRegistry::GAHTunable<float> kLower_DampingRatio{{
        .section = "Button-Toggled Lowering", .group = "Lowering Spring", .key = "Lower_DampingRatio",
        .label = "Spring Damping Zeta",
        .description = "Damping ratio zeta for the spring used while lowering the weapon",
        .defaultValue = 1.2f, .min = 0.01f, .max = 2.0f,
        .hardMin = 0.0f, // negative zeta injects energy every step instead of removing it
    }};

    // ---- Lowering Scaling. Each simulate toggle also starts a simulated lowering if none is running. ----

    inline TunableRegistry::GAHTunable<bool> kSimLowerWeaponWeight{{
        .section = "Button-Toggled Lowering", .group = "Lowering Scaling", .key = "SimLowerWeaponWeight",
        .label = "Simulate Weapon Weight Penalty",
        .description = "Simulates maximum equipped weapon weight for this penalty's preview.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { if (self.value) EngageSimLoweringIfIdle(); },
    }};
    inline TunableRegistry::GAHTunable<float> kLower_WeightPenaltyFrac{{
        .section = "Button-Toggled Lowering", .group = "Lowering Scaling", .key = "Lower_WeightPenaltyFrac",
        .label = "Weapon Weight Penalty",
        .description = "Percentage of stiffness reduction at maximum equipped weapon weight",
        .defaultValue = 0.20f, .min = 0.01f, .max = 1.0f,
        .hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
        .inlineWithPrevious = true,
    }};

    inline TunableRegistry::GAHTunable<bool> kSimLowerArmArmorWeight{{
        .section = "Button-Toggled Lowering", .group = "Lowering Scaling", .key = "SimLowerArmArmorWeight",
        .label = "Simulate Arm Armor Weight Penalty",
        .description = "Simulates maximum equipped arm armor weight for this penalty's preview.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { if (self.value) EngageSimLoweringIfIdle(); },
    }};
    inline TunableRegistry::GAHTunable<float> kLower_ArmArmorWeightPenaltyFrac{{
        .section = "Button-Toggled Lowering", .group = "Lowering Scaling", .key = "Lower_ArmArmorWeightPenaltyFrac",
        .label = "Arm Armor Weight Penalty",
        .description = "Percentage of stiffness reduction at maximum equipped arm armor weight",
        .defaultValue = 0.08f, .min = 0.01f, .max = 1.0f,
        .hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
        .inlineWithPrevious = true,
    }};

    inline TunableRegistry::GAHTunable<bool> kSimLowerFatigue{{
        .section = "Button-Toggled Lowering", .group = "Lowering Scaling", .key = "SimLowerFatigue",
        .label = "Simulate Fatigue Penalty",
        .description = "Simulates 0 AP for this penalty's preview.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { if (self.value) EngageSimLoweringIfIdle(); },
    }};
    inline TunableRegistry::GAHTunable<float> kLower_FatiguePenaltyFrac{{
        .section = "Button-Toggled Lowering", .group = "Lowering Scaling", .key = "Lower_FatiguePenaltyFrac",
        .label = "Fatigue Penalty",
        .description = "Percentage of stiffness reduction at 0 AP",
        .defaultValue = 0.50f, .min = 0.01f, .max = 1.0f,
        .hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
        .inlineWithPrevious = true,
    }};

    inline TunableRegistry::GAHTunable<bool> kSimLowerStr{{
        .section = "Button-Toggled Lowering", .group = "Lowering Scaling", .key = "SimLowerStr",
        .label = "Simulate Strength Bonus",
        .description = "Simulates 10 Strength for this bonus's preview.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { if (self.value) EngageSimLoweringIfIdle(); },
    }};
    inline TunableRegistry::GAHTunable<float> kLower_StrBonusFrac{{
        .section = "Button-Toggled Lowering", .group = "Lowering Scaling", .key = "Lower_StrBonusFrac",
        .label = "Strength Bonus",
        .description = "Percentage of stiffness increase at 10 Strength",
        .defaultValue = 0.40f, .min = 0.01f, .max = 1.0f,
        .hardMin = -1.0f, // feeds an unguarded (1 + frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
        .inlineWithPrevious = true,
    }};

    inline TunableRegistry::GAHTunable<bool> kSimLowerMove{{
        .section = "Button-Toggled Lowering", .group = "Lowering Scaling", .key = "SimLowerMove",
        .label = "Simulate Movement Speed Penalty",
        .description = "Simulates maximum move speed for this penalty's preview.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { if (self.value) EngageSimLoweringIfIdle(); },
    }};
    inline TunableRegistry::GAHTunable<float> kLower_MovePenaltyFrac{{
        .section = "Button-Toggled Lowering", .group = "Lowering Scaling", .key = "Lower_MovePenaltyFrac",
        .label = "Movement Speed Penalty",
        .description = "Percentage of stiffness reduction at maximum move speed",
        .defaultValue = 0.35f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
    }};

    inline TunableRegistry::GAHTunable<bool> kSimLowerCrouch{{
        .section = "Button-Toggled Lowering", .group = "Lowering Scaling", .key = "SimLowerCrouch",
        .label = "Simulate Crouch Bonus",
        .description = "Simulates fully crouched for this bonus's preview.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { if (self.value) EngageSimLoweringIfIdle(); },
    }};
    inline TunableRegistry::GAHTunable<float> kLower_CrouchBonusFrac{{
        .section = "Button-Toggled Lowering", .group = "Lowering Scaling", .key = "Lower_CrouchBonusFrac",
        .label = "Crouch Bonus",
        .description = "Percentage of stiffness increase while crouched",
        .defaultValue = 0.25f, .min = 0.01f, .max = 1.0f,
        .hardMin = -1.0f, // feeds an unguarded (1 + frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
        .inlineWithPrevious = true,
    }};

    inline TunableRegistry::GAHTunable<bool> kSimLowerPowerArmor{{
        .section = "Button-Toggled Lowering", .group = "Lowering Scaling", .key = "SimLowerPowerArmor",
        .label = "Simulate Power Armor Bonus",
        .description = "Simulates power armor for this bonus's preview.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { if (self.value) EngageSimLoweringIfIdle(); },
    }};
    inline TunableRegistry::GAHTunable<float> kLower_PowerArmorBonusFrac{{
        .section = "Button-Toggled Lowering", .group = "Lowering Scaling", .key = "Lower_PowerArmorBonusFrac",
        .label = "Power Armor Bonus",
        .description = "Percentage of stiffness increase while using power armor",
        .defaultValue = 0.55f, .min = 0.01f, .max = 1.0f,
        .hardMin = -1.0f, // feeds an unguarded (1 + frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
        .inlineWithPrevious = true,
    }};

    inline TunableRegistry::GAHTunable<bool> kSimLowerArmCondition{{
        .section = "Button-Toggled Lowering", .group = "Lowering Scaling", .key = "SimLowerArmCondition",
        .label = "Simulate Arm Limb Condition Penalty",
        .description = "Simulates both arms fully crippled for this penalty's preview.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { if (self.value) EngageSimLoweringIfIdle(); },
    }};
    inline TunableRegistry::GAHTunable<float> kLower_ArmConditionPenaltyFrac{{
        .section = "Button-Toggled Lowering", .group = "Lowering Scaling", .key = "Lower_ArmConditionPenaltyFrac",
        .label = "Arm Limb Condition Penalty",
        .description = "Percentage of stiffness reduction when both arms are crippled",
        .defaultValue = 0.60f, .min = 0.01f, .max = 1.0f,
        .hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
        .inlineWithPrevious = true,
    }};

    inline TunableRegistry::GAHTunable<bool> kSimLowerCombatPressure{{
        .section = "Button-Toggled Lowering", .group = "Lowering Scaling", .key = "SimLowerCombatPressure",
        .label = "Simulate Combat Pressure Penalty",
        .description = "Simulates 100% Combat Pressure for this penalty's preview.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { if (self.value) EngageSimLoweringIfIdle(); },
    }};
    inline TunableRegistry::GAHTunable<float> kLower_CombatPressurePenaltyFrac{{
        .section = "Button-Toggled Lowering", .group = "Lowering Scaling", .key = "Lower_CombatPressurePenaltyFrac",
        .label = "Combat Pressure Penalty",
        .description = "Percentage of stiffness reduction at 100% Combat Pressure, so the weapon is "
            "reluctant to lower under fire",
        .defaultValue = 0.70f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
    }};

    // ---- Raising Spring (GunUp) ----

    inline TunableRegistry::GAHTunable<float> kRaise_BaseK{{
        .section = "Button-Toggled Lowering", .group = "Raising Spring", .key = "Raise_BaseK",
        .label = "Spring Stiffness",
        .description = "Base stiffness K for the spring used while raising the weapon back up, before scaling",
        .defaultValue = 60.0f, .min = 1.0f, .max = 1000.0f,
        .hardMin = 0.0f, // negative K feeds sqrt() in the damping-C formula
    }};
    inline TunableRegistry::GAHTunable<float> kRaise_DampingRatio{{
        .section = "Button-Toggled Lowering", .group = "Raising Spring", .key = "Raise_DampingRatio",
        .label = "Spring Damping Zeta",
        .description = "Damping ratio zeta for the spring used while raising the weapon",
        .defaultValue = 1.2f, .min = 0.01f, .max = 2.0f,
        .hardMin = 0.0f, // negative zeta injects energy every step instead of removing it
    }};

    // ---- Raising Scaling. These isolate the scaling for the raise that happens when the lowering
    // simulation is turned off, so they do NOT start a lowering themselves. ----

    inline TunableRegistry::GAHTunable<bool> kSimRaiseWeaponWeight{{
        .section = "Button-Toggled Lowering", .group = "Raising Scaling", .key = "SimRaiseWeaponWeight",
        .label = "Simulate Weapon Weight Penalty",
        .description = "Simulates maximum equipped weapon weight for this penalty's preview.",
        .defaultValue = false, .transient = true,
    }};
    inline TunableRegistry::GAHTunable<float> kRaise_WeightPenaltyFrac{{
        .section = "Button-Toggled Lowering", .group = "Raising Scaling", .key = "Raise_WeightPenaltyFrac",
        .label = "Weapon Weight Penalty",
        .description = "Percentage of stiffness reduction at maximum equipped weapon weight",
        .defaultValue = 0.40f, .min = 0.01f, .max = 1.0f,
        .hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier
        .inlineWithPrevious = true,
    }};

    inline TunableRegistry::GAHTunable<bool> kSimRaiseArmArmorWeight{{
        .section = "Button-Toggled Lowering", .group = "Raising Scaling", .key = "SimRaiseArmArmorWeight",
        .label = "Simulate Arm Armor Weight Penalty",
        .description = "Simulates maximum equipped arm armor weight for this penalty's preview.",
        .defaultValue = false, .transient = true,
    }};
    inline TunableRegistry::GAHTunable<float> kRaise_ArmArmorWeightPenaltyFrac{{
        .section = "Button-Toggled Lowering", .group = "Raising Scaling", .key = "Raise_ArmArmorWeightPenaltyFrac",
        .label = "Arm Armor Weight Penalty",
        .description = "Percentage of stiffness reduction at maximum equipped arm armor weight",
        .defaultValue = 0.20f, .min = 0.01f, .max = 1.0f,
        .hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier
        .inlineWithPrevious = true,
    }};

    inline TunableRegistry::GAHTunable<bool> kSimRaiseFatigue{{
        .section = "Button-Toggled Lowering", .group = "Raising Scaling", .key = "SimRaiseFatigue",
        .label = "Simulate Fatigue Penalty",
        .description = "Simulates 0 AP for this penalty's preview.",
        .defaultValue = false, .transient = true,
    }};
    inline TunableRegistry::GAHTunable<float> kRaise_FatiguePenaltyFrac{{
        .section = "Button-Toggled Lowering", .group = "Raising Scaling", .key = "Raise_FatiguePenaltyFrac",
        .label = "Fatigue Penalty",
        .description = "Percentage of stiffness reduction at 0 AP",
        .defaultValue = 0.70f, .min = 0.01f, .max = 1.0f,
        .hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier
        .inlineWithPrevious = true,
    }};

    inline TunableRegistry::GAHTunable<bool> kSimRaiseStr{{
        .section = "Button-Toggled Lowering", .group = "Raising Scaling", .key = "SimRaiseStr",
        .label = "Simulate Strength Bonus",
        .description = "Simulates 10 Strength for this bonus's preview.",
        .defaultValue = false, .transient = true,
    }};
    inline TunableRegistry::GAHTunable<float> kRaise_StrBonusFrac{{
        .section = "Button-Toggled Lowering", .group = "Raising Scaling", .key = "Raise_StrBonusFrac",
        .label = "Strength Bonus",
        .description = "Percentage of stiffness increase at 10 Strength",
        .defaultValue = 0.30f, .min = 0.01f, .max = 1.0f,
        .hardMin = -1.0f, // feeds an unguarded (1 + frac*x) K multiplier
        .inlineWithPrevious = true,
    }};

    inline TunableRegistry::GAHTunable<bool> kSimRaiseMove{{
        .section = "Button-Toggled Lowering", .group = "Raising Scaling", .key = "SimRaiseMove",
        .label = "Simulate Movement Speed Penalty",
        .description = "Simulates maximum move speed for this penalty's preview.",
        .defaultValue = false, .transient = true,
    }};
    inline TunableRegistry::GAHTunable<float> kRaise_MovePenaltyFrac{{
        .section = "Button-Toggled Lowering", .group = "Raising Scaling", .key = "Raise_MovePenaltyFrac",
        .label = "Movement Speed Penalty",
        .description = "Percentage of stiffness reduction at maximum move speed",
        .defaultValue = 0.40f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
    }};

    inline TunableRegistry::GAHTunable<bool> kSimRaiseCrouch{{
        .section = "Button-Toggled Lowering", .group = "Raising Scaling", .key = "SimRaiseCrouch",
        .label = "Simulate Crouch Bonus",
        .description = "Simulates fully crouched for this bonus's preview.",
        .defaultValue = false, .transient = true,
    }};
    inline TunableRegistry::GAHTunable<float> kRaise_CrouchBonusFrac{{
        .section = "Button-Toggled Lowering", .group = "Raising Scaling", .key = "Raise_CrouchBonusFrac",
        .label = "Crouch Bonus",
        .description = "Percentage of stiffness increase while crouched",
        .defaultValue = 0.25f, .min = 0.01f, .max = 1.0f,
        .hardMin = -1.0f, // feeds an unguarded (1 + frac*x) K multiplier
        .inlineWithPrevious = true,
    }};

    inline TunableRegistry::GAHTunable<bool> kSimRaisePowerArmor{{
        .section = "Button-Toggled Lowering", .group = "Raising Scaling", .key = "SimRaisePowerArmor",
        .label = "Simulate Power Armor Bonus",
        .description = "Simulates power armor for this bonus's preview.",
        .defaultValue = false, .transient = true,
    }};
    inline TunableRegistry::GAHTunable<float> kRaise_PowerArmorBonusFrac{{
        .section = "Button-Toggled Lowering", .group = "Raising Scaling", .key = "Raise_PowerArmorBonusFrac",
        .label = "Power Armor Bonus",
        .description = "Percentage of stiffness increase while using power armor",
        .defaultValue = 0.50f, .min = 0.01f, .max = 1.0f,
        .hardMin = -1.0f, // feeds an unguarded (1 + frac*x) K multiplier
        .inlineWithPrevious = true,
    }};

    inline TunableRegistry::GAHTunable<bool> kSimRaiseArmCondition{{
        .section = "Button-Toggled Lowering", .group = "Raising Scaling", .key = "SimRaiseArmCondition",
        .label = "Simulate Arm Limb Condition Penalty",
        .description = "Simulates both arms fully crippled for this penalty's preview.",
        .defaultValue = false, .transient = true,
    }};
    inline TunableRegistry::GAHTunable<float> kRaise_ArmConditionPenaltyFrac{{
        .section = "Button-Toggled Lowering", .group = "Raising Scaling", .key = "Raise_ArmConditionPenaltyFrac",
        .label = "Arm Limb Condition Penalty",
        .description = "Percentage of stiffness reduction when both arms are crippled",
        .defaultValue = 0.80f, .min = 0.01f, .max = 1.0f,
        .hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier
        .inlineWithPrevious = true,
    }};

    inline TunableRegistry::GAHTunable<bool> kSimRaiseCombatPressure{{
        .section = "Button-Toggled Lowering", .group = "Raising Scaling", .key = "SimRaiseCombatPressure",
        .label = "Simulate Combat Pressure Bonus",
        .description = "Simulates 100% Combat Pressure for this bonus's preview.",
        .defaultValue = false, .transient = true,
    }};
    inline TunableRegistry::GAHTunable<float> kRaise_CombatPressureBonusFrac{{
        .section = "Button-Toggled Lowering", .group = "Raising Scaling", .key = "Raise_CombatPressureBonusFrac",
        .label = "Combat Pressure Bonus",
        .description = "Percentage of stiffness increase at 100% Combat Pressure, so the weapon "
            "snaps back up when danger is near",
        .defaultValue = 0.90f, .min = 0.01f, .max = 1.0f,
        .hardMin = -1.0f, // feeds an unguarded (1 + frac*x) K multiplier
        .inlineWithPrevious = true,
    }};

    // ---- Pose Tracking ----

    // hardMax: IsGatingADS() keeps the ADS-follower tracking gate closed this long after every toggle — a typed
    // huge value would stop ADS pose tracking for that long.
    inline TunableRegistry::GAHTunable<float> kTransitionDuration{{
        .section = "Button-Toggled Lowering", .group = "Pose Tracking", .key = "TransitionDuration",
        .label = "Transition Duration",
        .description = "Seconds after lowering or raising during which the pose change is tracked "
            "and the aim-down-sights pose tracking is paused",
        .defaultValue = 0.4f, .min = 0.01f, .max = 5.0f, .hardMin = 0.0f, .hardMax = 10.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kPoseSpring_MaxTransLen{{
        .section = "Button-Toggled Lowering", .group = "Pose Tracking", .key = "PoseSpring_MaxTransLen",
        .label = "Maximum Pose Translation",
        .description = "Maximum units the pose-locking spring may offset the weapon, so the pose "
            "can't clip through the camera",
        .defaultValue = 20.0f, .min = 1.0f, .max = 50.0f,
        .hardMin = 0.0f, // ClampLen bound — a negative value inverts it
    }};
    // Authored in degrees, converted with DegToRad at the use site (same as JumpImpulse::kMaxRotDeg).
    inline TunableRegistry::GAHTunable<float> kPoseSpring_MaxRotLenDeg{{
        .section = "Button-Toggled Lowering", .group = "Pose Tracking", .key = "PoseSpring_MaxRotLenDeg",
        .label = "Maximum Pose Rotation",
        .description = "Maximum degrees the pose-locking spring may rotate the weapon, so the pose "
            "can't clip through the camera",
        .defaultValue = 180.0f, .min = 1.0f, .max = 180.0f,
        .hardMin = 0.0f, // ClampLen bound — a negative value inverts it
    }};

    void Install();
    void Tick(float dt);
    void Toggle();
    void Reset();

    bool IsActive() noexcept;
    bool IsGatingADS() noexcept;
    // True only during the brief spring transition itself, not IsActive()'s raw toggle state.
    bool IsTransitioning() noexcept;
    float GetLowerFactor() noexcept;

    void Update(const RE::NiPoint3& relPosScreen, const RE::NiMatrix3& relRotMatrix, float dt, const RE::NiPoint3& a_stanceDeltaScreen);
    void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate);

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		bool  active = false;
		float lowerFactor = 0.f;
		float lowerVelocity = 0.f;
		float transitionTimer = 0.f;
		bool  lowering = false;
		bool  raising = false;

		// Spring Offsets
		RE::NiPoint3 transOffset{ 0.f, 0.f, 0.f };
		RE::NiPoint3 transVelocity{ 0.f, 0.f, 0.f };
		RE::NiPoint3 rotOffset{ 0.f, 0.f, 0.f };
		RE::NiPoint3 rotVelocity{ 0.f, 0.f, 0.f };

		// Live Spring Coefficients
		float stiffnessK = 0.f;
		float dampingC = 0.f;

		// Multipliers breakdown
		float weightMult = 1.f;
		float statMult = 1.f;
		float fatigueMult = 1.f;
		float armCondMult = 1.f;
		float moveMult = 1.f;
		float crouchMult = 1.f;
		float powerArmorMult = 1.f;
		float combatPressureMult = 1.f;

		// Live clamp bounds (ClampLen targets in Tick) — exposed so the overlay's deflection bars
		// scale against the real clamps instead of an arbitrary/hardcoded display range.
		float maxTransLen = 0.f;
		float maxRotLen   = 0.f; // radians

		// Settle fidget (driven by the pose-lock spring's speed — see kFidgetSettleSpeedThreshold)
		float fidgetSpeed = 0.f;
		bool  fidgetWasMoving = false;
	};

	DebugData GetDebugData();
#endif
}
