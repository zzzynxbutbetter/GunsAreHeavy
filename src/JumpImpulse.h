#pragma once

namespace JumpImpulse
{
	// Master enable switch for this feature. When false, Tick()/UpdateCameraInfo() short-circuit
	// and GetNodeContribution() reads back the spring at rest (zero/identity). Maps 1:1 to a
	// future MCM toggle.
	inline bool kEnabled = true;

	// ---- Tuning constants ----
	inline constexpr float kBaseImpulse    = -160.0f; // Z velocity applied on jump (downward)
	inline constexpr float kBaseRotImpulse = 3.0f;    // pitch velocity on jump (barrel dips)
	inline constexpr float kBaseK          = 40.0f;   // spring stiffness at baseline (light weapon, high STR)
	inline constexpr float kDamping        = 1.2f;    // damping ratio zeta (C = 2*zeta*sqrt(K))

	// ---- Spring stiffness (K) scaling ----
	inline constexpr float kWeightKPenaltyFrac         = 0.40f; // fraction of K lost at max weapon weight
	inline constexpr float kArmArmorWeightKPenaltyFrac = 0.15f; // fraction of K lost at max arm armor weight
	inline constexpr float kStrKBonusFrac              = 0.50f; // K bonus at STR 10
	inline constexpr float kFatigueKPenaltyFrac        = 0.60f; // max penalty at 0 AP
	inline constexpr float kArmConditionKPenaltyFrac   = 0.80f; // fraction of K lost at 0% arm condition
	inline constexpr float kMoveKPenaltyFrac           = 0.25f; // fraction of K lost at reference speed
	inline constexpr float kPowerArmorKBonusFrac       = 0.50f; // stiffness bonus in power armor
	inline constexpr float kCombatPressureKPenaltyFrac = 0.60f; // fraction of K lost at 100% combat pressure

	// ---- Impulse magnitude scaling ----
	inline constexpr float kFatigueImpulsePenaltyFrac = 0.50f;  // extra jump-dip impulse added at 0 AP
	inline constexpr float kWeightImpulsePenaltyFrac         = 0.50f; // extra impulse at max weapon weight
	inline constexpr float kArmArmorWeightImpulsePenaltyFrac = 0.30f; // extra impulse at max arm armor weight
	inline constexpr float kMoveImpulsePenaltyFrac           = 0.25f; // extra impulse at reference speed
	inline constexpr float kArmConditionImpulsePenaltyFrac   = 1.00f; // extra impulse at 0% arm condition
	inline constexpr float kStrImpulseBonusFrac              = 0.50f; // impulse reduction at STR 10
	inline constexpr float kPowerArmorImpulseBonusFrac       = 0.75f; // impulse reduction in power armor
	inline constexpr float kCombatPressureImpulsePenaltyFrac = 1.00f; // extra impulse at 100% combat pressure

	// Safety caps.
	inline constexpr float kMaxTransZ   = 12.0f;
	inline constexpr float kMaxRotDeg   = 28.6f;
	inline constexpr float kMaxSpeed    = 100.f;
	inline constexpr float kMaxRotSpeed = 100.0f;

	void Install();
	void Tick(float dt);
	void Reset();
	void UpdateCameraInfo(float weaponForwardDepth, float weaponVerticalOffset, const RE::NiPoint3& worldDownInScreen);
	void GetNodeContribution(RE::NiPoint3& outTrans, RE::NiMatrix3& outRot);

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		float transOffset = 0.f;
		float transVelocity = 0.f;
		float rotOffset = 0.f;
		float rotVelocity = 0.f;
		bool  prevJumping = false;

		// Live clamp bounds (kMaxTransZ/kMaxRotRad) — exposed so the overlay's deflection bars
		// scale against the real tuning constants instead of a hardcoded duplicate.
		float maxTransZ = 0.f;
		float maxRotRad = 0.f;

		float pivotForwardDepth = 0.f;
		float pivotVertOffset = 0.f;
		RE::NiPoint3 worldDownInScreen{ 0.f, 0.f, -1.f };

		// Computed live parameters
		float effectiveK = 0.f;
		float effectiveC = 0.f;
		float impulseMult = 0.f;
		float pitchScale = 0.f;
		float appliedPitch = 0.f;
		RE::NiPoint3 appliedTrans{ 0.f, 0.f, 0.f };

		// Scaling components — spring K
		float baseK = 0.f;
		float weightKMult = 1.f;
		float strKMult = 1.f;
		float armCondKMult = 1.f;
		float moveKMult = 1.f;
		float fatigueKMult = 1.f;
		float powerArmorKMult = 1.f;
		float combatPressureKMult = 1.f;

		// Scaling components — impulse magnitude
		float weightImpulseMult = 1.f;
		float moveImpulseMult = 1.f;
		float fatigueImpulseMult = 1.f;
		float armCondImpulseMult = 1.f;
		float strImpulseMult = 1.f;
		float powerArmorImpulseMult = 1.f;
		float combatPressureImpulseMult = 1.f;
	};

	DebugData GetDebugData();
#endif
}
