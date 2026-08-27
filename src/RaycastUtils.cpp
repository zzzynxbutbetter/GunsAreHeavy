#include "pch.h"
#include "RaycastUtils.h"

// ============================================================
//  bhkPickData — RE'd from Commonwealth Ballistics PDB, cross-checked against
//  Ryan-rsm-McKenzie/CommonLibF4 (community branch) and Dear-Modding-FO4/CommonLibF4
//  (main), which independently agree on every offset below.
//  Total size: 0xE0, alignment 0x8
//  field_0   (0x00): hknpCollisionFilter* — MUST be set by the real constructor
//                     (REL::ID 526783), not left zeroed. Skipping the ctor and only
//                     calling Reset() leaves this null and crashes the broadphase
//                     (observed as bhkNPCollisionObject::GetCollisionFilterInfo
//                     deref'ing a near-null candidate body).
//  collisionFilter (0x0C): CFilter bitmask input (query's own collision-filter info)
//  rayOrigin (0x20): hkVector4f start in Havok coords
//  rayDest   (0x30): hkVector4f end in Havok coords
//  result    (0x60): hknpCollisionResult output; fraction at +0x20
//  collisionLayer (0xC8): 64-bit layer bitmask input
// ============================================================

namespace
{
    struct bhkPickData
    {
        std::uint64_t              field_0          = 0;        // 0x00
        std::uint16_t              field_8          = 0;        // 0x08
        std::uint8_t               pad_A[2]         = {};       // 0x0A
        RE::CFilter                collisionFilter  = {};       // 0x0C
        std::uint64_t              field_10         = 0;        // 0x10
        std::uint32_t              field_18         = 0;        // 0x18
        std::uint32_t              pad_1C           = 0;        // 0x1C
        RE::hkVector4f             rayOrigin        = {};       // 0x20
        RE::hkVector4f             rayDest          = {};       // 0x30
        std::uint8_t               gap40[16]        = {};       // 0x40
        std::uint32_t              field_50         = 0;        // 0x50
        std::uint8_t               pad_54[0xC]      = {};       // 0x54
        RE::hknpCollisionResult    result           = {};       // 0x60
        RE::hknpCollisionResult*   field_C0         = nullptr;  // 0xC0
        std::uint64_t              collisionLayer   = 0;        // 0xC8
        std::int64_t               collector        = 0;        // 0xD0
        std::uint32_t              field_D8         = 0;        // 0xD8
        std::uint16_t              field_DC         = 0;        // 0xDC
        std::uint8_t               field_DE         = 0;        // 0xDE
        std::uint8_t               field_DF         = 0;        // 0xDF
    };
    static_assert(sizeof(bhkPickData) == 0xE0);
    static_assert(offsetof(bhkPickData, collisionFilter) == 0x0C);
    static_assert(offsetof(bhkPickData, rayOrigin)        == 0x20);
    static_assert(offsetof(bhkPickData, rayDest)          == 0x30);
    static_assert(offsetof(bhkPickData, result)           == 0x60);
    static_assert(offsetof(bhkPickData, collisionLayer)   == 0xC8);

    // bhkPickData::ctor — REL::ID 526783 (0x808bf), confirmed identical in both
    // Ryan-rsm-McKenzie/community and Dear-Modding-FO4 CommonLibF4 forks, and confirmed
    // via Ghidra on the clean 1.10.163 dump: PDB names offset 0x1f760 as
    // bhkPickData::bhkPickData(void), XREF'd from Update/InitRayCasts/CalculateLOS —
    // i.e. vanilla code also calls this rarely, from setup contexts, not per-cast. This
    // is the real initializer; Reset() below is NOT a substitute for it.
    static constexpr REL::ID kPickCtor_ID{ 526783 };
    using PickCtor_t = void(__cdecl*)(bhkPickData*);
    static REL::Relocation<PickCtor_t> s_PickCtor{ kPickCtor_ID };

    // bhkPickData::Reset(void) — confirmed via Ghidra: offset 0x1d72be0, PDB-named
    // bhkPickData::Reset(void), XREF'd from every RayCast/UnderWaterRayCast/PickObject
    // call site in vanilla code. This is the engine's own per-cast entry point.
    static constexpr REL::ID kPickInit_ID{ 0x6b01b };
    using PickInit_t = void(__cdecl*)(bhkPickData*);
    static REL::Relocation<PickInit_t> s_PickInit{ kPickInit_ID };

    // bhkPickData::SetStartEnd(NiPoint3&,NiPoint3&) — confirmed via Ghidra: offset
    // 0x266c0, PDB-named bhkPickData::SetStartEnd, XREF'd from TestLOS/CalculateExactLOS/
    // UnderWaterRayCast. Takes the two ray-endpoint NiPoint3 refs, matching the signature
    // below.
    static constexpr REL::ID kSetupRay_ID{ 0xb67ce };
    using SetupRay_t = void(__cdecl*)(bhkPickData*, const RE::NiPoint3*, const RE::NiPoint3*);
    static REL::Relocation<SetupRay_t> s_SetupRay{ kSetupRay_ID };

    // TESObjectCELL::Pick(bhkPickData&) — REL::ID 434717, resolves to offset 0x3b4aa0.
    // Confirmed via Ghidra on the clean 1.10.163 dump: PDB names this exact address
    // TESObjectCELL::Pick(bhkPickData&), with XREFs from GetMaterialType, FindPickTarget,
    // CalculateProjectileLOS, and other legitimate raycasting call sites. Replaces the
    // previously-used raw Pick(bhkWorld*, bhkPickData*) at 0x859b1, which appears in
    // neither CommonLibF4 fork and had no independent corroboration.
    static constexpr REL::ID kPick_ID{ 434717 };
    using Pick_t = RE::NiAVObject*(__cdecl*)(RE::TESObjectCELL*, bhkPickData*);
    static REL::Relocation<Pick_t> s_Pick{ kPick_ID };

    // Collision filter root — REL::ID 0x729f7, sourced from Commonwealth Ballistics PDB.
    // Dereference once to get the filter table base, then index by layer.
    static constexpr REL::ID kCollisionFilterRoot_ID{ 0x729f7 };

    static std::uint64_t s_cachedLayer = 0;
    static bool          s_layerReady  = false;

    // bhkPickData is constructed once and reused for every raycast. The real ctor
    // (kPickCtor_ID) is only called by vanilla engine code from setup/update contexts
    // (Update, InitRayCasts, ...), never once per cast — Reset() is the engine's own
    // per-cast entry point (its XREFs are every RayCast/UnderWaterRayCast call site,
    // confirmed via Ghidra on the clean 1.10.163 dump). Calling the ctor on every
    // raycast (as this file previously did) ran it tens of thousands of times per
    // session instead of once, which is suspected to have contributed to intermittent
    // CTDs in bhkNPCollisionObject::GetCollisionFilterInfo / hkbnpRagdollInterface::
    // updateConstraints — both crash exactly at a release-before-use race on Havok's
    // collision body table, and this mod's per-frame ProximityLower raycast was the
    // highest-volume caller of the ctor. All raycasts run on the main thread only, so
    // a single reused instance is safe (no reentrancy).
    static bhkPickData s_pick{};
    static bool        s_pickCtorRun = false;

    void EnsurePickCtor()
    {
        if (!s_pickCtorRun) {
            s_PickCtor(&s_pick);
            s_pickCtorRun = true;
        }
    }
}

namespace RaycastUtils
{
    bool TryInitLayer()
    {
        if (s_layerReady) return true;
        const auto filterAddr = REL::Relocation<std::uintptr_t>{ kCollisionFilterRoot_ID }.address();
        const auto base = *reinterpret_cast<std::uintptr_t*>(filterAddr);
        if (!base) return false;
        // Layer 30 = L_CHARCONTROLLER: player/NPC navigation capsule mask in Fallout 4.
        const auto layerMask = *reinterpret_cast<std::uint64_t*>(base + 0x1A0 + 30 * 8);

        // Blacklist mask containing corrected non-collidable layers:
        constexpr std::uint64_t kBlacklistMask =
            (1ULL << 3)  |  // TRANSPARENT
            (1ULL << 7)  |  // SPELL
            (1ULL << 12) |  // TRIGGER
            (1ULL << 16) |  // CLOUDTRAP
            (1ULL << 22) |  // ACTORZONE
            (1ULL << 24) |  // GASTRAP
            (1ULL << 26) |  // TRANSPARENT_SMALL
            (1ULL << 28) |  // TRANSPARENT_SMALL_ANIM
            (1ULL << 30) |  // CHARCONTROLLER
            (1ULL << 33) |  // BIPED_NO_CC
            (1ULL << 38) |  // CONEPROJECTILE
            (1ULL << 45) |  // SPELLEXPLOSION
            // Bits 47+ are "data defined" per-form layers in FO4's real COL_LAYER enum
            // (confirmed via Dear-Modding-FO4/CommonLibF4's RE/C/COL_LAYER.h — layers 47-63
            // have no fixed semantic meaning, they're assigned dynamically). The names below
            // (LIVING_AND_DEAD_ACTORS/TRAP_TRIGGER/CHARBUMPER) do NOT correspond to what these
            // bit positions actually are; kept only because removing them would change behavior
            // that hasn't been verified either way. Do not trust these three names.
            (1ULL << 52) |  // was labeled LIVING_AND_DEAD_ACTORS — actually kDataDefined6
            (1ULL << 54) |  // was labeled TRAP_TRIGGER — actually kDataDefined8
            (1ULL << 56);   // was labeled CHARBUMPER — actually kDataDefined10

        s_cachedLayer = layerMask & ~kBlacklistMask;
        s_layerReady  = true;
        return true;
    }

    RE::TESObjectCELL* GetCellForPlayer()
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) return nullptr;
        return player->GetParentCell();
    }

    float CastRayFraction(RE::TESObjectCELL* cell, const RE::NiPoint3& from, const RE::NiPoint3& to,
                          std::uint64_t excludeMask)
    {
        EnsurePickCtor();            // real initializer — runs once for the process, not per-cast
        s_PickInit(&s_pick);         // Reset() — clears any stale hit state before reuse
        s_SetupRay(&s_pick, &from, &to);
        s_pick.collisionFilter.filter = 30 << 16;  // L_CHARCONTROLLER (Layer 30 in FO4)
        s_pick.collisionLayer         = s_cachedLayer & ~excludeMask;
        s_Pick(cell, &s_pick);

        // If hitResult is 0, nothing was hit.
        if (s_pick.result.hitResult.storage == 0) return 1.0f;

        const float frac = s_pick.result.fraction.storage;
        return (frac < 1.0f) ? frac : 1.0f;
    }

    float CastRay3D(RE::TESObjectCELL* cell, const RE::NiPoint3& origin,
                    float dirX, float dirY, float dirZ, float maxDist,
                    std::uint64_t excludeMask)
    {
        const RE::NiPoint3 dest{
            origin.x + dirX * maxDist,
            origin.y + dirY * maxDist,
            origin.z + dirZ * maxDist
        };
        const float frac = CastRayFraction(cell, origin, dest, excludeMask);
        return (frac < 1.0f) ? frac * maxDist : kNoHit;
    }

    float CastHorizontalRay(RE::TESObjectCELL* cell, const RE::NiPoint3& origin,
                             float dirX, float dirY, float maxDist)
    {
        return CastRay3D(cell, origin, dirX, dirY, 0.0f, maxDist);
    }

    float CastDownRay(RE::TESObjectCELL* cell, const RE::NiPoint3& origin, float maxDist)
    {
        return CastRay3D(cell, origin, 0.0f, 0.0f, -1.0f, maxDist);
    }
}
