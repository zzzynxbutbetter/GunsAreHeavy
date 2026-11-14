#include "pch.h"
#include "StrafeRoll.h"
#include "MovementScaling.h"
#include "RaiseSuppression.h"
#include "SpecialScaling.h"
#include "MathUtils.h"

namespace
{
    using namespace StrafeRoll;  // tuning constants now live in StrafeRoll.h

    static float s_rollFactor   = 0.f;
    static float s_rollVelocity = 0.f;

    // 0..1 blend between orbit-pivot (0) and legacy camera-local (1) paths — see GetNodeContribution.
    static float s_adsBlend    = 0.f;
    static float s_adsBlendVel = 0.f;
}

namespace StrafeRoll
{
    // Turning either simulate toggle ON drives it true and its sibling false; turning one OFF clears
    // both. Direct .value writes never re-trigger onChanged.
    void SyncSimStrafe(bool a_value, bool a_isRight)
    {
        kSimStrafeLeft.value  = a_value && !a_isRight;
        kSimStrafeRight.value = a_value && a_isRight;
    }

    void Install()
    {
        Reset();
        F4SE::log::info("StrafeRoll::Install - ready");
    }

    void Tick(float dt)
    {
        if (!kEnabled.value) return;

        const bool simStrafe = kSimStrafeLeft.value || kSimStrafeRight.value;
        float target = simStrafe ? (kSimStrafeRight.value ? 1.0f : -1.0f)
                                 : MovementScaling::GetStrafeFactor() * SpecialScaling::GetLoweringMagnitudeMult();

        const float c = MathUtils::CriticalDamping(kSpringK.value, kDampingRatio.value);

        MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
            const float accel = kSpringK.value * (target - s_rollFactor) - c * s_rollVelocity;
            s_rollVelocity += accel * stepDt;
            s_rollFactor += s_rollVelocity * stepDt;
        });

        s_rollFactor = std::clamp(s_rollFactor, -1.5f, 1.5f);

        // Eases the orbit/legacy split gradually instead of snapping the instant ADS toggles.
        const float blendTarget = RaiseSuppression::IsADSActive() ? 1.f : 0.f;
        const float blendC = MathUtils::CriticalDamping(kAdsBlendSpringK.value, 1.0f); // zeta=1.0, not kDampingRatio
        MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
            const float accel = kAdsBlendSpringK.value * (blendTarget - s_adsBlend) - blendC * s_adsBlendVel;
            s_adsBlendVel += accel * stepDt;
            s_adsBlend    += s_adsBlendVel * stepDt;
        });
        s_adsBlend = std::clamp(s_adsBlend, 0.f, 1.f);
    }

    void Reset()
    {
        s_rollFactor   = 0.f;
        s_rollVelocity = 0.f;
        s_adsBlend     = 0.f;
        s_adsBlendVel  = 0.f;
    }

    void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outOrbitRotate, RE::NiMatrix3& outLegacyRotate)
    {
        if (!kEnabled.value) {
            outTranslate = { 0.f, 0.f, 0.f };
            outOrbitRotate.MakeIdentity();
            outLegacyRotate.MakeIdentity();
            return;
        }

        // MathUtils::GetCameraRotationMatrix parameters: 1st (roll) rotates around X (pitch up/down), 2nd (pitch) around Z
        // (tilt left/right), 3rd (yaw) around Y (yaw left/right).
        float roll = s_rollFactor * MathUtils::DegToRad(kMaxRollAngleDeg.value);

        outOrbitRotate  = MathUtils::GetCameraRotationMatrix(roll * (1.f - s_adsBlend), 0.f, 0.f);
        outLegacyRotate = MathUtils::GetCameraRotationMatrix(roll * s_adsBlend, 0.f, 0.f);
        outTranslate = { 0.f, 0.f, 0.f };
    }

#ifdef GUNSAREHEAVY_OVERLAY
	DebugData GetDebugData()
	{
		float rawStrafe = MovementScaling::GetStrafeFactor();
		float mag = SpecialScaling::GetLoweringMagnitudeMult();
		float target = rawStrafe * mag;
		const float c = MathUtils::CriticalDamping(kSpringK.value, kDampingRatio.value);
		float roll = s_rollFactor * MathUtils::DegToRad(kMaxRollAngleDeg.value);

		return DebugData{
			.rollFactor = s_rollFactor,
			.rollVelocity = s_rollVelocity,
			.target = target,
			.rollAngle = roll,
			.stiffnessK = kSpringK.value,
			.dampingC = c,
			.maxRollAngle = MathUtils::DegToRad(kMaxRollAngleDeg.value),
			.rawStrafeFactor = rawStrafe,
			.magMult = mag,
			.adsBlend = s_adsBlend
		};
	}
#endif
}
