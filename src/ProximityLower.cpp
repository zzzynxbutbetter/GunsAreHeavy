#include "pch.h"
#include "ProximityLower.h"
#include "RaiseSuppression.h"
#include "MathUtils.h"
#include "RelaxedLower.h"
#include "RaycastUtils.h"
#include "WaterRaise.h"
#include "PitchLeveling.h"
#include "FidgetSound.h"

namespace
{
    using namespace ProximityLower;  // tuning constants now live in ProximityLower.h

    // Detection-ray "no hit" sentinel — runtime since the range is tunable.
    float NoHit() noexcept { return kMaxDist.value; }

    // While the steep-pitch exclusion is active, hits on near-horizontal surfaces (|normal.z|) are dropped as floor/ceiling.
    // See ARCHITECTURE.md#PitchLeveling.
    constexpr float kFlatSurfaceNormalZ = 0.7f;

    static float s_lowerFactor   = 0.0f;
    static float s_lowerVelocity = 0.0f;
    static bool  s_fastRaiseActive = false;
    static bool  s_npcDominant     = false;

    static FidgetSound::SettleFidgetState s_fidgetState{}; // see ARCHITECTURE.md#FidgetSound

#ifdef GUNSAREHEAVY_OVERLAY
    static ProximityLower::RayDebugData s_rayDebug{};
#endif

    // ── Physics raycast ───────────────────────────────────────────────────────
    float DoRaycast()
    {
        if (!RaycastUtils::TryInitLayer()) return NoHit();

        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) return NoHit();
        auto* cell = RaycastUtils::GetCellForPlayer();
        if (!cell) return NoHit();

        auto* cam     = RE::PlayerCamera::GetSingleton();
        auto* camRoot = cam ? cam->cameraRoot.get() : nullptr;
        if (!camRoot) return NoHit();

        // Forward direction from player angles (same convention as CameraHooks).
        const float az    = player->data.angle.z;
        const float ax    = player->data.angle.x;
        const float cosAx = std::cos(ax);
        const float sinAx = std::sin(ax);
        const float normX = std::sin(az) * cosAx;
        const float normY = std::cos(az) * cosAx;
        const float normZ = -sinAx;

        // Exclude ground/water hits while WaterRaise is active — otherwise the ray hitting the
        // water plane reads as "close to an obstacle" and fights WaterRaise's own raise pose.
        const bool suppressGroundWater = WaterRaise::IsMuzzleUnderClearance() || WaterRaise::IsActive();

        // Same exclusion, triggered by a steep PitchLeveling angle instead.
        const bool suppressGroundWaterPitch = PitchLeveling::ShouldExcludeGroundFromProximity();

        std::uint64_t excludeMask = 0;
        if (suppressGroundWater || suppressGroundWaterPitch) {
            excludeMask |= RaycastUtils::kLayerWater | RaycastUtils::kLayerTerrain;
        }

        const RE::NiPoint3 cameraPos = camRoot->world.translate;
        float dist  = RaycastUtils::CastRay3D(cell, cameraPos, normX, normY, normZ, kMaxDist, excludeMask);
        bool hasHit = dist < RaycastUtils::kNoHit;

        const float hitNormalZ = hasHit ? RaycastUtils::GetLastHitNormalZ() : 0.0f;
        const bool flatRejected = hasHit && suppressGroundWaterPitch && std::abs(hitNormalZ) >= kFlatSurfaceNormalZ;
        if (flatRejected) {
            dist = RaycastUtils::kNoHit;
            hasHit = false;
        }

#ifdef GUNSAREHEAVY_OVERLAY
        s_rayDebug = { cameraPos, normX, normY, normZ, dist, hasHit, kMaxDist, suppressGroundWater, suppressGroundWaterPitch, hitNormalZ, flatRejected };
#endif

        if (!hasHit) return NoHit();
        return dist;
    }

    float ProximityFactor(float dist) noexcept
    {
        if (dist >= kMaxDist) return 0.0f;
        if (dist <= kMinDist) return 1.0f;
        float linearFactor = 1.0f - (dist - kMinDist) / (kMaxDist - kMinDist);
        return std::pow(linearFactor, kPowerCurveExponent);
    }

    // The Simulate Wall/NPC toggles force one channel to 1.0 and the other to 0; the gates that raise the weapon
    // still apply. Shared by Tick() and GetDebugData().
    bool IsSimulatingProximity() noexcept { return kSimWall || kSimNPC; }

    // Shared by Tick() and GetDebugData().
    struct NPCLowerInfo
    {
        float factor = 0.f;
        bool  found = false;
        float distance = 0.f;
        bool  isFriendly = false;
        bool  isNeutral = false;
    };

    // See ARCHITECTURE.md#Pistol-pose-override.
    RE::BGSKeyword* GetPistolKeyword()
    {
        static auto* kwd = RE::TESForm::GetFormByID<RE::BGSKeyword>(0x0001F948);
        return kwd;
    }

    bool IsPistolEquipped()
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !player->currentProcess || !player->currentProcess->middleHigh) return false;
        auto* kywd = GetPistolKeyword();
        if (!kywd) return false;

        for (const auto& equip : player->currentProcess->middleHigh->equippedItems) {
            if (equip.item.object && equip.item.object->IsWeapon()) {
                auto* weapon   = static_cast<RE::TESObjectWEAP*>(equip.item.object);
                auto* instData = static_cast<RE::TESObjectWEAP::InstanceData*>(equip.item.instanceData.get());
                return weapon->HasKeyword(kywd, instData);
            }
        }
        return false;
    }

    NPCLowerInfo GetNPCLowerInfo()
    {
        NPCLowerInfo info{};

        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) return info;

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

        if (!actor || actor->IsDead(false) || actor->GetHostileToActor(player)) return info;

        const float dist = (float)std::sqrt(MathUtils::DistSq(player->data.location, actor->data.location));
        if (dist >= kFriendlyMaxDist) return info;

        info.found = true;
        info.distance = dist;

        float npcFactor = 1.0f;
        if (dist > kFriendlyMinDist) {
            float linear = 1.0f - (dist - kFriendlyMinDist) / (kFriendlyMaxDist - kFriendlyMinDist);
            npcFactor = std::pow(linear, kPowerCurveExponent);
        }

        auto* dfm = RE::BGSDefaultObjectManager::GetSingleton();
        auto* playerFaction = dfm ? dfm->GetDefaultObject<RE::TESFaction>(RE::DEFAULT_OBJECT::kPlayerFaction) : nullptr;
        info.isFriendly = playerFaction && actor->IsInFaction(playerFaction);
        info.isNeutral = !info.isFriendly;

        info.factor = info.isFriendly
            ? (kLowerOnFriendly ? npcFactor : 0.0f)
            : (kLowerOnNeutral ? npcFactor : 0.0f);
        return info;
    }
}

// Public API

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

    // Mutually exclusive: turning one on turns the other off (direct .value write). Turning the active one off latches
    // the fast spring for the raise when Simulate Fast Raise is on. See ARCHITECTURE.md#ProximityLower.
    void OnSimProximityChanged(bool a_isNpc, bool a_on)
    {
        if (a_on) {
            (a_isNpc ? kSimWall : kSimNPC).value = false;
        } else if (kSimFastRaise) {
            s_fastRaiseActive = true;
        }
    }

    // Pose simulations only show up while lowered, so they start a wall lowering if none is running.
    void EngageSimLoweringIfIdle()
    {
        if (!kSimWall && !kSimNPC) {
            kSimWall.value = true;
        }
    }

    void KeepObstacleMaxAboveMin() { if (kMaxDist.value < kMinDist.value) kMaxDist.value = kMinDist.value; }
    void KeepObstacleMinBelowMax() { if (kMinDist.value > kMaxDist.value) kMinDist.value = kMaxDist.value; }
    void KeepNpcMaxAboveMin()      { if (kFriendlyMaxDist.value < kFriendlyMinDist.value) kFriendlyMaxDist.value = kFriendlyMinDist.value; }
    void KeepNpcMinBelowMax()      { if (kFriendlyMinDist.value > kFriendlyMaxDist.value) kFriendlyMinDist.value = kFriendlyMaxDist.value; }

    void Reset()
    {
        s_lowerFactor     = 0.0f;
        s_lowerVelocity   = 0.0f;
        s_fastRaiseActive = false;
        s_npcDominant     = false;
        s_fidgetState     = {};
    }

    void Tick(float dt)
    {
        if (!kEnabled) return;

        float proxFactor, npcFactor;
        if (IsSimulatingProximity()) {
            proxFactor = kSimWall ? 1.0f : 0.0f;
            npcFactor  = kSimNPC  ? 1.0f : 0.0f;
        } else {
            proxFactor = ProximityFactor(DoRaycast());
            npcFactor  = GetNPCLowerInfo().factor;
        }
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

        FidgetSound::TryTriggerSettleFidget(s_fidgetState, std::fabs(s_lowerVelocity), kFidgetSettleSpeedThreshold);
    }

    void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate)
    {
        if (!kEnabled) {
            outTranslate = { 0.f, 0.f, 0.f };
            outRotate.MakeIdentity();
            return;
        }

        const float lf = s_lowerFactor;
        const float rf = kSimWaterRaise ? 1.0f : std::clamp(WaterRaise::GetRaiseFactor(), 0.f, 1.f);

        const bool  isPistol  = kSimPistolPose || (kUsePistolPose && IsPistolEquipped());
        const float baseRoll  = MathUtils::DegToRad(isPistol ? kPistolRollAngleDeg  : kMaxRollAngleDeg);
        const float basePitch = MathUtils::DegToRad(isPistol ? kPistolPitchAngleDeg : kMaxPitchAngleDeg);
        const float baseYaw   = MathUtils::DegToRad(isPistol ? kPistolYawAngleDeg   : kMaxYawAngleDeg);
        const float baseTX    = isPistol ? kPistolTranslateX : kMaxTranslateX;
        const float baseTY    = isPistol ? kPistolTranslateY : kMaxTranslateY;
        const float baseTZ    = isPistol ? kPistolTranslateZ : kMaxTranslateZ;

        // Lerp angles/translate (never NiMatrix3 directly — not orthonormal-preserving) between
        // the lowered and ProximityWaterRaise poses, weighted by rf; both stay scaled by lf.
        const float roll  = lf * MathUtils::Lerp(baseRoll,  MathUtils::DegToRad(kProximityWaterRaiseRollDeg),  rf);
        const float pitch = lf * MathUtils::Lerp(basePitch, MathUtils::DegToRad(kProximityWaterRaisePitchDeg), rf);
        const float yaw   = lf * MathUtils::Lerp(baseYaw,   MathUtils::DegToRad(kProximityWaterRaiseYawDeg),   rf);
        outRotate = MathUtils::GetCameraRotationMatrix(roll, pitch, yaw);

        // Z not blended — WaterRaise's own clearance-tracking Z addition handles it independently.
        outTranslate = {
            lf * MathUtils::Lerp(baseTX, kProximityWaterRaiseX, rf),
            lf * MathUtils::Lerp(baseTY, kProximityWaterRaiseY, rf),
            lf * baseTZ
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

        const NPCLowerInfo npcInfo = GetNPCLowerInfo();
        const bool npcFound = npcInfo.found;
        const float npcDistance = npcInfo.distance;
        const bool isFriendly = npcInfo.isFriendly;
        const bool isNeutral = npcInfo.isNeutral;
        float npcFactor = npcInfo.factor;

        if (IsSimulatingProximity()) {
            proxFactor = kSimWall ? 1.0f : 0.0f;
            npcFactor  = kSimNPC  ? 1.0f : 0.0f;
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
            .fidgetSpeed = std::fabs(s_lowerVelocity),
            .fidgetWasMoving = s_fidgetState.wasMoving,
            .maxTranslateX = kMaxTranslateX,
            .maxTranslateY = kMaxTranslateY,
            .maxTranslateZ = kMaxTranslateZ,
            .maxRollAngle  = MathUtils::DegToRad(kMaxRollAngleDeg),
            .maxPitchAngle = MathUtils::DegToRad(kMaxPitchAngleDeg),
            .maxYawAngle   = MathUtils::DegToRad(kMaxYawAngleDeg),
            .isPistolEquipped = IsPistolEquipped()
        };
    }
#endif
}
