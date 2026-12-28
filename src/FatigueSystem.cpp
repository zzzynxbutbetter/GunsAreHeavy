#include "pch.h"
#include "SimIsolation.h"
#include "FatigueSystem.h"
#include "LimbPainOverride.h"
#include "WeightScaling.h"
#include "MovementScaling.h"
#include "SpecialScaling.h"
#include "SharedTuning.h"
#include "MathUtils.h"
#include "InputBlockHooks.h"
#include "Flinch.h"
#include <algorithm>

// Tuning constants
namespace
{
	// AP drain/regen state machine while ADS (standing/crouching x stationary/moving) — see
	// ARCHITECTURE.md#FatigueSystem for the full behavior table and regen-rationale.
	using namespace FatigueSystem;  // tuning constants now live in FatigueSystem.h

	// ---- State ----
	static bool  s_adsActive     = false;
	static bool  s_prevJumping   = false;
	static float s_frozenAP      = -1.f; // AP level we're holding at while stationary ADS; -1 = inactive

	static float s_cachedControlFactor = 1.0f;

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
	static float s_dbgWeaponMult = 1.f;
	static float s_dbgArmorMult = 1.f;
	static float s_dbgFatigueMult = 1.f;
	static float s_dbgStrMult = 1.f;
	static float s_dbgSpeedMult = 1.f;
	static float s_dbgPowerArmorMult = 1.f;
	static float s_dbgLegMult = 1.f;
	static float s_dbgCombatPressureMult = 1.f;
#endif

	// Action Points actor value via the ActorValue singleton: GetFormByID<ActorValueInfo>(0x2D86) is null in this
	// CommonLibF4 build, and the singleton's named pointers are safer and faster.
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

		// Low END gives a higher power and a faster stiffness drop. Raw curve; each consumer shapes its own penalty.
		// See ARCHITECTURE.md#FatigueSystem.
		const float controlPower = 1.0f + (1.5f * (1.0f - endMod));
		s_cachedControlFactor = 1.0f - std::pow(1.0f - apRatio, 1.0f / controlPower);

		// Arm condition deliberately not folded in — these are pure AP/END signals; consumers
		// apply GetArmConditionFactor() themselves via their own discrete constant.
	}

	// The ADS group's isolation pool. Crouch joins it for isolation only; it is applied separately
	// via ComputeCrouchDrainMult().
	bool AnyDrainScalingSim()
	{
		return kSimDrainWeaponPenalty || kSimDrainArmorPenalty || kSimDrainEnduranceBonus || kSimDrainCrouchBonus;
	}

	// Crouch Bonus term: separate from GetDrainScale() but in the same isolation pool, and independent of
	// s_adsActive. Not reused by DrainAP()'s regen branch, which is real-state only.
	float ComputeCrouchDrainMult()
	{
		const bool simCrouch = kSimDrainCrouchBonus;
		const bool anySim = AnyDrainScalingSim();
		const bool crouching = SimIsolation::Flag(simCrouch, anySim, MovementScaling::IsCrouching());
		return crouching ? FatigueSystem::kCrouchFatigueRateFrac : 1.0f;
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
		drain *= ComputeCrouchDrainMult();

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

// Public API

void FatigueSystem::TriggerSyntheticJump()
{
	InputBlockHooks::RequestSyntheticJumpPress();
}

// Combined AP-drain-rate multiplier: weapon + full-armor weight penalties * Endurance bonus.
// Ground-truth isolated by the ADS group's own Simulate toggles — see AnyDrainScalingSim() above.
float FatigueSystem::GetDrainScale()
{
	const bool simWeapon = kSimDrainWeaponPenalty;
	const bool simArmor  = kSimDrainArmorPenalty;
	const bool simEnd    = kSimDrainEnduranceBonus;
	const bool anySim    = AnyDrainScalingSim();

	const float weaponLerp = SimIsolation::Lerp(simWeapon, anySim, WeightScaling::GetWeaponWeightLerp());
	const float armorLerp  = SimIsolation::Lerp(simArmor, anySim, WeightScaling::GetTotalArmorWeightLerp());
	const float endLerp    = SimIsolation::Lerp(simEnd, anySim, SpecialScaling::GetEnduranceLerp());

	const float weaponMult = 1.0f + kDrainWeaponPenaltyFrac_Heavy * weaponLerp;
	const float armorMult  = 1.0f + kDrainArmorPenaltyFrac_Heavy * armorLerp;
	const float endMult    = (std::max)(SharedTuning::kStatMinMultFloor, 1.0f - kEndDrainBonusFrac_Max * endLerp);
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
	s_dbgWeaponMult = 1.f;
	s_dbgArmorMult = 1.f;
	s_dbgFatigueMult = 1.f;
	s_dbgStrMult = 1.f;
	s_dbgSpeedMult = 1.f;
	s_dbgPowerArmorMult = 1.f;
	s_dbgLegMult = 1.f;
	s_dbgCombatPressureMult = 1.f;
#endif

	F4SE::log::info("FatigueSystem::Install - ready");
}


void FatigueSystem::SetADS(bool a_active)
{
	if (s_adsActive == a_active) return;
	s_adsActive = a_active;
	s_frozenAP  = -1.f;  // re-latch on next stationary tick
}

// Undoes the jump height override, which the controller otherwise keeps.
void FatigueSystem::Release()
{
	auto* player = RE::PlayerCharacter::GetSingleton();
	if (player && player->currentProcess && player->currentProcess->middleHigh) {
		if (auto* charController = player->currentProcess->middleHigh->charController.get()) {
			charController->jumpHeight = GetTrueBaseJumpHeight(charController);
		}
	}
	s_prevJumping = false;
	s_frozenAP    = -1.f;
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

			// Ground-truth isolation: while any Jumping-group simulate toggle is on, every other term reads neutral.
			// See ARCHITECTURE.md#FatigueSystem.
			const bool simWeapon         = kSimJumpWeaponWeightPenalty;
			const bool simArmor          = kSimJumpArmorWeightPenalty;
			const bool simFatigue        = kSimJumpFatiguePenalty;
			const bool simStr            = kSimJumpStrBonus;
			const bool simSpeed          = kSimJumpSpeedBonus;
			const bool simPowerArmor     = kSimJumpPowerArmorBonus;
			const bool simLeg            = kSimJumpLegConditionPenalty;
			const bool simCombatPressure = kSimJumpCombatPressurePenalty;
			const bool anySim = simWeapon || simArmor || simFatigue || simStr || simSpeed ||
				simPowerArmor || simLeg || simCombatPressure;

			const float weaponLerp = SimIsolation::Lerp(simWeapon, anySim, WeightScaling::GetWeaponWeightLerp());
			const float armorLerp  = SimIsolation::Lerp(simArmor, anySim, WeightScaling::GetTotalArmorWeightLerp());
			// apRatioEff feeds the fatigue curve below — 0.0 (fully exhausted) when simulated, 1.0
			// (full AP, no-op) while some OTHER term is isolated, else the real live ratio.
			const float apRatioEff = SimIsolation::Factor(simFatigue, anySim, apRatio);
			const float strLerp    = SimIsolation::Lerp(simStr, anySim, SpecialScaling::GetStrengthLerp());
			const bool  inPowerArmor = simPowerArmor || (!anySim && SpecialScaling::IsInPowerArmor());
			const float legCond    = SimIsolation::Factor(simLeg, anySim, GetLegConditionFactor());
			const float combatPressure = SimIsolation::Lerp(simCombatPressure, anySim, Flinch::GetCombatPressure());

			const float t = 1.0f - apRatioEff;
			const float fatigueCurve = 1.0f - std::pow(std::clamp(t, 0.0f, 1.0f), kJumpHeightFatigueCurveExp);

			const float weaponMult = 1.0f - kJumpHeightPenaltyFrac_Weapon * weaponLerp;
			const float armorMult = 1.0f - kJumpHeightPenaltyFrac_Armor * armorLerp;
			const float fatigueMult = 1.0f - kJumpHeightPenaltyFrac_Fatigue * (1.0f - fatigueCurve);
			const float strMult = 1.0f + (kJumpHeightBonusFrac_Str * strLerp);

			const float currentSpeed = MovementScaling::GetCurrentSpeed();
			const float refSpeed = MovementScaling::GetRefSpeed();
			const float speedRatioReal = (refSpeed > 0.0f) ? std::clamp(currentSpeed / refSpeed, 0.0f, 1.0f) : 1.0f;
			const float speedRatio = SimIsolation::Lerp(simSpeed, anySim, speedRatioReal);
			const float speedCurve = std::pow(speedRatio, kJumpHeightSpeedCurveExp);
			const float speedMult = 1.0f + (kJumpHeightBonusFrac_Speed * speedCurve);

			const float powerArmorMult = inPowerArmor ? (1.0f + kJumpHeightBonusFrac_PowerArmor) : 1.0f;
			const float legMult = 1.0f - kJumpHeightPenaltyFrac_Leg * (1.0f - legCond);
			const float combatPressureMult = 1.0f - kJumpHeightPenaltyFrac_CombatPressure * combatPressure;

			charController->jumpHeight = baseJumpHeight * weaponMult * armorMult * fatigueMult * strMult
				* speedMult * powerArmorMult * legMult * combatPressureMult;

#ifdef GUNSAREHEAVY_OVERLAY
			s_dbgIsJumping = isJumping;
			s_dbgBaseJumpHeight = baseJumpHeight;
			s_dbgCurrentJumpHeight = charController->jumpHeight;
			s_dbgJumpCost = kBaseJumpAPCost * FatigueSystem::GetDrainScale();
			s_dbgWeaponMult = weaponMult;
			s_dbgArmorMult = armorMult;
			s_dbgFatigueMult = fatigueMult;
			s_dbgStrMult = strMult;
			s_dbgSpeedMult = speedMult;
			s_dbgPowerArmorMult = powerArmorMult;
			s_dbgLegMult = legMult;
			s_dbgCombatPressureMult = combatPressureMult;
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

float FatigueSystem::GetControlFactor() { return s_cachedControlFactor; }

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
		.drainScale = FatigueSystem::GetDrainScale(),
		.crouchDrainMult = ComputeCrouchDrainMult(),
		.controlFactor = s_cachedControlFactor,
		.armCondition = GetArmConditionFactor(),
		.legCondition = GetLegConditionFactor(),
		.isJumping = s_dbgIsJumping,
		.baseJumpHeight = s_dbgBaseJumpHeight,
		.currentJumpHeight = s_dbgCurrentJumpHeight,
		.jumpCost = s_dbgJumpCost,
		.weaponMult = s_dbgWeaponMult,
		.armorMult = s_dbgArmorMult,
		.fatigueMult = s_dbgFatigueMult,
		.strMult = s_dbgStrMult,
		.speedMult = s_dbgSpeedMult,
		.powerArmorMult = s_dbgPowerArmorMult,
		.legMult = s_dbgLegMult,
		.combatPressureMult = s_dbgCombatPressureMult
	};
}
#endif

