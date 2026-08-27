#pragma once

namespace RaycastUtils
{
    static constexpr float kNoHit = 9999.0f;

    // Layer-bit constants for the optional excludeMask param below. Inferred from this file's own
    // already-confirmed layer indices (TRANSPARENT=3, SPELL=7, TRIGGER=12, CLOUDTRAP=16,
    // ACTORZONE=22, GASTRAP=24, TRANSPARENT_SMALL=26, TRANSPARENT_SMALL_ANIM=28, CHARCONTROLLER=30
    // — see TryInitLayer()'s kBlacklistMask), which match the classic Bethesda/Skyrim-shared
    // low-layer table exactly — by that same numbering, WATER=11 and TERRAIN=13. NOT independently
    // confirmed against FO4 specifically (the vendored CommonLibF4 COL_LAYER enum is
    // forward-declared only, with no defined values) — verify in-game before trusting this
    // elsewhere (see WaterRaise/ProximityLower's ground/water raycast suppression for the
    // verification method: confirm a known water/terrain hit actually disappears when excluded).
    inline constexpr std::uint64_t kLayerWater   = 1ULL << 11;
    inline constexpr std::uint64_t kLayerTerrain = 1ULL << 13;

    // Lazy-init the L_BIPED collision layer mask. Returns false if the filter root
    // is not yet ready — retry next frame. Must be true before calling CastRay*.
    bool TryInitLayer();

    // Returns the player's current cell, or nullptr. Passed directly to TESObjectCELL::Pick
    // by the Cast* functions below — no separate bhkWorld resolution needed.
    RE::TESObjectCELL* GetCellForPlayer();

    // General-purpose single-hit ray. (dirX, dirY, dirZ) must be a unit vector.
    // Returns hit distance in game units, or kNoHit on miss or fraction >= 1.
    // excludeMask: layer bits (see kLayerWater/kLayerTerrain above) to remove from the shared
    // collision mask for THIS call only — the cached mask itself is untouched, so other callers
    // are unaffected. Default 0 preserves existing behavior exactly.
    float CastRay3D(RE::TESObjectCELL* cell, const RE::NiPoint3& origin,
                    float dirX, float dirY, float dirZ, float maxDist,
                    std::uint64_t excludeMask = 0);

    // Horizontal shorthand (dirZ = 0).
    float CastHorizontalRay(RE::TESObjectCELL* cell, const RE::NiPoint3& origin,
                             float dirX, float dirY, float maxDist);

    // Straight-down shorthand.
    float CastDownRay(RE::TESObjectCELL* cell, const RE::NiPoint3& origin, float maxDist);

    // Low-level: ray between two exact world points; returns raw hit fraction [0, 1].
    // Returns 1.0f on miss. Used by Flinch occlusion which needs both fractions.
    // excludeMask: see CastRay3D above.
    float CastRayFraction(RE::TESObjectCELL* cell, const RE::NiPoint3& from, const RE::NiPoint3& to,
                          std::uint64_t excludeMask = 0);
}
