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

	static float s_recoilAccumulation = 0.0f; // dont touch this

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
		// Rotation and translation channels share the same spring tuning (both need to be snappier
		// than draw/ADS movement); only their impulse magnitudes and gating differ.
		InertiaUpdate::SpringParams params;
		params.stiffness = kRecoilStiffness;
		params.dampingMult = kRecoilDamping;
		params.maxOffset = kRecoilMaxOffset;
		params.maxSpeed = kRecoilMaxSpeed;

		InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kRecoil_Rot, params);
		InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kRecoil_Trans, params);
		F4SE::log::info("[ProcRecoil] Installed with K={:.1f}, C_mult={:.1f}", kRecoilStiffness, kRecoilDamping);
	}

	void Tick(float a_dt)
	{
		if (s_recoilAccumulation > 0.0f)
			s_recoilAccumulation = std::max(0.0f, s_recoilAccumulation - kRecoilAccumDecayRate * a_dt);
	}

	void Fire()
	{
		if (!kEnabled) return;

		// Weight-based scaling (includes Strength/SPECIAL bonuses).
		const float weightRecoilScale = WeightScaling::GetImpulseScale();

		// Movement-based recoil scaling: sprinting increases kick (worse control = Penalty).
		const float speed = MovementScaling::GetCurrentSpeed();
		const float speedRef = MovementScaling::GetRefSpeed();
		// Final Mult = 1.0 + (Speed / kRefSpeed) * PenaltyFrac
		const float speedRecoilPenalty = 1.0f + (speed / speedRef) * kRecoilSpeedPenaltyFrac;

		// Stance-based reduction: crouching significantly reduces recoil (a Bonus).
		const float stanceMult = 1.0f - kCrouchRecoilBonusFrac * MovementScaling::GetCrouchBlend();

		// Fatigue-based recoil: low stability increases kick (worse control = Penalty).
		const float stabilityMult = 1.0f + (1.0f - FatigueSystem::GetStabilityFactor()) * kFatigueRecoilPenaltyFrac;

		// Arm-condition-based recoil: worse arm condition increases kick, independently tunable
		// from fatigue (see kArmConditionRecoilPenaltyFrac comment).
		const float armCondMult = 1.0f + (1.0f - FatigueSystem::GetArmConditionFactor()) * kArmConditionRecoilPenaltyFrac;

		// Combat pressure: sustained fire under pressure increases kick (Penalty).
		const float combatPressureMult = 1.0f + Flinch::GetCombatPressure() * kCombatPressureRecoilPenaltyFrac;

		// Power armor: stabilizes the weapon, reduces kick (a Bonus).
		const float powerArmorMult = SpecialScaling::IsInPowerArmor() ? (1.0f - kPowerArmorRecoilBonusFrac) : 1.0f;

		// Bipod/wall brace stability buff (a Bonus — reduces effective recoil).
		const float braceMult = 1.0f - ProximityBrace::GetStabilityBuff(ProximityBrace::SystemType::kRecoil);

		// Combined control factor from every non-fire-mode modifier above. Feeds the final recoil
		// magnitude — NOT the per-shot accumulation rise below, which uses its own deliberately
		// narrower factor set (see accumRiseMult).
		// Attachment-based control factor: derived from the equipped weapon instance's patched
		// BGSAimModel vs. the base form's — see AttachmentScaling for the ratio math.
		const float controlScale = weightRecoilScale * speedRecoilPenalty * stanceMult * stabilityMult * armCondMult
		                          * combatPressureMult * powerArmorMult * braceMult * AttachmentScaling::GetRecoilImpulseScale();

		// --- Check if the weapon is automatic via InstanceData ---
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

		// Auto weapons: accumulate over the burst and scale up; semi-auto: flat kSemiAutoRecoilScale.
		// Rise-per-shot uses a deliberately NARROWER factor set than controlScale — penalty fatigue,
		// bonus Strength/crouch/power-armor only (no weight/movement/brace/attachment) — mirrors
		// Flinch::TriggerFlinch's accumRiseMult exactly.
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

		// Combine all modifiers
		const float recoilScale = controlScale * fireModeMult;

		// Normalised sway velocity ∈ [-amplitude, +amplitude].
		const float swayRoll = FatigueOscillator::GetCurrentRollVelocity();
		const float swayPitch = FatigueOscillator::GetCurrentPitchVelocity();

		// Each kick component = max * (sway_fraction + rng_fraction).
		const float rngValYaw = s_dist(s_rng);
		const float rngValPitch = s_dist(s_rng);
		const float yawImpulse   = kMaxKickYaw   * (swayPitch * kSwayInfluence + rngValYaw * kRecoilVariance);
		const float pitchImpulse = kMaxKickPitch * (swayRoll  * kSwayInfluence + rngValPitch * kRecoilVariance);

		// Translation only fires on fully automatic weapons — semi-auto gets rotation alone.
		// Independent RNG draws so translation isn't perfectly locked to the rotation impulse.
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

		// Shift and record shot history
		for (int i = 9; i > 0; --i) {
			s_shotHistory[i] = s_shotHistory[i - 1];
		}
		s_shotHistory[0] = { yawImpulse * recoilScale, pitchImpulse * recoilScale };
#endif

		// Rotation applies on every shot regardless of fire mode, using the same convention as
		// kFlinch_Rot/kExplosion_Rot: spring x=Pitch, y=Yaw, z=Roll (unused here).
		// InertiaUpdate::ComputeOrbitedRotationNoJitter reads this spring's offset directly.
		InertiaUpdate::ApplyImpulse(
			pitchImpulse * recoilScale,
			yawImpulse * recoilScale,
			0.f,
			InertiaUpdate::SpringType::kRecoil_Rot
		);

		// Translation applies on top, automatic fire only — InertiaUpdate::GetProceduralTransform
		// collects this spring's offset as screen-space kick.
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
		// Query if current weapon is automatic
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
