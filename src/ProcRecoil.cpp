#include "pch.h"
#include "ProcRecoil.h"
#include "FatigueOscillator.h"
#include "FatigueSystem.h"
#include "InertiaUpdate.h"
#include "WeightScaling.h"
#include "MovementScaling.h"
#include "ProximityBrace.h"
#include "AttachmentScaling.h"
#include "SpecialScaling.h"
#include "Flinch.h"
#include <random>
#include <algorithm>

namespace
{
	using namespace ProcRecoil;  // tunables now live in ProcRecoil.h

	static float s_recoilAccumulation = 0.0f;
	static float s_sustainedTimer = 0.0f;

	constexpr float kSimShotsPerSecond = 10.0f; // kSimSustainedAuto's fire rate

	static std::mt19937 s_rng{ std::random_device{}() };
	static std::uniform_real_distribution<float> s_dist(-1.0f, 1.0f);

#ifdef GUNSAREHEAVY_OVERLAY
	static float s_lastYawImpulse = 0.f;
	static float s_lastPitchImpulse = 0.f;
	static float s_lastRecoilScale = 0.f;
	static ProcRecoil::ShotImpulse s_shotHistory[10]{};

	static float s_weightRecoilScale = 1.f;
	static float s_strRecoilMult = 1.f;
	static float s_speedRecoilPenalty = 1.f;
	static float s_stanceMult = 1.f;
	static float s_stabilityMult = 1.f;
	static float s_armCondMult = 1.f;
	static float s_combatPressureMult = 1.f;
	static float s_powerArmorMult = 1.f;
	static float s_fireModeMult = 1.f;
	static float s_braceMult = 1.f;
	static float s_controlScale = 1.f;
	static float s_accumFatigueMult = 1.f;
	static float s_accumStrMult = 1.f;
	static float s_accumCrouchMult = 1.f;
	static float s_accumPowerArmorMult = 1.f;
	static float s_accumRiseMult = 1.f;
	static float s_lastAccumScale = 1.f;
	static float s_attachmentImpulseScale = 1.f;
	static float s_attachmentAccumScale = 1.f;

	static float s_lastSwayYaw = 0.f;
	static float s_lastRngYaw = 0.f;
	static float s_lastSwayPitch = 0.f;
	static float s_lastRngPitch = 0.f;

	static float s_lastTransX = 0.f;
	static float s_lastTransZ = 0.f;
#endif

	struct Dir2 { float x = 0.f, y = 0.f; };

	Dir2 Normalized(float a_x, float a_y)
	{
		const float len = std::sqrt(a_x * a_x + a_y * a_y);
		return len > 1e-6f ? Dir2{ a_x / len, a_y / len } : Dir2{};
	}

	// Unit direction of a random draw. Never zero-length.
	Dir2 RandomDirection()
	{
		const Dir2 d = Normalized(s_dist(s_rng), s_dist(s_rng));
		return (d.x == 0.f && d.y == 0.f) ? Dir2{ 0.f, 1.f } : d;
	}

	// Blend of sway and random direction, renormalised so kick magnitude is independent of the mix; zero sway uses the
	// random direction. See ARCHITECTURE.md#ProcRecoil.
	Dir2 BlendDirection(const Dir2& a_sway, const Dir2& a_rng, float a_swayWeight, float a_rngWeight)
	{
		const Dir2 d = Normalized(a_sway.x * a_swayWeight + a_rng.x * a_rngWeight,
		                          a_sway.y * a_swayWeight + a_rng.y * a_rngWeight);
		return (d.x == 0.f && d.y == 0.f) ? a_rng : d; // exact cancellation
	}

	// Shared by real shots (Fire) and simulated ones (FireSimulated). Each scaling pool applies
	// ground-truth isolation — see ARCHITECTURE.md#ProcRecoil.
	void ApplyShot(bool a_isAutomatic)
	{
		const bool anyImpulseSim = kSimImpulseWeaponWeight || kSimImpulseArmArmorWeight || kSimImpulseFatigue ||
			kSimImpulseStr || kSimImpulseMove || kSimImpulseCrouch || kSimImpulsePowerArmor ||
			kSimImpulseArmCondition || kSimImpulseCombatPressure;

		const float weaponLerp   = kSimImpulseWeaponWeight   ? 1.0f : (anyImpulseSim ? 0.0f : WeightScaling::GetWeaponWeightLerp());
		const float armLerp      = kSimImpulseArmArmorWeight ? 1.0f : (anyImpulseSim ? 0.0f : WeightScaling::GetArmArmorWeightLerp());
		const float strLerp      = kSimImpulseStr            ? 1.0f : (anyImpulseSim ? 0.0f : SpecialScaling::GetStrengthLerp());
		const float speedRatio   = kSimImpulseMove           ? 1.0f : (anyImpulseSim ? 0.0f : MovementScaling::GetCurrentSpeed() / MovementScaling::GetRefSpeed());
		const float crouchBlend  = kSimImpulseCrouch         ? 1.0f : (anyImpulseSim ? 0.0f : MovementScaling::GetCrouchBlend());
		const float apRatio      = kSimImpulseFatigue        ? 0.0f : (anyImpulseSim ? 1.0f : FatigueSystem::GetAPRatio());
		const float armCond      = kSimImpulseArmCondition   ? 0.0f : (anyImpulseSim ? 1.0f : FatigueSystem::GetArmConditionFactor());
		const float pressure     = kSimImpulseCombatPressure ? 1.0f : (anyImpulseSim ? 0.0f : Flinch::GetCombatPressure());
		const bool  inPowerArmor = kSimImpulsePowerArmor     || (!anyImpulseSim && SpecialScaling::IsInPowerArmor());

		// Local terms, same architecture as every other factor in this section — a frac applied
		// directly to a raw lerp, no shared "provider" function. See ARCHITECTURE.md#ProcRecoil.
		const float weaponWeightMult = 1.0f + kWeaponWeightRecoilPenaltyFrac * weaponLerp;
		const float armArmorWeightMult = 1.0f + kArmArmorWeightRecoilPenaltyFrac * armLerp;
		const float strMult = 1.0f - kStrRecoilBonusFrac * strLerp;
		const float weightRecoilScale = weaponWeightMult * armArmorWeightMult * strMult;

		const float speedRecoilPenalty = 1.0f + speedRatio * kRecoilSpeedPenaltyFrac;
		const float stanceMult = 1.0f - kCrouchRecoilBonusFrac * crouchBlend;
		const float stabilityMult = 1.0f + (1.0f - apRatio) * kFatigueRecoilPenaltyFrac;
		const float armCondMult = 1.0f + (1.0f - armCond) * kArmConditionRecoilPenaltyFrac;
		const float combatPressureMult = 1.0f + pressure * kCombatPressureRecoilPenaltyFrac;
		const float powerArmorMult = inPowerArmor ? (1.0f - kPowerArmorRecoilBonusFrac) : 1.0f;
		const float braceMult = anyImpulseSim ? 1.0f : 1.0f - ProximityBrace::GetStabilityBuff(ProximityBrace::SystemType::kRecoil);
		const float attachmentImpulseScale = anyImpulseSim ? 1.0f : AttachmentScaling::GetRecoilImpulseScale();

		// Feeds final recoil magnitude only — NOT accumRiseMult (a deliberately narrower factor set below).
		const float controlScale = weightRecoilScale * speedRecoilPenalty * stanceMult * stabilityMult * armCondMult
		                          * combatPressureMult * powerArmorMult * braceMult * attachmentImpulseScale;

		const bool anyAccumSim = kSimAccumFatigue || kSimAccumStr || kSimAccumCrouch || kSimAccumPowerArmor;
		const float attachmentAccumScale = anyAccumSim ? 1.0f : AttachmentScaling::GetRecoilAccumScale();

		// Auto weapons accumulate over the burst; semi-auto uses flat kSemiAutoRecoilScale. Narrower
		// factor set than controlScale — see ARCHITECTURE.md#ProcRecoil.
		float accumMult = 1.0f;
		if (a_isAutomatic) {
			const float fatigueFactor  = kSimAccumFatigue    ? 0.0f : (anyAccumSim ? 1.0f : FatigueSystem::GetControlFactor());
			const float accumStrLerp   = kSimAccumStr        ? 1.0f : (anyAccumSim ? 0.0f : SpecialScaling::GetStrengthLerp());
			const float accumCrouch    = kSimAccumCrouch     ? 1.0f : (anyAccumSim ? 0.0f : MovementScaling::GetCrouchBlend());
			const bool  accumInPA      = kSimAccumPowerArmor || (!anyAccumSim && SpecialScaling::IsInPowerArmor());

			const float accumFatigueMult = 1.0f + kRecoilAccum_FatiguePenaltyFrac * (1.0f - fatigueFactor);
			const float accumStrMult = 1.0f - kRecoilAccum_StrBonusFrac * accumStrLerp;
			const float accumCrouchMult = 1.0f - kRecoilAccum_CrouchBonusFrac * accumCrouch;
			const float accumPowerArmorMult = accumInPA ? (1.0f - kRecoilAccum_PowerArmorBonusFrac) : 1.0f;
			const float accumRiseMult = accumFatigueMult * accumStrMult * accumCrouchMult * accumPowerArmorMult;

			// Clamped both ways: pow(accumulation, curveExp) below is NaN for a negative base.
			s_recoilAccumulation = std::clamp(s_recoilAccumulation + kRecoilAccumRisePerShot * accumRiseMult * attachmentAccumScale, 0.0f, 1.0f);
			if (kSimAccumulation) {
				s_recoilAccumulation = std::clamp(kSimAccumulationLevel.value, 0.0f, 1.0f);
			}
			accumMult = kRecoilAccumMinScale + (1.0f - kRecoilAccumMinScale) * std::pow(s_recoilAccumulation, kRecoilAccumCurveExp);
#ifdef GUNSAREHEAVY_OVERLAY
			s_accumFatigueMult = accumFatigueMult;
			s_accumStrMult = accumStrMult;
			s_accumCrouchMult = accumCrouchMult;
			s_accumPowerArmorMult = accumPowerArmorMult;
			s_accumRiseMult = accumRiseMult;
			s_lastAccumScale = accumRiseMult;
#endif
		}
		const float fireModeMult = a_isAutomatic ? accumMult : kSemiAutoRecoilScale;
		const float recoilScale = controlScale * fireModeMult;

		// Sway contributes only its DIRECTION (yaw <- sway pitch velocity, pitch <- sway roll velocity),
		// never its amplitude, so fatigue-driven sway size can't change the kick.
		const Dir2 swayDir = Normalized(FatigueOscillator::GetCurrentPitchVelocity(), FatigueOscillator::GetCurrentRollVelocity());

		const Dir2 rngDir = RandomDirection();
		const Dir2 kickDir = BlendDirection(swayDir, rngDir, kSwayInfluence, kRecoilVariance);
		const float yawImpulse   = kMaxKickYaw   * kickDir.x;
		const float pitchImpulse = kMaxKickPitch * kickDir.y;

		// Automatic-only; independent random draw so translation isn't locked to the rotation impulse.
		float transX = 0.f, transZ = 0.f;
		if (a_isAutomatic) {
			const Dir2 transDir = BlendDirection(swayDir, RandomDirection(), kSwayInfluence, kRecoilVariance);
			transX = kMaxKickTransX * transDir.x;
			transZ = kMaxKickTransZ * transDir.y;
		}

#ifdef GUNSAREHEAVY_OVERLAY
		s_lastYawImpulse = yawImpulse;
		s_lastPitchImpulse = pitchImpulse;
		s_lastTransX = transX;
		s_lastTransZ = transZ;
		s_lastRecoilScale = recoilScale;

		s_weightRecoilScale = weightRecoilScale;
		s_strRecoilMult = strMult;
		s_speedRecoilPenalty = speedRecoilPenalty;
		s_stanceMult = stanceMult;
		s_stabilityMult = stabilityMult;
		s_armCondMult = armCondMult;
		s_combatPressureMult = combatPressureMult;
		s_powerArmorMult = powerArmorMult;
		s_fireModeMult = fireModeMult;
		s_braceMult = braceMult;
		s_controlScale = controlScale;
		s_attachmentImpulseScale = attachmentImpulseScale;
		s_attachmentAccumScale = attachmentAccumScale;

		s_lastSwayYaw = swayDir.x * kSwayInfluence;
		s_lastRngYaw = rngDir.x * kRecoilVariance;
		s_lastSwayPitch = swayDir.y * kSwayInfluence;
		s_lastRngPitch = rngDir.y * kRecoilVariance;

		for (int i = 9; i > 0; --i) {
			s_shotHistory[i] = s_shotHistory[i - 1];
		}
		s_shotHistory[0] = { yawImpulse * recoilScale, pitchImpulse * recoilScale };
#endif

		// Every shot regardless of fire mode. Convention matches kFlinch_Rot/kExplosion_Rot: x=Pitch, y=Yaw, z=Roll (unused).
		InertiaUpdate::ApplyImpulse(
			pitchImpulse * recoilScale,
			yawImpulse * recoilScale,
			0.f,
			InertiaUpdate::SpringType::kRecoil_Rot
		);

		if (a_isAutomatic) {
			InertiaUpdate::ApplyImpulse(
				transX * recoilScale,
				0.f,
				transZ * recoilScale,
				InertiaUpdate::SpringType::kRecoil_Trans
			);
		}
	}

	bool IsEquippedWeaponAutomatic()
	{
		if (auto* weapData = AttachmentScaling::GetEquippedWeaponData()) {
			return (weapData->flags & 0x00008000) != 0; // kAutomatic
		}
		return false;
	}
}

namespace ProcRecoil
{
	// Rotation and translation channels share the same spring tuning; only impulse magnitude/gating differ.
	void ApplyRecoilSpringParams()
	{
		InertiaUpdate::SpringParams params;
		params.stiffness = kRecoilStiffness;
		params.dampingMult = kRecoilDamping;
		params.maxOffset = kRecoilMaxOffset;
		params.maxSpeed = kRecoilMaxSpeed;

		InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kRecoil_Rot, params);
		InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kRecoil_Trans, params);
	}

	// Direct .value writes (not setNumeric) so the sibling's own onChanged doesn't re-fire.
	void SyncRandomnessToSway()
	{
		kRecoilVariance.value = 1.0f - kSwayInfluence.value;
	}

	void SyncSwayToRandomness()
	{
		kSwayInfluence.value = 1.0f - kRecoilVariance.value;
	}

	void ResetAccumulation()
	{
		s_recoilAccumulation = 0.0f;
	}

	void Install()
	{
		ApplyRecoilSpringParams();
		F4SE::log::info("ProcRecoil::Install - ready");
	}

	StiffnessMults GetStiffnessMults()
	{
		using namespace MathUtils;

		const bool anySim = kSimStiffWeaponWeight || kSimStiffArmArmorWeight || kSimStiffFatigue || kSimStiffStr ||
			kSimStiffMove || kSimStiffCrouch || kSimStiffPowerArmor || kSimStiffArmCondition || kSimStiffCombatPressure;

		const float weaponLerp     = kSimStiffWeaponWeight   ? 1.0f : (anySim ? 0.0f : WeightScaling::GetWeaponWeightLerp());
		const float armLerp        = kSimStiffArmArmorWeight ? 1.0f : (anySim ? 0.0f : WeightScaling::GetArmArmorWeightLerp());
		const float strLerp        = kSimStiffStr            ? 1.0f : (anySim ? 0.0f : SpecialScaling::GetStrengthLerp());
		const float fatigueFactor  = kSimStiffFatigue        ? 0.0f : (anySim ? 1.0f : FatigueSystem::GetControlFactor());
		const float armCond        = kSimStiffArmCondition   ? 0.0f : (anySim ? 1.0f : FatigueSystem::GetArmConditionFactor());
		const float speedFactor    = kSimStiffMove           ? 1.0f : (anySim ? 0.0f : MovementScaling::GetSpeedFactor());
		const float crouchBlend    = kSimStiffCrouch         ? 1.0f : (anySim ? 0.0f : MovementScaling::GetCrouchBlend());
		const float combatPressure = kSimStiffCombatPressure ? 1.0f : (anySim ? 0.0f : Flinch::GetCombatPressure());
		const bool  inPowerArmor   = kSimStiffPowerArmor     || (!anySim && SpecialScaling::IsInPowerArmor());

		StiffnessMults m;
		m.weight = (1.0f - kRecoil_WeightPenaltyFrac * std::pow(weaponLerp, kWeaponWeightCurveExp))
		         * Lerp(1.0f, 1.0f - kRecoil_ArmArmorWeightPenaltyFrac, armLerp);
		m.stat = 1.0f + kRecoil_StrBonusFrac * strLerp;
		m.fatigue = 1.0f - kRecoil_FatiguePenaltyFrac * (1.0f - fatigueFactor);
		m.cond = 1.0f - kRecoil_ArmConditionPenaltyFrac * (1.0f - armCond);
		m.move = LinearPenaltyKMult(speedFactor, kRecoil_MovePenaltyFrac);
		m.crouch = 1.0f + kRecoil_CrouchBonusFrac * crouchBlend;
		m.combatPressure = LinearPenaltyKMult(combatPressure, kRecoil_CombatPressurePenaltyFrac);
		m.powerArmor = inPowerArmor ? (1.0f + kRecoil_PowerArmorBonusFrac) : 1.0f;
		return m;
	}

	void Tick(float a_dt)
	{
		if (kSimAccumulation) {
			s_recoilAccumulation = std::clamp(kSimAccumulationLevel.value, 0.0f, 1.0f);
		} else if (s_recoilAccumulation > 0.0f) {
			s_recoilAccumulation = std::max(0.0f, s_recoilAccumulation - kRecoilAccumDecayRate * a_dt);
		}

		// Proximity Brace's Simulate Recoil toggles also fire sustained shots, to show the buff live.
		if (kEnabled && (kSimSustainedAuto || ProximityBrace::IsSystemSimulated(ProximityBrace::SystemType::kRecoil))) {
			s_sustainedTimer += a_dt;
			constexpr float interval = 1.0f / kSimShotsPerSecond;
			if (s_sustainedTimer >= interval) {
				s_sustainedTimer = std::fmod(s_sustainedTimer, interval);
				ApplyShot(true);
			}
		} else {
			s_sustainedTimer = 0.0f;
		}
	}

	void Fire()
	{
		if (!kEnabled) return;
		ApplyShot(IsEquippedWeaponAutomatic());
	}

	void FireSimulated(bool a_automatic)
	{
		if (!kEnabled) return;
		ApplyShot(a_automatic);
	}

#ifdef GUNSAREHEAVY_OVERLAY
	DebugData GetDebugData()
	{
		DebugData dd{
			.recoilAccumulation = s_recoilAccumulation,
			.isAutomatic = IsEquippedWeaponAutomatic(),

			.accumRise = kRecoilAccumRisePerShot,
			.accumDecay = kRecoilAccumDecayRate,
			.accumMinScale = kRecoilAccumMinScale,
			.accumCurve = kRecoilAccumCurveExp,
			.semiAutoRecoilScale = kSemiAutoRecoilScale,

			.accumFatigueMult = s_accumFatigueMult,
			.accumStrMult = s_accumStrMult,
			.accumCrouchMult = s_accumCrouchMult,
			.accumPowerArmorMult = s_accumPowerArmorMult,
			.accumRiseMult = s_accumRiseMult,

			.lastAccumScale = s_lastAccumScale,

			.lastYawImpulse = s_lastYawImpulse,
			.lastPitchImpulse = s_lastPitchImpulse,
			.lastTransX = s_lastTransX,
			.lastTransZ = s_lastTransZ,
			.lastRecoilScale = s_lastRecoilScale,

			.weightRecoilScale = s_weightRecoilScale,
			.strRecoilMult = s_strRecoilMult,
			.speedRecoilPenalty = s_speedRecoilPenalty,
			.stanceMult = s_stanceMult,
			.stabilityMult = s_stabilityMult,
			.armCondMult = s_armCondMult,
			.combatPressureMult = s_combatPressureMult,
			.powerArmorMult = s_powerArmorMult,
			.fireModeMult = s_fireModeMult,
			.braceMult = s_braceMult,
			.controlScale = s_controlScale,
			.attachmentImpulseScale = s_attachmentImpulseScale,
			.attachmentAccumScale = s_attachmentAccumScale,

			.lastSwayYaw = s_lastSwayYaw,
			.lastRngYaw = s_lastRngYaw,
			.lastSwayPitch = s_lastSwayPitch,
			.lastRngPitch = s_lastRngPitch,

			.maxKickYaw = kMaxKickYaw,
			.maxKickPitch = kMaxKickPitch,
			.maxKickTransX = kMaxKickTransX,
			.maxKickTransZ = kMaxKickTransZ,
			.swayInfluence = kSwayInfluence,
			.recoilVariance = kRecoilVariance,
			.fatiguePenaltyFrac = kFatigueRecoilPenaltyFrac,
			.armConditionPenaltyFrac = kArmConditionRecoilPenaltyFrac
		};
		std::copy(std::begin(s_shotHistory), std::end(s_shotHistory), std::begin(dd.shotHistory));
		return dd;
	}
#endif
}
