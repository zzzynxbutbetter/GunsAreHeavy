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
	using namespace ProcRecoil;  // tuning constants now live in ProcRecoil.h

	static float s_recoilAccumulation = 0.0f;

	static std::mt19937 s_rng{ std::random_device{}() };
	static std::uniform_real_distribution<float> s_dist(-1.0f, 1.0f);

#ifdef GUNSAREHEAVY_OVERLAY
	static float s_lastYawImpulse = 0.f;
	static float s_lastPitchImpulse = 0.f;
	static float s_lastRecoilScale = 0.f;
	static ProcRecoil::ShotImpulse s_shotHistory[10]{};

	static float s_weightRecoilScale = 1.f;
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
}

namespace ProcRecoil
{
	void Install()
	{
		// Rotation and translation channels share the same spring tuning; only impulse magnitude/gating differ.
		InertiaUpdate::SpringParams params;
		params.stiffness = kRecoilStiffness;
		params.dampingMult = kRecoilDamping;
		params.maxOffset = kRecoilMaxOffset;
		params.maxSpeed = kRecoilMaxSpeed;

		InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kRecoil_Rot, params);
		InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kRecoil_Trans, params);
		F4SE::log::info("ProcRecoil::Install - ready");
	}

	void Tick(float a_dt)
	{
		if (s_recoilAccumulation > 0.0f)
			s_recoilAccumulation = std::max(0.0f, s_recoilAccumulation - kRecoilAccumDecayRate * a_dt);
	}

	void Fire()
	{
		if (!kEnabled) return;

		const float weightRecoilScale = WeightScaling::GetImpulseScale(); // includes Strength/SPECIAL bonuses

		const float speed = MovementScaling::GetCurrentSpeed();
		const float speedRef = MovementScaling::GetRefSpeed();
		const float speedRecoilPenalty = 1.0f + (speed / speedRef) * kRecoilSpeedPenaltyFrac;

		const float stanceMult = 1.0f - kCrouchRecoilBonusFrac * MovementScaling::GetCrouchBlend();
		const float stabilityMult = 1.0f + (1.0f - FatigueSystem::GetStabilityFactor()) * kFatigueRecoilPenaltyFrac;
		const float armCondMult = 1.0f + (1.0f - FatigueSystem::GetArmConditionFactor()) * kArmConditionRecoilPenaltyFrac;
		const float combatPressureMult = 1.0f + Flinch::GetCombatPressure() * kCombatPressureRecoilPenaltyFrac;
		const float powerArmorMult = SpecialScaling::IsInPowerArmor() ? (1.0f - kPowerArmorRecoilBonusFrac) : 1.0f;
		const float braceMult = 1.0f - ProximityBrace::GetStabilityBuff(ProximityBrace::SystemType::kRecoil);

		// Feeds final recoil magnitude only — NOT accumRiseMult (a deliberately narrower factor set below).
		const float controlScale = weightRecoilScale * speedRecoilPenalty * stanceMult * stabilityMult * armCondMult
		                          * combatPressureMult * powerArmorMult * braceMult * AttachmentScaling::GetRecoilImpulseScale();

		bool isAutomatic = false;
		auto* player = RE::PlayerCharacter::GetSingleton();

		if (player && player->currentProcess && player->currentProcess->middleHigh) {
			for (const auto& equip : player->currentProcess->middleHigh->equippedItems) {
				if (equip.item.object && equip.item.object->IsWeapon()) {
					auto* weapon = static_cast<RE::TESObjectWEAP*>(equip.item.object);
					auto* weapData = static_cast<RE::TESObjectWEAP::InstanceData*>(equip.item.instanceData.get());
					if (!weapData) {
						weapData = &weapon->weaponData; // Fallback for base forms with no instance data
					}

					if (weapData) {
						isAutomatic = (weapData->flags & 0x00008000) != 0; // kAutomatic
					}
					break;
				}
			}
		}

		// Auto weapons accumulate over the burst; semi-auto uses flat kSemiAutoRecoilScale. Narrower
		// factor set than controlScale — see ARCHITECTURE.md#ProcRecoil.
		float accumMult = 1.0f;
		if (isAutomatic) {
			const float accumFatigueMult = 1.0f + kRecoilAccum_FatiguePenaltyFrac * (1.0f - FatigueSystem::GetControlFactor());
			const float accumStrMult = 1.0f - kRecoilAccum_StrBonusFrac * SpecialScaling::GetStrengthLerp();
			const float accumCrouchMult = 1.0f - kRecoilAccum_CrouchBonusFrac * MovementScaling::GetCrouchBlend();
			const float accumPowerArmorMult = SpecialScaling::IsInPowerArmor() ? (1.0f - kRecoilAccum_PowerArmorBonusFrac) : 1.0f;
			const float accumRiseMult = accumFatigueMult * accumStrMult * accumCrouchMult * accumPowerArmorMult;

			s_recoilAccumulation = std::min(1.0f, s_recoilAccumulation + kRecoilAccumRisePerShot * accumRiseMult * AttachmentScaling::GetRecoilAccumScale());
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
		const float fireModeMult = isAutomatic ? accumMult : kSemiAutoRecoilScale;
		const float recoilScale = controlScale * fireModeMult;

		const float swayRoll = FatigueOscillator::GetCurrentRollVelocity();  // normalised ∈ [-amplitude, +amplitude]
		const float swayPitch = FatigueOscillator::GetCurrentPitchVelocity();

		// Each kick component = max * (sway_fraction + rng_fraction).
		const float rngValYaw = s_dist(s_rng);
		const float rngValPitch = s_dist(s_rng);
		const float yawImpulse   = kMaxKickYaw   * (swayPitch * kSwayInfluence + rngValYaw * kRecoilVariance);
		const float pitchImpulse = kMaxKickPitch * (swayRoll  * kSwayInfluence + rngValPitch * kRecoilVariance);

		// Automatic-only; independent RNG draws so translation isn't locked to the rotation impulse.
		float transX = 0.f, transZ = 0.f;
		if (isAutomatic) {
			const float rngValTransX = s_dist(s_rng);
			const float rngValTransZ = s_dist(s_rng);
			transX = kMaxKickTransX * (swayPitch * kSwayInfluence + rngValTransX * kRecoilVariance);
			transZ = kMaxKickTransZ * (swayRoll  * kSwayInfluence + rngValTransZ * kRecoilVariance);
		}

#ifdef GUNSAREHEAVY_OVERLAY
		s_lastYawImpulse = yawImpulse;
		s_lastPitchImpulse = pitchImpulse;
		s_lastTransX = transX;
		s_lastTransZ = transZ;
		s_lastRecoilScale = recoilScale;

		s_weightRecoilScale = weightRecoilScale;
		s_speedRecoilPenalty = speedRecoilPenalty;
		s_stanceMult = stanceMult;
		s_stabilityMult = stabilityMult;
		s_armCondMult = armCondMult;
		s_combatPressureMult = combatPressureMult;
		s_powerArmorMult = powerArmorMult;
		s_fireModeMult = fireModeMult;
		s_braceMult = braceMult;
		s_controlScale = controlScale;
		s_attachmentImpulseScale = AttachmentScaling::GetRecoilImpulseScale();
		s_attachmentAccumScale = AttachmentScaling::GetRecoilAccumScale();

		s_lastSwayYaw = swayPitch * kSwayInfluence;
		s_lastRngYaw = rngValYaw * kRecoilVariance;
		s_lastSwayPitch = swayRoll * kSwayInfluence;
		s_lastRngPitch = rngValPitch * kRecoilVariance;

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

		if (isAutomatic) {
			InertiaUpdate::ApplyImpulse(
				transX * recoilScale,
				0.f,
				transZ * recoilScale,
				InertiaUpdate::SpringType::kRecoil_Trans
			);
		}
	}

#ifdef GUNSAREHEAVY_OVERLAY
	DebugData GetDebugData()
	{
		bool isAutomatic = false;
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (player && player->currentProcess && player->currentProcess->middleHigh) {
			for (const auto& equip : player->currentProcess->middleHigh->equippedItems) {
				if (equip.item.object && equip.item.object->IsWeapon()) {
					auto* weapon = static_cast<RE::TESObjectWEAP*>(equip.item.object);
					auto* weapData = static_cast<RE::TESObjectWEAP::InstanceData*>(equip.item.instanceData.get());
					if (!weapData) {
						weapData = &weapon->weaponData;
					}
					if (weapData) {
						isAutomatic = (weapData->flags & 0x00008000) != 0;
					}
					break;
				}
			}
		}

		DebugData dd{
			.recoilAccumulation = s_recoilAccumulation,
			.isAutomatic = isAutomatic,
			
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
