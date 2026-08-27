#pragma once

namespace FatigueOscillator
{
	// Master enable switch for this feature. When false, Tick() short-circuits (outputs
	// stay zeroed/identity, internal drift/phase state stops advancing) and the velocity
	// getters (GetCurrentRollVelocity/GetCurrentPitchVelocity) read back 0, so ProcRecoil's
	// sway-biased recoil isn't influenced by stale sway. Maps 1:1 to a future MCM toggle.
	inline bool kEnabled = true;

	// Movement/crouch sway response (formerly MovementScaling provider fracs — this is the only
	// consumer). speedPenalty = 1 + (Speed / kRefSpeed) * kSwaySpeedPenaltyFrac (more sway when moving);
	// stanceMult = 1 - kCrouchSwayBonusFrac * crouchBlend (less sway while crouched).
	inline constexpr float kSwaySpeedPenaltyFrac = 2.0f;  // Max sway increase at reference speed
	inline constexpr float kCrouchSwayBonusFrac  = 0.50f; // -50% sway while crouched

	// Combat pressure: amplitude bonus (less sway) — same "distracted by combat" full-suppression
	// convention as AdrenalineJitter/WetShiver (1.0 = fully suppressed at 100% combat pressure).
	inline constexpr float kCombatPressureSuppressionFrac_Max = 1.0f;

	// Power armor: amplitude bonus (less sway) — same convention as kCrouchSwayBonusFrac.
	inline constexpr float kPowerArmorSwayBonusFrac = 0.50f;

	// STR-based sway magnitude reduction (formerly SpecialScaling::GetSwayMagnitudeMult; this is the
	// only consumer). Getter exposes the computed mult (used internally and by the overlay).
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

	// ---- Sway floor scaling (raises kSwayFloor's effective minimum) ----
	// Heavier weapon/arm-armor and worse arm condition mean the player can never hold as
	// still — additive bumps to the floor, not amplitude multipliers (contrast with the
	// amplitude bonus/penalty group above).
	inline constexpr float kFloorWeaponWeightPenaltyFrac   = 0.40f; // max floor raise at max weapon weight
	inline constexpr float kFloorArmArmorWeightPenaltyFrac = 0.20f; // max floor raise at max arm armor weight
	inline constexpr float kFloorArmConditionPenaltyFrac   = 0.65f; // max floor raise at 0% arm condition

	// Sniper perk (SpecialScaling::GetSniperPerkRank) — sway reduction applied regardless of
	// ADS/hipfire state, using the vanilla perk's own rank curve. Rank 3 removes sway entirely.
	inline constexpr float kSniperSwayReductionFrac_Rank1 = 0.33f;
	inline constexpr float kSniperSwayReductionFrac_Rank2 = 0.66f;
	inline constexpr float kSniperSwayReductionFrac_Rank3 = 1.00f;

	void Install();
	void Tick(float a_dt, RE::NiPoint3& a_outTranslate, RE::NiMatrix3& a_outRotate);
	void Reset();

	// Normalized instantaneous sway velocity in [-amplitude, +amplitude].
	// Positive = gun moving upward/rightward; negative = downward/leftward.
	// Returned value is already divided by the theoretical max velocity
	// (kMaxSway * kFreq * 2π), so multiplying by kSwayInfluenceX/Z gives
	// a spring impulse directly comparable to kVisualKickZ constants.
	// Use these (not the offset getters) when biasing per-shot recoil.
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