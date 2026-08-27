#pragma once

namespace AdrenalineJitter
{
	// Master enable switch for this feature. When false, Tick() short-circuits before any
	// per-frame work and GetContribution() returns zero/identity so dependent composition sees
	// "this feature contributes nothing" rather than stale state. Maps 1:1 to a future MCM toggle.
	inline bool kEnabled = true;

	// ---- Tuning constants ----
	inline constexpr int   kPeakRank     = 3;     // rank [1,10] at which amplitude is maximum
	inline constexpr float kFallCurveExp = 1.25f; // bell-curve dropoff steepness above peak rank
	inline constexpr float kAllFreqs[3]{ 6.1f, 7.3f, 8.7f }; // roll/pitch/yaw base frequencies (Hz)
	inline constexpr float kModFreqs[3]{ 0.13f, 0.19f, 0.23f }; // slow modulation rates
	inline constexpr float kFreqModDepth = 0.20f; // ±20% frequency modulation
	inline constexpr float kMaxRollDeg  = 0.13f; // rotation amplitude ceilings (degrees) at peak rank
	inline constexpr float kMaxPitchDeg = 0.15f;
	inline constexpr float kMaxYawDeg   = 0.16f;
	inline constexpr float kWeaponWeightBonusFrac   = 0.40f; // amplitude lost at max weapon weight
	inline constexpr float kArmArmorWeightBonusFrac = 0.12f; // amplitude lost at max arm-armor weight
	inline constexpr float kMovementSpeedPenaltyFrac = 0.30f; // max amplitude increase at reference speed
	inline constexpr float kPerceptionBonusFrac_Max  = 1.f;  // max amplitude reduction at PER 10
	inline constexpr float kCrouchBonusFrac    = 0.50f; // amplitude lost while crouching
	inline constexpr float kPowerArmorBonusFrac = 0.85f; // flat amplitude reduction in power armor
	inline constexpr float kArmConditionPenaltyFrac_Max = 0.60f; // max amplitude increase at 0 arm condition (adrenaline contribution)
	inline constexpr float kCombatPressureSuppressionFrac_Max = 1.0f; // max amplitude suppression at 100% combat pressure (adrenaline contribution)
	inline constexpr float kFatiguePenaltyFrac_Max = 0.50f; // max amplitude increase at 0 stability (adrenaline contribution)
	inline constexpr float kPercCurveExp = 0.6f; // local PER-lerp curve exponent before reduction
	inline constexpr float kFireSuppressMin = 1.5f; // suppression seconds when firing, PER1..PER9
	inline constexpr float kFireSuppressMax = 6.f;

	void Install();
	void Tick(float a_dt);
	void Reset();
	void OnFire();
	void GetContribution(RE::NiPoint3& a_outTrans, RE::NiMatrix3& a_outRot);

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		bool  espFound = false;
		int   adrenalineRank = 0;
		float bellFactor = 0.f;
		float weightFactor = 1.f;
		float movementFactor = 1.f;
		float percFactor = 1.f;
		float crouchFactor = 1.f;
		float braceFactor = 1.f;
		float armConditionFactor = 1.f;
		float combatPressureFactor = 0.f;
		float fatigueFactor = 1.f;
		float ampScale = 0.f;
		float freqScale = 1.f;

		// Suppression Telemetry
		float suppressTimer = 0.f;
		float suppressDuration = 0.1f;
		float suppressMult = 1.f;

		// Current rotation displacement
		float roll = 0.f;
		float pitch = 0.f;
		float yaw = 0.f;

		// Frequency Telemetry
		float rollFreq = 0.f;
		float pitchFreq = 0.f;
		float yawFreq = 0.f;

		// Live base-amplitude constants (kMaxRoll/Pitch/Yaw, converted from kMaxRoll/Pitch/YawDeg) — exposed so the overlay's
		// displayed max and plot bounds track the real tuning constants instead of a hardcoded
		// duplicate. Actual per-frame displacement is further scaled by ampScale.
		float maxRoll  = 0.f;
		float maxPitch = 0.f;
		float maxYaw   = 0.f;
	};

	DebugData GetDebugData();
#endif
}
