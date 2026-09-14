#pragma once

namespace SpeedLower
{
    // Master enable switch. When false, Tick() short-circuits and GetNodeContribution() returns zero/identity.
    inline bool kEnabled = true;

    // See ARCHITECTURE.md#Pistol-pose-override. false = always use the rifle pose below.
    inline bool kUsePistolPose = true;

    // std::pow(t, exp): <1 = more sensitive to speed, >1 = less sensitive.
    inline constexpr float kLoweringCurveExp = 1.0f;

    // ---- Tuning constants ----
    inline constexpr float kMaxRollAngleDeg  = -9.0f;
    inline constexpr float kMaxPitchAngleDeg = -6.0f;
    inline constexpr float kMaxYawAngleDeg   = 6.0f;
    inline constexpr float kMaxStrafeLateral = 3.0f;  // units at ref speed, ±sign tracks strafe direction
    inline constexpr float kMaxTranslateY    = 0.0f;
    inline constexpr float kMaxTranslateVert = -1.0f;

    // Pistol pose. See ARCHITECTURE.md#Pistol-pose-override.
    inline constexpr float kPistolRollAngleDeg  = -5.0f;
    inline constexpr float kPistolPitchAngleDeg = -5.0f;
    inline constexpr float kPistolYawAngleDeg   = 2.0f;
    inline constexpr float kPistolTranslateY    = -8.0f;
    inline constexpr float kPistolTranslateVert = -1.0f;

    inline constexpr float kSpringK_Normal = 20.0f;
    inline constexpr float kSpringK_Fast   = 400.0f;
    inline constexpr float kSpringK_Strafe = 20.0f;
    inline constexpr float kDampingRatio   = 1.1f; // over-damped zeta (C = 2*zeta*sqrt(K))

    // ---- Spring stiffness scaling (K multiplier); no movement penalty (redundant, already speed-driven) ----
    inline constexpr float kWeightPenaltyFrac         = 0.40f; // max penalty at max weapon weight
    inline constexpr float kArmArmorWeightPenaltyFrac = 0.15f; // max penalty at max arm armor weight
    inline constexpr float kFatiguePenaltyFrac        = 0.60f; // max penalty at 0 AP
    inline constexpr float kArmConditionPenaltyFrac   = 0.80f; // max penalty at 0% arm condition
    inline constexpr float kStrBonusFrac              = 0.60f; // max stiffness bonus at 10 STR
    inline constexpr float kCrouchBonusFrac           = 0.25f; // stiffness bonus while crouching
    inline constexpr float kCombatPressureBonusFrac   = 0.60f; // stiffness bonus at 100% combat pressure
    inline constexpr float kPowerArmorBonusFrac       = 0.50f; // stiffness bonus in power armor

    // Settle-fidget threshold, lowerFactor-units/sec. See ARCHITECTURE.md#FidgetSound.
    inline constexpr float kFidgetSettleSpeedThreshold = 0.2f;

    void Install();
    void Tick(float dt);

    void Reset();
    bool IsFastRaise();

    void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate);

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		float lowerFactor = 0.f;
		float lowerVelocity = 0.f;
		bool  fastRaiseActive = false;
		float strafeLateralFactor = 0.f;
		float strafeLateralVelocity = 0.f;
		float smoothedSpeed = 0.f;

		// Dynamic terms
		float target = 0.f;
		float speedFactor = 0.f;
		float magMult = 1.f;

		// Active spring physics
		float stiffnessK = 0.f;
		float dampingC = 0.f;

		// Spring-K multiplier breakdown (see SpeedLower.cpp's ComputeEffectiveSpringK)
		float weightMult = 1.f;
		float statMult = 1.f;
		float fatigueMult = 1.f;
		float armCondMult = 1.f;
		float crouchMult = 1.f;
		float combatPressureMult = 1.f;
		float powerArmorMult = 1.f;

		// Real applied value = lowerFactor * maxXxx (see GetNodeContribution).
		float maxStrafeLateral = 0.f;
		float maxTranslateY    = 0.f;
		float maxTranslateVert = 0.f;
		float maxRollAngle     = 0.f;
		float maxPitchAngle    = 0.f;
		float maxYawAngle      = 0.f;

		bool  isPistolEquipped = false;
	};

	DebugData GetDebugData();
#endif
}
