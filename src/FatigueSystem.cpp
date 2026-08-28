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
	// ---- AP drain / regen while ADS ----
	//
	//  STANDING:
	//    Stationary: AP frozen — counteract all vanilla regen each frame.
	//    Moving    : drain scales linearly with speed (kMovementDrainRate at kReferenceRunSpeed).
	//
	//  CROUCHING (kCrouchMultiplier = 0.50 applied to both drain and regen):
	//    Stationary: actively regenerate AP at 50% of the player's true vanilla regen rate.
	//                True vanilla rate = 6% of maxAP/s × restoreAPRate AV (perks).
	//                Computed dynamically each frame so it scales correctly with build.
	//    Moving    : drain = kMovementDrainRate * kCrouchMultiplier.
	//    The same 2× advantage vs standing ADS applies to both drain and regen.
	//
	//  Regen rationale: delta-tracking (pass 50% of vanilla's per-frame delta through)
	//    fails in practice because vanilla applies a post-sprint delay and near-full-AP
	//    slowdown — delta is often < 0.01 AP/frame, making crouch regen imperceptible.
	//    The active approach computes a fixed fraction of the player's true rate and
	//    applies it unconditionally, then advances the freeze latch to match.
	//
	// Examples (standing, vanilla speeds):
	//   Stationary    (  0 u/s): AP frozen  (no drain, no regen)
	//   Walk          (150 u/s): drain = 20*(150/350) ≈  8.6 AP/s
	//   Jog           (250 u/s): drain = 20*(250/350) ≈ 14.3 AP/s
	//   Run           (350 u/s): drain = 20*(350/350) = 20.0 AP/s
	//
	// Examples (crouching, base character ≈ 100 maxAP, no Action Boy):
	//   Stationary: AP regens at ~vanillaRate * 0.50 AP/s (dynamic, build-accurate)
	//   Jog: drain ≈ 14.3 * 0.50 ≈ 7.1 AP/s
	//
	// MCM range suggestions:
	//   kMovementDrainRate : 0–40 AP/s  (default 20)
	//   kReferenceRunSpeed : 200–700 u/s (default 350)
	//   kMovingThreshold   : 5–30 u/s dead-zone (default 10)
	//   kCrouchMultiplier  : 0–1 fraction  (default 0.50)
	//
	// Crouch stationary regen — dynamic (not a constant):
	//   Crouch stationary regen = 50% of the player's live vanilla AP/s, read directly
	//   from the restoreAPRate AV (already includes Agility, Action Boy/Girl, etc.).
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

	// True base jump height, computed the same way the engine itself does (confirmed via Ghidra:
	// bhkCharacterController::Jump writes controllerScale * height * kHavokUnitsPerGameUnit into
	// jumpHeight, and Actor::Jump's normal player path sets height = fJumpHeightMin GMST for a
	// non-swimming jump with no jump-height-modifying actor value set — the vanilla-default case).
	// Reading the GMST directly means we never depend on charController->jumpHeight, which is an
	// uninitialized placeholder until the engine's own Jump() has fired at least once (confirmed:
	// observed 0.4408 pre-jump vs. the correct 1.2859 = 90 * 1.0 * kHavokUnitsPerGameUnit post-jump).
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

		// Control Factor: Loss of stiffness. 
		// Endurance delays the drop (higher power = stays snappy longer).
		const float controlPower = 1.0f + (1.5f * (1.0f - endMod)); // Low END -> higher power -> faster drop
		s_cachedControlFactor = 1.0f - kControlPenaltyFrac_Max * std::pow(1.0f - apRatio, 1.0f / controlPower);

		// Spring Control Factor: More aggressive floor for transitions.
		s_cachedSpringControlFactor = 1.0f - kSpringControlPenaltyFrac_Max * std::pow(1.0f - apRatio, 1.0f / controlPower);

		// Stability Factor: Sway and recoil magnitude.
		// Higher power = "cliff" effect where sway only kicks in at low AP.
		const float stabilityPower = kStabilityOnsetCurveExp * endMod;
		const float t = 1.0f - apRatio;
		const float stabilityRatio = 1.0f - std::pow(std::clamp(t, 0.0f, 1.0f), stabilityPower);
		s_cachedStabilityFactor = stabilityRatio;

		// NOTE: arm condition is deliberately NOT folded in here. GetControlFactor/
		// GetSpringControlFactor/GetStabilityFactor are pure AP/END-based fatigue signals.
		// Every consumer that wants arm condition to matter applies GetArmConditionFactor()
		// itself via its own discrete tuning constant — baking it in here made it impossible
		// for a consumer to zero out arm-condition sensitivity independently of fatigue
		// sensitivity (they were multiplied together, not adjustable separately).
	}

	// -------------------------------------------------------
	//  Compute the effective MOVEMENT drain for this frame.
	//  Returns 0 when not ADS or when stationary.
	//  Stationary freeze is handled separately in DrainAP.
	// -------------------------------------------------------
	//  Computes the target AP/s drain for the current ADS + movement state.
	//  Stationary freeze is handled separately in DrainAP.
	// -------------------------------------------------------
	float EffectiveDrainRate()
	{
		if (!s_adsActive) return 0.f;

		float drain = kStationaryADSDrain;

		// Movement bonus — linear above the dead-zone threshold.
		if (MovementScaling::GetCurrentSpeed() >= MovementScaling::GetMovingThreshold())
			drain += kMovementDrainRate * MovementScaling::GetSpeedFactor();

		if (drain <= 0.f) return 0.f;

		// Weight + SPECIAL scaling (via WeightScaling cache — no per-frame cost).
		// Heavier weapon/armor and lower END push drain up; higher END pulls it down.
		drain *= FatigueSystem::GetDrainScale();

		const float crouchFatigueMult = MovementScaling::IsCrouching() ? FatigueSystem::kCrouchFatigueRateFrac : 1.0f;
		drain *= crouchFatigueMult;

		return drain;
	}

	// -------------------------------------------------------
	//  Internal drain / freeze implementation.
	//
	//  Confirmed: vanilla FO4 does NOT suppress AP regen during ADS.
	//
	//  STANDING STATIONARY ADS:
	//    Latch AP on first frame; each frame drain 100% of any regen delta back down.
	//    Net: AP bar is completely frozen.
	//
	//  CROUCHING STATIONARY ADS:
	//    Vanilla regen is frozen entirely (same as standing), then 50% of the player's
	//    true vanilla regen rate is applied via ModActorValue each frame.  True rate is
	//    read directly from restoreAPRate AV (includes Agility, Action Boy, etc.).
	//    The freeze latch advances by the same amount so the next frame doesn't see our
	//    own regen as a vanilla delta.
	//    Net: AP regens at a perceptible, build-accurate rate regardless of vanilla regen
	//    conditions.  Delta-tracking (old approach) was imperceptible in practice because
	//    vanilla delta is often < 0.01 AP/frame during post-sprint delay or near-full AP.
	//
	//  STANDING MOVING ADS:
	//    Apply full movement drain (kMovementDrainRate scaled by speed).
	//
	//  CROUCHING MOVING ADS:
	//    Apply kCrouchMultiplier (50%) of the standing moving drain.
	//
	//  ModActorValue modifier index 2 = kTemporary (confirmed):
	//    positive delta → adds to pool (AP rises)
	//    negative delta → removes from pool (AP falls)
	// -------------------------------------------------------
	void DrainAP(float a_dt)
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) return;

		RE::ActorValueInfo* avi = GetAPActorValue();
		if (!avi) {
			F4SE::log::error("FatigueSystem::DrainAP - ActorValueInfo (AP) not found");
			return;
		}

		const float currentAP = player->GetActorValue(*avi);
		if (currentAP <= 0.f) {
			s_frozenAP = -1.f;
			return;
		}

		constexpr auto kTemporary = static_cast<RE::ACTOR_VALUE_MODIFIER>(2);

		// Crouch detection: centralized in MovementScaling.
		const float drain = EffectiveDrainRate() * a_dt;

#ifdef GUNSAREHEAVY_OVERLAY
		const float maxAP = player->GetBaseActorValue(*avi);
		s_dbgCurrentAP = currentAP;
		s_dbgMaxAP = maxAP;
		s_dbgEffectiveDrainRate = EffectiveDrainRate();
#endif

		if (drain <= 0.f) {
			// ---- Stationary ADS ----
			if (s_frozenAP < 0.f) {
				s_frozenAP = currentAP;
				F4SE::log::info(
					"FatigueSystem::DrainAP - stationary latch {:.1f} AP [crouch={}]",
					s_frozenAP, MovementScaling::IsCrouching());
			}

			// Stationary ADS: freeze vanilla regen entirely, then apply
			// the lerped portion of the player's live vanilla regen rate.
			// restoreAPRate is the engine's already-computed AP/s value.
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

		// ---- Moving ADS ----
		if (s_frozenAP >= 0.f) {
			s_frozenAP = -1.f;
			F4SE::log::info("FatigueSystem::DrainAP - latch cleared (now moving)");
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
// Formerly WeightScaling::GetDrainScale composed with SpecialScaling::GetFatigueDrainMult.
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

	F4SE::log::info(
		"FatigueSystem::Install - ready "
		"(stand stationary: frozen | stand jog: {:.1f} AP/s drain | stand run: {:.0f} AP/s drain | "
		"crouch stationary: +{:.0f}% of true vanilla regen | crouch jog: {:.2f} AP/s drain)",
		kMovementDrainRate * (250.f / MovementScaling::GetRefSpeed()),
		kMovementDrainRate,
		FatigueSystem::kCrouchFatigueRateFrac * 100.f,
		kMovementDrainRate * (250.f / MovementScaling::GetRefSpeed()) * FatigueSystem::kCrouchFatigueRateFrac);
}


void FatigueSystem::SetADS(bool a_active)
{
	if (s_adsActive == a_active) return;
	s_adsActive = a_active;
	s_frozenAP  = -1.f;  // re-latch on next stationary tick
	F4SE::log::info("FatigueSystem::SetADS - ADS {}", a_active ? "active (drain ON)" : "inactive (drain OFF)");
}

void FatigueSystem::Tick(float a_dt)
{
	RefreshScaling();

	auto* player = RE::PlayerCharacter::GetSingleton();
	if (player && player->currentProcess && player->currentProcess->middleHigh) {
		if (auto* charController = player->currentProcess->middleHigh->charController.get()) {
			using StateType = RE::hknpCharacterState::hknpCharacterStateType;
			const bool isJumping = (charController->context.currentState == StateType::kJumping);

			// Read live every tick from the engine's own fJumpHeightMin GMST (see
			// GetTrueBaseJumpHeight) rather than charController->jumpHeight itself — that field is
			// an uninitialized placeholder until the engine's Jump() has actually fired once, and a
			// one-time cached read would also miss a runtime GMST change (e.g. via GCM/MCM).
			const float baseJumpHeight = GetTrueBaseJumpHeight(charController);

			// Read AP ratio before this tick's jump-start cost (below) is paid, so a jump's own
			// height isn't penalized by the AP it just spent to trigger.
			const float apRatio = GetAPRatio();

			// Jump Edge Detection (AP Drain)
			if (kEnabled && isJumping && !s_prevJumping) {
				const float cost = kBaseJumpAPCost * FatigueSystem::GetDrainScale();
				constexpr auto kTemporary = static_cast<RE::ACTOR_VALUE_MODIFIER>(2);
				player->ModActorValue(kTemporary, *GetAPActorValue(), -cost);
			}
			s_prevJumping = isJumping;

			// Jump Height Scaling (Continuous)
			const float weightLerp = (WeightScaling::GetWeaponWeightLerp() + WeightScaling::GetTotalArmorWeightLerp()) * 0.5f;

			// Use a power curve for fatigue so it stays at 100% height longer, 
			// then drops off as the player nears 0 AP (less harsh than linear).
			const float t = 1.0f - apRatio;
			const float fatigueCurve = 1.0f - std::pow(std::clamp(t, 0.0f, 1.0f), kJumpHeightFatigueCurveExp);

			const float weightMult = 1.0f - kJumpHeightPenaltyFrac_Weight * weightLerp;
			const float fatigueMult = 1.0f - kJumpHeightPenaltyFrac_Fatigue * (1.0f - fatigueCurve);
			const float strMult = 1.0f + (kJumpHeightBonusFrac_Str * SpecialScaling::GetStrengthLerp());

			// Speed-based jump height bonus
			const float currentSpeed = MovementScaling::GetCurrentSpeed();
			const float refSpeed = MovementScaling::GetRefSpeed();
			const float speedRatio = (refSpeed > 0.0f) ? std::clamp(currentSpeed / refSpeed, 0.0f, 1.0f) : 1.0f;
			const float speedCurve = std::pow(speedRatio, kJumpHeightSpeedCurveExp);
			const float speedMult = 1.0f + (kJumpHeightBonusFrac_Speed * speedCurve);

			// Leg condition scaling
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

