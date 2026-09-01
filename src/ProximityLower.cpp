#include "pch.h"
#include "ProximityLower.h"
#include "RaiseSuppression.h"
#include "MathUtils.h"
#include "RelaxedLower.h"
#include "RaycastUtils.h"
#include "WaterRaise.h"

namespace
{
    using namespace ProximityLower;  // tuning constants now live in ProximityLower.h

    static constexpr float kMaxRollAngle  = MathUtils::DegToRad(kMaxRollAngleDeg);
    static constexpr float kMaxPitchAngle = MathUtils::DegToRad(kMaxPitchAngleDeg);
    static constexpr float kMaxYawAngle   = MathUtils::DegToRad(kMaxYawAngleDeg);
    static constexpr float kProximityWaterRaiseRoll  = MathUtils::DegToRad(kProximityWaterRaiseRollDeg);
    static constexpr float kProximityWaterRaisePitch = MathUtils::DegToRad(kProximityWaterRaisePitchDeg);
    static constexpr float kProximityWaterRaiseYaw   = MathUtils::DegToRad(kProximityWaterRaiseYawDeg);

    static float s_lowerFactor   = 0.0f;
    static float s_lowerVelocity = 0.0f;
    static bool  s_fastRaiseActive = false;
    static bool  s_npcDominant     = false;

#ifdef GUNSAREHEAVY_OVERLAY
    static ProximityLower::RayDebugData s_rayDebug{};
#endif

    // ── Physics raycast ───────────────────────────────────────────────────────
    float DoRaycast()
    {
        if (!RaycastUtils::TryInitLayer()) return kNoHit;

        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) return kNoHit;
        auto* cell = RaycastUtils::GetCellForPlayer();
        if (!cell) return kNoHit;

        auto* cam     = RE::PlayerCamera::GetSingleton();
        auto* camRoot = cam ? cam->cameraRoot.get() : nullptr;
        if (!camRoot) return kNoHit;

        // Forward direction from player angles (same convention as CameraHooks).
        const float az    = player->data.angle.z;
        const float ax    = player->data.angle.x;
        const float cosAx = std::cos(ax);
        const float sinAx = std::sin(ax);
        const float normX = std::sin(az) * cosAx;
        const float normY = std::cos(az) * cosAx;
        const float normZ = -sinAx;

        // WaterRaise dominance: while it's actively raising/leveling the weapon to clear the water
        // surface (or the muzzle has just dipped under the clearance target, ahead of the springs
        // catching up — see IsMuzzleUnderClearance()'s doc comment), stop counting ground/water
        // hits from this forward ray. Otherwise the ray hitting the water plane or nearby lake bed
        // reads as "close to an obstacle" and drives this system's own lowering pose directly
        // against what WaterRaise is trying to do.
        const bool suppressGroundWater = WaterRaise::IsMuzzleUnderClearance() || WaterRaise::IsActive();
        const std::uint64_t excludeMask = suppressGroundWater
            ? (RaycastUtils::kLayerWater | RaycastUtils::kLayerTerrain)
            : 0;

        const RE::NiPoint3 cameraPos = camRoot->world.translate;
        const float dist  = RaycastUtils::CastRay3D(cell, cameraPos, normX, normY, normZ, kMaxDist, excludeMask);
        const bool hasHit = dist < RaycastUtils::kNoHit;

#ifdef GUNSAREHEAVY_OVERLAY
        s_rayDebug = { cameraPos, normX, normY, normZ, dist, hasHit, kMaxDist, suppressGroundWater };
#endif

        if (!hasHit) return kNoHit;
        return dist;
    }

    float ProximityFactor(float dist) noexcept
    {
        if (dist >= kMaxDist) return 0.0f;
        if (dist <= kMinDist) return 1.0f;
        float linearFactor = 1.0f - (dist - kMinDist) / (kMaxDist - kMinDist);
        return std::pow(linearFactor, kPowerCurveExponent);
    }

    float GetNPCLowerFactor()
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) return 0.0f;

        RE::Actor* actor = nullptr;

        // Use physical interaction target (covers unacquainted/neutral NPCs)
        if (auto* t3d = player->targeted3D.get()) {
            RE::NiAVObject* curr = t3d;
            while (curr) {
                if (curr->userData) {
                    auto* ref = reinterpret_cast<RE::TESObjectREFR*>(curr->userData);
                    if (ref && ref->GetFormType() == RE::ENUM_FORM_ID::kACHR) {
                        actor = static_cast<RE::Actor*>(ref);
                        break;
                    }
                }
                curr = curr->parent;
            }
        }

        if (!actor || actor->IsDead(false)) return 0.0f;

        float dist = (float)std::sqrt(MathUtils::DistSq(player->data.location, actor->data.location));
        if (dist >= kFriendlyMaxDist) return 0.0f;

        float npcFactor = 1.0f;
        if (dist > kFriendlyMinDist) {
            float linear = 1.0f - (dist - kFriendlyMinDist) / (kFriendlyMaxDist - kFriendlyMinDist);
            npcFactor = std::pow(linear, kPowerCurveExponent);
        }

        // Relationship checks
        if (actor->GetHostileToActor(player)) return 0.0f;

        auto* dfm = RE::BGSDefaultObjectManager::GetSingleton();
        auto* playerFaction = dfm ? dfm->GetDefaultObject<RE::TESFaction>(RE::DEFAULT_OBJECT::kPlayerFaction) : nullptr;
        bool isFriendly = playerFaction && actor->IsInFaction(playerFaction);

        if (isFriendly) {
            return kLowerOnFriendly ? npcFactor : 0.0f;
        } else {
            return kLowerOnNeutral ? npcFactor : 0.0f;
        }
    }
}

// ============================================================
//  Public API
// ============================================================

namespace ProximityLower
{
#ifdef GUNSAREHEAVY_OVERLAY
    RayDebugData GetLastRayDebug() { return s_rayDebug; }
#endif

    void Install()
    {
        Reset();
        F4SE::log::info("ProximityLower::Install - ready");
    }

    void Reset()
    {
        s_lowerFactor     = 0.0f;
        s_lowerVelocity   = 0.0f;
        s_fastRaiseActive = false;
        s_npcDominant     = false;
    }

    void Tick(float dt)
    {
        if (!kEnabled) return;

        const float dist      = DoRaycast();
        const float npcFactor = GetNPCLowerFactor();

        float proxFactor = ProximityFactor(dist);
        s_npcDominant = (npcFactor > proxFactor);

        float target = std::max(proxFactor, npcFactor);

        if (RelaxedLower::IsActive() || RaiseSuppression::IsHardLowered() ||
            RaiseSuppression::IsADSActive() || RaiseSuppression::IsSprinting() || RaiseSuppression::IsFireSuppressActive()) {
            target = 0.0f;
        }

        if (RaiseSuppression::IsFireSuppressActive() && s_lowerFactor > 0.05f)
            s_fastRaiseActive = true;

        if (s_lowerFactor <= 0.01f)
            s_fastRaiseActive = false;

        float currentK = kSpringK_Normal;
        if (s_fastRaiseActive) {
            currentK = kSpringK_Fast;
        } else if (s_npcDominant) {
            currentK = kSpringK_NPC;
        }

        const float c = MathUtils::CriticalDamping(currentK, kDampingRatio);

        MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
            const float accel = currentK * (target - s_lowerFactor) - c * s_lowerVelocity;
            s_lowerVelocity += accel * stepDt;
            s_lowerFactor   += s_lowerVelocity * stepDt;
        });

        s_lowerFactor = std::clamp(s_lowerFactor, -0.1f, 1.1f);
    }

    void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate)
    {
        if (!kEnabled) {
            outTranslate = { 0.f, 0.f, 0.f };
            outRotate.MakeIdentity();
            return;
        }

        const float lf = s_lowerFactor;
        const float rf = std::clamp(WaterRaise::GetRaiseFactor(), 0.f, 1.f);

        // Blend the ANGLES/TRANSLATE components between the lowered pose and the raised
        // "ProximityWaterRaise" pose, weighted by rf, then build rotation once — never lerp
        // NiMatrix3 directly (not orthonormal-preserving), same convention GetCameraRotationMatrix
        // callers use throughout this codebase. Both poses stay scaled by lf (this system's own
        // raycast-driven intensity) — rf only selects which pose direction to lean toward.
        const float roll  = lf * MathUtils::Lerp(kMaxRollAngle,  kProximityWaterRaiseRoll,  rf);
        const float pitch = lf * MathUtils::Lerp(kMaxPitchAngle, kProximityWaterRaisePitch, rf);
        const float yaw   = lf * MathUtils::Lerp(kMaxYawAngle,   kProximityWaterRaiseYaw,   rf);
        outRotate = MathUtils::GetCameraRotationMatrix(roll, pitch, yaw);

        // Z is NOT blended — WaterRaise's own unconditional clearance-tracking Z addition already
        // keeps the muzzle above water "at all costs," independent of this system.
        outTranslate = {
            lf * MathUtils::Lerp(kMaxTranslateX, kProximityWaterRaiseX, rf),
            lf * MathUtils::Lerp(kMaxTranslateY, kProximityWaterRaiseY, rf),
            lf * kMaxTranslateZ
        };
    }

    bool IsActive()
    {
        return s_lowerFactor > 0.05f;
    }

    float GetLowerFactor()
    {
        return s_lowerFactor;
    }

    float GetInputBlockThreshold()
    {
        return kInputBlockThreshold;
    }

#ifdef GUNSAREHEAVY_OVERLAY
    DebugData GetDebugData()
    {
        // Compute standard proximity factor
        float rawDist = s_rayDebug.hitDist;
        float proxFactor = ProximityFactor(rawDist);

        // Fetch NPC information
        bool npcFound = false;
        float npcDistance = 0.f;
        bool isFriendly = false;
        bool isNeutral = false;
        float npcFactor = 0.f;

        auto* player = RE::PlayerCharacter::GetSingleton();
        if (player) {
            RE::Actor* actor = nullptr;
            if (auto* t3d = player->targeted3D.get()) {
                RE::NiAVObject* curr = t3d;
                while (curr) {
                    if (curr->userData) {
                        auto* ref = reinterpret_cast<RE::TESObjectREFR*>(curr->userData);
                        if (ref && ref->GetFormType() == RE::ENUM_FORM_ID::kACHR) {
                            actor = static_cast<RE::Actor*>(ref);
                            break;
                        }
                    }
                    curr = curr->parent;
                }
            }

            if (actor && !actor->IsDead(false) && !actor->GetHostileToActor(player)) {
                float dist = (float)std::sqrt(MathUtils::DistSq(player->data.location, actor->data.location));
                if (dist < kFriendlyMaxDist) {
                    npcFound = true;
                    npcDistance = dist;
                    if (dist > kFriendlyMinDist) {
                        float linear = 1.0f - (dist - kFriendlyMinDist) / (kFriendlyMaxDist - kFriendlyMinDist);
                        npcFactor = std::pow(linear, kPowerCurveExponent);
                    } else {
                        npcFactor = 1.0f;
                    }

                    auto* dfm = RE::BGSDefaultObjectManager::GetSingleton();
                    auto* playerFaction = dfm ? dfm->GetDefaultObject<RE::TESFaction>(RE::DEFAULT_OBJECT::kPlayerFaction) : nullptr;
                    isFriendly = playerFaction && actor->IsInFaction(playerFaction);
                    isNeutral = !isFriendly;

                    // If friendly/neutral is disabled, npcFactor goes to zero
                    if (isFriendly && !kLowerOnFriendly) npcFactor = 0.f;
                    if (isNeutral && !kLowerOnNeutral) npcFactor = 0.f;
                }
            }
        }

        float target = std::max(proxFactor, npcFactor);
        if (RelaxedLower::IsActive() || RaiseSuppression::IsHardLowered() ||
            RaiseSuppression::IsADSActive() || RaiseSuppression::IsSprinting() || RaiseSuppression::IsFireSuppressActive()) {
            target = 0.0f;
        }

        float currentK = kSpringK_Normal;
        if (s_fastRaiseActive) {
            currentK = kSpringK_Fast;
        } else if (s_npcDominant) {
            currentK = kSpringK_NPC;
        }
        const float c = MathUtils::CriticalDamping(currentK, kDampingRatio);

        return DebugData{
            .ray = s_rayDebug,
            .lowerFactor = s_lowerFactor,
            .lowerVelocity = s_lowerVelocity,
            .fastRaiseActive = s_fastRaiseActive,
            .npcDominant = s_npcDominant,
            .proxFactor = proxFactor,
            .npcFactor = npcFactor,
            .target = target,
            .npcFound = npcFound,
            .npcDistance = npcDistance,
            .npcIsFriendly = isFriendly,
            .npcIsNeutral = isNeutral,
            .stiffnessK = currentK,
            .dampingC = c,
            .powerCurveExponent = kPowerCurveExponent,
            .maxTranslateX = kMaxTranslateX,
            .maxTranslateY = kMaxTranslateY,
            .maxTranslateZ = kMaxTranslateZ,
            .maxRollAngle  = kMaxRollAngle,
            .maxPitchAngle = kMaxPitchAngle,
            .maxYawAngle   = kMaxYawAngle
        };
    }
#endif
}
