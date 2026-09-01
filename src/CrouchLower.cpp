#include "pch.h"
#include "CrouchLower.h"
#include "RaiseSuppression.h"
#include "MovementScaling.h"
#include "SpecialScaling.h"
#include "MathUtils.h"
#include "RelaxedLower.h"
#include "FidgetSound.h"
#include "WaterRaise.h"
#include "WeightScaling.h"
#include "FatigueSystem.h"
#include "Flinch.h"

namespace
{
    using namespace CrouchLower;  // tuning constants now live in CrouchLower.h

    static constexpr float kCrouchRollAngle  = MathUtils::DegToRad(kCrouchRollAngleDeg);
    static constexpr float kCrouchPitchAngle = MathUtils::DegToRad(kCrouchPitchAngleDeg);
    static constexpr float kCrouchYawAngle   = MathUtils::DegToRad(kCrouchYawAngleDeg);

    static float s_crouchFactor   = 0.f;
    static float s_crouchVelocity = 0.f;
    static bool  s_fastRaiseActive = false;

    static bool  s_lowerFidgetFired = false;
    static bool  s_raiseFidgetFired = false;

    // Scales the lower/raise spring's base stiffness by the same contextual signals
    // RelaxedLower::GetStiffnessAndDamping / CQBAiming's ComputeEffectiveSpringK already use for
    // their own springs. Single implementation shared by Tick() and GetDebugData(), called with
    // whichever baseK (kSpringK_Normal or kSpringK_Fast) is active that frame.
    struct SpringKBreakdown
    {
        float effectiveK = 0.f;
        float weightMult = 1.f, statMult = 1.f, fatigueMult = 1.f, armCondMult = 1.f,
              moveMult = 1.f, combatPressureMult = 1.f, powerArmorMult = 1.f;
    };

    SpringKBreakdown ComputeEffectiveSpringK(float a_baseK)
    {
        const float weaponLerp     = WeightScaling::GetWeaponWeightLerp();
        const float armLerp        = WeightScaling::GetArmArmorWeightLerp();
        const float strLerp        = SpecialScaling::GetStrengthLerp();
        const float fKSpring       = FatigueSystem::GetSpringControlFactor();
        const float armCond        = FatigueSystem::GetArmConditionFactor();
        const float speedFactor    = MovementScaling::GetSpeedFactor();
        const float combatPressure = Flinch::GetCombatPressure();

        SpringKBreakdown b{};
        b.weightMult        = (1.0f - kWeightPenaltyFrac * weaponLerp) * (1.0f - kArmArmorWeightPenaltyFrac * armLerp);
        b.statMult          = 1.0f + kStrBonusFrac * strLerp;
        b.fatigueMult       = 1.0f - kFatiguePenaltyFrac * (1.0f - fKSpring);
        b.armCondMult       = 1.0f - kArmConditionPenaltyFrac * (1.0f - armCond);
        b.moveMult          = MathUtils::LinearPenaltyKMult(speedFactor, kMovePenaltyFrac);
        b.combatPressureMult = MathUtils::LinearPenaltyKMult(combatPressure, kCombatPressurePenaltyFrac);
        b.powerArmorMult    = SpecialScaling::IsInPowerArmor() ? (1.0f + kPowerArmorBonusFrac) : 1.0f;
        b.effectiveK = a_baseK * b.weightMult * b.statMult * b.fatigueMult * b.armCondMult
                     * b.moveMult * b.combatPressureMult * b.powerArmorMult;
        return b;
    }
}

namespace CrouchLower
{
    void Install()
    {
        Reset();
        F4SE::log::info("CrouchLower::Install - ready");
    }

    void Tick(float dt)
    {
        if (!kEnabled) return;

        float target = MovementScaling::IsCrouching() ? 1.0f : 0.0f;
        target *= SpecialScaling::GetLoweringMagnitudeMult();

        const bool suppressed = kIgnoreRaiseSuppression
            ? RaiseSuppression::IsADSActive()  // ADS must still neutralize crouch lower (sight alignment)
            : RaiseSuppression::IsSuppressed();

        if (suppressed || RelaxedLower::IsActive() || WaterRaise::IsActive())
        {
            target = 0.0f;
        }

        const bool isLowering = target > 0.5f;

        // Lower settle: weapon has descended far enough and spring has slowed.
        if (isLowering) {
            s_raiseFidgetFired = false;
            if (!s_lowerFidgetFired &&
                s_crouchFactor >= kLowerFidgetThreshold)
            {
                FidgetSound::PlayLowerSound();
                FidgetSound::TriggerFidget();
                s_lowerFidgetFired = true;
            }
        }
        // Raise settle: weapon has returned far enough and spring has slowed.
        else {
            s_lowerFidgetFired = false;
            if (!s_raiseFidgetFired &&
                s_crouchFactor <= kRaiseFidgetThreshold)
            {
                FidgetSound::PlayRaiseSound();
                FidgetSound::TriggerFidget();
                s_raiseFidgetFired = true;
            }
        }

        // Fast-raise is a suppression-recovery snap (fire/reversal/crouch-entry); with suppression
        // ignored, CrouchLower's own transitions no longer pair with it, so skip it entirely here.
        if (!kIgnoreRaiseSuppression && RaiseSuppression::IsFastRaiseTriggered() && s_crouchFactor > 0.05f)
        {
            s_fastRaiseActive = true;
        }

        if (s_crouchFactor <= 0.01f)
        {
            s_fastRaiseActive = false;
        }

        const float baseK = s_fastRaiseActive ? kSpringK_Fast : kSpringK_Normal;
        const float currentK = ComputeEffectiveSpringK(baseK).effectiveK;
        const float c = MathUtils::CriticalDamping(currentK, kDampingRatio);

        MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
            const float accel = currentK * (target - s_crouchFactor) - c * s_crouchVelocity;
            s_crouchVelocity += accel * stepDt;
            s_crouchFactor += s_crouchVelocity * stepDt;
        });

        s_crouchFactor = std::clamp(s_crouchFactor, -0.1f, 1.1f); // small overshoot allowed past [0,1], not hard-clamped
    }

    bool IsFastRaise()
    {
        return s_fastRaiseActive;
    }

    void Reset()
    {
        s_crouchFactor    = 0.f;
        s_crouchVelocity  = 0.f;
        s_fastRaiseActive = false;
        s_lowerFidgetFired = false;
        s_raiseFidgetFired = false;
    }

    void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate)
    {
        if (!kEnabled) {
            outTranslate = { 0.f, 0.f, 0.f };
            outRotate.MakeIdentity();
            return;
        }

        const float cf = s_crouchFactor;

        float roll   = cf * kCrouchRollAngle;
        float pitch  = cf * kCrouchPitchAngle;
        float yaw    = cf * kCrouchYawAngle;
        float transX = cf * kCrouchTranslateX;
        float transY = cf * kCrouchTranslateY;
        float transZ = cf * kCrouchTranslateVert;

        outRotate = MathUtils::GetCameraRotationMatrix(roll, pitch, yaw);
        outTranslate = { transX, transY, transZ };
    }

#ifdef GUNSAREHEAVY_OVERLAY
	DebugData GetDebugData()
	{
		bool isCrouched = MovementScaling::IsCrouching();
		float mag = SpecialScaling::GetLoweringMagnitudeMult();
		float target = isCrouched ? 1.0f : 0.0f;
		target *= mag;

		const bool suppressed = kIgnoreRaiseSuppression
			? RaiseSuppression::IsADSActive()
			: RaiseSuppression::IsSuppressed();

		if (suppressed || RelaxedLower::IsActive() || WaterRaise::IsActive())
		{
			target = 0.0f;
		}

		const float baseK = s_fastRaiseActive ? kSpringK_Fast : kSpringK_Normal;
		const SpringKBreakdown b = ComputeEffectiveSpringK(baseK);
		const float currentK = b.effectiveK;
		const float c = MathUtils::CriticalDamping(currentK, kDampingRatio);

		return DebugData{
			.crouchFactor = s_crouchFactor,
			.crouchVelocity = s_crouchVelocity,
			.fastRaiseActive = s_fastRaiseActive,
			.target = target,
			.isCrouching = isCrouched,
			.magMult = mag,
			.stiffnessK = currentK,
			.dampingC = c,
			.weightMult = b.weightMult,
			.statMult = b.statMult,
			.fatigueMult = b.fatigueMult,
			.armCondMult = b.armCondMult,
			.moveMult = b.moveMult,
			.combatPressureMult = b.combatPressureMult,
			.powerArmorMult = b.powerArmorMult,
			.maxRollAngle = kCrouchRollAngle,
			.maxPitchAngle = kCrouchPitchAngle,
			.maxYawAngle = kCrouchYawAngle,
			.maxTranslateX = kCrouchTranslateX,
			.maxTranslateY = kCrouchTranslateY,
			.maxTranslateVert = kCrouchTranslateVert
		};
	}
#endif
}
