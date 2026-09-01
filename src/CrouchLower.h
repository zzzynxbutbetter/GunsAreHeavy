#pragma once

namespace CrouchLower
{
    // Master enable switch. When false, Tick() short-circuits and GetNodeContribution() returns zero/identity.
    inline bool kEnabled = true;

    // ---- Tuning constants ----
    inline constexpr float kCrouchRollAngleDeg  = -11.5f;
    inline constexpr float kCrouchPitchAngleDeg = 0.0f;
    inline constexpr float kCrouchYawAngleDeg   = 0.0f;
    inline constexpr float kCrouchTranslateX    = 0.0f;
    inline constexpr float kCrouchTranslateY    = 2.0f;
    inline constexpr float kCrouchTranslateVert = -3.0f;

    inline constexpr float kSpringK_Normal = 40.0f;
    inline constexpr float kSpringK_Fast   = 400.0f;
    inline constexpr float kDampingRatio   = 1.1f; // over-damped zeta (C = 2*zeta*sqrt(K))

    // ---- Spring stiffness scaling (K multiplier); no crouch-blend term (target is already crouch-gated) ----
    inline constexpr float kWeightPenaltyFrac         = 0.40f; // max penalty at max weapon weight
    inline constexpr float kArmArmorWeightPenaltyFrac = 0.15f; // max penalty at max arm armor weight
    inline constexpr float kFatiguePenaltyFrac        = 0.40f; // max penalty at 0 AP
    inline constexpr float kArmConditionPenaltyFrac   = 0.80f; // max penalty at 0% arm condition
    inline constexpr float kMovePenaltyFrac           = 0.20f; // fraction of K lost at reference speed
    inline constexpr float kStrBonusFrac              = 0.50f; // max stiffness bonus at 10 STR
    inline constexpr float kCombatPressurePenaltyFrac = 0.60f; // fraction of K lost at 100% combat pressure
    inline constexpr float kPowerArmorBonusFrac       = 0.50f; // stiffness bonus in power armor

    // CrouchLower ignores sprint/fast-raise suppression (ADS still forces raised, for sight alignment).
    // Only this feature opts out for now — do NOT apply broadly.
    inline constexpr bool kIgnoreRaiseSuppression = true;

    // Independent per-feature knobs (RelaxedLower/SpeedLower have their own) — do NOT re-merge.
    inline constexpr float kLowerFidgetThreshold = 0.75f;
    inline constexpr float kRaiseFidgetThreshold = 0.25f;

    void Install();
    void Tick(float dt);

    void Reset();
    bool IsFastRaise();

    void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate);

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		float crouchFactor = 0.f;
		float crouchVelocity = 0.f;
		bool  fastRaiseActive = false;

		// Dynamic terms
		float target = 0.f;
		bool  isCrouching = false;
		float magMult = 1.f;

		// Active spring physics
		float stiffnessK = 0.f;
		float dampingC = 0.f;

		// Spring-K multiplier breakdown (see CrouchLower.cpp's ComputeEffectiveSpringK)
		float weightMult = 1.f;
		float statMult = 1.f;
		float fatigueMult = 1.f;
		float armCondMult = 1.f;
		float moveMult = 1.f;
		float combatPressureMult = 1.f;
		float powerArmorMult = 1.f;

		// Real applied value = crouchFactor * maxXxx (see GetNodeContribution).
		float maxRollAngle     = 0.f;
		float maxPitchAngle    = 0.f;
		float maxYawAngle      = 0.f;
		float maxTranslateX    = 0.f;
		float maxTranslateY    = 0.f;
		float maxTranslateVert = 0.f;
	};

	DebugData GetDebugData();
#endif
}
