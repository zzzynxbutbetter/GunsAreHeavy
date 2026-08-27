#include "pch.h"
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

	constexpr auto kTemporary = static_cast<RE::ACTOR_VALUE_MODIFIER>(2);

	inline float GetRampTime()
	{
		const float weaponLerp = WeightScaling::GetWeaponWeightLerp();
		const float armorLerp  = WeightScaling::GetTotalArmorWeightLerp();
		const float agiLerp    = SpecialScaling::GetAgilityLerp();
		const float apRatio    = FatigueSystem::GetAPRatio();
		const float legCond    = FatigueSystem::GetLegConditionFactor();
		const float crouchBlend    = MovementScaling::GetCrouchBlend();
		const float combatPressure = Flinch::GetCombatPressure();
		const bool  inPowerArmor   = SpecialScaling::IsInPowerArmor();

		// Movement speed is deliberately NOT a term here — Update()'s pre-warm block already
		// credits pre-sprint speed by seeding s_linearProgress partway up the ramp curve, so a
		// second movement bonus here would double-count the same effect.
		float T = kBaseRampTime
		        + weaponLerp      * kWeightRampPenalty_Seconds
		        + armorLerp       * kArmorRampPenalty_Seconds
		        + (1.f - apRatio) * kFatigueRampPenalty_Seconds
		        + (1.f - legCond) * kLegConditionRampPenalty_Seconds
		        - agiLerp         * kAgilityRampBonus_Seconds
		        + crouchBlend     * kCrouchRampPenalty_Seconds
		        + combatPressure  * kCombatPressureRampPenalty_Seconds
		        - (inPowerArmor ? kPowerArmorRampBonus_Seconds : 0.f);
		return (std::max)(kMinRampTime, T);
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
	void Update(float dt, bool)
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* avs    = RE::ActorValue::GetSingleton();
		if (!player || !avs || !avs->speedMult) return;

		if (!kEnabled) {
			RemoveModifier(player, avs->speedMult);
			return;
		}

		const bool isSprinting = player->sprintToggled;

		// naturalSM = SpeedMult excluding our own kTemporary modifier.
		// While not sprinting this equals the player's true run SpeedMult.
		// While sprinting FO4 adds its own kTemporary modifier a few frames in to normalize
		// SpeedMult to ~100 regardless of the player's base value, so naturalSM shifts then too.
		const float naturalSM = player->GetActorValue(*avs->speedMult) - s_appliedModifier;
		if (!isSprinting) {
			s_preSprintSpeedMult = naturalSM;
		}

		if (isSprinting && !s_prevSprinting) {
			// Pre-warm: set linearProgress to the point on the power curve that corresponds to
			// the player's pre-sprint speed as a fraction of full sprint speed.  This credits
			// existing momentum so faster runners immediately start higher on the curve — they
			// experience an instant speed boost above their run speed and reach full sprint much
			// sooner than someone who was standing still.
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
			s_linearProgress = (std::max)(0.f, s_linearProgress - dt / (std::max)(0.05f, kDecayWindow));
		}

		// targetMod drives effectiveSM from runEquivSM (world speed = pre-sprint run speed) toward
		// naturalSM (full sprint speed) as blend approaches 1. Reading naturalSM live each frame
		// means FO4's own sprint normalization (adds kTemporary to force SM→100) is absorbed
		// automatically with no special-case branching.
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
