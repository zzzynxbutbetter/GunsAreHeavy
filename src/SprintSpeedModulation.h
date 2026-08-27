#pragma once

namespace SprintSpeedModulation
{
	// Master enable switch for this feature. When false, Update() removes any outstanding
	// speedMult modifier and returns, leaving vanilla sprint speed unmodified. Maps 1:1 to a
	// future MCM toggle.
	inline bool kEnabled = true;

	// ---- Sprint speed ramp tuning ----
	inline constexpr float kSprintSpeedMult = 1.8f;  // observed FO4 player sprint multiplier; do not change
	inline constexpr float kRampCurveExp    = 2.0f;  // >1 = slow start, fast finish
	inline constexpr float kBaseRampTime    = 0.80f; // seconds base ramp window
	inline constexpr float kMinRampTime     = 0.50f; // hard floor
	inline constexpr float kWeightRampPenalty_Seconds  = 0.35f; // +X seconds at max weapon weight
	inline constexpr float kArmorRampPenalty_Seconds   = 0.60f; // +X seconds at max total armor weight
	inline constexpr float kFatigueRampPenalty_Seconds = 0.80f; // +X seconds when fully fatigued (AP=0)
	inline constexpr float kAgilityRampBonus_Seconds   = 0.60f; // -X seconds at max agility
	inline constexpr float kLegConditionRampPenalty_Seconds = 1.50f; // +X seconds when legs fully crippled
	inline constexpr float kCrouchRampPenalty_Seconds         = 0.60f; // +X seconds while fully crouched
	inline constexpr float kCombatPressureRampPenalty_Seconds = 0.40f; // +X seconds at 100% combat pressure
	inline constexpr float kPowerArmorRampBonus_Seconds       = 0.50f; // -X seconds flat in power armor
	inline constexpr float kDecayWindow     = 1.25f; // seconds to decay 1.0 -> 0.0 after sprint ends

	void Install();
	void Update(float dt, bool isSprinting);
	void Reset();

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		float linearProgress = 0.f;
		float appliedModifier = 0.f;
		float preSprintSpeedMult = 0.f;
		bool  prevSprinting = false;

		float weaponLerp = 0.f;
		float armorLerp = 0.f;
		float agiLerp = 0.f;
		float apRatio = 0.f;
		float legCond = 0.f;
		float crouchBlend = 0.f;
		float combatPressure = 0.f;
		bool  inPowerArmor = false;

		float rampTime = 0.f;
		float currentBlend = 0.f;

		// Tuning constants
		float baseRampTime = 0.f;
		float weightRampPenalty_Seconds = 0.f;
		float armorRampPenalty_Seconds = 0.f;
		float fatigueRampPenalty_Seconds = 0.f;
		float agilityRampBonus_Seconds = 0.f;
		float legConditionRampPenalty_Seconds = 0.f;
		float crouchRampPenalty_Seconds = 0.f;
		float combatPressureRampPenalty_Seconds = 0.f;
		float powerArmorRampBonus_Seconds = 0.f;
		float minRampTime = 0.f;
	};

	DebugData GetDebugData();
#endif
}
