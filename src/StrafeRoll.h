#pragma once

namespace StrafeRoll
{
    // Master enable switch for this feature. When false, Tick() short-circuits and
    // GetNodeContribution() returns zero/identity. Maps 1:1 to a future MCM toggle.
    inline bool kEnabled = true;

    // ---- Tuning constants ----
    inline constexpr float kMaxRollAngleDeg = 15.0f; // max roll magnitude at strafeFactor == 1
    inline constexpr float kSpringK      = 30.0f;   // strafeFactor smoothing spring stiffness
    inline constexpr float kDampingRatio = 1.1f;    // over-damped zeta (C = 2*zeta*sqrt(K))

    inline constexpr float kAdsBlendSpringK = 180.0f; // critically-damped, matches LookInertia's kAdsFadeSpringK

    void Install();
    void Tick(float dt);
    void Reset();

    // Splits the total roll angle by the ADS blend: outOrbitRotate gets roll*(1-blend) (orbit-pivot
    // path, drifts the camera laterally — fine for hip-fire), outLegacyRotate gets roll*blend
    // (camera-local, needed in ADS to keep iron sights aligned). The two recombine to the same total.
    void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outOrbitRotate, RE::NiMatrix3& outLegacyRotate);

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		float rollFactor = 0.f;
		float rollVelocity = 0.f;
		float target = 0.f;
		float rollAngle = 0.f;

		// Parameters
		float stiffnessK = 0.f;
		float dampingC = 0.f;
		float maxRollAngle = 0.f;

		// Telemetry
		float rawStrafeFactor = 0.f;
		float magMult = 1.f;
		float adsBlend = 0.f; // 0 = full orbit-path roll, 1 = full legacy-path roll
	};

	DebugData GetDebugData();
#endif
}
