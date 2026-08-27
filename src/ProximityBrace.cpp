#include "pch.h"
#include "ProximityBrace.h"
#include "MathUtils.h"
#include "RaycastUtils.h"
#include <algorithm>

namespace
{
    using namespace ProximityBrace;  // tuning constants now live in ProximityBrace.h

    // ── Runtime state ─────────────────────────────────────────────
    // Derived sentinel (largest probe range) — not a tuning knob, kept local.
    static constexpr float kNoHit = std::max({ kFwdDist, kCornerDist, kWallDist, kLedgeFaceDist });

    struct SlotResult {
        bool  hit  = false;
        float dist = kNoHit;
    };

    // Probe results are gathered one slot per tick rather than all at once, spreading
    // the raycast cost across frames. This is a performance optimization only — it is
    // not required for correctness or stability, the underlying raycasting path is safe now.
    static SlotResult s_slots[6];
    static int        s_slotIndex    = 0;
    static int        s_warmupSlots  = 0;  // how many of the 6 slots have fired at least once this ADS session

    static bool       s_adsActive       = false;
    static float      s_buffFactor[5]   = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };

    static ProximityBrace::BraceType s_currentBrace = ProximityBrace::BraceType::kNone;
    static float                     s_ledgeDropHitDist = RaycastUtils::kNoHit;
    static bool                      s_ledgeClearPassed = false;
    static float                     s_tempFaceHit = RaycastUtils::kNoHit;
    static bool                      s_tempClearPassed = false;

    static int   s_diagFrame = 0;  // periodic trace throttle

    const char* BraceTypeName(ProximityBrace::BraceType t)
    {
        using BT = ProximityBrace::BraceType;
        switch (t) {
        case BT::kLedge:    return "kLedge";
        case BT::kCorner:   return "kCorner";
        case BT::kWall:     return "kWall";
        case BT::kWallBack: return "kWallBack";
        default:            return "kNone";
        }
    }

    void LogBraceChange(ProximityBrace::BraceType prev, ProximityBrace::BraceType next)
    {
        F4SE::log::info(
            "[ProximityBrace] {} -> {}  |  "
            "l45={:.1f} r45={:.1f} l90={:.1f} r90={:.1f} back={:.1f} ledge={}",
            BraceTypeName(prev), BraceTypeName(next),
            s_slots[0].dist, s_slots[1].dist, s_slots[2].dist,
            s_slots[3].dist, s_slots[4].dist,
            s_slots[5].hit ? "YES" : "no");
    }

    // Classify geometry from cached slot results.
    ProximityBrace::BraceType Classify() noexcept
    {
        using BT = ProximityBrace::BraceType;

        // Ledge: slot 5 gates itself internally on eye-level forward clearance.
        if (s_slots[5].hit)
            return BT::kLedge;

        const bool leftDiag  = s_slots[0].hit && s_slots[0].dist < kCornerDist;
        const bool rightDiag = s_slots[1].hit && s_slots[1].dist < kCornerDist;
        const bool leftSide  = s_slots[2].hit && s_slots[2].dist < kWallDist;
        const bool rightSide = s_slots[3].hit && s_slots[3].dist < kWallDist;
        const bool back      = s_slots[4].hit && s_slots[4].dist < kWallDist;

        const int diagHits = (int)leftDiag + (int)rightDiag;

        // Side wall: direct 90° contact or both diagonal rays blocked.
        if (leftSide || rightSide || diagHits >= 2)
            return BT::kWall;

        // Corner: exactly one diagonal ray hits.
        if (diagHits == 1)
            return BT::kCorner;

        // Back brace: only the rear slot hit.
        if (back)
            return BT::kWallBack;

        return BT::kNone;
    }

    float GetTargetBuff(ProximityBrace::BraceType t, ProximityBrace::SystemType s) noexcept
    {
        using BT = ProximityBrace::BraceType;
        using ST = ProximityBrace::SystemType;

        switch (t) {
        case BT::kLedge:
            switch (s) {
            case ST::kRecoil: return kLedgeRecoil;
            case ST::kSway:   return kLedgeSway;
            case ST::kJitter: return kLedgeJitter;
            case ST::kFlinch: return kLedgeFlinch;
            case ST::kShiver: return kLedgeShiver;
            }
            break;
        case BT::kCorner:
            switch (s) {
            case ST::kRecoil: return kCornerRecoil;
            case ST::kSway:   return kCornerSway;
            case ST::kJitter: return kCornerJitter;
            case ST::kFlinch: return kCornerFlinch;
            case ST::kShiver: return kCornerShiver;
            }
            break;
        case BT::kWall:
            switch (s) {
            case ST::kRecoil: return kWallRecoil;
            case ST::kSway:   return kWallSway;
            case ST::kJitter: return kWallJitter;
            case ST::kFlinch: return kWallFlinch;
            case ST::kShiver: return kWallShiver;
            }
            break;
        case BT::kWallBack:
            switch (s) {
            case ST::kRecoil: return kWallBackRecoil;
            case ST::kSway:   return kWallBackSway;
            case ST::kJitter: return kWallBackJitter;
            case ST::kFlinch: return kWallBackFlinch;
            case ST::kShiver: return kWallBackShiver;
            }
            break;
        default:
            return 0.0f;
        }
        return 0.0f;
    }

    // Fire the ray for the current slot index. Exactly ONE Pick() call per invocation,
    // except slot 6 which runs up to three conditional phases (forward clear, face, drop).
    // (Kept as one slot per tick for the per-frame cost spread noted above, not out of necessity.)
    void FireCurrentSlot(RE::TESObjectCELL* cell, const RE::NiPoint3& camPos,
                         float sinAz, float cosAz, float cosAx, float sinAx)
    {
        static constexpr float k45 = 0.70710678118f;  // 1/sqrt(2)

        switch (s_slotIndex) {
        case 0: {
            // Left-45°
            const float dx = k45 * (sinAz - cosAz);
            const float dy = k45 * (cosAz + sinAz);
            const float d  = RaycastUtils::CastHorizontalRay(cell, camPos, dx, dy, kCornerDist);
            s_slots[0] = { d < RaycastUtils::kNoHit, d };
            break;
        }
        case 1: {
            // Right-45°
            const float dx = k45 * (sinAz + cosAz);
            const float dy = k45 * (cosAz - sinAz);
            const float d  = RaycastUtils::CastHorizontalRay(cell, camPos, dx, dy, kCornerDist);
            s_slots[1] = { d < RaycastUtils::kNoHit, d };
            break;
        }
        case 2: {
            // Left-90°
            const float d = RaycastUtils::CastHorizontalRay(cell, camPos, -cosAz, sinAz, kWallDist);
            s_slots[2] = { d < RaycastUtils::kNoHit, d };
            break;
        }
        case 3: {
            // Right-90°
            const float d = RaycastUtils::CastHorizontalRay(cell, camPos, cosAz, -sinAz, kWallDist);
            s_slots[3] = { d < RaycastUtils::kNoHit, d };
            break;
        }
        case 4: {
            // Back-180°
            const float d = RaycastUtils::CastHorizontalRay(cell, camPos, -sinAz, -cosAz, kWallDist);
            s_slots[4] = { d < RaycastUtils::kNoHit, d };
            break;
        }
        case 5: {
            // Phase 1: weapon-height horizontal front-face ray (Face Probe)
            const RE::NiPoint3 weaponPos{ camPos.x, camPos.y, camPos.z - kLedgeHeightOffset };
            const float faceHit = RaycastUtils::CastHorizontalRay(cell, weaponPos, sinAz, cosAz, kLedgeFaceDist);
            s_tempFaceHit = faceHit;
            s_tempClearPassed = false;
            // s_slots[5] is NOT modified here to prevent intermediate flickering during evaluation
            break;
        }
        case 6: {
            // Phase 2: forward clear at eye level (Clear Probe) - only if Phase 1 passed
            if (s_tempFaceHit >= RaycastUtils::kNoHit) {
                s_tempClearPassed = false;
                break;
            }
            const float fdx = sinAz * cosAx, fdy = cosAz * cosAx, fdz = -sinAx;
            const bool clearHit = RaycastUtils::CastRay3D(cell, camPos, fdx, fdy, fdz, kFwdDist) < RaycastUtils::kNoHit;
            s_tempClearPassed = !clearHit;
            // s_slots[5] is NOT modified here to prevent intermediate flickering during evaluation
            break;
        }
        case 7: {
            // Phase 3: downward confirm (Drop Probe) - only if Phase 1 and 2 passed
            if (s_tempFaceHit >= RaycastUtils::kNoHit) {
                s_slots[5] = { false, RaycastUtils::kNoHit };
                s_ledgeDropHitDist = RaycastUtils::kNoHit;
                s_ledgeClearPassed = false;
                break;
            }
            if (!s_tempClearPassed) {
                s_slots[5] = { false, s_tempFaceHit };
                s_ledgeDropHitDist = RaycastUtils::kNoHit;
                s_ledgeClearPassed = false;
                break;
            }
            const RE::NiPoint3 weaponPos{ camPos.x, camPos.y, camPos.z - kLedgeHeightOffset };
            const RE::NiPoint3 probeOrigin{
                weaponPos.x + sinAz * (s_tempFaceHit + kLedgeProbeOvershoot),
                weaponPos.y + cosAz * (s_tempFaceHit + kLedgeProbeOvershoot),
                camPos.z
            };
            const float dropHit = RaycastUtils::CastDownRay(cell, probeOrigin, kLedgeHeightOffset);
            s_slots[5] = { dropHit < RaycastUtils::kNoHit, s_tempFaceHit };
            s_ledgeDropHitDist = dropHit;
            s_ledgeClearPassed = s_tempClearPassed;
            break;
        }
        default:
            break;
        }
    }
}

// ============================================================
//  Public API
// ============================================================

namespace ProximityBrace
{
    void Install()
    {
        Reset();
        F4SE::log::info("ProximityBrace::Install");
    }

    void Reset()
    {
        for (auto& s : s_slots) { s.hit = false; s.dist = kNoHit; }
        s_slotIndex    = 0;
        s_warmupSlots  = 0;
        for (int i = 0; i < 5; ++i) {
            s_buffFactor[i]   = 0.0f;
        }
        s_currentBrace = BraceType::kNone;
        s_ledgeDropHitDist = RaycastUtils::kNoHit;
        s_ledgeClearPassed = false;
        s_tempFaceHit      = RaycastUtils::kNoHit;
        s_tempClearPassed  = false;
        s_diagFrame    = 0;
    }

    void SetADS(bool active)
    {
        s_adsActive = active;
        if (!active) {
            // Clear slot results and warmup so stale data does not persist into the next ADS session
            for (auto& s : s_slots) { s.hit = false; s.dist = kNoHit; }
            s_warmupSlots = 0;
            s_slotIndex   = 0;
            s_ledgeDropHitDist = RaycastUtils::kNoHit;
            s_ledgeClearPassed = false;
            s_tempFaceHit      = RaycastUtils::kNoHit;
            s_tempClearPassed  = false;
        }
    }

    void Tick(float dt)
    {
        if (!kEnabled) return;

        s_diagFrame++;
        if (s_adsActive) {
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (player) {
                auto* cam     = RE::PlayerCamera::GetSingleton();
                auto* camRoot = cam ? cam->cameraRoot.get() : nullptr;

                RE::TESObjectCELL* cell = nullptr;
                if (camRoot && RaycastUtils::TryInitLayer() && (cell = RaycastUtils::GetCellForPlayer())) {
                    const RE::NiPoint3 camPos = camRoot->world.translate;
                    const float az    = player->data.angle.z;
                    const float ax    = player->data.angle.x;
                    const float sinAz = std::sin(az);
                    const float cosAz = std::cos(az);
                    const float cosAx = std::cos(ax);
                    const float sinAx = std::sin(ax);

                    FireCurrentSlot(cell, camPos, sinAz, cosAz, cosAx, sinAx);
                }
            }

            // Advance slot and track warmup progress
            s_slotIndex = (s_slotIndex + 1) % 8;
            if (s_warmupSlots < 8)
                ++s_warmupSlots;

            // Hold off classification until every slot has a fresh reading this ADS session
            if (s_warmupSlots < 8) {
                s_currentBrace = BraceType::kNone;
            } else {
                const BraceType newBrace = Classify();
                if (newBrace != s_currentBrace) {
                    LogBraceChange(s_currentBrace, newBrace);
                    s_currentBrace = newBrace;
                }
            }
        } else {
            // ADS inactive — fade buff to zero, hold slot index
            s_currentBrace = BraceType::kNone;
        }

        // First-order blend each buff channel toward its target
        for (int i = 0; i < 5; ++i) {
            const float target = GetTargetBuff(s_currentBrace, static_cast<SystemType>(i));
            s_buffFactor[i] += (target - s_buffFactor[i]) * std::min(1.0f, dt * kBuffBlendSpeed);
        }

        // Periodic trace logging while buff is active (using Recoil channel as proxy for "any active")
        if (s_buffFactor[0] > 0.01f && (s_diagFrame % 180 == 0)) {
            F4SE::log::trace("[ProximityBrace] active={} buffs=({:.3f}, {:.3f}, {:.3f}, {:.3f}, {:.3f})",
                BraceTypeName(s_currentBrace),
                s_buffFactor[0], s_buffFactor[1], s_buffFactor[2], s_buffFactor[3], s_buffFactor[4]);
        }
    }

    float GetStabilityBuff(SystemType a_system)
    {
        return s_buffFactor[static_cast<int>(a_system)];
    }

    BraceType GetActiveBrace()
    {
        return s_currentBrace;
    }

#ifdef GUNSAREHEAVY_OVERLAY
    DebugData GetDebugData()
    {
        DebugData pd;
        pd.adsActive = s_adsActive;
        pd.activeBrace = s_currentBrace;
        pd.slotIndex = s_slotIndex;
        pd.warmupSlots = s_warmupSlots;
        
        for (int i = 0; i < 6; ++i) {
            pd.slots[i].hit = s_slots[i].hit;
            pd.slots[i].dist = s_slots[i].dist;
        }

        pd.recoilBuff = s_buffFactor[static_cast<int>(SystemType::kRecoil)];
        pd.swayBuff   = s_buffFactor[static_cast<int>(SystemType::kSway)];
        pd.jitterBuff = s_buffFactor[static_cast<int>(SystemType::kJitter)];
        pd.flinchBuff = s_buffFactor[static_cast<int>(SystemType::kFlinch)];
        pd.shiverBuff = s_buffFactor[static_cast<int>(SystemType::kShiver)];

        pd.fwdDist = kFwdDist;
        pd.cornerDist = kCornerDist;
        pd.wallDist = kWallDist;
        pd.ledgeFaceDist = kLedgeFaceDist;
        pd.ledgeHeightOffset = kLedgeHeightOffset;
        pd.ledgeProbeOvershoot = kLedgeProbeOvershoot;

        pd.ledgeDropHitDist = s_ledgeDropHitDist;
        pd.ledgeClearPassed = s_ledgeClearPassed;

        return pd;
    }
#endif
}
