#include "pch.h"
#include "RaycastUtils.h"

// ============================================================
//  bhkPickData — RE'd from Commonwealth Ballistics PDB, cross-checked against
//  Ryan-rsm-McKenzie/CommonLibF4 and Dear-Modding-FO4/CommonLibF4. Total size 0xE0, align 0x8.
//  field_0 (0x00): hknpCollisionFilter* — must be set by the real ctor, not left zeroed
//  (see ARCHITECTURE.md#RaycastUtils). collisionFilter (0x0C): CFilter bitmask input.
//  rayOrigin/rayDest (0x20/0x30): hkVector4f in Havok coords. result (0x60): hknpCollisionResult,
//  fraction at +0x20. collisionLayer (0xC8): 64-bit layer bitmask input.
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

    // bhkPickData::ctor — REL::ID 526783 (0x808bf). Vanilla calls this rarely, from setup
    // contexts (Update/InitRayCasts/CalculateLOS), never per-cast — see ARCHITECTURE.md#RaycastUtils.
    static constexpr REL::ID kPickCtor_ID{ 526783 };
    using PickCtor_t = void(__cdecl*)(bhkPickData*);
    static REL::Relocation<PickCtor_t> s_PickCtor{ kPickCtor_ID };

    // bhkPickData::Reset(void) — REL::ID 0x6b01b. The engine's own per-cast entry point.
    static constexpr REL::ID kPickInit_ID{ 0x6b01b };
    using PickInit_t = void(__cdecl*)(bhkPickData*);
    static REL::Relocation<PickInit_t> s_PickInit{ kPickInit_ID };

    // bhkPickData::SetStartEnd(NiPoint3&,NiPoint3&) — REL::ID 0xb67ce.
    static constexpr REL::ID kSetupRay_ID{ 0xb67ce };
    using SetupRay_t = void(__cdecl*)(bhkPickData*, const RE::NiPoint3*, const RE::NiPoint3*);
    static REL::Relocation<SetupRay_t> s_SetupRay{ kSetupRay_ID };

    // TESObjectCELL::Pick(bhkPickData&) — REL::ID 434717. Replaces the previously-used raw
    // Pick(bhkWorld*, bhkPickData*) at 0x859b1, which had no independent corroboration.
    static constexpr REL::ID kPick_ID{ 434717 };
    using Pick_t = RE::NiAVObject*(__cdecl*)(RE::TESObjectCELL*, bhkPickData*);
    static REL::Relocation<Pick_t> s_Pick{ kPick_ID };

    // Collision filter root — REL::ID 0x729f7. Dereference once for the filter table base, then
    // index by layer.
    static constexpr REL::ID kCollisionFilterRoot_ID{ 0x729f7 };

    static std::uint64_t s_cachedLayer = 0;
    static bool          s_layerReady  = false;

    // Constructed once and reused for every raycast (main-thread only, no reentrancy) — see
    // ARCHITECTURE.md#RaycastUtils for why calling the real ctor per-cast is unsafe.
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

        // Non-collidable layers to exclude. Bits 52/54/56 have unverified names — see ARCHITECTURE.md#RaycastUtils.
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
            (1ULL << 52) |  // unverified name (was labeled LIVING_AND_DEAD_ACTORS)
            (1ULL << 54) |  // unverified name (was labeled TRAP_TRIGGER)
            (1ULL << 56);   // unverified name (was labeled CHARBUMPER)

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
        EnsurePickCtor();
        s_PickInit(&s_pick);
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
