#pragma once

// Weapon/armor weight cache, produces scale multipliers consumed by InertiaUpdate,
// FatigueSystem, and LookInertia. See ARCHITECTURE.md#WeightScaling.

namespace WeightScaling
{
    void Install();
    void Tick();

    // Force an immediate cache refresh — the periodic Tick only refreshes every ~60 frames.
    void ForceRefresh();

    float GetImpulseScale();

    // [0,1]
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

        float weaponWeightMin = 0.f;
        float weaponWeightMax = 0.f;
        float armArmorWeightMin = 0.f;
        float armArmorWeightMax = 0.f;
        float totalArmorWeightMin = 0.f;
        float totalArmorWeightMax = 0.f;

        float impulseWeaponPenaltyFrac_Heavy = 0.f;
        float impulseArmorPenaltyFrac_Heavy = 0.f;
    };

    DebugData GetDebugData();
#endif
}
