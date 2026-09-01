#pragma once

namespace FatigueOscillator
{
	// When false, Tick() short-circuits and the velocity getters read back 0.
	inline bool kEnabled = true;

	inline constexpr float kSwaySpeedPenaltyFrac = 2.0f;  // max sway increase at reference speed
	inline constexpr float kCrouchSwayBonusFrac  = 0.50f; // -50% sway while crouched
	inline constexpr float kCombatPressureSuppressionFrac_Max = 1.0f; // fully suppressed at 100% combat pressure
	inline constexpr float kPowerArmorSwayBonusFrac = 0.50f; // -50% sway in power armor

	inline constexpr float kStrSwayBonusFrac_Max = 0.60f; // -60% sway magnitude at STR 10
	float GetStrengthSwayMult();

	// ---- Sway oscillator tuning ----
	inline constexpr float kMaxSwayRollDeg  = 0.69f; // max roll sway amplitude (degrees) at 100% amplitude
	inline constexpr float kMaxSwayPitchDeg = 0.98f;
	inline constexpr float kMaxSwayYawDeg   = 0.86f;
	inline constexpr float kFreqPrimary = 0.52f;
	inline constexpr float kFreqSecond  = 0.31f;
	inline constexpr float kBreathSpeedCalm      = 0.48f; // ~0.25 Hz primary multiplier
	inline constexpr float kBreathSpeedExhausted = 1.53f; // ~0.8 Hz primary multiplier
	inline constexpr float kPhaseOffset = 1.5708f; // pi/2 — organic figure-8 curve
	inline constexpr float kBlendInSpeed = 3.0f;
	inline constexpr float kSwayFloor = 0.25f; // minimum sway multiplier even at 100% stability

	// Additive bumps to kSwayFloor's minimum, not amplitude multipliers.
	inline constexpr float kFloorWeaponWeightPenaltyFrac   = 0.40f; // max floor raise at max weapon weight
	inline constexpr float kFloorArmArmorWeightPenaltyFrac = 0.20f; // max floor raise at max arm armor weight
	inline constexpr float kFloorArmConditionPenaltyFrac   = 0.65f; // max floor raise at 0% arm condition

	// Sniper perk rank curve; rank 3 removes sway entirely.
	inline constexpr float kSniperSwayReductionFrac_Rank1 = 0.33f;
	inline constexpr float kSniperSwayReductionFrac_Rank2 = 0.66f;
	inline constexpr float kSniperSwayReductionFrac_Rank3 = 1.00f;

	void Install();
	void Tick(float a_dt, RE::NiPoint3& a_outTranslate, RE::NiMatrix3& a_outRotate);
	void Reset();

	// Normalized [-amplitude,+amplitude] sway velocity, pre-divided by the theoretical max
	// (kMaxSway * kFreq * 2π) so it's directly usable as a recoil spring impulse.
	[[nodiscard]] float GetCurrentRollVelocity();
	[[nodiscard]] float GetCurrentPitchVelocity();

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		float currentRoll = 0.f;
		float currentPitch = 0.f;
		float currentYaw = 0.f;
		float rollVelocity = 0.f;
		float pitchVelocity = 0.f;

		float breathingCycle1 = 0.f;
		float breathingCycle2 = 0.f;
		float effectivePhase1 = 0.f;
		float effectivePhase2 = 0.f;

		float freq1 = 0.f;
		float freq2 = 0.f;
		float ampScale = 0.f;
		float blendFactor = 0.f;
		float amplitude = 0.f;

		// Input factors (external systems)
		float inputApRatio = 0.f;
		float inputStability = 0.f;

		// Local scaling components
		float speedPenalty = 0.f;
		float stanceMult = 0.f;
		float braceMult = 0.f;
		float armCondition = 0.f;
		float floorWeightBonus = 0.f;
		float floorArmCondBonus = 0.f;
		float effectiveSwayFloor = 0.f;
		float combatPressureMult = 1.f;
		float powerArmorMult = 1.f;
		float sniperMult = 1.f;

		bool enabled = false;
	};

	DebugData GetDebugData();
#endif
}