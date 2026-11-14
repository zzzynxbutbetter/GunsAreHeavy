#pragma once

#include "TunableRegistry.h"

// SharedTuning: settings of the shared providers (MovementScaling, WeightScaling, SpecialScaling) and the fidget chance.
// See ARCHITECTURE.md#SharedTuning for what belongs here versus in per-feature headers.

namespace SharedTuning
{
    // Weight min/max pairs can't cross; defined in WeightScaling.cpp.
    void ClampWeaponWeights(bool a_minChanged);
    void ClampArmArmorWeights(bool a_minChanged);
    void ClampTotalArmorWeights(bool a_minChanged);

    // ---- Internal: cache cadences, the game's SPECIAL cap and safety floors/clamps stay hardcoded ----
    inline constexpr int   kWeightCacheFrames = 60;   // frames between periodic weight-cache refresh
    inline constexpr float kMinScale = 0.1f;          // lower safety clamp on weight output scales
    inline constexpr float kMaxScale = 4.0f;          // upper safety clamp on weight output scales
    inline constexpr float kMaxStatLevel = 10.0f;     // the game's SPECIAL cap / curve top
    inline constexpr int   kStatCacheFrames = 60;     // frames between SPECIAL stat-cache refresh
    inline constexpr float kStatMinMultFloor = 0.10f; // floor applied to every cached SPECIAL mult

    // ---- Movement ----

    inline TunableRegistry::GAHTunable<float> kRefSpeed{{
        .section = "Shared Settings", .group = "Movement", .key = "RefSpeed",
        .label = "Reference Run Speed",
        .description = "Movement speed in game units per second that counts as 100% for every speed-based effect "
            "(fatigue, flinch, recoil, speed-based lowering and so on). Lower values make those effects reach "
            "full strength at slower speeds",
        .defaultValue = 375.0f, .min = 100.0f, .max = 1000.0f,
        .hardMin = 1.0f, // divisor of every speed/strafe factor
    }};
    inline TunableRegistry::GAHTunable<float> kMovingThreshold{{
        .section = "Shared Settings", .group = "Movement", .key = "MovingThreshold",
        .label = "Standing Still Threshold",
        .description = "Movement speed in game units per second below which the player counts as standing still",
        .defaultValue = 10.0f, .min = 1.0f, .max = 100.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kCrouchBlendSpeed{{
        .section = "Shared Settings", .group = "Movement", .key = "CrouchBlendSpeed",
        .label = "Crouch Blend Speed",
        .description = "How quickly the crouch amount eases in and out when crouching or standing up, for every "
            "effect that scales with crouching. Higher is snappier",
        .defaultValue = 6.0f, .min = 0.5f, .max = 30.0f,
        .hardMin = 0.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kSmoothedSpeedRate{{
        .section = "Shared Settings", .group = "Movement", .key = "SmoothedSpeedRate",
        .label = "Smoothed Speed Rate",
        .description = "How quickly the smoothed movement speed follows the real speed, for the effects that use "
            "the smoothed value instead of the instant one. Lower values react more slowly",
        .defaultValue = 3.0f, .min = 0.5f, .max = 30.0f,
        .hardMin = 0.0f,
    }};

    // ---- Weight ----

    inline TunableRegistry::GAHTunable<float> kWeaponWeightMin{{
        .section = "Shared Settings", .group = "Weight", .key = "WeaponWeightMin",
        .label = "Weapon Weight Minimum",
        .description = "Equipped weapon weight at or below which weapon weight penalties and bonuses are zero. "
            "Can't exceed the maximum",
        .defaultValue = 0.0f, .min = 0.0f, .max = 100.0f,
        .onChanged = [](TunableRegistry::GAHTunable<float>&) { ClampWeaponWeights(true); },
    }};
    inline TunableRegistry::GAHTunable<float> kWeaponWeightMax{{
        .section = "Shared Settings", .group = "Weight", .key = "WeaponWeightMax",
        .label = "Weapon Weight Maximum",
        .description = "Equipped weapon weight at or above which weapon weight penalties and bonuses are at full "
            "strength. Can't go below the minimum",
        .defaultValue = 60.0f, .min = 1.0f, .max = 200.0f,
        .onChanged = [](TunableRegistry::GAHTunable<float>&) { ClampWeaponWeights(false); },
    }};
    inline TunableRegistry::GAHTunable<float> kArmArmorWeightMin{{
        .section = "Shared Settings", .group = "Weight", .key = "ArmArmorWeightMin",
        .label = "Arm Armor Weight Minimum",
        .description = "Combined weight of the equipped arm armor at or below which arm armor weight penalties "
            "and bonuses are zero. Can't exceed the maximum",
        .defaultValue = 0.0f, .min = 0.0f, .max = 50.0f,
        .onChanged = [](TunableRegistry::GAHTunable<float>&) { ClampArmArmorWeights(true); },
    }};
    inline TunableRegistry::GAHTunable<float> kArmArmorWeightMax{{
        .section = "Shared Settings", .group = "Weight", .key = "ArmArmorWeightMax",
        .label = "Arm Armor Weight Maximum",
        .description = "Combined weight of the equipped arm armor at or above which arm armor weight penalties "
            "and bonuses are at full strength. Can't go below the minimum",
        .defaultValue = 30.0f, .min = 1.0f, .max = 100.0f,
        .onChanged = [](TunableRegistry::GAHTunable<float>&) { ClampArmArmorWeights(false); },
    }};
    inline TunableRegistry::GAHTunable<float> kTotalArmorWeightMin{{
        .section = "Shared Settings", .group = "Weight", .key = "TotalArmorWeightMin",
        .label = "Total Armor Weight Minimum",
        .description = "Combined weight of all equipped armor at or below which total armor weight penalties and "
            "bonuses are zero. Can't exceed the maximum",
        .defaultValue = 0.0f, .min = 0.0f, .max = 100.0f,
        .onChanged = [](TunableRegistry::GAHTunable<float>&) { ClampTotalArmorWeights(true); },
    }};
    inline TunableRegistry::GAHTunable<float> kTotalArmorWeightMax{{
        .section = "Shared Settings", .group = "Weight", .key = "TotalArmorWeightMax",
        .label = "Total Armor Weight Maximum",
        .description = "Combined weight of all equipped armor at or above which total armor weight penalties and "
            "bonuses are at full strength. Can't go below the minimum",
        .defaultValue = 100.0f, .min = 1.0f, .max = 300.0f,
        .onChanged = [](TunableRegistry::GAHTunable<float>&) { ClampTotalArmorWeights(false); },
    }};

    // ---- SPECIAL ----

    inline TunableRegistry::GAHTunable<float> kGlobalStatCurveExp{{
        .section = "Shared Settings", .group = "SPECIAL", .key = "GlobalStatCurveExp",
        .label = "Stat Curve Exponent",
        .description = "Shapes how a SPECIAL level turns into bonus strength for every SPECIAL-based effect. "
            "Below 1 gives diminishing returns (the first levels matter most), above 1 gives accelerating "
            "returns, 1 is linear",
        .defaultValue = 0.75f, .min = 0.25f, .max = 3.0f,
        .hardMin = 0.05f, // pow(0, negative) is infinite
    }};
    inline TunableRegistry::GAHTunable<float> kAgiLoweringBonusFrac_Max{{
        .section = "Shared Settings", .group = "SPECIAL", .key = "AgiLoweringBonusFrac_Max",
        .label = "Agility Lowering Bonus",
        .description = "Percentage of unwanted weapon lowering removed at 10 Agility, for Crouch-based Lowering, "
            "Speed-based Lowering and Strafe Roll",
        .defaultValue = 0.30f, .min = 0.0f, .max = 1.0f,
    }};

    // ---- Zoom ----

    // Only ClipSpeed's ADS reload penalty reads this, whose own constants aren't exposed (ARCHITECTURE.md#SharedTuning).
    inline TunableRegistry::GAHTunable<float> kMaxZoomMagnification{{
        .section = "Shared Settings", .group = "Zoom", .key = "MaxZoomMagnification",
        .label = "Maximum Zoom Magnification",
        .description = "Scope magnification that counts as fully zoomed for the zoom-scaled ADS reload penalty "
            "in Animation Speed Modulation. Anything above it counts as full",
        .defaultValue = 12.0f, .min = 1.5f, .max = 30.0f,
        .hardMin = 1.01f, // (mag - 1) / (max - 1) divides by this
    }};

    // ---- Fidget ----

    inline TunableRegistry::GAHTunable<float> kFidgetChance{{
        .section = "Shared Settings", .group = "Fidget", .key = "FidgetChance",
        .label = "Fidget Chance",
        .description = "Chance that a fidget animation plays each time one of the settle triggers fires. 0 stops "
            "settle fidgets entirely, 1 plays every one. The lowering and raising fidgets are not affected",
        .defaultValue = 0.35f, .min = 0.0f, .max = 1.0f,
    }};
}
