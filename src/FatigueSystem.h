#pragma once

// ============================================================
//  FatigueSystem — AP drain while ADS, sway oscillator, per-shot/per-jump AP cost, SPECIAL
//  scaling, arm-armor weight penalty. See ARCHITECTURE.md#FatigueSystem.
// ============================================================

namespace FatigueSystem
{
	// kEnabled only gates AP-cost side effects (ADS drain/regen, jump AP cost) — the scaling
	// factors below keep updating unconditionally so other modules never read a stale value.
	inline bool kEnabled = true;

	inline constexpr float kCrouchFatigueRateFrac = 0.50f; // AP drain AND regen run at 50% while crouched

	// GetDrainScale returns the combined multiplier (weapon + total-armor weight penalties * END reduction).
	inline constexpr float kDrainWeaponPenaltyFrac_Heavy = 0.10f; // +10% faster drain at max weapon weight
	inline constexpr float kDrainArmorPenaltyFrac_Heavy  = 0.20f; // +20% faster drain at max total armor weight
	inline constexpr float kEndDrainBonusFrac_Max        = 0.65f; // -65% AP drain at END 10
	float GetDrainScale();

	// ---- AP drain/regen while ADS ----
	inline constexpr float kStationaryADSDrain = 0.0f; // AP/s base — always 0; freeze handled in DrainAP
	inline constexpr float kMovementDrainRate  = 2.5f; // AP/s at reference run speed (standing)

	// ---- Jump scaling ----
	inline constexpr float kBaseJumpAPCost = 5.0f; // AP cost at min weight / max stats
	inline constexpr float kJumpHeightPenaltyFrac_Weight  = 0.50f; // jump height lost at max weight
	inline constexpr float kJumpHeightPenaltyFrac_Fatigue = 0.60f; // ... at 0 AP
	inline constexpr float kJumpHeightPenaltyFrac_Leg     = 0.80f; // ... at 0% leg health
	inline constexpr float kJumpHeightFatigueCurveExp = 3.0f;  // convex fatigue-penalty curve
	inline constexpr float kJumpHeightBonusFrac_Str   = 0.20f; // max jump height bonus at STR 10
	inline constexpr float kJumpHeightBonusFrac_Speed = 0.50f; // max jump height bonus at reference speed
	inline constexpr float kJumpHeightSpeedCurveExp   = 2.0f;  // convex speed-bonus curve

	// ---- Fatigue curves ----
	inline constexpr float kControlPenaltyFrac_Max       = 0.55f; // stiffness lost at 0 AP
	inline constexpr float kSpringControlPenaltyFrac_Max = 0.80f; // muddier stiffness floor for ADS/Stance
	inline constexpr float kStabilityOnsetCurveExp       = 1.25f; // base power for sway onset

	void Install(); // idempotent
	void SetADS(bool a_active);
	void Tick(float a_dt); // a_dt clamped to [0.001, 0.1]

	[[nodiscard]] float GetAPRatio(); // [0,1], 0 = empty

	[[nodiscard]] float GetControlFactor();       // [1.0 Fresh, 0.0 Exhausted] — general spring stiffness
	[[nodiscard]] float GetSpringControlFactor(); // same, but more aggressive floor for ADS/Draw/Stance
	[[nodiscard]] float GetStabilityFactor();     // consumed by FatigueOscillator/ProcRecoil
	[[nodiscard]] float GetArmConditionFactor();  // [0,1]
	[[nodiscard]] float GetLegConditionFactor();  // [0,1]

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		// ADS AP Usage
		bool  adsActive = false;
		float currentAP = 0.f;
		float maxAP = 0.f;
		float apRatio = 0.f;
		float frozenAP = -1.f;
		float effectiveDrainRate = 0.f;
		float vanillaRegenRate = 0.f;
		float activeCrouchRegen = 0.f;

		// Factors & Conditions
		float controlFactor = 1.f;
		float springControlFactor = 1.f;
		float stabilityFactor = 1.f;
		float armCondition = 1.f;
		float legCondition = 1.f;

		// Jump Scaling
		bool  isJumping = false;
		float baseJumpHeight = -1.f;
		float currentJumpHeight = -1.f;
		float jumpCost = 0.f;
		float weightMult = 1.f;
		float fatigueMult = 1.f;
		float strMult = 1.f;
		float speedMult = 1.f;
		float legMult = 1.f;
	};

	DebugData GetDebugData();
#endif
}
