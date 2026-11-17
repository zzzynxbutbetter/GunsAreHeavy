#include "pch.h"
#include "SimIsolation.h"
#include "LookInertia.h"
#include "MathUtils.h"
#include "WeightScaling.h"
#include "FatigueSystem.h"
#include "SpecialScaling.h"
#include "RaiseSuppression.h"
#include "MovementScaling.h"
#include "Flinch.h"
#include "FidgetSound.h"

#include <deque>

namespace
{
	using namespace LookInertia;

	struct AxisSpring
	{
		float offset{ 0.f };
		float velocity{ 0.f };
		void Reset() { offset = 0.f; velocity = 0.f; }
	};

	// Yaw/pitch lag springs. See ARCHITECTURE.md#LookInertia for the mode split.
	static AxisSpring s_turnRot, s_pitchRot;

	// Bodycam-only undershoot-lag hold: pos/neg envelopes (offset = pos - neg), not one signed
	// spring — see ARCHITECTURE.md#LookInertia.
	static AxisSpring s_turnRotPos, s_turnRotNeg, s_pitchRotPos, s_pitchRotNeg;

	// Bodycam-only roll ("bank into the turn"): independent rate-driven spring.
	static AxisSpring s_rollRot;

	// Bodycam-only simulated input delay. s_unwrappedYaw/Pitch are wrap-safe running totals, raw/
	// unfiltered — see ARCHITECTURE.md#LookInertia.
	struct DelaySample { float t; float value; };
	static std::deque<DelaySample> s_turnDelayBuf, s_pitchDelayBuf;
	static float s_delayClock = 0.f;
	static float s_unwrappedYaw = 0.f, s_unwrappedPitch = 0.f;

	// Bodycam-only: dedicated smoothing spring for the viewmodel-facing copy of the hold-gap
	// offset — see ARCHITECTURE.md#LookInertia.
	static AxisSpring s_bodycamViewYaw, s_bodycamViewPitch;

	// Returns the buffered value from delaySeconds ago (linear interpolation), passing through
	// currentValue while there isn't enough history yet.
	float PushAndSampleDelayed(std::deque<DelaySample>& buf, float now, float currentValue, float delaySeconds)
	{
		constexpr float kMaxDelay = 0.5f; // must match the overlay's slider max
		buf.push_back({ now, currentValue });
		while (buf.size() > 1 && buf.front().t < now - kMaxDelay) {
			buf.pop_front();
		}

		if (delaySeconds <= 0.f) {
			return currentValue;
		}

		const float targetT = now - delaySeconds;
		if (buf.front().t > targetT) {
			// Not enough history yet — pass through undelayed rather than snapping/spiking.
			return currentValue;
		}

		// Walk from the newest sample backward to find the pair bracketing targetT.
		for (std::size_t i = buf.size() - 1; i > 0; --i) {
			const DelaySample& newer = buf[i];
			const DelaySample& older = buf[i - 1];
			if (older.t <= targetT && targetT <= newer.t) {
				const float span = newer.t - older.t;
				const float a    = span > 0.f ? (targetT - older.t) / span : 0.f;
				return MathUtils::Lerp(older.value, newer.value, a);
			}
		}
		return buf.front().value;
	}

	static bool  s_hasLast = false;
	static float s_lastYaw = 0.f;
	static float s_lastPitch = 0.f;
	static float s_yawVelRaw = 0.f, s_pitchVelRaw = 0.f;
	static float s_yawVelSmoothed = 0.f, s_pitchVelSmoothed = 0.f;

	// Bodycam-only: look-speed feeding the stiffness-velocity driver, filtered on its own
	// asymmetric attack/release tau — see ARCHITECTURE.md#LookInertia.
	static float s_velMagSmoothed = 0.f;

	// Dedicated ADS fade spring — fixed ~0.35s settle toward the active mode's ADS multiplier. See ARCHITECTURE.md#LookInertia.
	static float s_adsFade    = 1.f;
	static float s_adsFadeVel = 0.f;

	// ADS Bodycam-blend (see kBodycamInADS). s_bodycamBlendWeight is a critically-damped 0..1
	// spring for how much of Bodycam's simulation blends into the output.
	static float s_bodycamBlendWeight    = 0.f;
	static float s_bodycamBlendWeightVel = 0.f;

	// Settle fidget — see ARCHITECTURE.md#FidgetSound.
	static MathUtils::NumericVelocityTracker s_bodycamFidgetTracker{};
	static float s_fidgetSpeed = 0.f;
	static FidgetSound::SettleFidgetState s_fidgetState{};

	// Bodycam uses Agility, Conventional uses Strength — see ARCHITECTURE.md#LookInertia.
	float GetStatLerp(bool isBodycamBranch)
	{
		return isBodycamBranch ? SpecialScaling::GetAgilityLerp() : SpecialScaling::GetStrengthLerp();
	}

	// Live inputs for each group's ComputeXScale, isolated per group (four independent pools).
	// See ARCHITECTURE.md#LookInertia.
	struct ContributorInputs
	{
		float weaponLerp = 0.f;
		float armArmorLerp = 0.f; // arm-armor for Conventional, TOTAL armor for Bodycam — see callers
		float statLerp = 0.f;     // Strength (Conventional) or Agility (Bodycam)
		float fatigueFactor = 1.f;
		float armCond = 1.f;
		float speedFactor = 0.f;
		float crouchBlend = 0.f;
		float combatPressure = 0.f;
		bool  inPowerArmor = false;
	};

	ContributorInputs ComputeConvMagInputs()
	{
		const bool anySim = kSimConvMagWeaponWeightPenalty || kSimConvMagArmArmorWeightPenalty ||
			kSimConvMagFatiguePenalty || kSimConvMagStrBonus || kSimConvMagMovePenalty ||
			kSimConvMagCrouchBonus || kSimConvMagPowerArmorBonus || kSimConvMagArmConditionPenalty ||
			kSimConvMagCombatPressurePenalty;

		ContributorInputs in;
		in.weaponLerp = SimIsolation::Lerp(kSimConvMagWeaponWeightPenalty, anySim, WeightScaling::GetWeaponWeightLerp());
		in.armArmorLerp = SimIsolation::Lerp(kSimConvMagArmArmorWeightPenalty, anySim, WeightScaling::GetArmArmorWeightLerp());
		in.fatigueFactor = SimIsolation::Factor(kSimConvMagFatiguePenalty, anySim, FatigueSystem::GetControlFactor());
		in.statLerp = SimIsolation::Lerp(kSimConvMagStrBonus, anySim, SpecialScaling::GetStrengthLerp());
		in.speedFactor = SimIsolation::Lerp(kSimConvMagMovePenalty, anySim, MovementScaling::GetSpeedFactor());
		in.crouchBlend = SimIsolation::Lerp(kSimConvMagCrouchBonus, anySim, MovementScaling::GetCrouchBlend());
		in.inPowerArmor = SimIsolation::Flag(kSimConvMagPowerArmorBonus, anySim, SpecialScaling::IsInPowerArmor());
		in.armCond = SimIsolation::Factor(kSimConvMagArmConditionPenalty, anySim, FatigueSystem::GetArmConditionFactor());
		in.combatPressure = SimIsolation::Lerp(kSimConvMagCombatPressurePenalty, anySim, Flinch::GetCombatPressure());
		return in;
	}

	ContributorInputs ComputeConvStiffInputs()
	{
		const bool anySim = kSimConvStiffWeaponWeightPenalty || kSimConvStiffArmArmorWeightPenalty ||
			kSimConvStiffFatiguePenalty || kSimConvStiffStrBonus || kSimConvStiffMovePenalty ||
			kSimConvStiffCrouchBonus || kSimConvStiffPowerArmorBonus || kSimConvStiffArmConditionPenalty ||
			kSimConvStiffCombatPressurePenalty;

		ContributorInputs in;
		in.weaponLerp = SimIsolation::Lerp(kSimConvStiffWeaponWeightPenalty, anySim, WeightScaling::GetWeaponWeightLerp());
		in.armArmorLerp = SimIsolation::Lerp(kSimConvStiffArmArmorWeightPenalty, anySim, WeightScaling::GetArmArmorWeightLerp());
		in.fatigueFactor = SimIsolation::Factor(kSimConvStiffFatiguePenalty, anySim, FatigueSystem::GetControlFactor());
		in.statLerp = SimIsolation::Lerp(kSimConvStiffStrBonus, anySim, SpecialScaling::GetStrengthLerp());
		in.speedFactor = SimIsolation::Lerp(kSimConvStiffMovePenalty, anySim, MovementScaling::GetSpeedFactor());
		in.crouchBlend = SimIsolation::Lerp(kSimConvStiffCrouchBonus, anySim, MovementScaling::GetCrouchBlend());
		in.inPowerArmor = SimIsolation::Flag(kSimConvStiffPowerArmorBonus, anySim, SpecialScaling::IsInPowerArmor());
		in.armCond = SimIsolation::Factor(kSimConvStiffArmConditionPenalty, anySim, FatigueSystem::GetArmConditionFactor());
		in.combatPressure = SimIsolation::Lerp(kSimConvStiffCombatPressurePenalty, anySim, Flinch::GetCombatPressure());
		return in;
	}

	ContributorInputs ComputeBodyMagInputs()
	{
		const bool anySim = kSimBodyMagWeaponWeightPenalty || kSimBodyMagArmArmorWeightPenalty ||
			kSimBodyMagFatiguePenalty || kSimBodyMagAgiBonus || kSimBodyMagMovePenalty ||
			kSimBodyMagCrouchBonus || kSimBodyMagPowerArmorBonus || kSimBodyMagArmConditionPenalty ||
			kSimBodyMagCombatPressureBonus;

		ContributorInputs in;
		in.weaponLerp = SimIsolation::Lerp(kSimBodyMagWeaponWeightPenalty, anySim, WeightScaling::GetWeaponWeightLerp());
		in.armArmorLerp = SimIsolation::Lerp(kSimBodyMagArmArmorWeightPenalty, anySim, WeightScaling::GetTotalArmorWeightLerp());
		in.fatigueFactor = SimIsolation::Factor(kSimBodyMagFatiguePenalty, anySim, FatigueSystem::GetControlFactor());
		in.statLerp = SimIsolation::Lerp(kSimBodyMagAgiBonus, anySim, SpecialScaling::GetAgilityLerp());
		in.speedFactor = SimIsolation::Lerp(kSimBodyMagMovePenalty, anySim, MovementScaling::GetSpeedFactor());
		in.crouchBlend = SimIsolation::Lerp(kSimBodyMagCrouchBonus, anySim, MovementScaling::GetCrouchBlend());
		in.inPowerArmor = SimIsolation::Flag(kSimBodyMagPowerArmorBonus, anySim, SpecialScaling::IsInPowerArmor());
		in.armCond = SimIsolation::Factor(kSimBodyMagArmConditionPenalty, anySim, FatigueSystem::GetArmConditionFactor());
		in.combatPressure = SimIsolation::Lerp(kSimBodyMagCombatPressureBonus, anySim, Flinch::GetCombatPressure());
		return in;
	}

	ContributorInputs ComputeBodyStiffInputs()
	{
		const bool anySim = kSimBodyStiffWeaponWeightPenalty || kSimBodyStiffArmArmorWeightPenalty ||
			kSimBodyStiffFatiguePenalty || kSimBodyStiffAgiBonus || kSimBodyStiffMovePenalty ||
			kSimBodyStiffCrouchBonus || kSimBodyStiffPowerArmorBonus || kSimBodyStiffArmConditionPenalty ||
			kSimBodyStiffCombatPressureBonus;

		ContributorInputs in;
		in.weaponLerp = SimIsolation::Lerp(kSimBodyStiffWeaponWeightPenalty, anySim, WeightScaling::GetWeaponWeightLerp());
		in.armArmorLerp = SimIsolation::Lerp(kSimBodyStiffArmArmorWeightPenalty, anySim, WeightScaling::GetTotalArmorWeightLerp());
		in.fatigueFactor = SimIsolation::Factor(kSimBodyStiffFatiguePenalty, anySim, FatigueSystem::GetControlFactor());
		in.statLerp = SimIsolation::Lerp(kSimBodyStiffAgiBonus, anySim, SpecialScaling::GetAgilityLerp());
		in.speedFactor = SimIsolation::Lerp(kSimBodyStiffMovePenalty, anySim, MovementScaling::GetSpeedFactor());
		in.crouchBlend = SimIsolation::Lerp(kSimBodyStiffCrouchBonus, anySim, MovementScaling::GetCrouchBlend());
		in.inPowerArmor = SimIsolation::Flag(kSimBodyStiffPowerArmorBonus, anySim, SpecialScaling::IsInPowerArmor());
		in.armCond = SimIsolation::Factor(kSimBodyStiffArmConditionPenalty, anySim, FatigueSystem::GetArmConditionFactor());
		in.combatPressure = SimIsolation::Lerp(kSimBodyStiffCombatPressureBonus, anySim, Flinch::GetCombatPressure());
		return in;
	}

	// Breakdown returned by every GetXScale below (same pattern as CQBAiming's SpringKBreakdown /
	// InertiaUpdate's SpringScaleData).
	struct ScaleBreakdown
	{
		float total = 1.f;
		float weightMult = 1.f, statMult = 1.f, fatigueMult = 1.f, condMult = 1.f,
		      moveMult = 1.f, crouchMult = 1.f, combatPressureMult = 1.f, powerArmorMult = 1.f,
		      velocityMult = 1.f, velocityLerp = 0.f;
	};

	// Scales the target magnitude (like adsMult). Arm armor is now its own tunable instead of folded into
	// the weapon term. See ARCHITECTURE.md#LookInertia.
	ScaleBreakdown GetConventionalMagnitudeScale(const ContributorInputs& in)
	{
		const float weaponCurve = std::pow(in.weaponLerp, 1.5f);

		ScaleBreakdown b{};
		b.weightMult = (1.0f + kConventionalMagWeaponWeightPenaltyFrac * weaponCurve)
		             * (1.0f + kConventionalMagArmArmorWeightPenaltyFrac * in.armArmorLerp);
		b.fatigueMult = 1.0f + kConventionalMagFatiguePenaltyFrac * (1.0f - in.fatigueFactor);
		b.condMult    = 1.0f + kConventionalMagArmConditionPenaltyFrac * (1.0f - in.armCond);
		b.statMult    = MathUtils::LinearPenaltyKMult(in.statLerp, kConventionalMagStatBonusFrac);
		b.moveMult    = 1.0f + kConventionalMagMovePenaltyFrac * in.speedFactor;
		b.crouchMult  = MathUtils::LinearPenaltyKMult(in.crouchBlend, kConventionalMagCrouchBonusFrac);
		b.combatPressureMult = 1.0f + kConventionalMagCombatPressureFrac * in.combatPressure;
		b.powerArmorMult = in.inPowerArmor ? (1.0f - kConventionalMagPowerArmorBonusFrac) : 1.0f;

		b.total = b.weightMult * b.statMult * b.fatigueMult * b.condMult
		        * b.moveMult * b.crouchMult * b.combatPressureMult * b.powerArmorMult;
		return b;
	}

	ScaleBreakdown GetBodycamMagnitudeScale(const ContributorInputs& in)
	{
		const float weaponCurve = std::pow(in.weaponLerp, 1.5f);

		ScaleBreakdown b{};
		b.weightMult = (1.0f + kBodycamMagWeaponWeightPenaltyFrac * weaponCurve)
		             * (1.0f + kBodycamMagArmArmorWeightPenaltyFrac * in.armArmorLerp);
		b.fatigueMult = 1.0f + kBodycamMagFatiguePenaltyFrac * (1.0f - in.fatigueFactor);
		b.condMult    = 1.0f + kBodycamMagArmConditionPenaltyFrac * (1.0f - in.armCond);
		b.statMult    = MathUtils::LinearPenaltyKMult(in.statLerp, kBodycamMagStatBonusFrac);
		b.moveMult    = 1.0f + kBodycamMagMovePenaltyFrac * in.speedFactor;
		b.crouchMult  = MathUtils::LinearPenaltyKMult(in.crouchBlend, kBodycamMagCrouchBonusFrac);
		// Combat pressure flips shape between modes — see ARCHITECTURE.md#LookInertia.
		b.combatPressureMult = MathUtils::LinearPenaltyKMult(in.combatPressure, kBodycamMagCombatPressureFrac);
		b.powerArmorMult = in.inPowerArmor ? (1.0f - kBodycamMagPowerArmorBonusFrac) : 1.0f;

		b.total = b.weightMult * b.statMult * b.fatigueMult * b.condMult
		        * b.moveMult * b.crouchMult * b.combatPressureMult * b.powerArmorMult;
		return b;
	}

	// Scales spring stiffness with the standard penalty shape (1 - frac*driver); stacks with the magnitude
	// scale. Arm armor is its own LinearPenaltyKMult-guarded tunable.
	ScaleBreakdown GetConventionalStiffnessScale(const ContributorInputs& in)
	{
		const float weaponCurve = std::pow(in.weaponLerp, 1.5f);

		ScaleBreakdown b{};
		b.weightMult = MathUtils::LinearPenaltyKMult(weaponCurve, kConventionalStiffWeaponWeightPenaltyFrac)
		             * MathUtils::LinearPenaltyKMult(in.armArmorLerp, kConventionalStiffArmArmorWeightPenaltyFrac);
		b.fatigueMult = MathUtils::LinearPenaltyKMult(1.0f - in.fatigueFactor, kConventionalStiffFatiguePenaltyFrac);
		b.condMult    = MathUtils::LinearPenaltyKMult(1.0f - in.armCond, kConventionalStiffArmConditionPenaltyFrac);
		b.statMult    = 1.0f + kConventionalStiffStatBonusFrac * in.statLerp;
		b.moveMult    = MathUtils::LinearPenaltyKMult(in.speedFactor, kConventionalStiffMovePenaltyFrac);
		b.crouchMult  = 1.0f + kConventionalStiffCrouchBonusFrac * in.crouchBlend;
		// Combat pressure flips shape between modes — see ARCHITECTURE.md#LookInertia.
		b.combatPressureMult = MathUtils::LinearPenaltyKMult(in.combatPressure, kConventionalStiffCombatPressureFrac);
		b.powerArmorMult = in.inPowerArmor ? (1.0f + kConventionalStiffPowerArmorBonusFrac) : 1.0f;

		b.total = b.weightMult * b.statMult * b.fatigueMult * b.condMult
		        * b.moveMult * b.crouchMult * b.combatPressureMult * b.powerArmorMult;
		return b;
	}

	// Bodycam's own stiffness scale additionally computes the velocity-driven driver (yaw/pitch
	// only — see ARCHITECTURE.md#LookInertia for the curve shape and why roll is excluded).
	ScaleBreakdown GetBodycamStiffnessScale(const ContributorInputs& in, float velMagSmoothed)
	{
		const float weaponCurve = std::pow(in.weaponLerp, 1.5f);

		ScaleBreakdown b{};
		b.weightMult = MathUtils::LinearPenaltyKMult(weaponCurve, kBodycamStiffWeaponWeightPenaltyFrac)
		             * MathUtils::LinearPenaltyKMult(in.armArmorLerp, kBodycamStiffArmArmorWeightPenaltyFrac);
		b.fatigueMult = MathUtils::LinearPenaltyKMult(1.0f - in.fatigueFactor, kBodycamStiffFatiguePenaltyFrac);
		b.condMult    = MathUtils::LinearPenaltyKMult(1.0f - in.armCond, kBodycamStiffArmConditionPenaltyFrac);
		b.statMult    = 1.0f + kBodycamStiffStatBonusFrac * in.statLerp;
		b.moveMult    = MathUtils::LinearPenaltyKMult(in.speedFactor, kBodycamStiffMovePenaltyFrac);
		b.crouchMult  = 1.0f + kBodycamStiffCrouchBonusFrac * in.crouchBlend;
		b.combatPressureMult = 1.0f + kBodycamStiffCombatPressureFrac * in.combatPressure;
		b.powerArmorMult = in.inPowerArmor ? (1.0f + kBodycamStiffPowerArmorBonusFrac) : 1.0f;

		b.velocityLerp = MathUtils::InverseLerp(0.f, kBodycamVelocityStiffnessRefSpeed, velMagSmoothed);
		const float velocityCurve = std::pow(b.velocityLerp, (std::max)(kBodycamStiffVelocityCurveExp.value, 0.01f));
		b.velocityMult = MathUtils::Lerp(kBodycamVelocityStiffnessFloor, 1.0f, velocityCurve);

		b.total = b.weightMult * b.statMult * b.fatigueMult * b.condMult
		        * b.moveMult * b.crouchMult * b.combatPressureMult * b.powerArmorMult;
		return b;
	}

	void IntegrateAxis(AxisSpring& s, float target, float k, float c, float maxOffset, float stepDt)
	{
		MathUtils::StepSpring(target, s.offset, s.velocity, k, c, stepDt);
		s.offset = std::clamp(s.offset, -maxOffset, maxOffset);
	}
}

namespace LookInertia
{
	void Install()
	{
		Reset();
		F4SE::log::info("LookInertia::Install - ready");
	}

	Mode GetMode()
	{
		return kUseBodycamMode.value ? Mode::kBodycam : Mode::kConventional;
	}

	bool GetBodycamInADS()
	{
		return kBodycamInADS.value;
	}

	void Tick(float dt)
	{
		if (!kEnabled) return;

		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) return;

		const float curYaw   = player->data.angle.z;
		const float curPitch = player->data.angle.x;

		// First tick after (re)install has no previous sample to difference against.
		if (!s_hasLast) {
			s_lastYaw   = curYaw;
			s_lastPitch = curPitch;
			s_hasLast   = true;
			return;
		}

		const bool isBodycamMode = kUseBodycamMode.value;

		// Yaw/pitch stay separate scalar channels, differenced independently (never composed into a
		// matrix and decomposed back) — keeps the effect heading-independent.
		const float yawDeltaRaw   = MathUtils::NormalizeAngle(curYaw - s_lastYaw);
		const float pitchDeltaRaw = MathUtils::NormalizeAngle(curPitch - s_lastPitch);
		const float maxAngularVelocity = isBodycamMode ? kBodycamMaxAngularVelocity.value : kConventionalMaxAngularVelocity.value;
		s_yawVelRaw   = std::clamp(yawDeltaRaw / dt, -maxAngularVelocity, maxAngularVelocity);
		s_pitchVelRaw = std::clamp(pitchDeltaRaw / dt, -maxAngularVelocity, maxAngularVelocity);
		s_lastYaw   = curYaw;
		s_lastPitch = curPitch;

		// Unclamped, so the Bodycam delay line always reflects exactly how far the camera moved.
		s_unwrappedYaw   += yawDeltaRaw;
		s_unwrappedPitch += pitchDeltaRaw;

		const float velocitySmoothingTau = isBodycamMode ? kBodycamVelocitySmoothingTau.value : kConventionalVelocitySmoothingTau.value;
		const float smoothAlpha = 1.0f - std::exp(-dt / (std::max)(velocitySmoothingTau, 0.001f));
		s_yawVelSmoothed   = MathUtils::Lerp(s_yawVelSmoothed, s_yawVelRaw, smoothAlpha);
		s_pitchVelSmoothed = MathUtils::Lerp(s_pitchVelSmoothed, s_pitchVelRaw, smoothAlpha);

		// ---- ADS fade (s_adsFade) — targets the active mode's ADS multiplier. ----
		{
			const float adsMult = isBodycamMode ? kBodycamAdsMult.value : kConventionalAdsMult.value;
			const float adsFadeTarget = RaiseSuppression::IsADSActive() ? adsMult : 1.0f;
			const float adsFadeC = 2.f * std::sqrt(kAdsFadeSpringK.value);
			MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
				MathUtils::StepSpring(adsFadeTarget, s_adsFade, s_adsFadeVel, kAdsFadeSpringK.value, adsFadeC, stepDt);
			});
			s_adsFade = std::clamp(s_adsFade, 0.f, 1.f);
		}

		// Not mutually exclusive during the ADS blend — see ARCHITECTURE.md#LookInertia.
		const bool tickConventionalBranch = !isBodycamMode;
		const bool adsBlendActive    = kBodycamInADS.value && tickConventionalBranch;
		const bool tickBodycamBranch = isBodycamMode || adsBlendActive;
		{
			const float blendTarget = (adsBlendActive && RaiseSuppression::IsADSActive()) ? 1.f : 0.f;
			const float blendC = 2.f * std::sqrt(kBodycamBlendSpringK.value);
			MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
				MathUtils::StepSpring(blendTarget, s_bodycamBlendWeight, s_bodycamBlendWeightVel, kBodycamBlendSpringK.value, blendC, stepDt);
			});
			s_bodycamBlendWeight = std::clamp(s_bodycamBlendWeight, 0.f, 1.f);
			if (!adsBlendActive) {
				// Inert this frame — force to 0 instantly rather than spring-decaying toward it.
				s_bodycamBlendWeight    = 0.f;
				s_bodycamBlendWeightVel = 0.f;
			}
		}

		// Bodycam branch: runs for native Bodycam mode or the ADS-blend simulation; both read the same live
		// Bodycam tunables. See ARCHITECTURE.md#LookInertia.
		if (tickBodycamBranch) {
			// Feeds GetBodycamStiffnessScale's velocity-stiffness driver. Asymmetric attack/release,
			// same idiom as kHoldAttackTau's envelopes — see ARCHITECTURE.md#LookInertia.
			{
				const float velMagRaw = std::hypot(s_yawVelSmoothed, s_pitchVelSmoothed);
				const bool  rising = velMagRaw >= s_velMagSmoothed;
				const float tau = rising ? kBodycamVelocityStiffnessAttackTau.value : kBodycamVelocityStiffnessReleaseTau.value;
				const float velStiffAlpha = 1.0f - std::exp(-dt / (std::max)(tau, 0.001f));
				s_velMagSmoothed = MathUtils::Lerp(s_velMagSmoothed, velMagRaw, velStiffAlpha);
			}

			const auto mag = GetBodycamMagnitudeScale(ComputeBodyMagInputs());
			const float magnitudeMult = mag.total;
			// ADS-blend output is only weighted in while ADS, so it takes kBodycamAdsMult directly.
			const float totalMult = magnitudeMult * (isBodycamMode ? s_adsFade : kBodycamAdsMult.value);

			const auto stiff = GetBodycamStiffnessScale(ComputeBodyStiffInputs(), s_velMagSmoothed);
			const float stiffnessScale = stiff.total;

			// Yaw/pitch alone also get the velocity-driven penalty (stiff.velocityMult) — deliberately
			// not applied to roll's stiffness. See GetBodycamStiffnessScale's velocity-driver comment.
			const float effectiveK      = kBodycamSpringK.value * stiffnessScale * stiff.velocityMult;
			const float effectiveC      = 2.0f * kBodycamDampingMult.value * std::sqrt(effectiveK);
			const float effectivePitchK = kBodycamPitchSpringK.value * stiffnessScale * stiff.velocityMult;
			const float effectivePitchC = 2.0f * kBodycamPitchDampingMult.value * std::sqrt(effectivePitchK);
			const float effectiveRollK  = kBodycamRollSpringK.value * stiffnessScale;
			const float effectiveRollC  = 2.0f * kBodycamRollDampingMult.value * std::sqrt(effectiveRollK);
			const float effectiveMaxAngle = MathUtils::DegToRad(kBodycamMaxAngleDeg.value) * totalMult;

			// Spring target = gap between camera-now and the delayed hold sample — see ARCHITECTURE.md#LookInertia.
			s_delayClock += dt;
			const float delayedYaw   = PushAndSampleDelayed(s_turnDelayBuf, s_delayClock, s_unwrappedYaw, kBodycamInputDelay.value);
			const float delayedPitch = PushAndSampleDelayed(s_pitchDelayBuf, s_delayClock, s_unwrappedPitch, kBodycamInputDelay.value);
			const float turnRotTarget  = std::clamp((s_unwrappedYaw - delayedYaw)   * totalMult, -effectiveMaxAngle, effectiveMaxAngle);
			const float pitchRotTarget = std::clamp((s_unwrappedPitch - delayedPitch) * totalMult, -effectiveMaxAngle, effectiveMaxAngle);

			// Fast EMA attack while growing, normal spring K/C decay while shrinking — see ARCHITECTURE.md#LookInertia.
			constexpr float kHoldAttackTau = 0.01f;
			auto ApplyEnvelope = [&](AxisSpring& env, float targetMag, float axisK, float axisC) {
				if (targetMag >= env.offset) {
					const float alpha = 1.f - std::exp(-dt / kHoldAttackTau);
					env.offset   = MathUtils::Lerp(env.offset, targetMag, alpha);
					env.velocity = 0.f;
				} else {
					MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
						IntegrateAxis(env, 0.f, axisK, axisC, effectiveMaxAngle, stepDt);
					});
					env.offset = (std::max)(env.offset, 0.f); // guard vs. underdamped undershoot past zero
				}
			};
			ApplyEnvelope(s_turnRotPos, (std::max)(turnRotTarget, 0.f), effectiveK, effectiveC);
			ApplyEnvelope(s_turnRotNeg, (std::max)(-turnRotTarget, 0.f), effectiveK, effectiveC);
			ApplyEnvelope(s_pitchRotPos, (std::max)(pitchRotTarget, 0.f), effectivePitchK, effectivePitchC);
			ApplyEnvelope(s_pitchRotNeg, (std::max)(-pitchRotTarget, 0.f), effectivePitchK, effectivePitchC);

			// Independent of the undershoot-lag hold envelopes above.
			const float effectiveRollGain     = MathUtils::DegToRad(kBodycamRollGainDeg.value) * totalMult;
			const float effectiveMaxRollAngle = MathUtils::DegToRad(kBodycamMaxRollAngleDeg.value) * totalMult;
			const float rollTarget = std::clamp(s_yawVelSmoothed * effectiveRollGain, -effectiveMaxRollAngle, effectiveMaxRollAngle);
			MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
				IntegrateAxis(s_rollRot, rollTarget, effectiveRollK, effectiveRollC, effectiveMaxRollAngle, stepDt);
			});

			// Dedicated viewmodel-only jitter filter — see ARCHITECTURE.md#LookInertia.
			{
				const float rawBodycamYaw   = s_turnRotPos.offset  - s_turnRotNeg.offset;
				const float rawBodycamPitch = s_pitchRotPos.offset - s_pitchRotNeg.offset;
				const float viewK = kBodycamViewmodelSmoothingK.value;
				const float viewC = 2.f * std::sqrt(viewK);
				MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
					IntegrateAxis(s_bodycamViewYaw,   rawBodycamYaw,   viewK, viewC, effectiveMaxAngle, stepDt);
					IntegrateAxis(s_bodycamViewPitch, rawBodycamPitch, viewK, viewC, effectiveMaxAngle, stepDt);
				});
			}
		}

		// ---- Conventional branch (always uses live-tunable Conventional-page values) ----
		if (tickConventionalBranch) {
			const auto mag = GetConventionalMagnitudeScale(ComputeConvMagInputs());
			const float magnitudeMult = mag.total;
			const float totalMult     = magnitudeMult * s_adsFade;

			const auto stiff = GetConventionalStiffnessScale(ComputeConvStiffInputs());
			const float stiffnessScale = stiff.total;

			// Heavier/fatigued/weaker-armed -> softer spring (slower settle); Strength -> stiffer.
			const float effectiveK = kConventionalSpringK.value * stiffnessScale;
			const float effectiveC = 2.0f * kConventionalDampingMult.value * std::sqrt(effectiveK);
			const float effectivePitchK = kConventionalPitchSpringK.value * stiffnessScale;
			const float effectivePitchC = 2.0f * kConventionalPitchDampingMult.value * std::sqrt(effectivePitchK);

			// Gain and clamp ceiling both scale with totalMult, so swing genuinely grows/shrinks
			// rather than just reaching the same fixed cap faster/slower.
			const float effectiveRotGain      = MathUtils::DegToRad(kConventionalRotGainDeg.value) * totalMult;
			const float effectiveMaxAngle     = MathUtils::DegToRad(kConventionalMaxAngleDeg.value) * totalMult;

			const float turnRotTarget  = std::clamp(s_yawVelSmoothed   * effectiveRotGain, -effectiveMaxAngle, effectiveMaxAngle);
			const float pitchRotTarget = std::clamp(s_pitchVelSmoothed * effectiveRotGain, -effectiveMaxAngle, effectiveMaxAngle);
			MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
				IntegrateAxis(s_turnRot, turnRotTarget, effectiveK, effectiveC, effectiveMaxAngle, stepDt);
				IntegrateAxis(s_pitchRot, pitchRotTarget, effectivePitchK, effectivePitchC, effectiveMaxAngle, stepDt);
			});
		}

		// Settle fidget — see ARCHITECTURE.md#FidgetSound.
		if (isBodycamMode) {
			const float bodycamYaw   = s_turnRotPos.offset  - s_turnRotNeg.offset;
			const float bodycamPitch = s_pitchRotPos.offset - s_pitchRotNeg.offset;
			const float mag = std::hypot(bodycamYaw, bodycamPitch);
			s_fidgetSpeed = s_bodycamFidgetTracker.Update(mag, dt);
		} else {
			s_fidgetSpeed = std::hypot(s_turnRot.velocity, s_pitchRot.velocity);
		}
		FidgetSound::TryTriggerSettleFidget(s_fidgetState, s_fidgetSpeed, kFidgetSettleSpeedThreshold);
	}

	void Reset()
	{
		s_turnRot.Reset();
		s_pitchRot.Reset();
		s_turnRotPos.Reset();
		s_turnRotNeg.Reset();
		s_pitchRotPos.Reset();
		s_pitchRotNeg.Reset();
		s_rollRot.Reset();

		s_turnDelayBuf.clear();
		s_pitchDelayBuf.clear();
		s_delayClock     = 0.f;
		s_unwrappedYaw   = 0.f;
		s_unwrappedPitch = 0.f;

		s_bodycamViewYaw.Reset();
		s_bodycamViewPitch.Reset();

		s_hasLast = false;
		s_yawVelRaw = s_pitchVelRaw = 0.f;
		s_yawVelSmoothed = s_pitchVelSmoothed = 0.f;
		s_velMagSmoothed = 0.f;

		s_adsFade    = 1.f;
		s_adsFadeVel = 0.f;

		// kBodycamInADS deliberately not reset here — user/menu toggle, survives Reset().
		s_bodycamBlendWeight    = 0.f;
		s_bodycamBlendWeightVel = 0.f;

		s_bodycamFidgetTracker.Reset();
		s_fidgetSpeed = 0.f;
		s_fidgetState = {};
	}

	void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate)
	{
		if (!kEnabled) {
			outTranslate = { 0.f, 0.f, 0.f };
			outRotate.MakeIdentity();
			return;
		}

		if (kUseBodycamMode.value) {
			// Feeds the orbit path — uses the smoothed s_bodycamViewYaw/Pitch copy, not the raw
			// offset GetStanceLagContribution reads. See ARCHITECTURE.md#LookInertia.
			outRotate = MathUtils::GetCameraRotationMatrix(
				s_rollRot.offset, -s_bodycamViewPitch.offset, -s_bodycamViewYaw.offset);
			outTranslate = { 0.f, 0.f, 0.f };
			return;
		}

		// Blends Conventional's rotation with Bodycam's (negated) by s_bodycamBlendWeight — see ARCHITECTURE.md#LookInertia.
		const float w = s_bodycamBlendWeight;

		// Rotation convention (validated ground truth, see InertiaUpdate::GetTotalDeviation):
		// param1 = roll (lean, unused in pure Conventional), param2 = pitch (barrel up/down), param3 = yaw (barrel left/right).
		const float blendedRoll  = MathUtils::Lerp(0.f,               s_rollRot.offset, w);
		const float blendedPitch = MathUtils::Lerp(s_pitchRot.offset, -s_bodycamViewPitch.offset, w);
		const float blendedYaw   = MathUtils::Lerp(s_turnRot.offset,  -s_bodycamViewYaw.offset,   w);
		outRotate = MathUtils::GetCameraRotationMatrix(blendedRoll, blendedPitch, blendedYaw);

		outTranslate = { 0.f, 0.f, 0.f }; // rotation-only, see Mode::kConventional comment above
	}

	void GetStanceLagContribution(RE::NiMatrix3& outRotate)
	{
		if (!kEnabled) {
			outRotate.MakeIdentity();
			return;
		}

		if (kUseBodycamMode.value) {
			// Negated sign relative to GetNodeContribution — see ARCHITECTURE.md#LookInertia.
			const float bodycamYaw   = s_turnRotPos.offset  - s_turnRotNeg.offset;
			const float bodycamPitch = s_pitchRotPos.offset - s_pitchRotNeg.offset;
			outRotate = MathUtils::GetCameraRotationMatrix(s_rollRot.offset, -bodycamPitch, -bodycamYaw);
			return;
		}

		const float w = s_bodycamBlendWeight; // identity at w=0
		const float bodycamYaw   = s_turnRotPos.offset  - s_turnRotNeg.offset;
		const float bodycamPitch = s_pitchRotPos.offset - s_pitchRotNeg.offset;
		const float blendedRoll  = MathUtils::Lerp(0.f, s_rollRot.offset, w);
		const float blendedPitch = MathUtils::Lerp(0.f, -bodycamPitch,    w);
		const float blendedYaw   = MathUtils::Lerp(0.f, -bodycamYaw,      w);
		outRotate = MathUtils::GetCameraRotationMatrix(blendedRoll, blendedPitch, blendedYaw);
	}

#ifdef GUNSAREHEAVY_OVERLAY
	DebugData GetDebugData()
	{
		const bool isBodycam = kUseBodycamMode.value;

		const auto mag = isBodycam ? GetBodycamMagnitudeScale(ComputeBodyMagInputs()) : GetConventionalMagnitudeScale(ComputeConvMagInputs());
		const float magnitudeMult = mag.total;
		const float totalMult     = magnitudeMult * s_adsFade;

		const auto stiff = isBodycam ? GetBodycamStiffnessScale(ComputeBodyStiffInputs(), s_velMagSmoothed) : GetConventionalStiffnessScale(ComputeConvStiffInputs());
		const float stiffnessScale = stiff.total;
		// Mirrors Tick()'s Bodycam branch: velocity penalty hits yaw/pitch only, never roll.
		const float springK      = isBodycam ? kBodycamSpringK.value : kConventionalSpringK.value;
		const float dampingMult  = isBodycam ? kBodycamDampingMult.value : kConventionalDampingMult.value;
		const float pitchSpringK = isBodycam ? kBodycamPitchSpringK.value : kConventionalPitchSpringK.value;
		const float pitchDampingMult = isBodycam ? kBodycamPitchDampingMult.value : kConventionalPitchDampingMult.value;
		const float rollSpringK  = kBodycamRollSpringK.value;
		const float rollDampingMult = kBodycamRollDampingMult.value;
		const float maxAngle     = MathUtils::DegToRad(isBodycam ? kBodycamMaxAngleDeg.value : kConventionalMaxAngleDeg.value);

		const float effectiveK    = springK * stiffnessScale * stiff.velocityMult;
		const float effectiveC    = 2.0f * dampingMult * std::sqrt(effectiveK);
		const float effectivePitchK = pitchSpringK * stiffnessScale * stiff.velocityMult;
		const float effectivePitchC = 2.0f * pitchDampingMult * std::sqrt(effectivePitchK);
		const float effectiveRollK  = rollSpringK * stiffnessScale;
		const float effectiveRollC  = 2.0f * rollDampingMult * std::sqrt(effectiveRollK);

		// Mirrors GetNodeContribution/GetStanceLagContribution's blend math for display purposes.
		const float w = s_bodycamBlendWeight;
		const float bodycamYaw   = s_turnRotPos.offset  - s_turnRotNeg.offset;
		const float bodycamPitch = s_pitchRotPos.offset - s_pitchRotNeg.offset;
		float blendedNodeRoll = 0.f, blendedNodePitch = 0.f, blendedNodeYaw = 0.f;
		float blendedStanceRoll = 0.f, blendedStancePitch = 0.f, blendedStanceYaw = 0.f;
		if (isBodycam) {
			blendedNodeRoll   = s_rollRot.offset;
			blendedNodePitch  = -s_bodycamViewPitch.offset;
			blendedNodeYaw    = -s_bodycamViewYaw.offset;
			blendedStanceRoll  = s_rollRot.offset;
			blendedStancePitch = -bodycamPitch;
			blendedStanceYaw   = -bodycamYaw;
		} else {
			blendedNodeRoll  = MathUtils::Lerp(0.f,               s_rollRot.offset, w);
			blendedNodePitch = MathUtils::Lerp(s_pitchRot.offset, -s_bodycamViewPitch.offset, w);
			blendedNodeYaw   = MathUtils::Lerp(s_turnRot.offset,  -s_bodycamViewYaw.offset,   w);
			blendedStanceRoll  = MathUtils::Lerp(0.f, s_rollRot.offset, w);
			blendedStancePitch = MathUtils::Lerp(0.f, -bodycamPitch,    w);
			blendedStanceYaw   = MathUtils::Lerp(0.f, -bodycamYaw,      w);
		}

		return DebugData{
			.mode = isBodycam ? Mode::kBodycam : Mode::kConventional,
			.yawVelRaw = s_yawVelRaw,
			.yawVelSmoothed = s_yawVelSmoothed,
			.pitchVelRaw = s_pitchVelRaw,
			.pitchVelSmoothed = s_pitchVelSmoothed,

			// Native Bodycam never writes s_turnRot/s_pitchRot — report the pos/neg envelope readout instead.
			.yawRotOffset = isBodycam ? bodycamYaw : s_turnRot.offset,
			.yawRotVelocity = s_turnRot.velocity,
			.pitchRotOffset = isBodycam ? bodycamPitch : s_pitchRot.offset,
			.pitchRotVelocity = s_pitchRot.velocity,
			.rollRotOffset = s_rollRot.offset,   // Bodycam only; stays 0 in Conventional.
			.rollRotVelocity = s_rollRot.velocity,

			.stiffnessK = effectiveK,
			.dampingC = effectiveC,
			.pitchStiffnessK = effectivePitchK,
			.pitchDampingC = effectivePitchC,
			.rollStiffnessK = effectiveRollK,
			.rollDampingC = effectiveRollC,
			.maxAngle = maxAngle * totalMult,

			.magnitudeMult = magnitudeMult,
			.weightMult = mag.weightMult,
			.statMult = mag.statMult,
			.fatigueMult = mag.fatigueMult,
			.condMult = mag.condMult,
			.moveMult = mag.moveMult,
			.crouchMult = mag.crouchMult,
			.combatPressureMult = mag.combatPressureMult,
			.powerArmorMult = mag.powerArmorMult,
			.adsMult = s_adsFade,

			.stiffnessScale = stiffnessScale,
			.stiffnessWeightMult = stiff.weightMult,
			.stiffnessStatMult = stiff.statMult,
			.stiffnessFatigueMult = stiff.fatigueMult,
			.stiffnessCondMult = stiff.condMult,
			.stiffnessMoveMult = stiff.moveMult,
			.stiffnessCrouchMult = stiff.crouchMult,
			.stiffnessCombatPressureMult = stiff.combatPressureMult,
			.stiffnessPowerArmorMult = stiff.powerArmorMult,
			.stiffnessVelocityMult = stiff.velocityMult,
			.velocityLerp = stiff.velocityLerp,

			.bodycamInADSEnabled = kBodycamInADS.value,
			.bodycamBlendWeight  = s_bodycamBlendWeight,

			.blendedNodeRoll  = blendedNodeRoll,
			.blendedNodePitch = blendedNodePitch,
			.blendedNodeYaw   = blendedNodeYaw,
			.blendedStanceRoll  = blendedStanceRoll,
			.blendedStancePitch = blendedStancePitch,
			.blendedStanceYaw   = blendedStanceYaw,

			.adsBodycamYawOffset   = bodycamYaw,
			.adsBodycamPitchOffset = bodycamPitch,
			.adsBodycamRollOffset  = s_rollRot.offset,

			.fidgetSpeed = s_fidgetSpeed,
			.fidgetWasMoving = s_fidgetState.wasMoving
		};
	}
#endif
}
