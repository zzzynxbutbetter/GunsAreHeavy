#include "pch.h"
#include "AttachmentScaling.h"
#include "SharedTuning.h"
#include <algorithm>

namespace
{
    static int s_frameCounter = 0;

    static float s_recoilImpulseScale = 1.0f;
    static float s_recoilAccumScale = 1.0f;

#ifdef GUNSAREHEAVY_OVERLAY
    static float s_baseMaxDegPerShot = 0.f;
    static float s_instMaxDegPerShot = 0.f;
    static float s_baseMinDegPerShot = 0.f;
    static float s_instMinDegPerShot = 0.f;
    static std::uint32_t s_baseShotsForRunaway = 0;
    static std::uint32_t s_instShotsForRunaway = 0;
#endif

    void RefreshCache()
    {
        float recoilImpulseScale = 1.0f;
        float recoilAccumScale = 1.0f;

#ifdef GUNSAREHEAVY_OVERLAY
        float baseMax = 0.f, instMax = 0.f, baseMin = 0.f, instMin = 0.f;
        std::uint32_t baseRunaway = 0, instRunaway = 0;
#endif

        auto* player = RE::PlayerCharacter::GetSingleton();
        if (AttachmentScaling::kEnabled && player && player->currentProcess && player->currentProcess->middleHigh) {
            for (const auto& equip : player->currentProcess->middleHigh->equippedItems) {
                if (equip.item.object && equip.item.object->IsWeapon()) {
                    auto* weapon = static_cast<RE::TESObjectWEAP*>(equip.item.object);
                    auto* instData = static_cast<RE::TESObjectWEAP::InstanceData*>(equip.item.instanceData.get());

                    auto* baseAim = weapon->weaponData.aimModel;
                    auto* instAim = instData ? instData->aimModel : nullptr;

                    if (baseAim && instAim) {
                        const float baseMaxDegPerShot = baseAim->aimModelData.aimModelRecoilMaxDegPerShot;
                        const float baseMinDegPerShot = baseAim->aimModelData.aimModelRecoilMinDegPerShot;
                        const float instMaxDegPerShot = instAim->aimModelData.aimModelRecoilMaxDegPerShot;
                        const float instMinDegPerShot = instAim->aimModelData.aimModelRecoilMinDegPerShot;

                        // Order the Min/Max pair before the clamps below: std::clamp needs lo <= hi, and a crossed pair from the
                        // menu would misbehave. See ARCHITECTURE.md#AttachmentScaling.
                        const float scaleLo = std::min(
                            static_cast<float>(AttachmentScaling::kAttachmentScaleMin),
                            static_cast<float>(AttachmentScaling::kAttachmentScaleMax));
                        const float scaleHi = std::max(
                            static_cast<float>(AttachmentScaling::kAttachmentScaleMin),
                            static_cast<float>(AttachmentScaling::kAttachmentScaleMax));

                        const float maxRatio = baseMaxDegPerShot > 0.f ? instMaxDegPerShot / baseMaxDegPerShot : 1.0f;
                        const float minRatio = baseMinDegPerShot > 0.f ? instMinDegPerShot / baseMinDegPerShot : 1.0f;
                        recoilImpulseScale = std::clamp((maxRatio + minRatio) * 0.5f, scaleLo, scaleHi);

                        const std::uint32_t baseShotsForRunaway = baseAim->aimModelData.aimModelRecoilShotsForRunaway;
                        const std::uint32_t instShotsForRunaway = instAim->aimModelData.aimModelRecoilShotsForRunaway;

                        const float runawayDelta = static_cast<float>(instShotsForRunaway) - static_cast<float>(baseShotsForRunaway);
                        const float denom = std::max(0.1f, 1.0f + AttachmentScaling::kRunawayAccumScaleFrac * runawayDelta);
                        recoilAccumScale = std::clamp(1.0f / denom, scaleLo, scaleHi);

#ifdef GUNSAREHEAVY_OVERLAY
                        baseMax = baseMaxDegPerShot;
                        instMax = instMaxDegPerShot;
                        baseMin = baseMinDegPerShot;
                        instMin = instMinDegPerShot;
                        baseRunaway = baseShotsForRunaway;
                        instRunaway = instShotsForRunaway;
#endif
                    }
                    break;
                }
            }
        }

        s_recoilImpulseScale = recoilImpulseScale;
        s_recoilAccumScale = recoilAccumScale;

#ifdef GUNSAREHEAVY_OVERLAY
        s_baseMaxDegPerShot = baseMax;
        s_instMaxDegPerShot = instMax;
        s_baseMinDegPerShot = baseMin;
        s_instMinDegPerShot = instMin;
        s_baseShotsForRunaway = baseRunaway;
        s_instShotsForRunaway = instRunaway;
#endif
    }
}

// Called from kAttachmentScaleMin/Max's onChanged to keep the pair from crossing. Direct .value write,
// so the sibling's onChanged doesn't re-fire.
void AttachmentScaling::KeepScaleMaxAboveMin()
{
    if (kAttachmentScaleMax.value < kAttachmentScaleMin.value) {
        kAttachmentScaleMax.value = kAttachmentScaleMin.value;
    }
}
void AttachmentScaling::KeepScaleMinBelowMax()
{
    if (kAttachmentScaleMin.value > kAttachmentScaleMax.value) {
        kAttachmentScaleMin.value = kAttachmentScaleMax.value;
    }
}

void AttachmentScaling::Install()
{
    F4SE::log::info("AttachmentScaling::Install - ready");
}

void AttachmentScaling::Tick()
{
    if (++s_frameCounter >= SharedTuning::kWeightCacheFrames) {
        s_frameCounter = 0;
        RefreshCache();
    }
}

void AttachmentScaling::ForceRefresh()
{
    s_frameCounter = 0;
    RefreshCache();
}

RE::TESObjectWEAP::InstanceData* AttachmentScaling::GetEquippedWeaponData()
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || !player->currentProcess || !player->currentProcess->middleHigh) {
        return nullptr;
    }
    for (const auto& equip : player->currentProcess->middleHigh->equippedItems) {
        if (equip.item.object && equip.item.object->IsWeapon()) {
            auto* weapon = static_cast<RE::TESObjectWEAP*>(equip.item.object);
            auto* weapData = static_cast<RE::TESObjectWEAP::InstanceData*>(equip.item.instanceData.get());
            return weapData ? weapData : &weapon->weaponData;
        }
    }
    return nullptr;
}

float AttachmentScaling::GetRecoilImpulseScale() { return s_recoilImpulseScale; }
float AttachmentScaling::GetRecoilAccumScale() { return s_recoilAccumScale; }

#ifdef GUNSAREHEAVY_OVERLAY
AttachmentScaling::DebugData AttachmentScaling::GetDebugData()
{
    DebugData dd;
    dd.baseMaxDegPerShot = s_baseMaxDegPerShot;
    dd.instMaxDegPerShot = s_instMaxDegPerShot;
    dd.baseMinDegPerShot = s_baseMinDegPerShot;
    dd.instMinDegPerShot = s_instMinDegPerShot;
    dd.baseShotsForRunaway = s_baseShotsForRunaway;
    dd.instShotsForRunaway = s_instShotsForRunaway;
    dd.recoilImpulseScale = s_recoilImpulseScale;
    dd.recoilAccumScale = s_recoilAccumScale;
    return dd;
}
#endif
