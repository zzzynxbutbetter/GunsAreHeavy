#include "pch.h"
#include "SimIsolation.h"
#include "SprintSpeedModulation.h"
#include "WeightScaling.h"
#include "SpecialScaling.h"
#include "FatigueSystem.h"
#include "MovementScaling.h"
#include "Flinch.h"


namespace
{
	using namespace SprintSpeedModulation;  // tuning constants now live in SprintSpeedModulation.h

	static float s_linearProgress     = 0.f;
	static float s_appliedModifier    = 0.f;
	static float s_preSprintSpeedMult = 0.f;
	static bool  s_prevSprinting      = false;
	static float s_noticeTimer        = 0.f; // throttles the live ramp-time info message

	constexpr auto kTemporary = static_cast<RE::ACTOR_VALUE_MODIFIER>(2); // positive delta adds, negative removes

	inline float GetRampTime()
	{
		// Ground-truth isolation: while ANY Scaling simulate toggle is on, every other term reads
		// neutral instead of live game state. See ARCHITECTURE.md#SprintSpeedModulation.
		const bool anySim = kSimWeaponWeightPenalty || kSimArmorWeightPenalty || kSimFatiguePenalty ||
			kSimAgilityBonus || kSimCrouchPenalty || kSimPowerArmorBonus || kSimLegConditionPenalty ||
			kSimCombatPressurePenalty;

		const float weaponLerp     = SimIsolation::Lerp(kSimWeaponWeightPenalty, anySim, WeightScaling::GetWeaponWeightLerp());
		const float armorLerp      = SimIsolation::Lerp(kSimArmorWeightPenalty, anySim, WeightScaling::GetTotalArmorWeightLerp());
		const float agiLerp        = SimIsolation::Lerp(kSimAgilityBonus, anySim, SpecialScaling::GetAgilityLerp());
		const float apRatio        = SimIsolation::Factor(kSimFatiguePenalty, anySim, FatigueSystem::GetAPRatio());
		const float legCond        = SimIsolation::Factor(kSimLegConditionPenalty, anySim, FatigueSystem::GetLegConditionFactor());
		const float crouchBlend    = SimIsolation::Lerp(kSimCrouchPenalty, anySim, MovementScaling::GetCrouchBlend());
		const float combatPressure = SimIsolation::Lerp(kSimCombatPressurePenalty, anySim, Flinch::GetCombatPressure());
		const bool  inPowerArmor   = kSimPowerArmorBonus      || (!anySim && SpecialScaling::IsInPowerArmor());

		// No movement-speed term here — Update()'s pre-warm block already credits pre-sprint
		// speed via s_linearProgress, so a term here would double-count it.
		float T = kBaseRampTime
		        + weaponLerp      * kWeightRampPenalty_Seconds
		        + armorLerp       * kArmorRampPenalty_Seconds
		        + (1.f - apRatio) * kFatigueRampPenalty_Seconds
		        + (1.f - legCond) * kLegConditionRampPenalty_Seconds
		        - agiLerp         * kAgilityRampBonus_Seconds
		        + crouchBlend     * kCrouchRampPenalty_Seconds
		        + combatPressure  * kCombatPressureRampPenalty_Seconds
		        - (inPowerArmor ? kPowerArmorRampBonus_Seconds : 0.f);
		return (std::max)(kMinRampTime.value, T);
	}

	void RemoveModifier(RE::PlayerCharacter* a_player, RE::ActorValueInfo* a_avSpeedMult)
	{
		if (std::abs(s_appliedModifier) > 0.001f) {
			a_player->ModActorValue(kTemporary, *a_avSpeedMult, -s_appliedModifier);
			s_appliedModifier = 0.f;
		}
	}
}

namespace SprintSpeedModulation
{
	void Update(float dt)
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* avs    = RE::ActorValue::GetSingleton();
		if (!player || !avs || !avs->speedMult) return;

		// Live info message under Base Ramp Time: the ramp time the current stats/settings produce.
		s_noticeTimer -= dt;
		if (s_noticeTimer <= 0.f) {
			s_noticeTimer = 0.25f;
			char text[64];
			std::snprintf(text, sizeof(text), "Current ramp time: %.2f s", GetRampTime());
			kBaseRampTime.SetNotice(TunableRegistry::Severity::kInfo, text);
		}

		if (!kEnabled) {
			RemoveModifier(player, avs->speedMult);
			return;
		}

		const bool isSprinting = player->sprintToggled;

		// SpeedMult excluding our own modifier. FO4 adds its own kTemporary modifier a few
		// frames into a sprint to normalize SpeedMult to ~100, so this shifts then too.
		const float naturalSM = player->GetActorValue(*avs->speedMult) - s_appliedModifier;
		if (!isSprinting) {
			s_preSprintSpeedMult = naturalSM;
		}

		if (isSprinting && !s_prevSprinting) {
			// Pre-warm: seed linearProgress from pre-sprint speed so faster runners start higher
			// on the ramp curve instead of everyone starting from a standstill.
			const float speedFactor   = std::clamp(MovementScaling::GetSpeedFactor(), 0.f, 1.f);
			const float runEquivSM0   = s_preSprintSpeedMult / kSprintSpeedMult;
			const float preSpeedBlend = std::clamp(runEquivSM0 / 100.f, 0.f, 1.f) * speedFactor;
			const float preWarm       = std::pow(preSpeedBlend, 1.f / kRampCurveExp);
			s_linearProgress = (std::max)(s_linearProgress, preWarm);
		}
		s_prevSprinting = isSprinting;

		// Advance or decay ramp progress
		const float rampTime = GetRampTime();
		if (isSprinting) {
			s_linearProgress = (std::min)(1.f, s_linearProgress + dt / rampTime);
		} else {
			s_linearProgress = (std::max)(0.f, s_linearProgress - dt / (std::max)(0.05f, kDecayWindow.value));
		}

		// Blends effective SpeedMult from runEquivSM toward naturalSM as blend approaches 1;
		// reading naturalSM live absorbs FO4's own sprint normalization automatically.
		const float runEquivSM = s_preSprintSpeedMult / kSprintSpeedMult;
		const float blend      = std::pow(s_linearProgress, kRampCurveExp);
		const float targetMod  = isSprinting ? (runEquivSM - naturalSM) * (1.f - blend) : 0.f;
		const float delta      = targetMod - s_appliedModifier;
		if (std::abs(delta) > 0.01f) {
			player->ModActorValue(kTemporary, *avs->speedMult, delta);
			s_appliedModifier = targetMod;
		}

	}

	void Reset()
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* avs    = RE::ActorValue::GetSingleton();
		if (player && avs && avs->speedMult) {
			RemoveModifier(player, avs->speedMult);
		}
		s_linearProgress     = 0.f;
		s_preSprintSpeedMult = 0.f;
		s_prevSprinting      = false;
	}

	void Install()
	{
		F4SE::log::info("SprintSpeedModulation::Install - ready");
	}

#ifdef GUNSAREHEAVY_OVERLAY
	DebugData GetDebugData()
	{
		DebugData data;
		data.linearProgress = s_linearProgress;
		data.appliedModifier = s_appliedModifier;
		data.preSprintSpeedMult = s_preSprintSpeedMult;
		data.prevSprinting = s_prevSprinting;

		data.weaponLerp = WeightScaling::GetWeaponWeightLerp();
		data.armorLerp  = WeightScaling::GetTotalArmorWeightLerp();
		data.agiLerp    = SpecialScaling::GetAgilityLerp();
		data.apRatio    = FatigueSystem::GetAPRatio();
		data.legCond    = FatigueSystem::GetLegConditionFactor();
		data.crouchBlend = MovementScaling::GetCrouchBlend();
		data.combatPressure = Flinch::GetCombatPressure();
		data.inPowerArmor = SpecialScaling::IsInPowerArmor();

		data.rampTime = GetRampTime();
		data.currentBlend = std::pow(s_linearProgress, kRampCurveExp);

		data.baseRampTime = kBaseRampTime;
		data.weightRampPenalty_Seconds = kWeightRampPenalty_Seconds;
		data.armorRampPenalty_Seconds = kArmorRampPenalty_Seconds;
		data.fatigueRampPenalty_Seconds = kFatigueRampPenalty_Seconds;
		data.agilityRampBonus_Seconds = kAgilityRampBonus_Seconds;
		data.legConditionRampPenalty_Seconds = kLegConditionRampPenalty_Seconds;
		data.crouchRampPenalty_Seconds = kCrouchRampPenalty_Seconds;
		data.combatPressureRampPenalty_Seconds = kCombatPressureRampPenalty_Seconds;
		data.powerArmorRampBonus_Seconds = kPowerArmorRampBonus_Seconds;
		data.minRampTime = kMinRampTime;

		return data;
	}
#endif
}
