#include "pch.h"
#include "SimIsolation.h"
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
	// HC_Adrenaline is a vanilla ActorValueInfo (0x0000080F) that AdrenalineRedone.esp drives via quest script, so
	// GetActorValue() gives the rank directly; esp presence still gates the feature.
	static constexpr std::uint32_t kAVFormID = 0x0000080Fu;

	static bool                s_espFound{ false };
	static RE::ActorValueInfo* s_adrenalineAV{ nullptr };

	using namespace AdrenalineJitter;

	// kMaxRollDeg/kMaxPitchDeg/kMaxYawDeg are runtime-tunable now, so these are computed fresh
	// wherever needed (Tick(), GetDebugData()) instead of cached as file-scope constexpr.

	static constexpr float kTwoPi = 6.28318530718f;
	static float s_phase[3]{};
	static float s_modPhase[3]{};
	static float s_fireSuppressTimer = 0.f;
	static float s_fireSuppressDuration = 0.1f;

	static RE::NiMatrix3 s_jitterRot;
	static RE::NiPoint3  s_jitterTrans{ 0.f, 0.f, 0.f };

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

	static int GetAdrenalineRank()
	{
		if (!s_adrenalineAV) return 0;
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) return 0;
		return static_cast<int>(player->GetActorValue(*s_adrenalineAV));
	}

	// kSimPerceptionRank previews fire suppression at a chosen Perception, like kSimRank does for rank.
	// Read everywhere percLerp is used (Tick, OnFire, GetDebugData).
	static float GetEffectivePerceptionLerp()
	{
		if (kSimPerceptionRank) {
			return SpecialScaling::ComputeStatCurve(static_cast<float>(kSimPerceptionRankValue.value));
		}
		return SpecialScaling::GetPerceptionLerp();
	}

	// Shared by Tick() and GetDebugData() — see ARCHITECTURE.md#AdrenalineJitter.
	struct AdrenAmpBreakdown
	{
		int   rank = 0;
		float bell = 0.f;
		float weightFactor = 1.f;
		float movementFactor = 1.f;
		float percFactor = 1.f;
		float crouchFactor = 1.f;
		float braceMult = 1.f;
		float powerArmorMult = 1.f;
		float armCondMult = 1.f;
		float combatPressureMult = 1.f;
		float fatigueMult = 1.f;
		float ampScale = 0.f;
	};

	// Each `kSimX` toggle below forces its own factor to maximum effect for isolated preview,
	// ignoring the corresponding live game-state input — see ARCHITECTURE.md#AdrenalineJitter.
	static AdrenAmpBreakdown ComputeAdrenAmp(float weaponLerp, float armLerp, float percLerp, float armCond, float combatPressure)
	{
		// Ground-truth isolation: while any Scaling simulate toggle is on, every other factor reads neutral (0, or 1 for
		// armCond/apRatio). Stacked toggles combine. See ARCHITECTURE.md#AdrenalineJitter.
		const bool anyScalingSim = kSimWeaponWeightBonus || kSimArmArmorWeightBonus || kSimFatiguePenalty ||
			kSimPerceptionBonus || kSimMovementSpeedPenalty || kSimCrouchBonus || kSimPowerArmorBonus ||
			kSimArmConditionPenalty || kSimCombatPressureSuppressionBonus;

		if (kSimWeaponWeightBonus) weaponLerp = 1.0f;
		else if (anyScalingSim) weaponLerp = 0.0f;

		if (kSimArmArmorWeightBonus) armLerp = 1.0f;
		else if (anyScalingSim) armLerp = 0.0f;

		if (kSimPerceptionBonus) percLerp = 1.0f;
		else if (anyScalingSim) percLerp = 0.0f;

		if (kSimArmConditionPenalty) armCond = 0.0f;
		else if (anyScalingSim) armCond = 1.0f;

		if (kSimCombatPressureSuppressionBonus) combatPressure = 1.0f;
		else if (anyScalingSim) combatPressure = 0.0f;

		const float speedFactor = SimIsolation::Lerp(kSimMovementSpeedPenalty, anyScalingSim, MovementScaling::GetSpeedFactor());
		const float crouchBlend = SimIsolation::Lerp(kSimCrouchBonus, anyScalingSim, MovementScaling::GetCrouchBlend());
		const bool  inPowerArmor = kSimPowerArmorBonus || (!anyScalingSim && SpecialScaling::IsInPowerArmor());
		const float apRatio = SimIsolation::Factor(kSimFatiguePenalty, anyScalingSim, FatigueSystem::GetAPRatio());

		AdrenAmpBreakdown b{};
		const bool simMax = kSimMaxJitter || ProximityBrace::IsSystemSimulated(ProximityBrace::SystemType::kJitter);
		b.rank = simMax ? kPeakRank : (kSimRank ? kSimRankValue.value : GetAdrenalineRank());
		b.bell = simMax ? 1.0f : BellCurve(b.rank, kPeakRank);
		b.weightFactor = (1.0f - kWeaponWeightBonusFrac * weaponLerp) * (1.0f - kArmArmorWeightBonusFrac * armLerp);
		b.movementFactor = 1.0f + speedFactor * kMovementSpeedPenaltyFrac;
		b.percFactor = 1.0f - std::pow(percLerp, kPercCurveExp) * kPerceptionBonusFrac_Max;
		b.crouchFactor = 1.0f - kCrouchBonusFrac * crouchBlend;
		b.braceMult = anyScalingSim ? 1.0f : 1.0f - ProximityBrace::GetStabilityBuff(ProximityBrace::SystemType::kJitter);
		b.powerArmorMult = inPowerArmor ? (1.0f - kPowerArmorBonusFrac) : 1.0f;
		b.armCondMult = 1.0f + kArmConditionPenaltyFrac_Max * (1.0f - armCond);
		b.combatPressureMult = 1.0f - kCombatPressureSuppressionFrac_Max * combatPressure;
		b.fatigueMult = 1.0f + kFatiguePenaltyFrac_Max * (1.0f - apRatio);
		b.ampScale = b.bell * b.weightFactor * b.movementFactor * b.percFactor * b.crouchFactor * b.braceMult
		           * b.powerArmorMult * b.armCondMult * b.combatPressureMult * b.fatigueMult;
		return b;
	}
}

// Public API

namespace
{
	// Page-level banner shown at the top of the "Adrenaline Jitter" pane in both menu frameworks —
	// see ARCHITECTURE.md#AdrenalineJitter and ARCHITECTURE.md#TunableRegistry (Registry::SetPageStatus).
	void ReportEspStatus(bool a_found, const char* a_text)
	{
		TunableRegistry::Registry::Get().SetPageStatus("Adrenaline Jitter",
			a_found ? TunableRegistry::Severity::kInfo : TunableRegistry::Severity::kError, a_text);
	}
}

void AdrenalineJitter::Install()
{
	auto* dh = RE::TESDataHandler::GetSingleton();
	if (!dh) {
		ReportEspStatus(false, "Could not check for AdrenalineRedone.esp - Adrenaline Jitter cannot be active.");
		return;
	}

	auto tryFind = [&](const RE::BSTArray<RE::TESFile*>& arr) {
		for (auto* f : arr)
			if (f && _stricmp(f->GetFilename().data(), "AdrenalineRedone.esp") == 0)
				return true;
		return false;
	};

	if (!tryFind(dh->compiledFileCollection.files) &&
	    !tryFind(dh->compiledFileCollection.smallFiles)) {
		F4SE::log::info("AdrenalineJitter::Install - AdrenalineRedone.esp not found; jitter disabled");
		ReportEspStatus(false, "AdrenalineRedone.esp not found - Adrenaline Jitter cannot be active.");
		return;
	}

	s_espFound = true;

	auto* avForm   = RE::TESForm::GetFormByID(kAVFormID);
	s_adrenalineAV = avForm ? avForm->As<RE::ActorValueInfo>() : nullptr;

	if (s_adrenalineAV) {
		F4SE::log::info("AdrenalineJitter::Install - ready");
		ReportEspStatus(true, "AdrenalineRedone.esp found - Adrenaline Jitter can be active.");
	} else if (avForm) {
		F4SE::log::warn("AdrenalineJitter::Install - form {:08X} is not ActorValueInfo (type={}); disabled",
		                kAVFormID, static_cast<int>(avForm->GetFormType()));
		s_espFound = false;
		ReportEspStatus(false, "AdrenalineRedone.esp found, but its HC_Adrenaline record is invalid - "
			"Adrenaline Jitter cannot be active.");
	} else {
		F4SE::log::warn("AdrenalineJitter::Install - HC_Adrenaline ({:08X}) not in form DB; disabled",
		                kAVFormID);
		s_espFound = false;
		ReportEspStatus(false, "AdrenalineRedone.esp found, but HC_Adrenaline is missing - "
			"Adrenaline Jitter cannot be active.");
	}
}

void AdrenalineJitter::Tick(float a_dt)
{
	s_jitterRot.MakeIdentity();
	s_jitterTrans = { 0.f, 0.f, 0.f };

	if (s_fireSuppressTimer > 0.f) {
		s_fireSuppressTimer -= a_dt;
	}

	// Weapon-node effect — gates both the adrenaline and wet/rain shiver contributions below.
	if (!AnimEventHook::IsWeaponDrawn()) {
		return;
	}

	// Read once, applied per-system below through each system's own independent tuning constants
	// — see ARCHITECTURE.md#AdrenalineJitter.
	const float weaponLerp   = WeightScaling::GetWeaponWeightLerp();
	const float armLerp      = WeightScaling::GetArmArmorWeightLerp();
	const float percLerp     = GetEffectivePerceptionLerp();
	const float armCond        = FatigueSystem::GetArmConditionFactor();
	const float combatPressure = Flinch::GetCombatPressure();

	// Gated on kEnabled here, not at the top of Tick, so the shiver contribution below still runs with adrenaline jitter off.
	// Simulate toggles bypass kEnabled/esp/AV, and every Scaling toggle also enables kSimMaxJitter.
	float adrenAmp = 0.0f;
	if (kSimMaxJitter || kSimRank || ProximityBrace::IsSystemSimulated(ProximityBrace::SystemType::kJitter) ||
		(kEnabled && s_espFound && s_adrenalineAV)) {
		adrenAmp = ComputeAdrenAmp(weaponLerp, armLerp, percLerp, armCond, combatPressure).ampScale;
	}

	// Independent of adrenaline; presentation-layer scaling with its own independently-tunable
	// constants (not shared with adrenAmp's). See ARCHITECTURE.md#AdrenalineJitter.
	const float shiverAmp = WetShiver::ComputeShiverScale(weaponLerp, armLerp, armCond, combatPressure).scaledAmp;

	float ampScale = adrenAmp + shiverAmp;
	if (ampScale <= 0.0f) {
		return;
	}
	float freqScale = 1.0f; // only fire-suppression affects frequency, not weight

	if (s_fireSuppressTimer > 0.f) {
		// 0.91473 = percLerp's curved value at PER 9 — see ARCHITECTURE.md#AdrenalineJitter.
		const float suppressLerp = MathUtils::InverseLerp(0.0f, 0.91473f, percLerp);
		const float suppressionDepth = MathUtils::Lerp(0.15f, 0.0f, suppressLerp);
		const float recovery = 1.0f - std::clamp(s_fireSuppressTimer / s_fireSuppressDuration, 0.f, 1.f);
		const float suppressMult = MathUtils::Lerp(suppressionDepth, 1.0f, recovery); // depth -> 1.0 over duration
		
		ampScale *= suppressMult;
		freqScale *= suppressMult;
	}

	// Each channel's frequency is modulated by a slow secondary oscillator so the pattern never
	// locks into a repeating cycle.
	const float allFreqs[3]{ kRollFreq, kPitchFreq, kYawFreq };
	const float modFreqs[3]{ kRollModRate, kPitchModRate, kYawModRate };
	for (int i = 0; i < 3; ++i) {
		s_modPhase[i] = std::fmod(s_modPhase[i] + modFreqs[i] * kTwoPi * a_dt, kTwoPi);
		const float instFreq = allFreqs[i] * freqScale * (1.0f + kFreqModDepth * std::sin(s_modPhase[i]));
		s_phase[i] = std::fmod(s_phase[i] + instFreq * kTwoPi * a_dt, kTwoPi);
	}

	// Rotation (3 DOF): cross-couple adjacent channels at 0.4x to break strict periodicity.
	const float kMaxRoll  = MathUtils::DegToRad(kMaxRollDeg);
	const float kMaxPitch = MathUtils::DegToRad(kMaxPitchDeg);
	const float kMaxYaw   = MathUtils::DegToRad(kMaxYawDeg);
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

// Called from kFireSuppressMin/Max's onChanged to keep the pair from crossing. Direct .value write,
// so the sibling's onChanged doesn't re-fire.
void AdrenalineJitter::KeepFireSuppressMaxAboveMin()
{
	if (kFireSuppressMax.value < kFireSuppressMin.value) {
		kFireSuppressMax.value = kFireSuppressMin.value;
	}
}
void AdrenalineJitter::KeepFireSuppressMinBelowMax()
{
	if (kFireSuppressMin.value > kFireSuppressMax.value) {
		kFireSuppressMin.value = kFireSuppressMax.value;
	}
}

void AdrenalineJitter::OnFire()
{
	const float percLerp = GetEffectivePerceptionLerp();
	// 0.91473 = percLerp's curved value at PER 9 — see ARCHITECTURE.md#AdrenalineJitter.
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
	const float weaponLerp = WeightScaling::GetWeaponWeightLerp();
	const float armLerp = WeightScaling::GetArmArmorWeightLerp();
	const float percLerp = GetEffectivePerceptionLerp();
	const float armCondition = FatigueSystem::GetArmConditionFactor();
	const float combatPressure = Flinch::GetCombatPressure();

	const auto b = ComputeAdrenAmp(weaponLerp, armLerp, percLerp, armCondition, combatPressure);
	const int rank = b.rank;
	const float bell = b.bell;
	const float weightFactor = b.weightFactor;
	const float movementFactor = b.movementFactor;
	const float percFactor = b.percFactor;
	const float crouchFactor = b.crouchFactor;
	const float braceMult = b.braceMult;
	const float powerArmorMult = b.powerArmorMult;
	const float armCondMult = b.armCondMult;
	const float combatPressureMult = b.combatPressureMult;
	const float fatigueMult = b.fatigueMult;

	float ampScale = b.ampScale;
	float freqScale = 1.0f; // only fire-suppression affects frequency, not weight

	float suppressMult = 1.0f;
	if (s_fireSuppressTimer > 0.f) {
		// 0.91473 = percLerp's curved value at PER 9 — see ARCHITECTURE.md#AdrenalineJitter.
		const float suppressLerp = MathUtils::InverseLerp(0.0f, 0.91473f, percLerp);
		const float suppressionDepth = MathUtils::Lerp(0.15f, 0.0f, suppressLerp);
		const float recovery = 1.0f - std::clamp(s_fireSuppressTimer / s_fireSuppressDuration, 0.f, 1.f);
		suppressMult = MathUtils::Lerp(suppressionDepth, 1.0f, recovery);
		
		ampScale *= suppressMult;
		freqScale *= suppressMult;
	}

	const float kMaxRoll  = MathUtils::DegToRad(kMaxRollDeg);
	const float kMaxPitch = MathUtils::DegToRad(kMaxPitchDeg);
	const float kMaxYaw   = MathUtils::DegToRad(kMaxYawDeg);
	const float roll  = ampScale * kMaxRoll  * (std::sin(s_phase[0]) + 0.4f * std::sin(s_phase[2]));
	const float pitch = ampScale * kMaxPitch * (std::sin(s_phase[1]) + 0.4f * std::sin(s_phase[0]));
	const float yaw   = ampScale * kMaxYaw   * (std::sin(s_phase[2]) + 0.4f * std::sin(s_phase[1]));

	const float freq0 = kRollFreq  * freqScale * (1.0f + kFreqModDepth * std::sin(s_modPhase[0]));
	const float freq1 = kPitchFreq * freqScale * (1.0f + kFreqModDepth * std::sin(s_modPhase[1]));
	const float freq2 = kYawFreq   * freqScale * (1.0f + kFreqModDepth * std::sin(s_modPhase[2]));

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
