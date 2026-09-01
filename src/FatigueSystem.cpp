#include "pch.h"
#include "FatigueSystem.h"
#include "LimbPainOverride.h"
#include "WeightScaling.h"
#include "MovementScaling.h"
#include "SpecialScaling.h"
#include "SharedTuning.h"
#include "MathUtils.h"
#include <algorithm>

// ============================================================
//  Tuning constants
// ============================================================
namespace
{
	// AP drain/regen state machine while ADS (standing/crouching x stationary/moving) — see
	// ARCHITECTURE.md#FatigueSystem for the full behavior table and regen-rationale.
	using namespace FatigueSystem;  // tuning constants now live in FatigueSystem.h

	// ---- State ----
	static bool  s_adsActive     = false;
	static bool  s_prevJumping   = false;
	static float s_frozenAP      = -1.f; // AP level we're holding at while stationary ADS; -1 = inactive

	static float s_cachedControlFactor       = 1.0f;
	static float s_cachedSpringControlFactor = 1.0f;
	static float s_cachedStabilityFactor     = 1.0f;

#ifdef GUNSAREHEAVY_OVERLAY
	static float s_dbgCurrentAP = 0.f;
	static float s_dbgMaxAP = 0.f;
	static float s_dbgEffectiveDrainRate = 0.f;
	static float s_dbgVanillaRegenRate = 0.f;
	static float s_dbgActiveCrouchRegen = 0.f;

	static bool  s_dbgIsJumping = false;
	static float s_dbgBaseJumpHeight = -1.f;
	static float s_dbgCurrentJumpHeight = -1.f;
	static float s_dbgJumpCost = 0.f;
	static float s_dbgWeightMult = 1.f;
	static float s_dbgFatigueMult = 1.f;
	static float s_dbgStrMult = 1.f;
	static float s_dbgSpeedMult = 1.f;
	static float s_dbgLegMult = 1.f;
#endif

	// ---- Action Points actor value — retrieved via the ActorValue singleton ----
	// GetFormByID<ActorValueInfo>(0x2D86) returns null in this CommonLibF4 build;
	// the singleton holds direct named pointers to every AVI, which is both safer
	// and faster (no form-map lookup each call).
	static RE::ActorValueInfo* GetAPActorValue()
	{
		return RE::ActorValue::GetSingleton()->actionPoints;
	}

	// Reads fJumpHeightMin GMST directly rather than charController->jumpHeight (uninitialized
	// until the engine's own Jump() has fired once) — Ghidra-confirmed, see ARCHITECTURE.md#FatigueSystem.
	float GetTrueBaseJumpHeight(const RE::bhkCharacterController* a_charController)
	{
		constexpr float kHavokUnitsPerGameUnit = 0.0142875f;
		float fJumpHeightMin = 90.0f;  // vanilla fallback if the GMST lookup ever fails
		if (auto* gmsts = RE::GameSettingCollection::GetSingleton()) {
			const auto it = gmsts->settings.find(RE::BSFixedString{ "fJumpHeightMin" });
			if (it != gmsts->settings.end() && it->second) {
				fJumpHeightMin = it->second->GetFloat();
			}
		}
		return fJumpHeightMin * a_charController->scale * kHavokUnitsPerGameUnit;
	}

	float GetArmConditionFactor()
	{
		if (LimbPainOverride::IsActive()) return 1.0f;

		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) return 1.0f;

		auto* avs = RE::ActorValue::GetSingleton();
		if (!avs || !avs->leftAttackCondition || !avs->rightAttackCondition) return 1.0f;

		// Limb condition AVs are 0-100 in vanilla FO4.
		const float leftArm = std::clamp(player->GetActorValue(*avs->leftAttackCondition) / 100.0f, 0.0f, 1.0f);
		const float rightArm = std::clamp(player->GetActorValue(*avs->rightAttackCondition) / 100.0f, 0.0f, 1.0f);

		return (leftArm + rightArm) * 0.5f;
	}

	void RefreshScaling()
	{
		const float apRatio = FatigueSystem::GetAPRatio();
		const float endMod = SpecialScaling::GetFatigueCurveModifier();

		// Low END -> higher power -> faster stiffness drop.
		const float controlPower = 1.0f + (1.5f * (1.0f - endMod));
		s_cachedControlFactor = 1.0f - kControlPenaltyFrac_Max * std::pow(1.0f - apRatio, 1.0f / controlPower);
		s_cachedSpringControlFactor = 1.0f - kSpringControlPenaltyFrac_Max * std::pow(1.0f - apRatio, 1.0f / controlPower);

		// Higher power = "cliff" effect where sway only kicks in at low AP.
		const float stabilityPower = kStabilityOnsetCurveExp * endMod;
		const float t = 1.0f - apRatio;
		const float stabilityRatio = 1.0f - std::pow(std::clamp(t, 0.0f, 1.0f), stabilityPower);
		s_cachedStabilityFactor = stabilityRatio;

		// Arm condition deliberately not folded in — these are pure AP/END signals; consumers
		// apply GetArmConditionFactor() themselves via their own discrete constant.
	}

	// Target AP/s drain for the current ADS + movement state; 0 when stationary (freeze handled in DrainAP).
	float EffectiveDrainRate()
	{
		if (!s_adsActive) return 0.f;

		float drain = kStationaryADSDrain;

		if (MovementScaling::GetCurrentSpeed() >= MovementScaling::GetMovingThreshold())
			drain += kMovementDrainRate * MovementScaling::GetSpeedFactor();

		if (drain <= 0.f) return 0.f;

		drain *= FatigueSystem::GetDrainScale();

		const float crouchFatigueMult = MovementScaling::IsCrouching() ? FatigueSystem::kCrouchFatigueRateFrac : 1.0f;
		drain *= crouchFatigueMult;

		return drain;
	}

	// Vanilla does not suppress AP regen during ADS, so this actively counters/replaces it — see
	// ARCHITECTURE.md#FatigueSystem for the per-state behavior and why delta-tracking regen was replaced.
	void DrainAP(float a_dt)
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) return;

		RE::ActorValueInfo* avi = GetAPActorValue();
		if (!avi) {
			return;
		}

		const float currentAP = player->GetActorValue(*avi);
		if (currentAP <= 0.f) {
			s_frozenAP = -1.f;
			return;
		}

		constexpr auto kTemporary = static_cast<RE::ACTOR_VALUE_MODIFIER>(2);

		const float drain = EffectiveDrainRate() * a_dt;

#ifdef GUNSAREHEAVY_OVERLAY
		const float maxAP = player->GetBaseActorValue(*avi);
		s_dbgCurrentAP = currentAP;
		s_dbgMaxAP = maxAP;
		s_dbgEffectiveDrainRate = EffectiveDrainRate();
#endif

		if (drain <= 0.f) {
			if (s_frozenAP < 0.f) {
				s_frozenAP = currentAP;
			}

			if (currentAP > s_frozenAP) {
				player->ModActorValue(kTemporary, *avi, -(currentAP - s_frozenAP));
			} else if (currentAP < s_frozenAP) {
				s_frozenAP = currentAP;
			}

			RE::ActorValueInfo* restoreRateAV = RE::ActorValue::GetSingleton()->restoreAPRate;
			const float vanillaRegen = restoreRateAV ? player->GetActorValue(*restoreRateAV) : 4.0f;
			const float crouchFactor = MovementScaling::IsCrouching() ? FatigueSystem::kCrouchFatigueRateFrac : 0.0f;
			const float activeRegen  = vanillaRegen * crouchFactor * a_dt;

#ifdef GUNSAREHEAVY_OVERLAY
			s_dbgVanillaRegenRate = vanillaRegen;
			s_dbgActiveCrouchRegen = vanillaRegen * crouchFactor;
#endif

			if (activeRegen > 0.f) {
				player->ModActorValue(kTemporary, *avi, activeRegen);
				s_frozenAP += activeRegen;
			}
			return;
		}

		if (s_frozenAP >= 0.f) {
			s_frozenAP = -1.f;
		}

#ifdef GUNSAREHEAVY_OVERLAY
		s_dbgVanillaRegenRate = 0.f;
		s_dbgActiveCrouchRegen = 0.f;
#endif

		player->ModActorValue(kTemporary, *avi, -drain);
	}
}

// ============================================================
//  Public API
// ============================================================

// Combined AP-drain multiplier: weapon + total-armor weight penalties * Endurance reduction.
float FatigueSystem::GetDrainScale()
{
	const float weaponMult = 1.0f + kDrainWeaponPenaltyFrac_Heavy * WeightScaling::GetWeaponWeightLerp();
	const float armorMult  = 1.0f + kDrainArmorPenaltyFrac_Heavy * WeightScaling::GetTotalArmorWeightLerp();
	const float endMult    = (std::max)(SharedTuning::kStatMinMultFloor, 1.0f - kEndDrainBonusFrac_Max * SpecialScaling::GetEnduranceLerp());
	return std::clamp(weaponMult * armorMult * endMult, SharedTuning::kMinScale, SharedTuning::kMaxScale);
}

void FatigueSystem::Install()
{
	RefreshScaling();

#ifdef GUNSAREHEAVY_OVERLAY
	s_dbgCurrentAP = 0.f;
	s_dbgMaxAP = 0.f;
	s_dbgEffectiveDrainRate = 0.f;
	s_dbgVanillaRegenRate = 0.f;
	s_dbgActiveCrouchRegen = 0.f;
	s_dbgIsJumping = false;
	s_dbgBaseJumpHeight = -1.f;
	s_dbgCurrentJumpHeight = -1.f;
	s_dbgJumpCost = 0.f;
	s_dbgWeightMult = 1.f;
	s_dbgFatigueMult = 1.f;
	s_dbgStrMult = 1.f;
	s_dbgSpeedMult = 1.f;
	s_dbgLegMult = 1.f;
#endif

	F4SE::log::info("FatigueSystem::Install - ready");
}


void FatigueSystem::SetADS(bool a_active)
{
	if (s_adsActive == a_active) return;
	s_adsActive = a_active;
	s_frozenAP  = -1.f;  // re-latch on next stationary tick
}

void FatigueSystem::Tick(float a_dt)
{
	RefreshScaling();

	auto* player = RE::PlayerCharacter::GetSingleton();
	if (player && player->currentProcess && player->currentProcess->middleHigh) {
		if (auto* charController = player->currentProcess->middleHigh->charController.get()) {
			using StateType = RE::hknpCharacterState::hknpCharacterStateType;
			const bool isJumping = (charController->context.currentState == StateType::kJumping);

			const float baseJumpHeight = GetTrueBaseJumpHeight(charController);

			// Before this tick's jump-start cost is paid, so a jump isn't penalized by its own cost.
			const float apRatio = GetAPRatio();

			if (kEnabled && isJumping && !s_prevJumping) {
				const float cost = kBaseJumpAPCost * FatigueSystem::GetDrainScale();
				constexpr auto kTemporary = static_cast<RE::ACTOR_VALUE_MODIFIER>(2);
				player->ModActorValue(kTemporary, *GetAPActorValue(), -cost);
			}
			s_prevJumping = isJumping;

			const float weightLerp = (WeightScaling::GetWeaponWeightLerp() + WeightScaling::GetTotalArmorWeightLerp()) * 0.5f;

			const float t = 1.0f - apRatio;
			const float fatigueCurve = 1.0f - std::pow(std::clamp(t, 0.0f, 1.0f), kJumpHeightFatigueCurveExp);

			const float weightMult = 1.0f - kJumpHeightPenaltyFrac_Weight * weightLerp;
			const float fatigueMult = 1.0f - kJumpHeightPenaltyFrac_Fatigue * (1.0f - fatigueCurve);
			const float strMult = 1.0f + (kJumpHeightBonusFrac_Str * SpecialScaling::GetStrengthLerp());

			const float currentSpeed = MovementScaling::GetCurrentSpeed();
			const float refSpeed = MovementScaling::GetRefSpeed();
			const float speedRatio = (refSpeed > 0.0f) ? std::clamp(currentSpeed / refSpeed, 0.0f, 1.0f) : 1.0f;
			const float speedCurve = std::pow(speedRatio, kJumpHeightSpeedCurveExp);
			const float speedMult = 1.0f + (kJumpHeightBonusFrac_Speed * speedCurve);

			const float legCond = GetLegConditionFactor();
			const float legMult = 1.0f - kJumpHeightPenaltyFrac_Leg * (1.0f - legCond);

			charController->jumpHeight = baseJumpHeight * weightMult * fatigueMult * strMult * speedMult * legMult;

#ifdef GUNSAREHEAVY_OVERLAY
			s_dbgIsJumping = isJumping;
			s_dbgBaseJumpHeight = baseJumpHeight;
			s_dbgCurrentJumpHeight = charController->jumpHeight;
			s_dbgJumpCost = kBaseJumpAPCost * FatigueSystem::GetDrainScale();
			s_dbgWeightMult = weightMult;
			s_dbgFatigueMult = fatigueMult;
			s_dbgStrMult = strMult;
			s_dbgSpeedMult = speedMult;
			s_dbgLegMult = legMult;
#endif
		} else {
#ifdef GUNSAREHEAVY_OVERLAY
			s_dbgIsJumping = false;
			s_dbgCurrentJumpHeight = -1.f;
#endif
		}
	} else {
#ifdef GUNSAREHEAVY_OVERLAY
		s_dbgIsJumping = false;
		s_dbgCurrentJumpHeight = -1.f;
#endif
	}

	if (kEnabled && s_adsActive) {
		DrainAP(a_dt);
	} else {
#ifdef GUNSAREHEAVY_OVERLAY
		s_dbgEffectiveDrainRate = 0.f;
		s_dbgVanillaRegenRate = 0.f;
		s_dbgActiveCrouchRegen = 0.f;
		if (player) {
			RE::ActorValueInfo* avi = GetAPActorValue();
			if (avi) {
				s_dbgCurrentAP = player->GetActorValue(*avi);
				s_dbgMaxAP = player->GetBaseActorValue(*avi);
			}
		}
#endif
	}
}

float FatigueSystem::GetAPRatio()
{
	auto* player = RE::PlayerCharacter::GetSingleton();
	if (!player) return 1.f;

	RE::ActorValueInfo* avi = GetAPActorValue();
	if (!avi) return 1.f;

	const float maxAP = player->GetBaseActorValue(*avi);
	if (maxAP <= 0.f) return 1.f;

	const float currentAP = player->GetActorValue(*avi);
	return std::clamp(currentAP / maxAP, 0.f, 1.f);
}

float FatigueSystem::GetControlFactor()       { return s_cachedControlFactor; }
float FatigueSystem::GetSpringControlFactor() { return s_cachedSpringControlFactor; }
float FatigueSystem::GetStabilityFactor()     { return s_cachedStabilityFactor; }

float FatigueSystem::GetArmConditionFactor()
{
	return ::GetArmConditionFactor();
}

float FatigueSystem::GetLegConditionFactor()
{
	if (LimbPainOverride::IsActive()) return 1.0f;

	auto* player = RE::PlayerCharacter::GetSingleton();
	if (!player) return 1.0f;

	auto* avs = RE::ActorValue::GetSingleton();
	if (!avs || !avs->leftMobiltyCondition || !avs->rightMobilityCondition) return 1.0f;

	// Limb condition AVs are 0-100 in vanilla FO4.
	// Note the pre-NG CommonLibF4 typo: leftMobiltyCondition is missing the 'i'.
	const float leftLeg = std::clamp(player->GetActorValue(*avs->leftMobiltyCondition) / 100.0f, 0.0f, 1.0f);
	const float rightLeg = std::clamp(player->GetActorValue(*avs->rightMobilityCondition) / 100.0f, 0.0f, 1.0f);

	return (leftLeg + rightLeg) * 0.5f;
}

#ifdef GUNSAREHEAVY_OVERLAY
FatigueSystem::DebugData FatigueSystem::GetDebugData()
{
	return DebugData{
		.adsActive = s_adsActive,
		.currentAP = s_dbgCurrentAP,
		.maxAP = s_dbgMaxAP,
		.apRatio = GetAPRatio(),
		.frozenAP = s_frozenAP,
		.effectiveDrainRate = s_dbgEffectiveDrainRate,
		.vanillaRegenRate = s_dbgVanillaRegenRate,
		.activeCrouchRegen = s_dbgActiveCrouchRegen,
		.controlFactor = s_cachedControlFactor,
		.springControlFactor = s_cachedSpringControlFactor,
		.stabilityFactor = s_cachedStabilityFactor,
		.armCondition = GetArmConditionFactor(),
		.legCondition = GetLegConditionFactor(),
		.isJumping = s_dbgIsJumping,
		.baseJumpHeight = s_dbgBaseJumpHeight,
		.currentJumpHeight = s_dbgCurrentJumpHeight,
		.jumpCost = s_dbgJumpCost,
		.weightMult = s_dbgWeightMult,
		.fatigueMult = s_dbgFatigueMult,
		.strMult = s_dbgStrMult,
		.speedMult = s_dbgSpeedMult,
		.legMult = s_dbgLegMult
	};
}
#endif

