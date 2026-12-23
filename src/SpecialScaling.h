#pragma once

namespace SpecialScaling
{
	// Public API
	
	void Install();
	void Update(); // Refreshes stat cache. Called by InertiaUpdate.

	// --- Raw Stat Lerps [0.0, 1.0] ---
	float GetStrengthLerp();
	float GetAgilityLerp();
	float GetEnduranceLerp();

	// --- Endurance Scaling ---
	float GetFatigueCurveModifier(); // Adjustment to the fatigue onset curve (dual-consumer: FatigueSystem + FatigueOscillator)

	// --- Agility Scaling ---
	float GetLoweringMagnitudeMult(); // Reduction to speed-based lowering magnitude

	// --- Perception Scaling ---
	float GetPerceptionLerp();

	// --- Global Helpers ---
	bool IsInPowerArmor();
	// Applies the cached lerps' stat curve to an arbitrary raw stat [1,10], for simulate tooling that must not touch
	// real state (e.g. AdrenalineJitter's Simulate Perception Rank).
	float ComputeStatCurve(float a_statValue);

	// --- Perk Reads (raw ranks/flags only — owning features hold the tuning) ---
	// Player's current rank in a perk (0 = not owned).
	int  GetPlayerPerkRank(RE::BGSPerk* a_perk);
	// Sniper (Fallout4.esm 0004C92A/B/C): highest rank currently owned, 0-3.
	int  GetSniperPerkRank();
	// Aquaboy/Aquagirl (Fallout4.esm 000E36F9 / 000E9453 — gender-specific forms, same effect):
	// true if either is owned.
	bool HasAquaticBreathingPerk();

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData {
		float strength = 0.f;
		float endurance = 0.f;
		float agility = 0.f;
		float perception = 0.f;
		bool inPowerArmor = false;
		
		float globalCurveExp = 0.f;
		
		float strLerp = 0.f;
		float agiLerp = 0.f;
		float endLerp = 0.f;
		float perLerp = 0.f;
		
		float curveModifier = 0.f;
		float loweringMult = 0.f;

		// Limits
		float endCurveBonusFrac_Max = 0.f;
		float agiLoweringBonusFrac_Max = 0.f;
	};

	DebugData GetDebugData();
#endif
}
