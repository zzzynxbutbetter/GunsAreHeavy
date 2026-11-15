#include "pch.h"
#include "WaterRaise.h"
#include "AnimEventHook.h"
#include "CameraHooks.h"
#include "WetShiver.h"
#include "MathUtils.h"

// See ARCHITECTURE.md#WaterRaise.

namespace
{
    using namespace WaterRaise;

    // Two channels of one spring, integrated together in Tick().
    static float s_raiseZ         = 0.0f;
    static float s_raiseZVelocity = 0.0f;
    static float s_raiseFactor    = 0.0f;

    static float s_levelFactor         = 0.0f;
    static float s_levelFactorVelocity = 0.0f;
    static float s_downPitch           = 0.0f;

    static bool s_muzzleUnderClearance = false;

#ifdef GUNSAREHEAVY_OVERLAY
    static WaterRaise::DebugData s_lastDebug{};
#endif

    struct Measurements
    {
        bool  haveWater  = false;
        bool  haveNode   = false;
        bool  haveMuzzle = false;

        float waterHeightGame = 0.f;

        float nodeWorldZ         = 0.f;
        float nodeClearance      = 0.f;
        float nodeMuzzleHorizDist = 0.f;

        float muzzleWorldZ  = 0.f;
        float muzzleClearance = 0.f;

        float zTarget           = 0.f;
        float levelFactorTarget = 0.f;
    };

    Measurements ComputeMeasurements()
    {
        Measurements m{};

        if (AnimEventHook::IsMeleeEquipped()) {
            return m;
        }

        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) return m;

        float waterHeightGame = 0.f;
        if (!WetShiver::TryGetWaterHeightGame(waterHeightGame)) {
            return m;
        }
        m.haveWater = true;
        m.waterHeightGame = waterHeightGame;

        // True world camera position, not the render-relative "Camera" bone — see ARCHITECTURE.md#WaterRaise.
        RE::NiPoint3 camPos{ 0.f, 0.f, 0.f };
        if (auto* cam = RE::PlayerCamera::GetSingleton(); cam && cam->cameraRoot) {
            camPos = cam->cameraRoot->world.translate;
        }
        if (camPos.x == 0.f && camPos.y == 0.f && camPos.z == 0.f) {
            camPos = { player->data.location.x, player->data.location.y, player->data.location.z + 120.f };
        }

        const RE::NiPoint3 nodeCamRel = CameraHooks::GetWeaponNodeCamRelRenderPos();
        if (nodeCamRel.x != FLT_MAX) {
            m.haveNode = true;
            m.nodeWorldZ = camPos.z + nodeCamRel.z;
            m.nodeClearance = m.nodeWorldZ - waterHeightGame;
            m.zTarget = std::max(0.0f, kMuzzleClearanceTarget.value - m.nodeClearance);
        }

        const RE::NiPoint3 muzCamRel = CameraHooks::GetMuzzleCamRelRenderPos();
        if (muzCamRel.x != FLT_MAX) {
            m.haveMuzzle = true;
            m.muzzleWorldZ = camPos.z + muzCamRel.z;
            m.muzzleClearance = m.muzzleWorldZ - waterHeightGame;

            const float muzzleDeficit = kMuzzleClearanceTarget.value - m.muzzleClearance;
            m.levelFactorTarget = std::clamp(s_levelFactor + muzzleDeficit * kLevelFactorGain.value, 0.0f, 1.0f);

            if (m.haveNode) {
                const RE::NiPoint3 horizDelta{
                    nodeCamRel.x - muzCamRel.x,
                    nodeCamRel.y - muzCamRel.y,
                    0.f
                };
                m.nodeMuzzleHorizDist = std::sqrt(MathUtils::LenSq(horizDelta));
            }
        }

        return m;
    }
}

namespace WaterRaise
{
    void Install()
    {
        Reset();
        F4SE::log::info("WaterRaise::Install - ready");
    }

    void Tick(float dt)
    {
        if (!kEnabled.value) {
            Reset();   // clear so the getters other systems read don't freeze mid-raise
            return;
        }

        Measurements m = ComputeMeasurements();
        if (kSimWaterRaise.value) {
            m.zTarget = kRaiseZFullPoseRange.value;
            m.levelFactorTarget = 1.0f;
        }

        s_muzzleUnderClearance = m.haveMuzzle && (m.muzzleClearance < kMuzzleClearanceTarget.value);

        s_downPitch = 0.0f;
        if (auto* player = RE::PlayerCharacter::GetSingleton()) {
            s_downPitch = std::max(0.0f, player->data.angle.x);
        }

        const float c = MathUtils::CriticalDamping(kSpringK.value, kDampingRatio.value);
        MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
            MathUtils::StepSpring(m.zTarget, s_raiseZ, s_raiseZVelocity, kSpringK.value, c, stepDt);
            MathUtils::StepSpring(m.levelFactorTarget, s_levelFactor, s_levelFactorVelocity, kSpringK.value, c, stepDt);
        });

        if (s_raiseZ <= -0.5f && s_raiseZVelocity < 0.0f) {
            s_raiseZVelocity = 0.0f;
        }
        s_raiseZ = std::max(s_raiseZ, -0.5f);

        s_raiseFactor = std::clamp(s_raiseZ / kRaiseZFullPoseRange.value, 0.0f, 1.0f);

        if (s_levelFactor >= 1.0f && s_levelFactorVelocity > 0.0f) s_levelFactorVelocity = 0.0f;
        if (s_levelFactor <= 0.0f && s_levelFactorVelocity < 0.0f) s_levelFactorVelocity = 0.0f;
        s_levelFactor = std::clamp(s_levelFactor, 0.0f, 1.0f);

        if (s_raiseFactor >= kInputBlockThreshold.value) {
            if (auto* player = RE::PlayerCharacter::GetSingleton()) {
                if (player->sprintToggled) {
                    player->sprintToggled = false;
                    player->NotifyAnimationGraphImpl("SprintStop");
                }
            }
        }

#ifdef GUNSAREHEAVY_OVERLAY
        s_lastDebug = DebugData{
            .raiseFactor = s_raiseFactor,
            .raiseZ = s_raiseZ,
            .raiseZVelocity = s_raiseZVelocity,
            .zTarget = m.zTarget,
            .haveMuzzle = m.haveMuzzle,
            .haveWater = m.haveWater,
            .muzzleWorldZ = m.muzzleWorldZ,
            .waterHeightGame = m.waterHeightGame,
            .clearance = m.muzzleClearance,
            .haveNode = m.haveNode,
            .nodeWorldZ = m.nodeWorldZ,
            .nodeClearance = m.nodeClearance,
            .nodeMuzzleHorizDist = m.nodeMuzzleHorizDist,
            .stiffnessK = kSpringK.value,
            .dampingC = c,
            .levelFactor = s_levelFactor,
            .levelFactorVelocity = s_levelFactorVelocity,
            .levelFactorTarget = m.levelFactorTarget,
            .maxRollAngle = MathUtils::DegToRad(kRaiseRollAngleDeg.value),
            .maxPitchAngle = MathUtils::DegToRad(kRaisePitchAngleDeg.value),
            .maxYawAngle = MathUtils::DegToRad(kRaiseYawAngleDeg.value),
            .maxTranslateX = kRaiseTranslateX.value,
            .maxTranslateY = kRaiseTranslateY.value,
            .downPitch = s_downPitch
        };
#endif
    }

    void Reset()
    {
        s_raiseZ               = 0.f;
        s_raiseZVelocity       = 0.f;
        s_raiseFactor          = 0.f;
        s_levelFactor          = 0.f;
        s_levelFactorVelocity  = 0.f;
        s_downPitch            = 0.f;
        s_muzzleUnderClearance = false;
    }

    void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate)
    {
        if (!kEnabled.value) {
            outTranslate = { 0.f, 0.f, 0.f };
            outRotate.MakeIdentity();
            return;
        }

        const float rf = s_raiseFactor;

        const RE::NiMatrix3 raisePoseRot = MathUtils::GetCameraRotationMatrix(rf * MathUtils::DegToRad(kRaiseRollAngleDeg.value),
                                                                                rf * MathUtils::DegToRad(kRaisePitchAngleDeg.value),
                                                                                rf * MathUtils::DegToRad(kRaiseYawAngleDeg.value));

        // See ARCHITECTURE.md#WaterRaise for the composition-order caveat.
        const RE::NiMatrix3 levelCorrection = MathUtils::GetCameraRotationMatrix(
            0.f, s_downPitch * s_levelFactor, 0.f);

        outRotate = MathUtils::MatMul(levelCorrection, raisePoseRot);
        outTranslate = { rf * kRaiseTranslateX.value, rf * kRaiseTranslateY.value, s_raiseZ };
    }

    bool IsActive()
    {
        return s_raiseFactor > 0.05f || s_raiseZ > 0.5f || s_levelFactor > 0.05f;
    }

    bool IsMuzzleUnderClearance()
    {
        return s_muzzleUnderClearance;
    }

    float GetRaiseFactor()
    {
        return s_raiseFactor;
    }

    float GetLevelCorrectionRad()
    {
        return s_downPitch * s_levelFactor;
    }

    float GetRaiseZ()
    {
        return s_raiseZ;
    }

    float GetInputBlockThreshold()
    {
        return kInputBlockThreshold.value;
    }

#ifdef GUNSAREHEAVY_OVERLAY
    DebugData GetDebugData()
    {
        return s_lastDebug;
    }
#endif
}
