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

    static float s_crouchFactor   = 0.f;
    static float s_crouchVelocity = 0.f;
    static bool  s_fastRaiseActive = false;

    static FidgetSound::FidgetState s_fidgetState{};

    // Scales the active spring's base stiffness (Normal or Fast) by the contextual signals; shared by Tick()
    // and GetDebugData(). Simulate toggles isolate terms. See ARCHITECTURE.md#CrouchLower.
    struct SpringKBreakdown
    {
        float effectiveK = 0.f;
        float weightMult = 1.f, statMult = 1.f, fatigueMult = 1.f, armCondMult = 1.f,
              moveMult = 1.f, combatPressureMult = 1.f, powerArmorMult = 1.f;
    };

    SpringKBreakdown ComputeEffectiveSpringK(float a_baseK)
    {
        const bool simWeapon         = kSimWeightPenalty;
        const bool simArmArmor       = kSimArmArmorWeightPenalty;
        const bool simFatigue        = kSimFatiguePenalty;
        const bool simStr            = kSimStrBonus;
        const bool simMove           = kSimMovePenalty;
        const bool simPowerArmor     = kSimPowerArmorBonus;
        const bool simArmCond        = kSimArmConditionPenalty;
        const bool simCombatPressure = kSimCombatPressurePenalty;
        const bool anySim = simWeapon || simArmArmor || simFatigue || simStr || simMove ||
            simPowerArmor || simArmCond || simCombatPressure;

        const float weaponLerp = simWeapon ? 1.0f : (anySim ? 0.0f : WeightScaling::GetWeaponWeightLerp());
        const float armLerp    = simArmArmor ? 1.0f : (anySim ? 0.0f : WeightScaling::GetArmArmorWeightLerp());
        const float strLerp    = simStr ? 1.0f : (anySim ? 0.0f : SpecialScaling::GetStrengthLerp());
        // fatigueFactor/armCond read as "1.0 = full/no penalty" — force 0.0 to simulate 0 AP / fully
        // crippled, or 1.0 (the neutral/no-penalty value) while some OTHER term is being isolated.
        const float fatigueFactor = simFatigue ? 0.0f : (anySim ? 1.0f : FatigueSystem::GetControlFactor());
        const float armCond  = simArmCond ? 0.0f : (anySim ? 1.0f : FatigueSystem::GetArmConditionFactor());
        const float speedFactor    = simMove ? 1.0f : (anySim ? 0.0f : MovementScaling::GetSpeedFactor());
        const float combatPressure = simCombatPressure ? 1.0f : (anySim ? 0.0f : Flinch::GetCombatPressure());
        const bool  powerArmorActive = simPowerArmor ? true : (anySim ? false : SpecialScaling::IsInPowerArmor());

        SpringKBreakdown b{};
        b.weightMult        = (1.0f - kWeightPenaltyFrac * weaponLerp) * (1.0f - kArmArmorWeightPenaltyFrac * armLerp);
        b.statMult          = 1.0f + kStrBonusFrac * strLerp;
        b.fatigueMult       = 1.0f - kFatiguePenaltyFrac * (1.0f - fatigueFactor);
        b.armCondMult       = 1.0f - kArmConditionPenaltyFrac * (1.0f - armCond);
        b.moveMult          = MathUtils::LinearPenaltyKMult(speedFactor, kMovePenaltyFrac);
        b.combatPressureMult = MathUtils::LinearPenaltyKMult(combatPressure, kCombatPressurePenaltyFrac);
        b.powerArmorMult    = powerArmorActive ? (1.0f + kPowerArmorBonusFrac) : 1.0f;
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

    // Keeps both Normal/Fast sim toggles mirrored (direct .value writes) and latches s_fastRaiseActive, like a real
    // fast-raise edge, so the chosen spring survives until the pose settles. See ARCHITECTURE.md#CrouchLower.
    void SyncSimCrouchPose(bool a_value, bool a_fromFast)
    {
        kSimCrouchPoseNormal.value = a_value;
        kSimCrouchPoseFast.value   = a_value;
        s_fastRaiseActive = a_fromFast;
    }

    void Tick(float dt)
    {
        if (!kEnabled) return;

        const bool simActive = kSimCrouchPoseNormal || kSimCrouchPoseFast;

        float target;
        if (simActive) {
            // Preview: force the pose on/off, bypassing real crouch state and every gate below.
            target = kSimCrouchPoseNormal ? 1.0f : 0.0f;
        } else {
            target = MovementScaling::IsCrouching() ? 1.0f : 0.0f;
            target *= SpecialScaling::GetLoweringMagnitudeMult();

            // kIgnoreRaiseSuppression's MEANING is flipped from the pre-conversion constant — true
            // now means "use firing suppression" (see CrouchLower.h).
            const bool suppressed = kIgnoreRaiseSuppression
                ? RaiseSuppression::IsSuppressed()
                : RaiseSuppression::IsADSActive();  // ADS must still neutralize crouch lower (sight alignment)

            if (suppressed || RelaxedLower::IsActive() || WaterRaise::IsActive()) {
                target = 0.0f;
            }
        }

        const bool isLowering = target > 0.5f;

        FidgetSound::UpdateLowerRaiseFidget(s_fidgetState, isLowering, std::fabs(s_crouchVelocity),
            kFidgetSettleSpeedThreshold);

        // Only real detection may set s_fastRaiseActive while no simulate preview runs, so it can't override
        // the toggle's spring choice. The settle-based reset below always applies.
        if (!simActive && kIgnoreRaiseSuppression && RaiseSuppression::IsFastRaiseTriggered() && s_crouchFactor > 0.05f)
        {
            s_fastRaiseActive = true;
        }

        // Also requires target <= 0.01f: an enable transition starts near 0 too, and would discard the latch.
        // See ARCHITECTURE.md#CrouchLower.
        if (s_crouchFactor <= 0.01f && target <= 0.01f)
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
        s_fidgetState = {};
    }

    void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate)
    {
        if (!kEnabled) {
            outTranslate = { 0.f, 0.f, 0.f };
            outRotate.MakeIdentity();
            return;
        }

        const float cf = s_crouchFactor;

        float roll   = cf * MathUtils::DegToRad(kCrouchRollAngleDeg);
        float pitch  = cf * MathUtils::DegToRad(kCrouchPitchAngleDeg);
        float yaw    = cf * MathUtils::DegToRad(kCrouchYawAngleDeg);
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
		const bool simActive = kSimCrouchPoseNormal || kSimCrouchPoseFast;
		float target = simActive ? (kSimCrouchPoseNormal ? 1.0f : 0.0f) : (isCrouched ? 1.0f : 0.0f) * mag;

		if (!simActive) {
			const bool suppressed = kIgnoreRaiseSuppression
				? RaiseSuppression::IsSuppressed()
				: RaiseSuppression::IsADSActive();

			if (suppressed || RelaxedLower::IsActive() || WaterRaise::IsActive())
			{
				target = 0.0f;
			}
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
			.maxRollAngle = MathUtils::DegToRad(kCrouchRollAngleDeg),
			.maxPitchAngle = MathUtils::DegToRad(kCrouchPitchAngleDeg),
			.maxYawAngle = MathUtils::DegToRad(kCrouchYawAngleDeg),
			.maxTranslateX = kCrouchTranslateX,
			.maxTranslateY = kCrouchTranslateY,
			.maxTranslateVert = kCrouchTranslateVert
		};
	}
#endif
}
