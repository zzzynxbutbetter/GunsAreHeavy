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

	static constexpr float kMaxSwayRoll  = MathUtils::DegToRad(kMaxSwayRollDeg);
	static constexpr float kMaxSwayPitch = MathUtils::DegToRad(kMaxSwayPitchDeg);
	static constexpr float kMaxSwayYaw   = MathUtils::DegToRad(kMaxSwayYawDeg);

	inline float StrengthSwayFactor() { return FatigueOscillator::GetStrengthSwayMult(); }
	inline float EnduranceCurveModifier() { return SpecialScaling::GetFatigueCurveModifier(); }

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

	// Drift/Variation State (Decoupled)
	static float s_freq1{ kFreqPrimary };
	static float s_targetFreq1{ kFreqPrimary };
	static float s_timerFreq1{ 0.f };

	static float s_freq2{ kFreqSecond };
	static float s_targetFreq2{ kFreqSecond };
	static float s_timerFreq2{ 0.f };
	
	// Master Breathing Cycles (Decoupled for Lissajous effect)
	static float s_breathingCycle1{ 0.f };
	static float s_breathingCycle2{ 0.f };
	static float s_effectivePhase1{ 0.f };
	static float s_effectivePhase2{ kPhaseOffset };
	
	// Derived angular velocities (for momentum tracking)
	static float s_omega1{ 0.f };
	static float s_omega2{ 0.f };
	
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
	static float s_stability{ 0.f };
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

	// Non-linear mapping for the breathing cycle.
	// Input: t in [0, 1] representing the cycle progress.
	// Input: apRatio in [0, 1] representing current AP (1 = full).
	// Output: warped phase angle [0, 2pi].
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
		
		// Map apRatio [0, 1] to a blend factor. 
		// At apRatio=1 (calm), we want the full warped curve.
		// At apRatio=0 (exhausted), we want more of the linear curve to minimize pauses.
		const float finalT = MathUtils::Lerp(linearT, warpedT, apRatio);

		return finalT * 6.28318530718f;
	}

	void UpdateDrift(float a_dt)
	{
		// Slower variation rate to eliminate visible pulsing: 0.25 (reduced from 1.0)
		const float lerpAlpha = std::min(1.0f, a_dt * 0.25f);

		// Independent Freq 1 Drift
		s_timerFreq1 -= a_dt;
		if (s_timerFreq1 <= 0.f) {
			s_timerFreq1 = std::uniform_real_distribution<float>(2.0f, 6.0f)(s_phaseRng);
			s_targetFreq1 = kFreqPrimary + std::uniform_real_distribution<float>(-0.05f, 0.05f)(s_phaseRng);
		}
		s_freq1 += (s_targetFreq1 - s_freq1) * lerpAlpha;

		// Independent Freq 2 Drift
		s_timerFreq2 -= a_dt;
		if (s_timerFreq2 <= 0.f) {
			s_timerFreq2 = std::uniform_real_distribution<float>(2.0f, 6.0f)(s_phaseRng);
			s_targetFreq2 = kFreqSecond + std::uniform_real_distribution<float>(-0.05f, 0.05f)(s_phaseRng);
		}
		s_freq2 += (s_targetFreq2 - s_freq2) * lerpAlpha;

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
	// STR-based sway magnitude reduction (formerly SpecialScaling::GetSwayMagnitudeMult).
	float GetStrengthSwayMult()
	{
		return (std::max)(SharedTuning::kStatMinMultFloor, 1.0f - kStrSwayBonusFrac_Max * SpecialScaling::GetStrengthLerp());
	}

	void Install()
	{
		s_freq1 = kFreqPrimary; s_targetFreq1 = kFreqPrimary; s_timerFreq1 = 0.f;
		s_freq2 = kFreqSecond; s_targetFreq2 = kFreqSecond; s_timerFreq2 = 0.f;
		
		s_breathingCycle1 = 0.f;
		s_breathingCycle2 = 0.f;
		s_effectivePhase1 = 0.f;
		s_effectivePhase2 = kPhaseOffset;
		s_omega1 = 0.f; s_omega2 = 0.f;
		
		s_ampScale = 1.0f; s_targetAmpScale = 1.0f; s_timerAmp = 0.f;

		s_currentRoll = 0.f; s_currentPitch = 0.f; s_currentYaw = 0.f;
		s_rollVelocity = 0.f; s_pitchVelocity = 0.f;
		s_blendFactor = 0.f;

#ifdef GUNSAREHEAVY_OVERLAY
		s_apRatio = 0.f;
		s_stability = 0.f;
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

		// Ramps the oscillator's magnitude in over kBlendInSpeed rather than stepping it, so
		// ADS<->hipfire transitions don't snap between magnitudes — see ARCHITECTURE.md Known Gaps.
		s_blendFactor = std::min(1.0f, s_blendFactor + (a_dt * kBlendInSpeed));

		const float apRatio = FatigueSystem::GetAPRatio();

		// Calculate current overall speed multiplier based on AP
		const float speedMult = MathUtils::Lerp(kBreathSpeedExhausted, kBreathSpeedCalm, apRatio);

		// Advance independent cycle times to generate Lissajous patterns
		s_breathingCycle1 = std::fmod(s_breathingCycle1 + (s_freq1 * speedMult) * a_dt, 1.0f);
		s_breathingCycle2 = std::fmod(s_breathingCycle2 + (s_freq2 * speedMult) * a_dt, 1.0f);

		// Cache previous phases to calculate angular velocity
		const float prevPhase1 = s_effectivePhase1;
		const float prevPhase2 = s_effectivePhase2;

		// Get warped effective phases
		s_effectivePhase1 = GetBreathingPhase(s_breathingCycle1, apRatio);
		// Secondary axis uses its own decoupled cycle, plus the phase offset
		s_effectivePhase2 = GetBreathingPhase(std::fmod(s_breathingCycle2 + (kPhaseOffset / 6.28318530718f), 1.0f), apRatio);

		// Calculate approximate angular velocity (omega) for momentum tracking.
		// Handle phase wrapping across the 2pi boundary.
		constexpr float kTwoPi = 6.28318530718f;
		
		float deltaPhase1 = s_effectivePhase1 - prevPhase1;
		if (deltaPhase1 < -kTwoPi * 0.5f) deltaPhase1 += kTwoPi;
		s_omega1 = (a_dt > 0.f) ? (deltaPhase1 / a_dt) : 0.f;

		float deltaPhase2 = s_effectivePhase2 - prevPhase2;
		if (deltaPhase2 < -kTwoPi * 0.5f) deltaPhase2 += kTwoPi;
		s_omega2 = (a_dt > 0.f) ? (deltaPhase2 / a_dt) : 0.f;

		// Heavier weapon/arm-armor and worse arm condition raise the sway FLOOR (the minimum sway
		// even at full stability) rather than scaling amplitude directly — see kFloorWeaponWeightPenaltyFrac/
		// kFloorArmArmorWeightPenaltyFrac/kFloorArmConditionPenaltyFrac comments.
		const float armCond = FatigueSystem::GetArmConditionFactor();
		const float weaponLerp = WeightScaling::GetWeaponWeightLerp();
		const float armLerp    = WeightScaling::GetArmArmorWeightLerp();

		const float floorWeightBonus  = kFloorWeaponWeightPenaltyFrac * weaponLerp + kFloorArmArmorWeightPenaltyFrac * armLerp;
		const float floorArmCondBonus = kFloorArmConditionPenaltyFrac * (1.0f - armCond);
		const float effectiveSwayFloor = std::clamp(kSwayFloor + floorWeightBonus + floorArmCondBonus, 0.0f, 1.0f);

		// Centralized stability factor [1.0 = stable, 0.0 = shaking]
		const float stability = FatigueSystem::GetStabilityFactor();
		const float swayFactor = effectiveSwayFloor + ((1.0f - effectiveSwayFloor) * (1.0f - stability));

		// Movement-based sway scaling: sway increases with speed.
		const float speed = MovementScaling::GetSmoothedSpeed();
		const float speedRef = MovementScaling::GetRefSpeed();
		// More sway at speed is worse for aim, so this is a Penalty even though it increases the mult.
		// Final Mult = 1.0 + (Speed / kRefSpeed) * PenaltyFrac
		const float speedPenalty = 1.0f + (speed / speedRef) * FatigueOscillator::kSwaySpeedPenaltyFrac;

		// Stance-based reduction: crouching significantly reduces sway (a Bonus — less sway is better).
		const float stanceMult = 1.0f - FatigueOscillator::kCrouchSwayBonusFrac * MovementScaling::GetCrouchBlend();

		const float braceMult = 1.0f - ProximityBrace::GetStabilityBuff(ProximityBrace::SystemType::kSway);
		const float sniperMult = SniperStabilityMult();

		// Combat pressure: amplitude bonus (less sway) — "distracted by combat," same full-suppression
		// convention as AdrenalineJitter/WetShiver.
		const float combatPressureMult = 1.0f - kCombatPressureSuppressionFrac_Max * Flinch::GetCombatPressure();

		// Power armor: amplitude bonus (less sway) — same convention as stanceMult/combatPressureMult.
		const float powerArmorMult = SpecialScaling::IsInPowerArmor() ? (1.0f - kPowerArmorSwayBonusFrac) : 1.0f;

		const float amplitude = swayFactor * StrengthSwayFactor() * s_blendFactor * s_ampScale
		                       * speedPenalty * stanceMult * braceMult * sniperMult * combatPressureMult * powerArmorMult;

		// 1. POSITION: Where is the gun pointing right now?
		s_currentRoll = amplitude * kMaxSwayRoll * std::sin(s_effectivePhase1);
		s_currentPitch   = amplitude * kMaxSwayPitch * std::sin(s_effectivePhase2);
		s_currentYaw  = amplitude * kMaxSwayYaw * std::cos(s_effectivePhase1);

		// 2. MOMENTUM (The Derivative): How fast is the gun moving right now?
		// We use the instantaneous angular velocity (s_omega) derived from the warped phase curve.
		s_rollVelocity = amplitude * kMaxSwayRoll * s_omega1 * std::cos(s_effectivePhase1);
		s_pitchVelocity   = amplitude * kMaxSwayPitch * s_omega2 * std::cos(s_effectivePhase2);

		a_outRotate = MathUtils::GetCameraRotationMatrix(s_currentRoll, s_currentPitch, s_currentYaw);

		const RE::NiPoint3 pivot(0.f, 25.f, -8.f);
		const RE::NiPoint3 rotatedPivot = MathUtils::MatVecMul(a_outRotate, pivot);

		a_outTranslate.x = pivot.x - rotatedPivot.x;
		a_outTranslate.y = pivot.y - rotatedPivot.y;
		a_outTranslate.z = pivot.z - rotatedPivot.z;

#ifdef GUNSAREHEAVY_OVERLAY
		s_apRatio = apRatio;
		s_stability = stability;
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
		s_freq1 = kFreqPrimary + std::uniform_real_distribution<float>(-0.05f, 0.05f)(s_phaseRng);
		s_targetFreq1 = s_freq1;
		s_timerFreq1 = std::uniform_real_distribution<float>(4.0f, 8.0f)(s_phaseRng);

		s_freq2 = kFreqSecond + std::uniform_real_distribution<float>(-0.05f, 0.05f)(s_phaseRng);
		s_targetFreq2 = s_freq2;
		s_timerFreq2 = std::uniform_real_distribution<float>(4.0f, 8.0f)(s_phaseRng);

		const float phase1 = s_phaseDist(s_phaseRng);
		const float phase2 = s_phaseDist(s_phaseRng);
		s_breathingCycle1 = std::fmod(phase1 / 6.28318530718f, 1.0f);
		s_breathingCycle2 = std::fmod(phase2 / 6.28318530718f, 1.0f);
		s_effectivePhase1 = phase1;
		s_effectivePhase2 = phase2;

		s_ampScale = std::uniform_real_distribution<float>(0.85f, 1.0f)(s_phaseRng);
		s_targetAmpScale = s_ampScale;
		s_timerAmp = std::uniform_real_distribution<float>(4.0f, 8.0f)(s_phaseRng);

		s_currentRoll = 0.f; s_currentPitch = 0.f; s_currentYaw = 0.f;
		s_rollVelocity = 0.f; s_pitchVelocity = 0.f;
		s_blendFactor = 0.f;
	}

	float GetCurrentRollVelocity()
	{
		// Normalize to [-amplitude, +amplitude] so kSwayInfluenceX/Z map directly
		// to spring impulse units.
		// A safe normalization factor based on the max possible frequency:
		if (!kEnabled) {
			return 0.f;
		}
		const float expectedPeakOmega = kFreqPrimary * kBreathSpeedExhausted * 6.28318530718f * 1.5f; // x1.5 because curve derivative is steeper than linear
		const float kMaxRollVel = kMaxSwayRoll * expectedPeakOmega;
		return (kMaxRollVel > 0.f) ? (s_rollVelocity / kMaxRollVel) : 0.f;
	}
	float GetCurrentPitchVelocity()
	{
		if (!kEnabled) {
			return 0.f;
		}
		const float expectedPeakOmega = kFreqSecond * kBreathSpeedExhausted * 6.28318530718f * 1.5f;
		const float kMaxPitchVel = kMaxSwayPitch * expectedPeakOmega;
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
			.breathingCycle1 = s_breathingCycle1,
			.breathingCycle2 = s_breathingCycle2,
			.effectivePhase1 = s_effectivePhase1,
			.effectivePhase2 = s_effectivePhase2,
			.freq1 = s_freq1,
			.freq2 = s_freq2,
			.ampScale = s_ampScale,
			.blendFactor = s_blendFactor,
			.amplitude = s_amplitude,
			.inputApRatio = s_apRatio,
			.inputStability = s_stability,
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