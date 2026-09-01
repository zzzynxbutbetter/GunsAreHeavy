#include "pch.h"
#include "SpecialScaling.h"
#include "SharedTuning.h"
#include <cmath>

namespace
{
	// BuffValue = MaxBuffAtLevel10 * pow((Stat - 1) / 9.0, kGlobalStatCurveExp) — 0 at stat 1,
	// max at stat 10. Per-stat _BonusFrac_Max constants mostly live in SharedTuning.h or their
	// owning feature; this file keeps only the multi-feature ones (impulse, fatigue curve, lowering).

	static float s_strength = 5.0f;
	static float s_endurance = 5.0f;
	static float s_agility = 5.0f;
	static float s_perception = 5.0f;
	static bool s_inPowerArmor = false;
	static int s_frameCounter = 0;

	// ---- Perk forms (resolved once in Install(); forms don't move at runtime) ----
	static RE::BGSPerk* s_sniperPerkRanks[3] = { nullptr, nullptr, nullptr };  // rank 1/2/3
	static RE::BGSPerk* s_aquaboyPerk = nullptr;
	static RE::BGSPerk* s_aquagirlPerk = nullptr;

	static int  s_sniperPerkRank = 0;
	static bool s_hasAquaticBreathing = false;

	// Actor::GetPerkRank(BGSPerk*) — not exposed by CommonLibF4. REL::ID(1368313).
	using GetPerkRank_t = std::int8_t(RE::Actor*, RE::BGSPerk*);

	std::int8_t GetActorPerkRank(RE::Actor* a_actor, RE::BGSPerk* a_perk)
	{
		if (!a_actor || !a_perk) return 0;
		static REL::Relocation<GetPerkRank_t> getPerkRankFn{ REL::ID(1368313) };
		return getPerkRankFn(a_actor, a_perk);
	}

	void RefreshPerks()
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) return;

		// Ranks aren't assumed cumulative — check each independently and take the highest owned.
		int rank = 0;
		for (int i = 0; i < 3; ++i) {
			if (GetActorPerkRank(player, s_sniperPerkRanks[i]) > 0) rank = i + 1;
		}
		s_sniperPerkRank = rank;

		s_hasAquaticBreathing = GetActorPerkRank(player, s_aquaboyPerk) > 0
		                      || GetActorPerkRank(player, s_aquagirlPerk) > 0;
	}

	static float s_cachedImpulseMult = 1.0f;
	static float s_cachedCurveModifier = 1.0f;
	static float s_cachedLoweringMult = 1.0f;

	static float s_strLerp = 0.5f;
	static float s_agiLerp = 0.5f;
	static float s_endLerp = 0.5f;
	static float s_perLerp = 0.5f;

	// Returns a value from 0.0 (Stat=1) to 1.0 (Stat=10).
	float GetCurveMult(float a_stat)
	{
		if (a_stat <= 1.0f) return 0.0f;
		// (Stat - 1) / (kMaxStatLevel - 1) maps 1->0 and 10->1.
		return std::pow((a_stat - 1.0f) / (SharedTuning::kMaxStatLevel - 1.0f), SharedTuning::kGlobalStatCurveExp);
	}

	// Refreshed every frame, unlike the stat curves below — WeightScaling's PA snapshot needs no lag.
	void RefreshPowerArmorState()
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) return;
		s_inPowerArmor = RE::PowerArmor::ActorInPowerArmor(*player);
	}

	void RefreshStats()
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) return;

		auto* avs = RE::ActorValue::GetSingleton();
		if (avs) {
			if (avs->strength)   s_strength   = std::clamp(player->GetActorValue(*avs->strength),   1.f, SharedTuning::kMaxStatLevel);
			if (avs->endurance)  s_endurance  = std::clamp(player->GetActorValue(*avs->endurance),  1.f, SharedTuning::kMaxStatLevel);
			if (avs->agility)    s_agility    = std::clamp(player->GetActorValue(*avs->agility),    1.f, SharedTuning::kMaxStatLevel);
			if (avs->perception) s_perception = std::clamp(player->GetActorValue(*avs->perception), 1.f, SharedTuning::kMaxStatLevel);
		}

		RefreshPowerArmorState();

		s_strLerp = GetCurveMult(s_strength);
		s_agiLerp = GetCurveMult(s_agility);
		s_endLerp = GetCurveMult(s_endurance);
		s_perLerp = GetCurveMult(s_perception);

		s_cachedImpulseMult = (std::max)(SharedTuning::kStatMinMultFloor, 1.0f - (SharedTuning::kStrImpulseBonusFrac_Max * s_strLerp));
		s_cachedCurveModifier = (std::max)(SharedTuning::kStatMinMultFloor, 1.0f - (SharedTuning::kEndCurveBonusFrac_Max * s_endLerp));
		s_cachedLoweringMult = (std::max)(SharedTuning::kStatMinMultFloor, 1.0f - (SharedTuning::kAgiLoweringBonusFrac_Max * s_agiLerp));

		RefreshPerks();
	}

	void ResolvePerkForms()
	{
		s_sniperPerkRanks[0] = RE::TESForm::GetFormByID<RE::BGSPerk>(0x0004C92A);
		s_sniperPerkRanks[1] = RE::TESForm::GetFormByID<RE::BGSPerk>(0x0004C92B);
		s_sniperPerkRanks[2] = RE::TESForm::GetFormByID<RE::BGSPerk>(0x0004C92C);
		s_aquaboyPerk  = RE::TESForm::GetFormByID<RE::BGSPerk>(0x000E36F9);
		s_aquagirlPerk = RE::TESForm::GetFormByID<RE::BGSPerk>(0x000E9453);

		if (!s_sniperPerkRanks[0] || !s_sniperPerkRanks[1] || !s_sniperPerkRanks[2]) {
			F4SE::log::warn("SpecialScaling::Install - sniper perk form(s) not resolved; sway reduction will stay inactive");
		}
		if (!s_aquaboyPerk && !s_aquagirlPerk) {
			F4SE::log::warn("SpecialScaling::Install - Aquaboy/Aquagirl perk forms not resolved; wet shiver mask will stay inactive");
		}
	}
}

namespace SpecialScaling
{
	void Install()
	{
		ResolvePerkForms();
		RefreshStats();
		F4SE::log::info("SpecialScaling::Install - ready");
	}

	void Update()
	{
		RefreshPowerArmorState();

		if (++s_frameCounter >= SharedTuning::kStatCacheFrames) {
			s_frameCounter = 0;
			RefreshStats();
		}
	}

	float GetStrengthLerp()  { return s_strLerp; }
	float GetAgilityLerp()   { return s_agiLerp; }
	float GetEnduranceLerp() { return s_endLerp; }

	// --- Strength Scaling ---

	float GetInertiaImpulseMult()
	{
		return s_cachedImpulseMult;
	}
	// GetSwayMagnitudeMult moved to FatigueOscillator::GetStrengthSwayMult.

	// --- Endurance Scaling ---
	// GetFatigueDrainMult moved to FatigueSystem::GetDrainScale.

	float GetFatigueCurveModifier()
	{
		return s_cachedCurveModifier;
	}

	// --- Agility Scaling ---
	// GetAgilityKMult removed (dead — JumpImpulse uses its own local frac).

	float GetLoweringMagnitudeMult()
	{
		return s_cachedLoweringMult;
	}

	// --- Perception Scaling ---
	// GetFlinchImpulseMult / GetFlinchVignetteMult moved to Flinch.

	float GetPerceptionLerp()     { return s_perLerp; }

	bool IsInPowerArmor()
	{
		return s_inPowerArmor;
	}

	// --- Perk Reads ---

	int GetSniperPerkRank()
	{
		return s_sniperPerkRank;
	}

	bool HasAquaticBreathingPerk()
	{
		return s_hasAquaticBreathing;
	}

#ifdef GUNSAREHEAVY_OVERLAY
	SpecialScaling::DebugData SpecialScaling::GetDebugData()
	{
		DebugData dd;
		dd.strength = s_strength;
		dd.endurance = s_endurance;
		dd.agility = s_agility;
		dd.perception = s_perception;
		dd.inPowerArmor = s_inPowerArmor;

		dd.globalCurveExp = SharedTuning::kGlobalStatCurveExp;

		dd.strLerp = s_strLerp;
		dd.agiLerp = s_agiLerp;
		dd.endLerp = s_endLerp;
		dd.perLerp = s_perLerp;

		dd.impulseMult = s_cachedImpulseMult;
		dd.curveModifier = s_cachedCurveModifier;
		dd.loweringMult = s_cachedLoweringMult;

		dd.strImpulseBonusFrac_Max = SharedTuning::kStrImpulseBonusFrac_Max;
		dd.endCurveBonusFrac_Max = SharedTuning::kEndCurveBonusFrac_Max;
		dd.agiLoweringBonusFrac_Max = SharedTuning::kAgiLoweringBonusFrac_Max;

		return dd;
	}
#endif
}
