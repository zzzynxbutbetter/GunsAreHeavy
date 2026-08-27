#include "pch.h"
#include "StrafeRoll.h"
#include "MovementScaling.h"
#include "RaiseSuppression.h"
#include "SpecialScaling.h"
#include "MathUtils.h"

namespace
{
    using namespace StrafeRoll;  // tuning constants now live in StrafeRoll.h

    static constexpr float kMaxRollAngle = MathUtils::DegToRad(kMaxRollAngleDeg);

    static float s_rollFactor   = 0.f;
    static float s_rollVelocity = 0.f;

    // 0..1 blend between the orbit-pivot path (0, hip-fire look) and the legacy camera-local
    // path (1, needed in ADS to keep iron sights from drifting laterally — see
    // GetNodeContribution). Critically-damped spring toward RaiseSuppression::IsADSActive(),
    // same idiom as LookInertia's s_bodycamBlendWeight.
    static float s_adsBlend    = 0.f;
    static float s_adsBlendVel = 0.f;
}

namespace StrafeRoll
{
    void Install()
    {
        Reset();
        F4SE::log::info("StrafeRoll::Install - ready");
    }

    void Tick(float dt)
    {
        if (!kEnabled) return;

        float target = MovementScaling::GetStrafeFactor();
        
        // Scale by special stats if needed, or just MCM magnitude.
        target *= SpecialScaling::GetLoweringMagnitudeMult();

        const float c = MathUtils::CriticalDamping(kSpringK, kDampingRatio);

        MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
            const float accel = kSpringK * (target - s_rollFactor) - c * s_rollVelocity;
            s_rollVelocity += accel * stepDt;
            s_rollFactor += s_rollVelocity * stepDt;
        });

        s_rollFactor = std::clamp(s_rollFactor, -1.5f, 1.5f);

        // Blend spring: eases s_adsBlend toward 1 while ADS is active, 0 otherwise, so the
        // orbit-path/legacy-path split in GetNodeContribution transitions gradually instead of
        // snapping the roll's on-screen behavior the instant ADS toggles.
        const float blendTarget = RaiseSuppression::IsADSActive() ? 1.f : 0.f;
        const float blendC = MathUtils::CriticalDamping(kAdsBlendSpringK, 1.0f);
        MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
            const float accel = kAdsBlendSpringK * (blendTarget - s_adsBlend) - blendC * s_adsBlendVel;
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
        if (!kEnabled) {
            outTranslate = { 0.f, 0.f, 0.f };
            outOrbitRotate.MakeIdentity();
            outLegacyRotate.MakeIdentity();
            return;
        }

        // In MathUtils::GetCameraRotationMatrix:
        // 1st param (roll)  -> rotation around X (Pitch up/down)
        // 2nd param (pitch) -> rotation around Z (Tilt left/right)
        // 3rd param (yaw)   -> rotation around Y (Yaw left/right)
        float roll = s_rollFactor * kMaxRollAngle;

        // Roll is a single-axis rotation, so splitting the angle by s_adsBlend and composing
        // each share on its own path recombines to the same total roll — see the declaration
        // comment in StrafeRoll.h for why the split exists (orbit-pivot drifts the camera
        // laterally off the weapon's sights, which only matters while ADS).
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
		const float c = MathUtils::CriticalDamping(kSpringK, kDampingRatio);
		float roll = s_rollFactor * kMaxRollAngle;

		return DebugData{
			.rollFactor = s_rollFactor,
			.rollVelocity = s_rollVelocity,
			.target = target,
			.rollAngle = roll,
			.stiffnessK = kSpringK,
			.dampingC = c,
			.maxRollAngle = kMaxRollAngle,
			.rawStrafeFactor = rawStrafe,
			.magMult = mag,
			.adsBlend = s_adsBlend
		};
	}
#endif
}
