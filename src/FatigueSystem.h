#pragma once

// ============================================================
//  FatigueSystem — AP drain while ADS, sway oscillator,
//  per-shot AP cost, SPECIAL scaling, arm-armor weight penalty.
//
//  Architecture:
//  - Tracks ADS state and movement speed to drive AP consumption.
//  - Provides centralized Control and Stability factors driven by
//    Endurance-based power curves.
//  - Integrates with WeightScaling and SpecialScaling to determine
//    physical handling and metabolic costs.
// ============================================================

namespace FatigueSystem
{
	// Master enable switch for this feature. When false, only the AP-cost side effects (ADS drain/
	// regen, per-jump AP cost) stop applying — RefreshScaling() and the jump-height scaling in
	// Tick() keep running unconditionally every frame so GetControlFactor()/GetSpringControlFactor()/
	// GetStabilityFactor()/GetArmConditionFactor()/GetLegConditionFactor()/GetAPRatio() never go
	// stale for the many other modules that read them. Maps 1:1 to a future MCM toggle.
	inline bool kEnabled = true;

	// AP drain/regen rate while crouched (formerly MovementScaling; this is the only consumer).
	// Applied to BOTH drain (lower = less AP cost, good) and active regen (lower = less regen, bad) —
	// a neutral rate with opposing outcomes depending on which side consumes it.
	inline constexpr float kCrouchFatigueRateFrac = 0.50f; // AP drain/regen operate at 50% rate while crouched

	// AP-drain weight/endurance scaling (formerly WeightScaling::GetDrainScale +
	// SpecialScaling::GetFatigueDrainMult; FatigueSystem is the only consumer). GetDrainScale returns
	// the combined multiplier (weapon + total-armor weight penalties * END reduction), used internally
	// and by the overlay.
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
	inline constexpr float kJumpHeightFatigueCurveExp = 3.0f;  // >1 = slower start, faster finish (convex) for fatigue-based jump height penalty
	inline constexpr float kJumpHeightBonusFrac_Str   = 0.20f; // max jump height bonus at STR 10
	inline constexpr float kJumpHeightBonusFrac_Speed = 0.50f; // max jump height bonus at reference speed
	inline constexpr float kJumpHeightSpeedCurveExp   = 2.0f;  // >1 = slower start, faster finish (convex) for speed-based jump height bonus

	// ---- Fatigue curves ----
	inline constexpr float kControlPenaltyFrac_Max       = 0.55f; // stiffness lost at 0 AP
	inline constexpr float kSpringControlPenaltyFrac_Max = 0.80f; // muddier stiffness floor for ADS/Stance
	inline constexpr float kStabilityOnsetCurveExp       = 1.25f; // base power for sway onset

	// Register the fatigue system. Call once on kGameLoaded (idempotent).
	void Install();

	// Called from AnimEventHook when ADS state changes.
	// Starts or stops AP drain on the next Tick().
	void SetADS(bool a_active);

	// Called every frame from InertiaUpdate::DoUpdate() with the player's current
	// Called every frame from InertiaUpdate::DoUpdate().
	// a_dt is the clamped frame delta (seconds, range [0.001, 0.1]).
	void Tick(float a_dt);

	// Returns the player's current AP as a ratio [0.0, 1.0] (0 = empty, 1 = full).
	[[nodiscard]] float GetAPRatio();

	// Centralized fatigue scaling factors [1.0 = Fresh, 0.0 = Exhausted]
	// Consumed by InertiaUpdate for spring stiffness.
	[[nodiscard]] float GetControlFactor();

	// Specialized factor for ADS, Draw, and Stance transitions (more aggressive floor).
	[[nodiscard]] float GetSpringControlFactor();

	// Consumed by FatigueOscillator and ProcRecoil for stability/kick.
	[[nodiscard]] float GetStabilityFactor();

	// Returns the average condition of the player's arms [0.0, 1.0].
	[[nodiscard]] float GetArmConditionFactor();

	// Returns the average condition of the player's legs [0.0, 1.0].
	[[nodiscard]] float GetLegConditionFactor();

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
