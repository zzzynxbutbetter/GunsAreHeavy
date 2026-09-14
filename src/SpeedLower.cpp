#include "pch.h"
#include "SpeedLower.h"
#include "RaiseSuppression.h"
#include "MathUtils.h"
#include "SpecialScaling.h"
#include "MovementScaling.h"
#include "RelaxedLower.h"
#include "FidgetSound.h"
#include "WeightScaling.h"
#include "FatigueSystem.h"
#include "Flinch.h"

namespace
{
    using namespace SpeedLower;  // tuning constants now live in SpeedLower.h

    static constexpr float kMaxRollAngle  = MathUtils::DegToRad(kMaxRollAngleDeg);
    static constexpr float kMaxPitchAngle = MathUtils::DegToRad(kMaxPitchAngleDeg);
    static constexpr float kMaxYawAngle   = MathUtils::DegToRad(kMaxYawAngleDeg);
    static constexpr float kPistolRollAngle  = MathUtils::DegToRad(kPistolRollAngleDeg);
    static constexpr float kPistolPitchAngle = MathUtils::DegToRad(kPistolPitchAngleDeg);
    static constexpr float kPistolYawAngle   = MathUtils::DegToRad(kPistolYawAngleDeg);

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

    static float s_lowerFactor    = 0.f;
    static float s_lowerVelocity  = 0.f;
    static bool  s_fastRaiseActive = false;

    static float s_strafeLateralFactor   = 0.f;
    static float s_strafeLateralVelocity = 0.f;

    static float s_smoothedSpeed = 0.f;

    static FidgetSound::FidgetState s_fidgetState{};

    float SpeedFactor(float speed) noexcept
    {
        const float threshold = MovementScaling::GetMovingThreshold();
        const float speedMax  = MovementScaling::GetRefSpeed();

        if (speed <= threshold) return 0.f;
        const float t = std::clamp(
            (speed - threshold) / (speedMax - threshold), 0.f, 1.f);
        return std::pow(t, SpeedLower::kLoweringCurveExp);
    }

    // Scales a base spring stiffness by the same contextual signals CrouchLower's
    // ComputeEffectiveSpringK already uses — one shared multiplier set, applied to whichever
    // baseK (Normal/Fast/Strafe) the caller passes in. No movement penalty (redundant — this
    // whole feature is already speed-driven); combat pressure is a BONUS here (stiffer), not a
    // penalty — matches RelaxedLower's Raise spring direction.
    struct SpringKBreakdown
    {
        float effectiveK = 0.f;
        float weightMult = 1.f, statMult = 1.f, fatigueMult = 1.f, armCondMult = 1.f,
              crouchMult = 1.f, combatPressureMult = 1.f, powerArmorMult = 1.f;
    };

    SpringKBreakdown ComputeEffectiveSpringK(float a_baseK)
    {
        const float weaponLerp     = WeightScaling::GetWeaponWeightLerp();
        const float armLerp        = WeightScaling::GetArmArmorWeightLerp();
        const float strLerp        = SpecialScaling::GetStrengthLerp();
        const float fKSpring       = FatigueSystem::GetSpringControlFactor();
        const float armCond        = FatigueSystem::GetArmConditionFactor();
        const float crouchBlend    = MovementScaling::GetCrouchBlend();
        const float combatPressure = Flinch::GetCombatPressure();

        SpringKBreakdown b{};
        b.weightMult        = MathUtils::PenaltyMult(kWeightPenaltyFrac, weaponLerp) * MathUtils::PenaltyMult(kArmArmorWeightPenaltyFrac, armLerp);
        b.statMult          = MathUtils::BonusMult(kStrBonusFrac, strLerp);
        b.fatigueMult       = MathUtils::PenaltyMult(kFatiguePenaltyFrac, 1.0f - fKSpring);
        b.armCondMult       = MathUtils::PenaltyMult(kArmConditionPenaltyFrac, 1.0f - armCond);
        b.crouchMult        = MathUtils::BonusMult(kCrouchBonusFrac, crouchBlend);
        b.combatPressureMult = MathUtils::BonusMult(kCombatPressureBonusFrac, combatPressure);
        b.powerArmorMult    = MathUtils::ConditionalBonusMult(SpecialScaling::IsInPowerArmor(), kPowerArmorBonusFrac);
        b.effectiveK = a_baseK * b.weightMult * b.statMult * b.fatigueMult * b.armCondMult
                     * b.crouchMult * b.combatPressureMult * b.powerArmorMult;
        return b;
    }
}

namespace SpeedLower
{
    void Install()
    {
        Reset();
        F4SE::log::info("SpeedLower::Install - ready");
    }

    void Tick(float dt)
    {
        if (!kEnabled) return;

        const float speed = MovementScaling::GetCurrentSpeed();
        s_smoothedSpeed = s_smoothedSpeed + (speed - s_smoothedSpeed) * (std::min)(1.0f, dt * 8.0f);

        float target = SpeedFactor(s_smoothedSpeed) * SpecialScaling::GetLoweringMagnitudeMult();

        if (RaiseSuppression::IsSuppressed() || RelaxedLower::IsActive())
        {
            target = 0.f;
        }

        const bool isLowering = target > 0.5f;

        FidgetSound::UpdateLowerRaiseFidget(s_fidgetState, isLowering, std::fabs(s_lowerVelocity),
            kFidgetSettleSpeedThreshold);

        if (RaiseSuppression::IsFastRaiseTriggered() && s_lowerFactor > 0.05f)
        {
            s_fastRaiseActive = true;
        }

        if (s_lowerFactor <= 0.01f)
        {
            s_fastRaiseActive = false;
        }

        const float baseK = s_fastRaiseActive ? kSpringK_Fast : kSpringK_Normal;
        const float currentK = ComputeEffectiveSpringK(baseK).effectiveK;
        const float c = MathUtils::CriticalDamping(currentK, kDampingRatio);

        MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
            const float accel = currentK * (target - s_lowerFactor) - c * s_lowerVelocity;
            s_lowerVelocity += accel * stepDt;
            s_lowerFactor += s_lowerVelocity * stepDt;
        });

        s_lowerFactor = std::clamp(s_lowerFactor, -0.1f, 1.1f); // small overshoot allowed past [0,1], not hard-clamped

        const float lateralTarget = (RaiseSuppression::IsSuppressed() || RelaxedLower::IsActive())
            ? 0.f
            : MovementScaling::GetStrafeFactor() * kMaxStrafeLateral * SpecialScaling::GetLoweringMagnitudeMult();
        const float lateralBaseK = s_fastRaiseActive ? kSpringK_Fast : kSpringK_Strafe;
        const float lateralK = ComputeEffectiveSpringK(lateralBaseK).effectiveK;
        const float cStrafe = MathUtils::CriticalDamping(lateralK, kDampingRatio);
        MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
            const float accel = lateralK * (lateralTarget - s_strafeLateralFactor)
                              - cStrafe * s_strafeLateralVelocity;
            s_strafeLateralVelocity += accel * stepDt;
            s_strafeLateralFactor   += s_strafeLateralVelocity * stepDt;
        });
        s_strafeLateralFactor = std::clamp(s_strafeLateralFactor, -1.5f * kMaxStrafeLateral, 1.5f * kMaxStrafeLateral);
    }

    bool IsFastRaise() { return s_fastRaiseActive; }

    void Reset()
    {
        s_lowerFactor          = 0.f;
        s_lowerVelocity        = 0.f;
        s_fastRaiseActive      = false;
        s_smoothedSpeed        = 0.f;
        s_fidgetState          = {};
        s_strafeLateralFactor  = 0.f;
        s_strafeLateralVelocity = 0.f;
    }

    void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate)
    {
        if (!kEnabled) {
            outTranslate = { 0.f, 0.f, 0.f };
            outRotate.MakeIdentity();
            return;
        }

        const float lf = s_lowerFactor;
        const bool  isPistol = kUsePistolPose && IsPistolEquipped();

        float roll   = lf * (isPistol ? kPistolRollAngle  : kMaxRollAngle);
        float pitch  = lf * (isPistol ? kPistolPitchAngle : kMaxPitchAngle);
        float yaw    = lf * (isPistol ? kPistolYawAngle   : kMaxYawAngle);
        float transX = s_strafeLateralFactor;
        float transY = lf * (isPistol ? kPistolTranslateY    : kMaxTranslateY);
        float transZ = lf * (isPistol ? kPistolTranslateVert : kMaxTranslateVert);

        outRotate = MathUtils::GetCameraRotationMatrix(roll, pitch, yaw);
        outTranslate = { transX, transY, transZ };
    }

#ifdef GUNSAREHEAVY_OVERLAY
	DebugData GetDebugData()
	{
		const float speed = s_smoothedSpeed;
		const float spdFact = SpeedFactor(speed);
		const float magMult = SpecialScaling::GetLoweringMagnitudeMult();

		float target = spdFact * magMult;
		if (RaiseSuppression::IsSuppressed() || RelaxedLower::IsActive())
		{
			target = 0.f;
		}

		const float baseK = s_fastRaiseActive ? kSpringK_Fast : kSpringK_Normal;
		const SpringKBreakdown b = ComputeEffectiveSpringK(baseK);
		const float currentK = b.effectiveK;
		const float c = MathUtils::CriticalDamping(currentK, kDampingRatio);

		return DebugData{
			.lowerFactor = s_lowerFactor,
			.lowerVelocity = s_lowerVelocity,
			.fastRaiseActive = s_fastRaiseActive,
			.strafeLateralFactor = s_strafeLateralFactor,
			.strafeLateralVelocity = s_strafeLateralVelocity,
			.smoothedSpeed = s_smoothedSpeed,
			.target = target,
			.speedFactor = spdFact,
			.magMult = magMult,
			.stiffnessK = currentK,
			.dampingC = c,
			.weightMult = b.weightMult,
			.statMult = b.statMult,
			.fatigueMult = b.fatigueMult,
			.armCondMult = b.armCondMult,
			.crouchMult = b.crouchMult,
			.combatPressureMult = b.combatPressureMult,
			.powerArmorMult = b.powerArmorMult,
			.maxStrafeLateral = kMaxStrafeLateral,
			.maxTranslateY = kMaxTranslateY,
			.maxTranslateVert = kMaxTranslateVert,
			.maxRollAngle = kMaxRollAngle,
			.maxPitchAngle = kMaxPitchAngle,
			.maxYawAngle = kMaxYawAngle,
			.isPistolEquipped = IsPistolEquipped()
		};
	}
#endif
}
