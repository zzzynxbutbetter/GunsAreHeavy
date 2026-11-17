#include "pch.h"
#include "SimIsolation.h"
#include "Fidgets.h"
#include "FidgetSound.h"
#include "ClipSpeed.h"
#include "Flinch.h"
#include "FatigueSystem.h"
#include "WeightScaling.h"
#include "SpecialScaling.h"
#include "MovementScaling.h"
#include "RaiseSuppression.h"
#include "MathUtils.h"
#include <random>
#include <algorithm>
#include <cmath>

namespace
{
	using namespace Fidgets;

	constexpr float kTwoPi = 6.28318530718f;

	// Sequence state. See ARCHITECTURE.md#Fidgets.
	float s_timeSinceLastShot{ 0.f };
	float s_continuousFireTime{ 0.f };
	bool  s_armed{ false };           // a shot happened and its sequence hasn't been rolled yet
	int   s_fidgetsRemaining{ 0 };
	float s_fidgetTimer{ 0.f };
	float s_currentInterval{ 0.f };

	// ADS blip state.
	float s_blipHold{ 0.f };          // seconds of drive left
	float s_blipDriveLevel{ 1.f };    // target while holding, normalized so the peak reaches 1
	float s_blipAmp{ 0.f };
	float s_blipScale{ 1.f };
	float s_axisWeight[3]{ 1.f, 1.f, 1.f };  // roll, pitch, yaw
	float s_phaseRoll{ 0.f };
	float s_phasePitch{ 0.f };
	float s_phaseYaw{ 0.f };
	RE::NiMatrix3 s_blipRot;

	std::mt19937 s_rng{ std::random_device{}() };
	std::uniform_real_distribution<float> s_dist(0.0f, 1.0f);

#ifdef GUNSAREHEAVY_OVERLAY
	int   s_dbgLastRolledCount{ 0 };
	bool  s_dbgPaused{ false };
	float s_dbgStress{ 0.f };
	float s_dbgRoll{ 0.f };
	float s_dbgPitch{ 0.f };
	float s_dbgYaw{ 0.f };
	float s_dbgMagnitudeMult{ 1.f };
	float s_dbgTauMult{ 1.f };
#endif

	// Live inputs for each Scaling group's mult, isolated per group. See ARCHITECTURE.md#Fidgets.
	struct ScalingInputs
	{
		float weaponLerp;
		float armLerp;
		float agilityBonus;
		float apRatio;
		float armCond;
		float speedFactor;
		bool  crouching;
		bool  inPowerArmor;
	};

	struct SimFlags
	{
		bool weapon, arm, fatigue, speed, armCond, agility, crouch, powerArmor;
	};

	ScalingInputs ComputeInputs(const SimFlags& a_sim)
	{
		const bool anySim = a_sim.weapon || a_sim.arm || a_sim.fatigue || a_sim.speed ||
			a_sim.armCond || a_sim.agility || a_sim.crouch || a_sim.powerArmor;

		ScalingInputs in;
		in.weaponLerp = SimIsolation::Lerp(a_sim.weapon, anySim, std::clamp(WeightScaling::GetWeaponWeightLerp(), 0.f, 1.f));
		in.armLerp = SimIsolation::Lerp(a_sim.arm, anySim, std::clamp(WeightScaling::GetArmArmorWeightLerp(), 0.f, 1.f));
		in.speedFactor = SimIsolation::Lerp(a_sim.speed, anySim, std::clamp(MovementScaling::GetSpeedFactor(), 0.f, 1.f));
		in.apRatio = SimIsolation::Factor(a_sim.fatigue, anySim, FatigueSystem::GetAPRatio());
		in.armCond = SimIsolation::Factor(a_sim.armCond, anySim, FatigueSystem::GetArmConditionFactor());
		in.agilityBonus = SimIsolation::Lerp(a_sim.agility, anySim, SpecialScaling::GetAgilityLerp());
		in.crouching = SimIsolation::Flag(a_sim.crouch, anySim, MovementScaling::IsCrouching());
		in.inPowerArmor = SimIsolation::Flag(a_sim.powerArmor, anySim, SpecialScaling::IsInPowerArmor());
		return in;
	}

	float ComputeAmpMult()
	{
		const ScalingInputs in = ComputeInputs({
			kSimAmpWeaponWeightPenalty, kSimAmpArmWeightPenalty, kSimAmpFatiguePenalty, kSimAmpMoveSpeedPenalty,
			kSimAmpArmConditionPenalty, kSimAmpAgilityBonus, kSimAmpCrouchBonus, kSimAmpPowerArmorBonus });
		return 1.0f
		    + in.weaponLerp * kAmpWeaponWeightPenalty
		    + in.armLerp * kAmpArmWeightPenalty
		    + in.speedFactor * kAmpMoveSpeedPenalty
		    + (1.0f - in.apRatio) * kAmpFatiguePenalty
		    + (1.0f - in.armCond) * kAmpArmConditionPenalty
		    - in.agilityBonus * kAmpAgilityBonus
		    - (in.crouching ? kAmpCrouchBonus.value : 0.f)
		    - (in.inPowerArmor ? kAmpPowerArmorBonus.value : 0.f);
	}

	float ComputeTauMult()
	{
		const ScalingInputs in = ComputeInputs({
			kSimTauWeaponWeightPenalty, kSimTauArmWeightPenalty, kSimTauFatiguePenalty, kSimTauMoveSpeedPenalty,
			kSimTauArmConditionPenalty, kSimTauAgilityBonus, kSimTauCrouchBonus, kSimTauPowerArmorBonus });
		return 1.0f
		    + in.weaponLerp * kTauWeaponWeightPenalty
		    + in.armLerp * kTauArmWeightPenalty
		    + in.speedFactor * kTauMoveSpeedPenalty
		    + (1.0f - in.apRatio) * kTauFatiguePenalty
		    + (1.0f - in.armCond) * kTauArmConditionPenalty
		    - in.agilityBonus * kTauAgilityBonus
		    - (in.crouching ? kTauCrouchBonus.value : 0.f)
		    - (in.inPowerArmor ? kTauPowerArmorBonus.value : 0.f);
	}

	float ComputeStress()
	{
		if (kSimMaxStress.value) return 1.0f;
		const float pressure = Flinch::GetCombatPressure();
		const float firing = std::clamp(s_continuousFireTime / (std::max)(kMaxContinuousFireTimeForMaxStress.value, 0.01f), 0.0f, 1.0f);
		const float fatigue = 1.0f - std::clamp(FatigueSystem::GetAPRatio(), 0.0f, 1.0f);
		return std::clamp(
			pressure * kCombatPressureStressWeight + firing * kFiringTimeStressWeight + fatigue * kFatigueStressWeight,
			0.0f, 1.0f);
	}

	// Weighted cascade: always at least 1; the 2nd, then each further one, needs a stress-scaled coin flip.
	int RollFidgetCount()
	{
		const float curved = std::pow(ComputeStress(), kStressCurveExp.value);
		const int cap = (std::max)(kMaxFidgets.value, 1);

		int count = 1;
		if (cap > 1 && s_dist(s_rng) < kP2ChanceAtMaxStress * curved) {
			count = 2;
			while (count < cap && s_dist(s_rng) < kP3GivenP2ChanceAtMaxStress * curved) {
				++count;
			}
		}
		return count;
	}

	float RollInterval()
	{
		const auto [lo, hi] = std::minmax(kFidgetIntervalMin.value, kFidgetIntervalMax.value);
		return std::uniform_real_distribution<float>(lo, hi)(s_rng);
	}

	void StartBlip()
	{
		const float variation = std::clamp(kBlipVariation.value, 0.0f, 1.0f);
		s_blipScale = 1.0f - variation * s_dist(s_rng);
		for (float& w : s_axisWeight) {
			const float sign = (variation > 0.0f && s_dist(s_rng) < 0.5f) ? -1.0f : 1.0f;
			w = sign * (1.0f - variation * s_dist(s_rng));
		}
		s_phaseRoll = s_phasePitch = s_phaseYaw = 0.0f;

		// Normalize the drive so the smoothed amplitude peaks at exactly 1 at the end of the hold,
		// independent of hold time and tau. See ARCHITECTURE.md#Fidgets.
		const float hold = (std::max)(kBlipHoldTime.value, 0.001f);
		const float tau = (std::max)(kBlipTau.value * ComputeTauMult(), 1e-3f);
		s_blipHold = hold;
		s_blipDriveLevel = 1.0f / (std::max)(1.0f - std::exp(-hold / tau), 1e-3f);
	}

	void TickBlip(float a_dt)
	{
		const float dt = (std::max)(a_dt, 1e-4f);
		const float tauMult = ComputeTauMult();
		const float magnitudeMult = ComputeAmpMult();

		const float drive = s_blipHold > 0.0f ? s_blipDriveLevel : 0.0f;
		s_blipHold = (std::max)(0.0f, s_blipHold - a_dt);

		const float alpha = std::clamp(dt / (std::max)(kBlipTau.value * tauMult, 1e-3f), 0.f, 1.f);
		s_blipAmp += (drive - s_blipAmp) * alpha;
		if (s_blipHold <= 0.0f && s_blipAmp < 1e-4f) {
			s_blipAmp = 0.0f;
		}

		s_phaseRoll  = std::fmod(s_phaseRoll  + kBlipFreqRoll  * kTwoPi * a_dt, kTwoPi);
		s_phasePitch = std::fmod(s_phasePitch + kBlipFreqPitch * kTwoPi * a_dt, kTwoPi);
		s_phaseYaw   = std::fmod(s_phaseYaw   + kBlipFreqYaw   * kTwoPi * a_dt, kTwoPi);

		const float amp = s_blipAmp * s_blipScale;
		const float roll  = amp * s_axisWeight[0] * MathUtils::DegToRad(kBlipMaxRollDeg.value  * magnitudeMult) * std::sin(s_phaseRoll);
		const float pitch = amp * s_axisWeight[1] * MathUtils::DegToRad(kBlipMaxPitchDeg.value * magnitudeMult) * std::sin(s_phasePitch);
		const float yaw   = amp * s_axisWeight[2] * MathUtils::DegToRad(kBlipMaxYawDeg.value   * magnitudeMult) * std::sin(s_phaseYaw);

		if (s_blipAmp > 0.0f) {
			s_blipRot = MathUtils::GetCameraRotationMatrix(roll, pitch, yaw);
		} else {
			s_blipRot.MakeIdentity();
		}

#ifdef GUNSAREHEAVY_OVERLAY
		s_dbgRoll = roll;
		s_dbgPitch = pitch;
		s_dbgYaw = yaw;
		s_dbgMagnitudeMult = magnitudeMult;
		s_dbgTauMult = tauMult;
#endif
	}

	// Hipfire plays the real animation; aiming has none, so it gets a blip. Anything else (lowered, no idle graph) skips.
	void FirePulse()
	{
		if (RaiseSuppression::IsADSActive()) {
			if (!kAdsBlipEnabled.value) return;
			if (kPlaySound.value) FidgetSound::PlayLowerSound();
			StartBlip();
			return;
		}

		if (!kHipAnimEnabled.value || !ClipSpeed::IsIdleFidgetAvailable()) return;
		ClipSpeed::ResetIdleRoundRobin();
		if (kPlaySound.value) FidgetSound::PlayLowerSound();
		FidgetSound::TriggerFidget();
	}

	// Postpones the timers while another system owns the weapon's animation.
	bool IsPaused()
	{
		return ClipSpeed::IsChamberActive() || ClipSpeed::IsReloadActive() ||
			ClipSpeed::IsDrawActive() || ClipSpeed::IsSheatheActive() || RaiseSuppression::IsSprinting();
	}
}

namespace Fidgets
{
	// A min/max pair can't cross: the slider just moved drags its partner along.
	void ClampIntervals(bool a_minChanged)
	{
		if (kFidgetIntervalMin.value <= kFidgetIntervalMax.value) return;
		if (a_minChanged) kFidgetIntervalMax.value = kFidgetIntervalMin.value;
		else              kFidgetIntervalMin.value = kFidgetIntervalMax.value;
	}

	// Starts the same path real firing ends in, minus the grace-period wait.
	void SimulateSequence()
	{
		s_armed = true;
		s_timeSinceLastShot = kGracePeriod.value;
		s_fidgetsRemaining = 0;
		s_fidgetTimer = 0.0f;
	}

	void SimulateBlip()
	{
		StartBlip();
	}

	void Reset()
	{
		s_timeSinceLastShot = 0.0f;
		s_continuousFireTime = 0.0f;
		s_armed = false;
		s_fidgetsRemaining = 0;
		s_fidgetTimer = 0.0f;
		s_currentInterval = 0.0f;
		s_blipHold = 0.0f;
		s_blipDriveLevel = 1.0f;
		s_blipAmp = 0.0f;
		s_phaseRoll = s_phasePitch = s_phaseYaw = 0.0f;
		s_blipRot.MakeIdentity();
	}

	void Install()
	{
		Reset();
	}

	void OnFire()
	{
		if (!kEnabled.value) return;

		// Summing the gap before each shot totals an unbroken burst's duration without timestamps;
		// a gap past the grace period means the previous burst had ended.
		if (s_timeSinceLastShot < kGracePeriod.value) {
			s_continuousFireTime += s_timeSinceLastShot;
		} else {
			s_continuousFireTime = 0.0f;
		}
		s_timeSinceLastShot = 0.0f;

		s_armed = true;
		s_fidgetsRemaining = 0;
		s_fidgetTimer = 0.0f;
	}

	void Tick(float a_dt)
	{
		if (!kEnabled.value) {
			s_armed = false;
			s_fidgetsRemaining = 0;
			s_blipHold = 0.0f;
			s_blipAmp = 0.0f;
			s_blipRot.MakeIdentity();
			return;
		}

		TickBlip(a_dt);

		const bool paused = IsPaused();
#ifdef GUNSAREHEAVY_OVERLAY
		s_dbgPaused = paused;
		s_dbgStress = ComputeStress();
#endif
		if (paused) return;

		s_timeSinceLastShot += a_dt;

		if (s_armed && s_timeSinceLastShot >= kGracePeriod.value) {
			s_armed = false;
			const int count = RollFidgetCount();
#ifdef GUNSAREHEAVY_OVERLAY
			s_dbgLastRolledCount = count;
#endif
			// First fidget fires as the grace period elapses; the rest follow at random intervals.
			FirePulse();
			s_fidgetsRemaining = count - 1;
			s_fidgetTimer = 0.0f;
			s_currentInterval = RollInterval();
		} else if (s_fidgetsRemaining > 0) {
			s_fidgetTimer += a_dt;
			if (s_fidgetTimer >= s_currentInterval) {
				s_fidgetTimer -= s_currentInterval;
				FirePulse();
				--s_fidgetsRemaining;
				s_currentInterval = RollInterval();
			}
		}
	}

	void GetBlipRotation(RE::NiMatrix3& outRot)
	{
		outRot = s_blipRot;
	}

#ifdef GUNSAREHEAVY_OVERLAY
	DebugData GetDebugData()
	{
		return DebugData{
			.timeSinceLastShot = s_timeSinceLastShot,
			.continuousFireTime = s_continuousFireTime,
			.combatPressure = Flinch::GetCombatPressure(),
			.fatigue = 1.0f - std::clamp(FatigueSystem::GetAPRatio(), 0.0f, 1.0f),
			.stress = s_dbgStress,

			.paused = s_dbgPaused,
			.sequenceActive = s_fidgetsRemaining > 0,
			.fidgetsRemaining = s_fidgetsRemaining,
			.lastRolledCount = s_dbgLastRolledCount,
			.fidgetTimer = s_fidgetTimer,
			.currentInterval = s_currentInterval,
			.idleFidgetAvailable = ClipSpeed::IsIdleFidgetAvailable(),
			.adsActive = RaiseSuppression::IsADSActive(),

			.blipAmp = s_blipAmp,
			.blipDrive = s_blipHold > 0.0f ? s_blipDriveLevel : 0.0f,
			.blipRoll = s_dbgRoll,
			.blipPitch = s_dbgPitch,
			.blipYaw = s_dbgYaw,
			.magnitudeMult = s_dbgMagnitudeMult,
			.tauMult = s_dbgTauMult,
		};
	}
#endif
}
