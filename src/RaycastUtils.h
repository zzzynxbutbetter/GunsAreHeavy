#pragma once

namespace RaycastUtils
{
    static constexpr float kNoHit = 9999.0f;

    inline constexpr std::uint64_t kLayerWater   = 1ULL << 11; // from FO4Edit, verified in-game
    inline constexpr std::uint64_t kLayerTerrain = 1ULL << 13;

    bool TryInitLayer(); // must be true before calling CastRay*; retry next frame if false

    RE::TESObjectCELL* GetCellForPlayer();

    // Unit vector direction. Returns hit distance in game units, or kNoHit on miss.
    // excludeMask: layer bits to drop from the mask for this call only.
    float CastRay3D(RE::TESObjectCELL* cell, const RE::NiPoint3& origin,
                    float dirX, float dirY, float dirZ, float maxDist,
                    std::uint64_t excludeMask = 0);

    float CastHorizontalRay(RE::TESObjectCELL* cell, const RE::NiPoint3& origin,
                             float dirX, float dirY, float maxDist);

    float CastDownRay(RE::TESObjectCELL* cell, const RE::NiPoint3& origin, float maxDist);

    // World-space Z of the surface normal of the most recent cast's hit (0 if it missed, or if the
    // engine left the normal unpopulated). +1 = floor-like, -1 = ceiling-like.
    float GetLastHitNormalZ();

    // Raw hit fraction [0,1] between two points, 1.0f on miss — Flinch occlusion needs both fractions.
    float CastRayFraction(RE::TESObjectCELL* cell, const RE::NiPoint3& from, const RE::NiPoint3& to,
                          std::uint64_t excludeMask = 0);
}
