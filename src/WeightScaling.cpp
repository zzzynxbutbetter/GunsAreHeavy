#include "pch.h"
#include "WeightScaling.h"
#include "MathUtils.h"
#include "SharedTuning.h"
#include "SpecialScaling.h"
#include "AnimEventHook.h"

namespace
{
    using namespace MathUtils;

    static constexpr std::uint32_t kArmSlots = (1u << 4) | (1u << 5) | (1u << 12) | (1u << 13);

    static float s_weaponWeight = 0.f;
    static float s_armArmorWeight = 0.f;
    static float s_totalArmorWeight = 0.f;

    // Power-armor freeze/snapshot mechanism — see ARCHITECTURE.md#WeightScaling.
    static float s_cachedNonPATotalArmorWeight = 0.f;
    static float s_cachedNonPAArmArmorWeight = 0.f;

    static int   s_frameCounter = 0;

    static float s_cachedImpulseScale = 1.0f;

    static float s_weaponWeightLerp = 0.f;
    static float s_armArmorWeightLerp = 0.f;
    static float s_totalArmorWeightLerp = 0.f;

    float ComputeImpulseScale()
    {
        float weaponMult = 1.0f + SharedTuning::kImpulseWeaponPenaltyFrac_Heavy * s_weaponWeightLerp;
        float armorMult = 1.0f + SharedTuning::kImpulseArmorPenaltyFrac_Heavy * s_armArmorWeightLerp;

        return std::clamp(weaponMult * armorMult * SpecialScaling::GetInertiaImpulseMult(), SharedTuning::kMinScale, SharedTuning::kMaxScale);
    }

    // Excludes power-armor frame/plating pieces from the weight total (handled by the PA
    // mechanic, not this scaling); non-PA items worn alongside the frame still count.
    static RE::BGSKeyword* GetPowerArmorKeyword()
    {
        static auto* kwd = RE::TESForm::GetFormByID<RE::BGSKeyword>(0x0004D8A1);
        return kwd;
    }

    void UpdateInventoryWeights(RE::PlayerCharacter* a_player)
    {
        s_weaponWeight = 0.f;
        s_armArmorWeight = 0.f;
        s_totalArmorWeight = 0.f;

        if (!a_player || !a_player->inventoryList) return;

        const bool isWeaponDrawn = a_player->weaponState != RE::WEAPON_STATE::kSheathed;
        auto* paKeyword = GetPowerArmorKeyword();

        const RE::BSAutoReadLock l{ a_player->inventoryList->rwLock };
        for (const auto& item : a_player->inventoryList->data) {
            if (!item.object) continue;

            const bool isWeapon = item.object->Is(RE::ENUM_FORM_ID::kWEAP);
            const bool isArmor = item.object->As<RE::TESObjectARMO>() != nullptr;

            if (!isWeapon && !isArmor) continue;

            for (auto stack = item.stackData.get(); stack; stack = stack->nextStack.get()) {
                if (!stack->IsEquipped()) continue;

                float weight = 0.0f;
                if (isWeapon) {
                    auto* weap = item.object->As<RE::TESObjectWEAP>();
                    if (!weap) continue;

                    static auto* dobj = RE::BGSDefaultObjectManager::GetSingleton();
                    if (dobj) {
                        static auto* grenadeKW = dobj->GetDefaultObject<RE::BGSKeyword>(RE::DEFAULT_OBJECT::kGrenadeItemKeyword);
                        static auto* mineKW = dobj->GetDefaultObject<RE::BGSKeyword>(RE::DEFAULT_OBJECT::kMineItemKeyword);

                        if ((grenadeKW && weap->HasKeyword(grenadeKW, nullptr)) ||
                            (mineKW && weap->HasKeyword(mineKW, nullptr))) {
                            continue;
                        }
                    }

                    weight = weap->weaponData.weight;
                } else {
                    auto* armor = item.object->As<RE::TESObjectARMO>();
                    if (paKeyword && armor->HasKeyword(paKeyword, nullptr)) continue;
                    weight = armor->data.weight;
                }

                if (stack->extra) {
                    if (auto* xInst = stack->extra->GetByType<RE::ExtraInstanceData>()) {
                        if (xInst->data) {
                            if (isWeapon) {
                                auto* inst = static_cast<RE::TESObjectWEAP::InstanceData*>(xInst->data.get());
                                weight = inst->weight;
                            } else {
                                auto* inst = static_cast<RE::TESObjectARMO::InstanceData*>(xInst->data.get());
                                weight = inst->weight;
                            }
                        }
                    }
                }

                if (isWeapon) {
                    if (isWeaponDrawn) {
                        s_weaponWeight = weight;
                    }
                } else {
                    auto* armor = item.object->As<RE::TESObjectARMO>();
                    const auto* biped = armor->As<RE::BGSBipedObjectForm>();
                    const auto filledSlots = biped ? biped->GetFilledSlots() : 0u;

                    s_totalArmorWeight += weight;
                    if ((filledSlots & kArmSlots) != 0u) {
                        s_armArmorWeight += weight;
                    }
                }
            }
        }

        // See ARCHITECTURE.md#WeightScaling for the incapacitated-guard race condition this avoids.
        if (!SpecialScaling::IsInPowerArmor() && !AnimEventHook::IsIncapacitated()) {
            s_cachedNonPATotalArmorWeight = s_totalArmorWeight;
            s_cachedNonPAArmArmorWeight = s_armArmorWeight;
        } else if (SpecialScaling::IsInPowerArmor()) {
            s_totalArmorWeight = s_cachedNonPATotalArmorWeight;
            s_armArmorWeight = s_cachedNonPAArmArmorWeight;
        }
    }

    void RefreshCache()
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        UpdateInventoryWeights(player);

        s_weaponWeightLerp = InverseLerp(SharedTuning::kWeaponWeightMin, SharedTuning::kWeaponWeightMax, s_weaponWeight);
        s_armArmorWeightLerp = InverseLerp(SharedTuning::kArmArmorWeightMin, SharedTuning::kArmArmorWeightMax, s_armArmorWeight);
        s_totalArmorWeightLerp = InverseLerp(SharedTuning::kTotalArmorWeightMin, SharedTuning::kTotalArmorWeightMax, s_totalArmorWeight);

        s_cachedImpulseScale = ComputeImpulseScale();
    }
}

void WeightScaling::Install()
{
    F4SE::log::info("WeightScaling::Install - ready");
}

void WeightScaling::Tick()
{
    if (++s_frameCounter >= SharedTuning::kWeightCacheFrames) {
        s_frameCounter = 0;
        RefreshCache();
    }
}

void WeightScaling::ForceRefresh()
{
    s_frameCounter = 0;
    RefreshCache();
}

float WeightScaling::GetImpulseScale()        { return s_cachedImpulseScale; }

float WeightScaling::GetWeaponWeightLerp()     { return s_weaponWeightLerp; }
float WeightScaling::GetArmArmorWeightLerp()   { return s_armArmorWeightLerp; }
float WeightScaling::GetTotalArmorWeightLerp() { return s_totalArmorWeightLerp; }

#ifdef GUNSAREHEAVY_OVERLAY
WeightScaling::DebugData WeightScaling::GetDebugData()
{
    DebugData dd;
    dd.weaponWeight = s_weaponWeight;
    dd.armArmorWeight = s_armArmorWeight;
    dd.totalArmorWeight = s_totalArmorWeight;

    dd.weaponWeightLerp = s_weaponWeightLerp;
    dd.armArmorWeightLerp = s_armArmorWeightLerp;
    dd.totalArmorWeightLerp = s_totalArmorWeightLerp;

    dd.impulseScale = s_cachedImpulseScale;

    dd.weaponWeightMin = SharedTuning::kWeaponWeightMin;
    dd.weaponWeightMax = SharedTuning::kWeaponWeightMax;
    dd.armArmorWeightMin = SharedTuning::kArmArmorWeightMin;
    dd.armArmorWeightMax = SharedTuning::kArmArmorWeightMax;
    dd.totalArmorWeightMin = SharedTuning::kTotalArmorWeightMin;
    dd.totalArmorWeightMax = SharedTuning::kTotalArmorWeightMax;

    dd.impulseWeaponPenaltyFrac_Heavy = SharedTuning::kImpulseWeaponPenaltyFrac_Heavy;
    dd.impulseArmorPenaltyFrac_Heavy = SharedTuning::kImpulseArmorPenaltyFrac_Heavy;

    return dd;
}
#endif
