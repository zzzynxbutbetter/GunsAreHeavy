#pragma once

// ============================================================
//  WeightScaling — weapon/armor weight + SPECIAL value cache,
//  produces scale multipliers consumed by InertiaUpdate, FatigueSystem, and LookInertia.
//
//  Reads:
//  - Equipped Weapon Weight
//  - Equipped Arm Armor Weight (left/right arms)
//  - Equipped Total Armor Weight (all slots)
//
//  Outputs:
//  - Impulse Scale: Weapon + Arms → recoil/sway magnitude
//  - Drain Scale: Weapon + Total → AP drain rate
// ============================================================

namespace WeightScaling
{
    void Install();
    void Tick();

    // Force an immediate cache refresh (the periodic Tick only refreshes every
    // ~60 frames, which is stale at the instant a weapon is drawn).
    void ForceRefresh();

    // GetDrainScale moved to FatigueSystem::GetDrainScale (FatigueSystem is the only consumer).
    float GetImpulseScale();
    // GetFlinchImpulseScale moved to Flinch::GetFlinchImpulseScale (Flinch is the only consumer).

    // --- Raw Weight Lerps [0.0, 1.0] ---
    float GetWeaponWeightLerp();
    float GetArmArmorWeightLerp();
    float GetTotalArmorWeightLerp();

#ifdef GUNSAREHEAVY_OVERLAY
    struct DebugData {
        float weaponWeight = 0.f;
        float armArmorWeight = 0.f;
        float totalArmorWeight = 0.f;
        
        float weaponWeightLerp = 0.f;
        float armArmorWeightLerp = 0.f;
        float totalArmorWeightLerp = 0.f;
        
        float impulseScale = 0.f;

        // Ranges
        float weaponWeightMin = 0.f;
        float weaponWeightMax = 0.f;
        float armArmorWeightMin = 0.f;
        float armArmorWeightMax = 0.f;
        float totalArmorWeightMin = 0.f;
        float totalArmorWeightMax = 0.f;
        
        // Penalty/bonus fractions at max weight
        float impulseWeaponPenaltyFrac_Heavy = 0.f;
        float impulseArmorPenaltyFrac_Heavy = 0.f;
    };

    DebugData GetDebugData();
#endif
}
