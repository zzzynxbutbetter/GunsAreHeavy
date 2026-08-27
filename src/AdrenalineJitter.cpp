#include "pch.h"
#include "AdrenalineJitter.h"
#include "AnimEventHook.h"
#include "RaiseSuppression.h"
#include "WeightScaling.h"
#include "MovementScaling.h"
#include "SpecialScaling.h"
#include "MathUtils.h"
#include "ProximityBrace.h"
#include "WetShiver.h"
#include "FatigueSystem.h"
#include "Flinch.h"
#include <random>

namespace
{
	// -------------------------------------------------------
	//  Form identity
	// -------------------------------------------------------
	// HC_Adrenaline is a vanilla Fallout4.esm ActorValueInfo (0x0000080F).
	// AdrenalineRedone.esp drives its value via quest script; reading it with
	// GetActorValue() gives the current rank directly — no event subscription needed.
	// AdrenalineRedone.esp presence gates the feature; the AV exists in every game.
	static constexpr std::uint32_t kAVFormID = 0x0000080Fu;

	static bool                s_espFound{ false };
	static RE::ActorValueInfo* s_adrenalineAV{ nullptr };

	// -------------------------------------------------------
	//  Tuning — now lives in AdrenalineJitter.h
	// -------------------------------------------------------
	using namespace AdrenalineJitter;

	static constexpr float kMaxRoll  = MathUtils::DegToRad(kMaxRollDeg);
	static constexpr float kMaxPitch = MathUtils::DegToRad(kMaxPitchDeg);
	static constexpr float kMaxYaw   = MathUtils::DegToRad(kMaxYawDeg);

	// -------------------------------------------------------
	//  Oscillator state
	// -------------------------------------------------------
	static constexpr float kTwoPi = 6.28318530718f;
	static float s_phase[3]{};
	static float s_modPhase[3]{};
	static float s_fireSuppressTimer = 0.f;
	static float s_fireSuppressDuration = 0.1f;

	// -------------------------------------------------------
	//  Cached per-frame output (game thread only)
	// -------------------------------------------------------
	static RE::NiMatrix3 s_jitterRot;
	static RE::NiPoint3  s_jitterTrans{ 0.f, 0.f, 0.f };

	// -------------------------------------------------------
	//  Bell curve helper
	// -------------------------------------------------------
	static float BellCurve(int rank, int peakRank)
	{
		if (rank <= 0) return 0.f;
		constexpr int kMaxRank = 10;
		float t;
		if (rank <= peakRank) {
			t = static_cast<float>(rank) / static_cast<float>(peakRank);
		} else {
			const float tLinear = 1.0f - static_cast<float>(rank - peakRank)
			                           / static_cast<float>(std::max(1, kMaxRank - peakRank));
			t = std::pow(tLinear, kFallCurveExp);
		}
		t = std::clamp(t, 0.f, 1.f);
		return t * t * (3.f - 2.f * t);
	}

	// -------------------------------------------------------
	//  Rank read
	// -------------------------------------------------------

	static int GetAdrenalineRank()
	{
		if (!s_adrenalineAV) return 0;
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) return 0;
		return static_cast<int>(player->GetActorValue(*s_adrenalineAV));
	}
}

// ============================================================
//  Public API
// ============================================================

void AdrenalineJitter::Install()
{
	auto* dh = RE::TESDataHandler::GetSingleton();
	if (!dh) return;

	auto tryFind = [&](const RE::BSTArray<RE::TESFile*>& arr) {
		for (auto* f : arr)
			if (f && _stricmp(f->GetFilename().data(), "AdrenalineRedone.esp") == 0)
				return true;
		return false;
	};

	if (!tryFind(dh->compiledFileCollection.files) &&
	    !tryFind(dh->compiledFileCollection.smallFiles)) {
		F4SE::log::info("AdrenalineJitter::Install — AdrenalineRedone.esp not found; jitter disabled");
		return;
	}

	s_espFound = true;

	// HC_Adrenaline is a vanilla ActorValueInfo; no compile-index math needed.
	auto* avForm   = RE::TESForm::GetFormByID(kAVFormID);
	s_adrenalineAV = avForm ? avForm->As<RE::ActorValueInfo>() : nullptr;

	if (s_adrenalineAV) {
		auto* player = RE::PlayerCharacter::GetSingleton();
		const float initialRank = player ? player->GetActorValue(*s_adrenalineAV) : -1.f;
		F4SE::log::info("AdrenalineJitter::Install — HC_Adrenaline AV resolved ({:08X}); "
		                "initial rank={:.0f}", kAVFormID, initialRank);
	} else if (avForm) {
		F4SE::log::warn("AdrenalineJitter::Install — form {:08X} is not ActorValueInfo (type={}); disabled",
		                kAVFormID, static_cast<int>(avForm->GetFormType()));
		s_espFound = false;
	} else {
		F4SE::log::warn("AdrenalineJitter::Install — HC_Adrenaline ({:08X}) not in form DB; disabled",
		                kAVFormID);
		s_espFound = false;
	}
}

void AdrenalineJitter::Tick(float a_dt)
{
	s_jitterRot.MakeIdentity();
	s_jitterTrans = { 0.f, 0.f, 0.f };

	if (s_fireSuppressTimer > 0.f) {
		s_fireSuppressTimer -= a_dt;
	}

	// Jitter is a weapon-node effect — only produce it while a weapon is drawn. This gate is shared
	// by both the adrenaline and the wet/rain shiver contributions below.
	if (!AnimEventHook::IsWeaponDrawn()) {
		return;
	}

	// Factors shared by both contributions. weaponLerp/armLerp/armCond/combatPressure are read once
	// here but applied per-system below through each system's own independent tuning constants
	// (adrenAmp uses kWeaponWeightBonusFrac/kArmArmorWeightBonusFrac; shiverAmp uses WetShiver's own
	// kShiverWeaponWeightBonusFrac/kShiverArmArmorWeightBonusFrac — see below).
	const float weaponLerp   = WeightScaling::GetWeaponWeightLerp();
	const float armLerp      = WeightScaling::GetArmArmorWeightLerp();
	const float percLerp     = SpecialScaling::GetPerceptionLerp();
	const float armCond        = FatigueSystem::GetArmConditionFactor();
	const float combatPressure = Flinch::GetCombatPressure();

	// ---- Adrenaline contribution (0 when disabled, AdrenalineRedone.esp is absent, or rank is 0).
	//      Gated on kEnabled here (not at the top of Tick) so the independent wet/rain shiver
	//      contribution below still runs when adrenaline jitter alone is disabled. ----
	float adrenAmp = 0.0f;
	if (kEnabled && s_espFound && s_adrenalineAV) {
		const int rank = GetAdrenalineRank();
		if (rank > 0) {
			const float bell           = BellCurve(rank, kPeakRank);
			const float weightMult     = (1.0f - kWeaponWeightBonusFrac * weaponLerp) * (1.0f - kArmArmorWeightBonusFrac * armLerp);
			const float movementFactor = 1.0f + MovementScaling::GetSpeedFactor() * kMovementSpeedPenaltyFrac;
			const float percFactor     = 1.0f - std::pow(percLerp, kPercCurveExp) * kPerceptionBonusFrac_Max;
			const float crouchFactor   = 1.0f - kCrouchBonusFrac * MovementScaling::GetCrouchBlend();
			const float braceMult      = 1.0f - ProximityBrace::GetStabilityBuff(ProximityBrace::SystemType::kJitter);
			const float powerArmorMult = SpecialScaling::IsInPowerArmor() ? (1.0f - kPowerArmorBonusFrac) : 1.0f;
			const float armCondMult    = 1.0f + kArmConditionPenaltyFrac_Max * (1.0f - armCond);
			const float combatPressureMult = 1.0f - kCombatPressureSuppressionFrac_Max * combatPressure;
			const float fatigueMult    = 1.0f + kFatiguePenaltyFrac_Max * (1.0f - FatigueSystem::GetStabilityFactor());
			adrenAmp = bell * weightMult * movementFactor * percFactor * crouchFactor * braceMult * powerArmorMult
			         * armCondMult * combatPressureMult * fatigueMult;
		}
	}

	// ---- Wet/rain shiver contribution (independent of adrenaline). Power-armor accumulation gating
	//      and endurance scaling of the raw envelope live inside WetShiver, so they must NOT be
	//      re-applied here; weight/movement/crouch/brace/arm-condition/combat-pressure/fatigue/
	//      power-armor amplitude are presentation-layer scaling applied the same way as the
	//      adrenaline contribution above, each with its OWN independently-tunable constant (weight via
	//      WetShiver::kShiverWeaponWeightBonusFrac/kShiverArmArmorWeightBonusFrac; brace via its own
	//      ProximityBrace::SystemType::kShiver channel — neither reuses adrenaline's weightFactor or
	//      SystemType::kJitter buff). ----
	const float shiverWeightMult = (1.0f - WetShiver::kShiverWeaponWeightBonusFrac * weaponLerp)
	                              * (1.0f - WetShiver::kShiverArmArmorWeightBonusFrac * armLerp);
	const float shiverMovementFactor = 1.0f + MovementScaling::GetSpeedFactor() * WetShiver::kShiverMovementPenaltyFrac;
	const float shiverCrouchFactor   = 1.0f - WetShiver::kShiverCrouchBonusFrac * MovementScaling::GetCrouchBlend();
	const float shiverBraceMult      = 1.0f - ProximityBrace::GetStabilityBuff(ProximityBrace::SystemType::kShiver);
	const float shiverArmCondMult    = 1.0f + WetShiver::kShiverArmConditionPenaltyFrac_Max * (1.0f - armCond);
	const float shiverCombatPressureMult = 1.0f - WetShiver::kShiverCombatPressureSuppressionFrac_Max * combatPressure;
	const float shiverFatigueMult    = 1.0f + WetShiver::kShiverFatiguePenaltyFrac_Max * (1.0f - FatigueSystem::GetStabilityFactor());
	const float shiverPowerArmorMult = SpecialScaling::IsInPowerArmor() ? (1.0f - WetShiver::kShiverPowerArmorBonusFrac) : 1.0f;
	const float shiverAmp = WetShiver::GetShiverAmp01() * WetShiver::kMaxShiverAmp
	                       * shiverWeightMult * shiverMovementFactor * shiverCrouchFactor * shiverBraceMult
	                       * shiverArmCondMult * shiverCombatPressureMult * shiverFatigueMult * shiverPowerArmorMult;

	float ampScale = adrenAmp + shiverAmp;
	if (ampScale <= 0.0f) {
		return;
	}
	float freqScale = 1.0f; // frequency is not weight-scaled; only fire-suppression (below) affects it

	// Apply firing suppression ramp (Perception-scaled depth and duration).
	if (s_fireSuppressTimer > 0.f) {
		// PER 9 is the ceiling for suppression benefits (0.91473 is the curved lerp value at PER 9).
		const float suppressLerp = MathUtils::InverseLerp(0.0f, 0.91473f, percLerp);
		const float suppressionDepth = MathUtils::Lerp(0.15f, 0.0f, suppressLerp);

		// Recovery factor: 0.0 at fire, 1.0 at end of duration.
		const float recovery = 1.0f - std::clamp(s_fireSuppressTimer / s_fireSuppressDuration, 0.f, 1.f);
		// Suppression multiplier ramps from 'depth' back to 1.0.
		const float suppressMult = MathUtils::Lerp(suppressionDepth, 1.0f, recovery);
		
		ampScale *= suppressMult;
		freqScale *= suppressMult;
	}

	// Advance all 3 oscillator phases with continuously varying instantaneous frequency.
	// Each channel's frequency is modulated by a slow secondary oscillator so the
	// jitter pattern never locks into a repeating cycle.
	for (int i = 0; i < 3; ++i) {
		s_modPhase[i] = std::fmod(s_modPhase[i] + kModFreqs[i] * kTwoPi * a_dt, kTwoPi);
		const float instFreq = kAllFreqs[i] * freqScale * (1.0f + kFreqModDepth * std::sin(s_modPhase[i]));
		s_phase[i] = std::fmod(s_phase[i] + instFreq * kTwoPi * a_dt, kTwoPi);
	}

	// Rotation (3 DOF): cross-couple adjacent channels at 0.4x to break strict periodicity.
	const float roll  = ampScale * kMaxRoll  * (std::sin(s_phase[0]) + 0.4f * std::sin(s_phase[2]));
	const float pitch = ampScale * kMaxPitch * (std::sin(s_phase[1]) + 0.4f * std::sin(s_phase[0]));
	const float yaw   = ampScale * kMaxYaw   * (std::sin(s_phase[2]) + 0.4f * std::sin(s_phase[1]));
	s_jitterRot = MathUtils::GetCameraRotationMatrix(roll, pitch, yaw);
}

void AdrenalineJitter::Reset()
{
	static std::mt19937 rng{ std::random_device{}() };
	static std::uniform_real_distribution<float> dist{ 0.f, kTwoPi };
	for (auto& p : s_phase)    p = dist(rng);
	for (auto& p : s_modPhase) p = dist(rng);
	s_jitterRot.MakeIdentity();
	s_jitterTrans = { 0.f, 0.f, 0.f };
	s_fireSuppressTimer = 0.f;
	s_fireSuppressDuration = 0.1f;
}

void AdrenalineJitter::OnFire()
{
	const float percLerp = SpecialScaling::GetPerceptionLerp();
	// PER 9 is the ceiling for suppression benefits (0.91473 is the curved lerp value at PER 9).
	const float suppressLerp = MathUtils::InverseLerp(0.0f, 0.91473f, percLerp);
	const float duration = MathUtils::Lerp(kFireSuppressMin, kFireSuppressMax, suppressLerp);
	s_fireSuppressTimer = duration;
	s_fireSuppressDuration = duration;
}

void AdrenalineJitter::GetContribution(RE::NiPoint3& a_outTrans, RE::NiMatrix3& a_outRot)
{
	a_outTrans = s_jitterTrans;
	a_outRot   = s_jitterRot;
}

#ifdef GUNSAREHEAVY_OVERLAY
AdrenalineJitter::DebugData AdrenalineJitter::GetDebugData()
{
	const int rank = GetAdrenalineRank();
	const float bell = BellCurve(rank, kPeakRank);
	const float weaponLerp = WeightScaling::GetWeaponWeightLerp();
	const float armLerp = WeightScaling::GetArmArmorWeightLerp();
	const float weightFactor = (1.0f - kWeaponWeightBonusFrac * weaponLerp) * (1.0f - kArmArmorWeightBonusFrac * armLerp);
	const float movementFactor = 1.0f + MovementScaling::GetSpeedFactor() * kMovementSpeedPenaltyFrac;
	const float percLerp = SpecialScaling::GetPerceptionLerp();
	const float percFactor = 1.0f - std::pow(percLerp, kPercCurveExp) * kPerceptionBonusFrac_Max;
	const float crouchFactor = 1.0f - kCrouchBonusFrac * MovementScaling::GetCrouchBlend();
	const float braceMult = 1.0f - ProximityBrace::GetStabilityBuff(ProximityBrace::SystemType::kJitter);
	const float powerArmorMult = SpecialScaling::IsInPowerArmor() ? (1.0f - kPowerArmorBonusFrac) : 1.0f;
	const float armCondition = FatigueSystem::GetArmConditionFactor();
	const float armCondMult = 1.0f + kArmConditionPenaltyFrac_Max * (1.0f - armCondition);
	const float combatPressure = Flinch::GetCombatPressure();
	const float combatPressureMult = 1.0f - kCombatPressureSuppressionFrac_Max * combatPressure;
	const float fatigueMult = 1.0f + kFatiguePenaltyFrac_Max * (1.0f - FatigueSystem::GetStabilityFactor());

	float ampScale = bell * weightFactor * movementFactor * percFactor * crouchFactor * braceMult * powerArmorMult
	                * armCondMult * combatPressureMult * fatigueMult;
	float freqScale = 1.0f; // frequency is not weight-scaled; only fire-suppression (below) affects it

	float suppressMult = 1.0f;
	if (s_fireSuppressTimer > 0.f) {
		const float suppressLerp = MathUtils::InverseLerp(0.0f, 0.91473f, percLerp);
		const float suppressionDepth = MathUtils::Lerp(0.15f, 0.0f, suppressLerp);
		const float recovery = 1.0f - std::clamp(s_fireSuppressTimer / s_fireSuppressDuration, 0.f, 1.f);
		suppressMult = MathUtils::Lerp(suppressionDepth, 1.0f, recovery);
		
		ampScale *= suppressMult;
		freqScale *= suppressMult;
	}

	const float roll  = ampScale * kMaxRoll  * (std::sin(s_phase[0]) + 0.4f * std::sin(s_phase[2]));
	const float pitch = ampScale * kMaxPitch * (std::sin(s_phase[1]) + 0.4f * std::sin(s_phase[0]));
	const float yaw   = ampScale * kMaxYaw   * (std::sin(s_phase[2]) + 0.4f * std::sin(s_phase[1]));

	const float freq0 = kAllFreqs[0] * freqScale * (1.0f + kFreqModDepth * std::sin(s_modPhase[0]));
	const float freq1 = kAllFreqs[1] * freqScale * (1.0f + kFreqModDepth * std::sin(s_modPhase[1]));
	const float freq2 = kAllFreqs[2] * freqScale * (1.0f + kFreqModDepth * std::sin(s_modPhase[2]));

	return DebugData{
		.espFound = s_espFound,
		.adrenalineRank = rank,
		.bellFactor = bell,
		.weightFactor = weightFactor,
		.movementFactor = movementFactor,
		.percFactor = percFactor,
		.crouchFactor = crouchFactor,
		.braceFactor = braceMult,
		.armConditionFactor = armCondition,
		.combatPressureFactor = combatPressure,
		.fatigueFactor = fatigueMult,
		.ampScale = ampScale,
		.freqScale = freqScale,
		.suppressTimer = s_fireSuppressTimer,
		.suppressDuration = s_fireSuppressDuration,
		.suppressMult = suppressMult,
		.roll = roll,
		.pitch = pitch,
		.yaw = yaw,
		.rollFreq = freq0,
		.pitchFreq = freq1,
		.yawFreq = freq2,
		.maxRoll = kMaxRoll,
		.maxPitch = kMaxPitch,
		.maxYaw = kMaxYaw
	};
}
#endif
