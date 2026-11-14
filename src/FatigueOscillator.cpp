#include "pch.h"
#include "FatigueOscillator.h"
#include "FatigueSystem.h"
#include "WeightScaling.h"
#include "MathUtils.h"
#include "SpecialScaling.h"
#include "SharedTuning.h"
#include "MovementScaling.h"
#include "ProximityBrace.h"
#include "Flinch.h"
#include <random>

namespace
{
	using namespace FatigueOscillator;  // tuning constants now live in FatigueOscillator.h

	// STR-based sway reduction, taking strLerp so Tick() can feed it the live or the simulated value.
	// GetStrengthSwayMult() is the real-only version for external callers.
	float ComputeStrengthSwayMult(float a_strLerp)
	{
		return (std::max)(SharedTuning::kStatMinMultFloor, 1.0f - kStrSwayBonusFrac_Max * a_strLerp);
	}

	// Sniper perk: sway reduction applies regardless of ADS/hipfire. Rank 0 -> 1.0 (no-op).
	float SniperStabilityMult()
	{
		switch (SpecialScaling::GetSniperPerkRank()) {
		case 1:  return 1.0f - kSniperSwayReductionFrac_Rank1;
		case 2:  return 1.0f - kSniperSwayReductionFrac_Rank2;
		case 3:  return 1.0f - kSniperSwayReductionFrac_Rank3;
		default: return 1.0f;
		}
	}

	// Three independent oscillators: roll/pitch/yaw each have their own frequency, breathing and phase.
	// See ARCHITECTURE.md#FatigueOscillator's "Third independent oscillator" entry.
	static float s_freqRoll{ kFreqRoll };
	static float s_targetFreqRoll{ kFreqRoll };
	static float s_timerFreqRoll{ 0.f };

	static float s_freqPitch{ kFreqPitch };
	static float s_targetFreqPitch{ kFreqPitch };
	static float s_timerFreqPitch{ 0.f };

	static float s_freqYaw{ kFreqYaw };
	static float s_targetFreqYaw{ kFreqYaw };
	static float s_timerFreqYaw{ 0.f };

	// Master Breathing Cycles (Decoupled per axis)
	static float s_rollCycle{ 0.f };
	static float s_pitchCycle{ 0.f };
	static float s_yawCycle{ 0.f };
	static float s_rollPhase{ 0.f };
	static float s_pitchPhase{ 0.f };
	static float s_yawPhase{ 0.f };

	// Derived angular velocities (for momentum tracking)
	static float s_rollOmega{ 0.f };
	static float s_pitchOmega{ 0.f };
	static float s_yawOmega{ 0.f };

	// Amplitude Variation State (Decoupled)
	static float s_ampScale{ 1.0f };
	static float s_targetAmpScale{ 1.0f };
	static float s_timerAmp{ 0.f };

	// Position Tracking
	static float s_currentRoll{ 0.f };
	static float s_currentPitch{ 0.f };
	static float s_currentYaw{ 0.f };

	// Momentum Tracking
	static float s_rollVelocity{ 0.f };
	static float s_pitchVelocity{ 0.f };

	static float s_blendFactor{ 0.f };

#ifdef GUNSAREHEAVY_OVERLAY
	static float s_apRatio{ 0.f };
	static float s_speedPenalty{ 0.f };
	static float s_stanceMult{ 0.f };
	static float s_braceMult{ 0.f };
	static float s_amplitude{ 0.f };
	static float s_armCondition{ 0.f };
	static float s_floorWeightBonus{ 0.f };
	static float s_floorArmCondBonus{ 0.f };
	static float s_effectiveSwayFloor{ 0.f };
	static float s_combatPressureMult{ 1.f };
	static float s_powerArmorMult{ 1.f };
	static float s_sniperMult{ 1.f };
#endif

	static std::mt19937 s_phaseRng{ std::random_device{}() };
	static std::uniform_real_distribution<float> s_phaseDist{ 0.f, 6.28318530718f };

	// Non-linear mapping for the breathing cycle: t in [0, 1] is cycle progress, apRatio in [0, 1] is AP (1 = full);
	// returns a warped phase angle [0, 2pi].
	float GetBreathingPhase(float t, float apRatio)
	{
		// Smoothstep function to create the "pause" plateaus
		auto smoothstep = [](float edge0, float edge1, float x) {
			float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
			return t * t * (3.0f - 2.0f * t);
		};

		// The cycle has two main sections: inhale (t 0.0 -> 0.5) and exhale (t 0.5 -> 1.0)
		float warpedT = 0.f;
		if (t < 0.5f) {
			// Inhale phase: map [0.0, 0.5] -> [0.0, 0.5] but non-linearly
			warpedT = smoothstep(0.0f, 0.5f, t) * 0.5f;
		} else {
			// Exhale phase: map [0.5, 1.0] -> [0.5, 1.0] but non-linearly
			warpedT = 0.5f + smoothstep(0.5f, 1.0f, t) * 0.5f;
		}

		// At low AP, the breathing is more linear (panting, less pausing)
		// We blend between the highly-warped "calm" curve and the perfect linear line
		const float linearT = t;

		// Map apRatio [0, 1] to a blend factor: full warped curve when calm, more linear (fewer pauses) when exhausted.
		const float finalT = MathUtils::Lerp(linearT, warpedT, apRatio);

		return finalT * 6.28318530718f;
	}

	void UpdateDrift(float a_dt)
	{
		// Slower variation rate to eliminate visible pulsing: 0.25 (reduced from 1.0)
		const float lerpAlpha = std::min(1.0f, a_dt * 0.25f);

		// Independent Roll Freq Drift
		s_timerFreqRoll -= a_dt;
		if (s_timerFreqRoll <= 0.f) {
			s_timerFreqRoll = std::uniform_real_distribution<float>(2.0f, 6.0f)(s_phaseRng);
			s_targetFreqRoll = kFreqRoll + std::uniform_real_distribution<float>(-0.05f, 0.05f)(s_phaseRng);
		}
		s_freqRoll += (s_targetFreqRoll - s_freqRoll) * lerpAlpha;

		// Independent Pitch Freq Drift
		s_timerFreqPitch -= a_dt;
		if (s_timerFreqPitch <= 0.f) {
			s_timerFreqPitch = std::uniform_real_distribution<float>(2.0f, 6.0f)(s_phaseRng);
			s_targetFreqPitch = kFreqPitch + std::uniform_real_distribution<float>(-0.05f, 0.05f)(s_phaseRng);
		}
		s_freqPitch += (s_targetFreqPitch - s_freqPitch) * lerpAlpha;

		// Independent Yaw Freq Drift
		s_timerFreqYaw -= a_dt;
		if (s_timerFreqYaw <= 0.f) {
			s_timerFreqYaw = std::uniform_real_distribution<float>(2.0f, 6.0f)(s_phaseRng);
			s_targetFreqYaw = kFreqYaw + std::uniform_real_distribution<float>(-0.05f, 0.05f)(s_phaseRng);
		}
		s_freqYaw += (s_targetFreqYaw - s_freqYaw) * lerpAlpha;

		// Independent Amplitude Drift
		s_timerAmp -= a_dt;
		if (s_timerAmp <= 0.f) {
			s_timerAmp = std::uniform_real_distribution<float>(2.0f, 6.0f)(s_phaseRng);
			s_targetAmpScale = std::uniform_real_distribution<float>(0.65f, 1.0f)(s_phaseRng);
		}
		s_ampScale += (s_targetAmpScale - s_ampScale) * lerpAlpha;
	}
}

namespace FatigueOscillator
{
	// STR-based sway magnitude reduction (formerly SpecialScaling::GetSwayMagnitudeMult) — real
	// live Strength only; Tick() computes its own isolated version for the Scaling simulate pool.
	float GetStrengthSwayMult()
	{
		return ComputeStrengthSwayMult(SpecialScaling::GetStrengthLerp());
	}

	// Calm and Exhausted are opposite ends of one apRatio, so they are mutually exclusive (not mirrored).
	// Direct .value writes never re-trigger onChanged; turning one off leaves the other alone.
	void SyncSimApRatio(bool a_calmValue, bool a_exhaustedValue)
	{
		if (a_calmValue) {
			kSimExhaustedState.value = false;
		}
		if (a_exhaustedValue) {
			kSimCalmState.value = false;
		}
	}

	void Install()
	{
		s_freqRoll = kFreqRoll; s_targetFreqRoll = kFreqRoll; s_timerFreqRoll = 0.f;
		s_freqPitch = kFreqPitch; s_targetFreqPitch = kFreqPitch; s_timerFreqPitch = 0.f;
		s_freqYaw = kFreqYaw; s_targetFreqYaw = kFreqYaw; s_timerFreqYaw = 0.f;

		s_rollCycle = 0.f;
		s_pitchCycle = 0.f;
		s_yawCycle = 0.f;
		s_rollPhase = 0.f;
		s_pitchPhase = 0.f;
		s_yawPhase = 0.f;
		s_rollOmega = 0.f; s_pitchOmega = 0.f; s_yawOmega = 0.f;

		s_ampScale = 1.0f; s_targetAmpScale = 1.0f; s_timerAmp = 0.f;

		s_currentRoll = 0.f; s_currentPitch = 0.f; s_currentYaw = 0.f;
		s_rollVelocity = 0.f; s_pitchVelocity = 0.f;
		s_blendFactor = 0.f;

#ifdef GUNSAREHEAVY_OVERLAY
		s_apRatio = 0.f;
		s_speedPenalty = 0.f;
		s_stanceMult = 0.f;
		s_braceMult = 0.f;
		s_amplitude = 0.f;
		s_armCondition = 0.f;
		s_floorWeightBonus = 0.f;
		s_floorArmCondBonus = 0.f;
		s_effectiveSwayFloor = 0.f;
		s_combatPressureMult = 1.f;
		s_powerArmorMult = 1.f;
		s_sniperMult = 1.f;
#endif
	}

	void Tick(float a_dt, RE::NiPoint3& a_outTranslate, RE::NiMatrix3& a_outRotate)
	{
		a_outTranslate = { 0.f, 0.f, 0.f };
		a_outRotate.MakeIdentity();

		if (!kEnabled) {
			return;
		}

		UpdateDrift(a_dt);

		// Ramps the magnitude in over kBlendInSpeed after a weapon draw/switch (not on ADS enter/exit).
		// See ARCHITECTURE.md#FatigueOscillator.
		s_blendFactor = std::min(1.0f, s_blendFactor + (a_dt * kBlendInSpeed));

		// Calm/Exhausted are mutually exclusive (see SyncSimApRatio) — force apRatio to whichever
		// extreme is simulated, else read the real live value.
		const bool simCalm = kSimCalmState;
		const bool simExhausted = kSimExhaustedState;
		// Proximity Brace's Simulate Sway toggles force maximum sway, same as Exhausted.
		const bool simBraceSway = ProximityBrace::IsSystemSimulated(ProximityBrace::SystemType::kSway);
		const float apRatio = simCalm ? 1.0f : ((simExhausted || simBraceSway) ? 0.0f : FatigueSystem::GetAPRatio());

		// Calculate current overall speed multiplier based on AP
		const float speedMult = MathUtils::Lerp(kBreathSpeedExhausted, kBreathSpeedCalm, apRatio);

		// Advance each axis's independent cycle time.
		s_rollCycle  = std::fmod(s_rollCycle  + (s_freqRoll  * speedMult) * a_dt, 1.0f);
		s_pitchCycle = std::fmod(s_pitchCycle + (s_freqPitch * speedMult) * a_dt, 1.0f);
		s_yawCycle   = std::fmod(s_yawCycle   + (s_freqYaw   * speedMult) * a_dt, 1.0f);

		// Cache previous phases to calculate angular velocity
		const float prevRollPhase  = s_rollPhase;
		const float prevPitchPhase = s_pitchPhase;
		const float prevYawPhase   = s_yawPhase;

		// Get warped effective phases — each axis fully decoupled.
		s_rollPhase  = GetBreathingPhase(s_rollCycle, apRatio);
		s_pitchPhase = GetBreathingPhase(s_pitchCycle, apRatio);
		s_yawPhase   = GetBreathingPhase(s_yawCycle, apRatio);

		// Calculate approximate angular velocity (omega) for momentum tracking.
		// Handle phase wrapping across the 2pi boundary.
		constexpr float kTwoPi = 6.28318530718f;

		float deltaRollPhase = s_rollPhase - prevRollPhase;
		if (deltaRollPhase < -kTwoPi * 0.5f) deltaRollPhase += kTwoPi;
		s_rollOmega = (a_dt > 0.f) ? (deltaRollPhase / a_dt) : 0.f;

		float deltaPitchPhase = s_pitchPhase - prevPitchPhase;
		if (deltaPitchPhase < -kTwoPi * 0.5f) deltaPitchPhase += kTwoPi;
		s_pitchOmega = (a_dt > 0.f) ? (deltaPitchPhase / a_dt) : 0.f;

		float deltaYawPhase = s_yawPhase - prevYawPhase;
		if (deltaYawPhase < -kTwoPi * 0.5f) deltaYawPhase += kTwoPi;
		s_yawOmega = (a_dt > 0.f) ? (deltaYawPhase / a_dt) : 0.f;

		// Ground-truth isolation: while any Scaling simulate toggle is on, every other term reads neutral.
		// See ARCHITECTURE.md#FatigueOscillator.
		const bool simStr            = kSimStrBonus;
		const bool simMove           = kSimMovePenalty;
		const bool simCrouch         = kSimCrouchBonus;
		const bool simPowerArmor     = kSimPowerArmorBonus;
		const bool simCombatPressure = kSimCombatPressureBonus;
		const bool simFloorWeight    = kSimFloorWeaponWeightPenalty;
		const bool simFloorArmArmor  = kSimFloorArmArmorWeightPenalty;
		const bool simFloorArmCond   = kSimFloorArmConditionPenalty;
		const bool simSniperRank1    = kSimSniperRank1;
		const bool simSniperRank2    = kSimSniperRank2;
		const bool simSniperRank3    = kSimSniperRank3;
		const bool anySim = simStr || simMove || simCrouch || simPowerArmor || simCombatPressure ||
			simFloorWeight || simFloorArmArmor || simFloorArmCond ||
			simSniperRank1 || simSniperRank2 || simSniperRank3;

		const float strLerp = simStr ? 1.0f : (anySim ? 0.0f : SpecialScaling::GetStrengthLerp());

		// Heavier weapon/arm armor and worse arm condition raise the sway floor (the minimum even at full stability) instead of
		// scaling amplitude. See the kFloor*Frac tunables.
		const float armCond = simFloorArmCond ? 0.0f : (anySim ? 1.0f : FatigueSystem::GetArmConditionFactor());
		const float weaponLerp = simFloorWeight ? 1.0f : (anySim ? 0.0f : WeightScaling::GetWeaponWeightLerp());
		const float armLerp    = simFloorArmArmor ? 1.0f : (anySim ? 0.0f : WeightScaling::GetArmArmorWeightLerp());

		const float floorWeightBonus  = kFloorWeaponWeightPenaltyFrac * weaponLerp + kFloorArmArmorWeightPenaltyFrac * armLerp;
		const float floorArmCondBonus = kFloorArmConditionPenaltyFrac * (1.0f - armCond);
		const float effectiveSwayFloor = std::clamp(kSwayFloor + floorWeightBonus + floorArmCondBonus, 0.0f, 1.0f);

		// AP ratio drives sway onset linearly and reuses the Calm/Exhausted-aware apRatio from above.
		// See ARCHITECTURE.md#FatigueOscillator.
		const float swayFactor = effectiveSwayFloor + ((1.0f - effectiveSwayFloor) * (1.0f - apRatio));

		// Movement-based sway scaling: sway increases with speed.
		const float speedRatioReal = MovementScaling::GetSmoothedSpeed() / MovementScaling::GetRefSpeed();
		const float speedRatio = simMove ? 1.0f : (anySim ? 0.0f : speedRatioReal);
		// More sway at speed is worse for aim, so this is a Penalty even though it increases the mult.
		// Final Mult = 1.0 + speedRatio * PenaltyFrac
		const float speedPenalty = 1.0f + speedRatio * kSwaySpeedPenaltyFrac;

		// Stance-based reduction: crouching significantly reduces sway (a Bonus — less sway is better).
		const float crouchBlend = simCrouch ? 1.0f : (anySim ? 0.0f : MovementScaling::GetCrouchBlend());
		const float stanceMult = 1.0f - kCrouchSwayBonusFrac * crouchBlend;

		const float braceMult = 1.0f - ProximityBrace::GetStabilityBuff(ProximityBrace::SystemType::kSway);

		// Sniper ranks are mutually exclusive with each other (like the real switch(rank)) and with
		// every other term in this pool — neutral (1.0, no bonus) while some OTHER term is isolated.
		float sniperMult;
		if (simSniperRank1)      sniperMult = 1.0f - kSniperSwayReductionFrac_Rank1;
		else if (simSniperRank2) sniperMult = 1.0f - kSniperSwayReductionFrac_Rank2;
		else if (simSniperRank3) sniperMult = 1.0f - kSniperSwayReductionFrac_Rank3;
		else if (anySim)         sniperMult = 1.0f;
		else                     sniperMult = SniperStabilityMult();

		// Combat pressure: amplitude bonus (less sway) — "distracted by combat," same full-suppression
		// convention as AdrenalineJitter/WetShiver.
		const float combatPressure = simCombatPressure ? 1.0f : (anySim ? 0.0f : Flinch::GetCombatPressure());
		const float combatPressureMult = 1.0f - kCombatPressureSuppressionFrac_Max * combatPressure;

		// Power armor: amplitude bonus (less sway) — same convention as stanceMult/combatPressureMult.
		const bool powerArmorActive = simPowerArmor ? true : (anySim ? false : SpecialScaling::IsInPowerArmor());
		const float powerArmorMult = powerArmorActive ? (1.0f - kPowerArmorSwayBonusFrac) : 1.0f;

		const float amplitude = swayFactor * ComputeStrengthSwayMult(strLerp) * s_blendFactor * s_ampScale
		                       * speedPenalty * stanceMult * braceMult * sniperMult * combatPressureMult * powerArmorMult;

		const float maxSwayRoll  = MathUtils::DegToRad(kMaxSwayRollDeg);
		const float maxSwayPitch = MathUtils::DegToRad(kMaxSwayPitchDeg);
		const float maxSwayYaw   = MathUtils::DegToRad(kMaxSwayYawDeg);

		// 1. POSITION: Where is the gun pointing right now? Each axis driven by its own independent
		// phase — see the "three genuinely independent oscillators" comment above.
		s_currentRoll  = amplitude * maxSwayRoll  * std::sin(s_rollPhase);
		s_currentPitch = amplitude * maxSwayPitch * std::sin(s_pitchPhase);
		s_currentYaw   = amplitude * maxSwayYaw   * std::sin(s_yawPhase);

		// 2. Momentum (derivative): the instantaneous angular velocity (s_*Omega) from each axis's warped phase curve.
		s_rollVelocity  = amplitude * maxSwayRoll  * s_rollOmega  * std::cos(s_rollPhase);
		s_pitchVelocity = amplitude * maxSwayPitch * s_pitchOmega * std::cos(s_pitchPhase);

		a_outRotate = MathUtils::GetCameraRotationMatrix(s_currentRoll, s_currentPitch, s_currentYaw);

		// Pure rotation: no self-derived pivot translate, since InertiaUpdate/CameraHooks already orbit the node.
		// See ARCHITECTURE.md#FatigueOscillator.
		a_outTranslate = { 0.f, 0.f, 0.f };

#ifdef GUNSAREHEAVY_OVERLAY
		s_apRatio = apRatio;
		s_speedPenalty = speedPenalty;
		s_stanceMult = stanceMult;
		s_braceMult = braceMult;
		s_amplitude = amplitude;
		s_armCondition = armCond;
		s_floorWeightBonus = floorWeightBonus;
		s_floorArmCondBonus = floorArmCondBonus;
		s_effectiveSwayFloor = effectiveSwayFloor;
		s_combatPressureMult = combatPressureMult;
		s_powerArmorMult = powerArmorMult;
		s_sniperMult = sniperMult;
#endif
	}

	void Reset()
	{
		s_freqRoll = kFreqRoll + std::uniform_real_distribution<float>(-0.05f, 0.05f)(s_phaseRng);
		s_targetFreqRoll = s_freqRoll;
		s_timerFreqRoll = std::uniform_real_distribution<float>(4.0f, 8.0f)(s_phaseRng);

		s_freqPitch = kFreqPitch + std::uniform_real_distribution<float>(-0.05f, 0.05f)(s_phaseRng);
		s_targetFreqPitch = s_freqPitch;
		s_timerFreqPitch = std::uniform_real_distribution<float>(4.0f, 8.0f)(s_phaseRng);

		s_freqYaw = kFreqYaw + std::uniform_real_distribution<float>(-0.05f, 0.05f)(s_phaseRng);
		s_targetFreqYaw = s_freqYaw;
		s_timerFreqYaw = std::uniform_real_distribution<float>(4.0f, 8.0f)(s_phaseRng);

		const float rollPhase0  = s_phaseDist(s_phaseRng);
		const float pitchPhase0 = s_phaseDist(s_phaseRng);
		const float yawPhase0   = s_phaseDist(s_phaseRng);
		s_rollCycle  = std::fmod(rollPhase0  / 6.28318530718f, 1.0f);
		s_pitchCycle = std::fmod(pitchPhase0 / 6.28318530718f, 1.0f);
		s_yawCycle   = std::fmod(yawPhase0   / 6.28318530718f, 1.0f);
		s_rollPhase  = rollPhase0;
		s_pitchPhase = pitchPhase0;
		s_yawPhase   = yawPhase0;

		s_ampScale = std::uniform_real_distribution<float>(0.85f, 1.0f)(s_phaseRng);
		s_targetAmpScale = s_ampScale;
		s_timerAmp = std::uniform_real_distribution<float>(4.0f, 8.0f)(s_phaseRng);

		s_currentRoll = 0.f; s_currentPitch = 0.f; s_currentYaw = 0.f;
		s_rollVelocity = 0.f; s_pitchVelocity = 0.f;
		s_blendFactor = 0.f;
	}

	float GetCurrentRollVelocity()
	{
		// Normalize to [-amplitude, +amplitude] so kSwayInfluenceX/Z map directly to spring impulse units,
		// using a factor from the maximum possible frequency.
		if (!kEnabled) {
			return 0.f;
		}
		const float expectedPeakOmega = kFreqRoll * kBreathSpeedExhausted * 6.28318530718f * 1.5f; // x1.5 because curve derivative is steeper than linear
		const float kMaxRollVel = MathUtils::DegToRad(kMaxSwayRollDeg) * expectedPeakOmega;
		return (kMaxRollVel > 0.f) ? (s_rollVelocity / kMaxRollVel) : 0.f;
	}
	float GetCurrentPitchVelocity()
	{
		if (!kEnabled) {
			return 0.f;
		}
		const float expectedPeakOmega = kFreqPitch * kBreathSpeedExhausted * 6.28318530718f * 1.5f;
		const float kMaxPitchVel = MathUtils::DegToRad(kMaxSwayPitchDeg) * expectedPeakOmega;
		return (kMaxPitchVel > 0.f) ? (s_pitchVelocity / kMaxPitchVel) : 0.f;
	}

#ifdef GUNSAREHEAVY_OVERLAY
	DebugData GetDebugData()
	{
		return DebugData{
			.currentRoll = s_currentRoll,
			.currentPitch = s_currentPitch,
			.currentYaw = s_currentYaw,
			.rollVelocity = s_rollVelocity,
			.pitchVelocity = s_pitchVelocity,
			.rollCycle = s_rollCycle,
			.pitchCycle = s_pitchCycle,
			.yawCycle = s_yawCycle,
			.rollPhase = s_rollPhase,
			.pitchPhase = s_pitchPhase,
			.yawPhase = s_yawPhase,
			.freqRoll = s_freqRoll,
			.freqPitch = s_freqPitch,
			.freqYaw = s_freqYaw,
			.ampScale = s_ampScale,
			.blendFactor = s_blendFactor,
			.amplitude = s_amplitude,
			.inputApRatio = s_apRatio,
			.speedPenalty = s_speedPenalty,
			.stanceMult = s_stanceMult,
			.braceMult = s_braceMult,
			.armCondition = s_armCondition,
			.floorWeightBonus = s_floorWeightBonus,
			.floorArmCondBonus = s_floorArmCondBonus,
			.effectiveSwayFloor = s_effectiveSwayFloor,
			.combatPressureMult = s_combatPressureMult,
			.powerArmorMult = s_powerArmorMult,
			.sniperMult = s_sniperMult,
			.enabled = kEnabled
		};
	}
#endif
}
