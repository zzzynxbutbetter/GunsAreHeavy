#include "pch.h"
#include "WeightScaling.h"
#include "MathUtils.h"
#include "SharedTuning.h"
#include "SpecialScaling.h"
#include "AnimEventHook.h"

// ============================================================
//  Tuning constants & Math Utils
// ============================================================
namespace
{
    using namespace MathUtils;

    // ============================================================
    //  TUNING PARAMETERS
    // ============================================================

    // ---- Weight Cache Settings / scaling limits / normalized weight ranges ----
    // Provider intrinsics — moved to SharedTuning (kWeightCacheFrames, kMinScale, kMaxScale,
    // SharedTuning::kWeaponWeightMin/Max, SharedTuning::kArmArmorWeightMin/Max, SharedTuning::kTotalArmorWeightMin/Max).

    // ---- Multiplier Caps (Weapon/Armor components) ----
    // Values define the scaling factor applied at Maximum Weight.
    // Final Scale = WeightMult * ArmorMult * SPECIALMult

    // AP-drain weight scaling moved to FatigueSystem (kDrainWeaponPenaltyFrac_Heavy /
    // kDrainArmorPenaltyFrac_Heavy) — FatigueSystem::GetDrainScale is the only consumer.

    // Inertia Impulse (Visual Lag/Kick on Procedural Recoil) — more kick/lag/chaos is worse for
    // control, so these are Penalty knobs even though the formula increases the multiplier.
    // Scales the magnitude of visual recoil kick and procedural sway.
    // Higher values = larger visual kick, more movement lag, and more chaotic sway.
    // result = base * (1.0f + frac * weightLerp)
	// These feed the multi-feature GetImpulseScale — moved to SharedTuning
	// (SharedTuning::kImpulseWeaponPenaltyFrac_Heavy, SharedTuning::kImpulseArmorPenaltyFrac_Heavy).

    // Flinch impulse weight scaling moved to Flinch (kFlinchWeaponBonusFrac_Heavy /
    // kFlinchArmorBonusFrac_Heavy) — Flinch::GetFlinchImpulseScale is the only consumer.


    // ============================================================
    //  INTERNAL STATE & MATH
    // ============================================================

    // ---- FO4 biped object slot bitmask values for arm armor ----
    static constexpr std::uint32_t kArmSlots = (1u << 4) | (1u << 5) | (1u << 12) | (1u << 13);

    // ---- Cached raw values ----
    static float s_weaponWeight = 0.f;
    static float s_armArmorWeight = 0.f;
    static float s_totalArmorWeight = 0.f;

    // Entering power armor force-unequips normal armor without leaving any detectable
    // marker on the item (confirmed: no PA-related ExtraDataType survives on those
    // stacks — the engine must track the restore-on-exit list somewhere else entirely).
    // So instead of trying to detect "should still count," snapshot the last computed
    // non-PA armor weight while NOT suited, and keep using that frozen snapshot while
    // suited (that's what the player will have again the moment they exit).
    static float s_cachedNonPATotalArmorWeight = 0.f;
    static float s_cachedNonPAArmArmorWeight = 0.f;

    static int   s_frameCounter = 0;

    static float s_cachedImpulseScale = 1.0f;

    static float s_weaponWeightLerp = 0.f;
    static float s_armArmorWeightLerp = 0.f;
    static float s_totalArmorWeightLerp = 0.f;

    // ============================================================
    //  Lerp Scale Factor Computation
    // ============================================================

    float ComputeImpulseScale()
    {
        float weaponMult = 1.0f + SharedTuning::kImpulseWeaponPenaltyFrac_Heavy * s_weaponWeightLerp;
        float armorMult = 1.0f + SharedTuning::kImpulseArmorPenaltyFrac_Heavy * s_armArmorWeightLerp;

        return std::clamp(weaponMult * armorMult * SpecialScaling::GetInertiaImpulseMult(), SharedTuning::kMinScale, SharedTuning::kMaxScale);
    }

    // ============================================================
    //  Helpers
    // ============================================================

    // Identifies individual power-armor frame/plating ARMO pieces so they can be
    // excluded from the under-armor weight total (they're handled by the power armor
    // mechanic, not this scaling) while still counting any non-PA items worn alongside
    // the frame (rings, hats, glasses, etc. on slots PA doesn't occupy).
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

                    // Filter out grenades and mines using keywords from the Default Object Manager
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

                // Retrieve modded weight from instance data if present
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
                        s_weaponWeight = weight; // Assume one primary weapon equipped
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

        // Entering power armor force-unequips normal armor (no detectable per-item marker
        // survives it), so the live scan above sees ~0 for it while suited. Freeze the last
        // reading taken while NOT suited and substitute it in — that's what the player will
        // be wearing again the instant they exit the frame.
        //
        // The PA enter/exit transition itself is where this breaks if we're not careful:
        // normal armor gets unequipped early in the climb-in sequence (well before
        // SpecialScaling::IsInPowerArmor() actually flips true — that only reflects the
        // engine's own PA state, which doesn't commit until the transition finishes), and
        // ForceRefresh() (called from the sheathe events that fire during that sequence)
        // can force a recompute in that exact window. Without the incapacitated guard, that
        // recompute would clobber the cached snapshot with 0 before we ever needed it.
        // AnimEventHook::IsIncapacitated() mirrors the same camera-override flag that gates
        // the transition elsewhere in the mod, so use it here too to detect "state is
        // currently in flux, don't trust this reading as the new baseline."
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

        // Diagnostic log to confirm PA pieces are being excluded from weight totals.
        static bool s_lastInPA = false;
        const bool inPA = SpecialScaling::IsInPowerArmor();
        if (inPA != s_lastInPA) {
            if (inPA) {
                F4SE::log::info("WeightScaling::RefreshCache - Entered Power Armor. Calculated Under-Armor Weight: {:.1f} (Plating excluded)", s_totalArmorWeight);
            }
            s_lastInPA = inPA;
        }
    }
}

// ============================================================
//  Public API
// ============================================================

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

// GetDrainScale moved to FatigueSystem::GetDrainScale.
float WeightScaling::GetImpulseScale()        { return s_cachedImpulseScale; }
// GetFlinchImpulseScale moved to Flinch::GetFlinchImpulseScale.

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
