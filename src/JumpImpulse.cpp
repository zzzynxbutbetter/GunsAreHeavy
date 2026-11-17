#include "pch.h"
#include "SimIsolation.h"
#include "JumpImpulse.h"
#include "WeightScaling.h"
#include "SpecialScaling.h"
#include "FatigueSystem.h"
#include "MathUtils.h"
#include "MovementScaling.h"
#include "Flinch.h"

// Tuning
namespace
{
	using namespace JumpImpulse;  // tuning constants now live in JumpImpulse.h

	// ---- Spring state ----
	static float s_transOffset   = 0.f;
	static float s_transVelocity = 0.f;
	static float s_rotOffset     = 0.f;
	static float s_rotVelocity   = 0.f;
	static bool  s_prevJumping   = false;

	// s_worldDownInScreen: world-down unit vector in screen space (X=right, Y=forward, Z=up) — {0,0,-1}
	// looking level, {0,+1,0} looking straight down. Updated each frame from CameraHooks.
	static float       s_pivotForwardDepth  = 0.f;
	static float       s_pivotVertOffset    = 0.f;
	static RE::NiPoint3 s_worldDownInScreen = { 0.f, 0.f, -1.f };

#ifdef GUNSAREHEAVY_OVERLAY
	static float s_effectiveK = 0.f;
	static float s_effectiveC = 0.f;
	static float s_impulseMult = 0.f;
	static float s_dbgWeightKMult = 1.f;
	static float s_dbgStrKMult = 1.f;
	static float s_dbgArmCondKMult = 1.f;
	static float s_dbgMoveKMult = 1.f;
	static float s_dbgFatigueKMult = 1.f;
	static float s_dbgPowerArmorKMult = 1.f;
	static float s_dbgCombatPressureKMult = 1.f;

	static float s_dbgWeightImpulseMult = 1.f;
	static float s_dbgMoveImpulseMult = 1.f;
	static float s_dbgFatigueImpulseMult = 1.f;
	static float s_dbgArmCondImpulseMult = 1.f;
	static float s_dbgStrImpulseMult = 1.f;
	static float s_dbgPowerArmorImpulseMult = 1.f;
	static float s_dbgCombatPressureImpulseMult = 1.f;
#endif

	// Live inputs for each Scaling group's ComputeXxxMult, isolated per group. Magnitude reads GetAPRatio() and
	// Stiffness reads GetControlFactor(). See ARCHITECTURE.md#JumpImpulse.
	struct ContributorInputs
	{
		float weaponLerp;
		float armLerp;
		float strLerp;
		float fatigueInput; // apRatio for Magnitude, GetControlFactor() for Stiffness
		float armCond;
		float speedFactor;
		float combatPressure;
		bool  inPowerArmor;
	};

	ContributorInputs ComputeMagnitudeInputs()
	{
		const bool anySim = kSimMagWeightImpulsePenalty || kSimMagArmArmorWeightImpulsePenalty ||
			kSimMagFatiguePenalty || kSimMagStrengthBonus || kSimMagMoveSpeedPenalty ||
			kSimMagPowerArmorBonus || kSimMagArmConditionPenalty || kSimMagCombatPressurePenalty;

		ContributorInputs in;
		in.weaponLerp = SimIsolation::Lerp(kSimMagWeightImpulsePenalty, anySim, WeightScaling::GetWeaponWeightLerp());
		in.armLerp = SimIsolation::Lerp(kSimMagArmArmorWeightImpulsePenalty, anySim, WeightScaling::GetArmArmorWeightLerp());
		in.strLerp = SimIsolation::Lerp(kSimMagStrengthBonus, anySim, SpecialScaling::GetStrengthLerp());
		in.fatigueInput = SimIsolation::Factor(kSimMagFatiguePenalty, anySim, FatigueSystem::GetAPRatio());
		in.armCond = SimIsolation::Factor(kSimMagArmConditionPenalty, anySim, FatigueSystem::GetArmConditionFactor());
		in.speedFactor = SimIsolation::Lerp(kSimMagMoveSpeedPenalty, anySim, MovementScaling::GetSpeedFactor());
		in.combatPressure = SimIsolation::Lerp(kSimMagCombatPressurePenalty, anySim, Flinch::GetCombatPressure());
		in.inPowerArmor = SimIsolation::Flag(kSimMagPowerArmorBonus, anySim, SpecialScaling::IsInPowerArmor());
		return in;
	}

	ContributorInputs ComputeStiffnessInputs()
	{
		const bool anySim = kSimStiffWeightKPenalty || kSimStiffArmArmorWeightKPenalty ||
			kSimStiffFatiguePenalty || kSimStiffStrengthBonus || kSimStiffMoveSpeedPenalty ||
			kSimStiffPowerArmorBonus || kSimStiffArmConditionPenalty || kSimStiffCombatPressurePenalty;

		ContributorInputs in;
		in.weaponLerp = SimIsolation::Lerp(kSimStiffWeightKPenalty, anySim, WeightScaling::GetWeaponWeightLerp());
		in.armLerp = SimIsolation::Lerp(kSimStiffArmArmorWeightKPenalty, anySim, WeightScaling::GetArmArmorWeightLerp());
		in.strLerp = SimIsolation::Lerp(kSimStiffStrengthBonus, anySim, SpecialScaling::GetStrengthLerp());
		in.fatigueInput = SimIsolation::Factor(kSimStiffFatiguePenalty, anySim, FatigueSystem::GetControlFactor());
		in.armCond = SimIsolation::Factor(kSimStiffArmConditionPenalty, anySim, FatigueSystem::GetArmConditionFactor());
		in.speedFactor = SimIsolation::Lerp(kSimStiffMoveSpeedPenalty, anySim, MovementScaling::GetSpeedFactor());
		in.combatPressure = SimIsolation::Lerp(kSimStiffCombatPressurePenalty, anySim, Flinch::GetCombatPressure());
		in.inPowerArmor = SimIsolation::Flag(kSimStiffPowerArmorBonus, anySim, SpecialScaling::IsInPowerArmor());
		return in;
	}
}

// Public API
namespace JumpImpulse
{
	void Install()
	{
		Reset();
		F4SE::log::info("JumpImpulse::Install - ready");
	}

	void Tick(float dt)
	{
		if (!kEnabled) return;

		auto* player = RE::PlayerCharacter::GetSingleton();
		bool isJumping = false;
		if (player && player->currentProcess && player->currentProcess->middleHigh) {
			if (auto* ctrl = player->currentProcess->middleHigh->charController.get()) {
				using StateType = RE::hknpCharacterState::hknpCharacterStateType;
				isJumping = (ctrl->context.currentState == StateType::kJumping ||
				             ctrl->context.currentState == StateType::kInAir);
			}
		}

		const auto magIn = ComputeMagnitudeInputs();

		// Crouch deliberately excluded from both impulse magnitude and spring K below.
		const float weightImpulseMult  = (1.0f + kWeightImpulsePenaltyFrac * magIn.weaponLerp) * (1.0f + kArmArmorWeightImpulsePenaltyFrac * magIn.armLerp);
		const float moveImpulseMult    = 1.0f + kMoveImpulsePenaltyFrac * magIn.speedFactor;
		const float fatigueImpulseMult = 1.0f + kFatigueImpulsePenaltyFrac * (1.0f - magIn.fatigueInput);
		const float armCondImpulseMult = 1.0f + kArmConditionImpulsePenaltyFrac * (1.0f - magIn.armCond);
		const float strImpulseMult     = 1.0f - kStrImpulseBonusFrac * magIn.strLerp;
		const float powerArmorImpulseMult = magIn.inPowerArmor ? (1.0f - kPowerArmorImpulseBonusFrac.value) : 1.0f;
		const float combatPressureImpulseMult = 1.0f + kCombatPressureImpulsePenaltyFrac * magIn.combatPressure;
		const float impulseMult = weightImpulseMult * moveImpulseMult * fatigueImpulseMult * armCondImpulseMult
		                         * strImpulseMult * powerArmorImpulseMult * combatPressureImpulseMult;

		const bool jumpEdge = isJumping && !s_prevJumping;
		if (jumpEdge) {
			s_transVelocity += kBaseImpulse    * impulseMult;
			s_rotVelocity   += kBaseRotImpulse * impulseMult;
		}
		s_prevJumping = isJumping;

		const auto stiffIn = ComputeStiffnessInputs();

		const float weightKMult        = (1.0f - kWeightKPenaltyFrac * stiffIn.weaponLerp) * (1.0f - kArmArmorWeightKPenaltyFrac * stiffIn.armLerp);
		const float strKMult           = 1.0f + kStrKBonusFrac * stiffIn.strLerp;
		const float fatigueKMult       = 1.0f - kFatigueKPenaltyFrac * (1.0f - stiffIn.fatigueInput);
		const float armCondKMult       = 1.0f - kArmConditionKPenaltyFrac * (1.0f - stiffIn.armCond);
		const float moveKMult          = MathUtils::LinearPenaltyKMult(stiffIn.speedFactor, kMoveKPenaltyFrac);
		const float powerArmorKMult    = stiffIn.inPowerArmor ? (1.0f + kPowerArmorKBonusFrac.value) : 1.0f;
		const float combatPressureKMult = MathUtils::LinearPenaltyKMult(stiffIn.combatPressure, kCombatPressureKPenaltyFrac);
		const float effectiveK = kBaseK * weightKMult * strKMult * fatigueKMult * armCondKMult
		                        * moveKMult * powerArmorKMult * combatPressureKMult;
		const float effectiveC = 2.0f * kDamping * std::sqrt(effectiveK);

#ifdef GUNSAREHEAVY_OVERLAY
		s_effectiveK = effectiveK;
		s_effectiveC = effectiveC;
		s_impulseMult = impulseMult;
		s_dbgWeightKMult = weightKMult;
		s_dbgStrKMult = strKMult;
		s_dbgArmCondKMult = armCondKMult;
		s_dbgMoveKMult = moveKMult;
		s_dbgFatigueKMult = fatigueKMult;
		s_dbgPowerArmorKMult = powerArmorKMult;
		s_dbgCombatPressureKMult = combatPressureKMult;

		s_dbgWeightImpulseMult = weightImpulseMult;
		s_dbgMoveImpulseMult = moveImpulseMult;
		s_dbgFatigueImpulseMult = fatigueImpulseMult;
		s_dbgArmCondImpulseMult = armCondImpulseMult;
		s_dbgStrImpulseMult = strImpulseMult;
		s_dbgPowerArmorImpulseMult = powerArmorImpulseMult;
		s_dbgCombatPressureImpulseMult = combatPressureImpulseMult;
#endif

		const float maxRotRad = MathUtils::DegToRad(kMaxRotDeg.value);
		const float dtClamped = std::clamp(dt, 0.001f, 0.1f);
		MathUtils::ExecuteSubsteps(dtClamped, [&](float stepDt) {
			const float accelTrans = effectiveK * (0.f - s_transOffset) - effectiveC * s_transVelocity;
			s_transVelocity = std::clamp(s_transVelocity + accelTrans * stepDt, -kMaxSpeed.value, kMaxSpeed.value);
			s_transOffset   = std::clamp(s_transOffset + s_transVelocity * stepDt, -kMaxTransZ.value, 0.f);

			const float accelRot = effectiveK * (0.f - s_rotOffset) - effectiveC * s_rotVelocity;
			s_rotVelocity = std::clamp(s_rotVelocity + accelRot * stepDt, -kMaxRotSpeed.value, kMaxRotSpeed.value);
			s_rotOffset   = std::clamp(s_rotOffset + s_rotVelocity * stepDt, 0.f, maxRotRad);
		});

	}

	void Reset()
	{
		s_transOffset   = 0.f;
		s_transVelocity = 0.f;
		s_rotOffset     = 0.f;
		s_rotVelocity   = 0.f;
		s_prevJumping   = false;
#ifdef GUNSAREHEAVY_OVERLAY
		s_effectiveK = 0.f;
		s_effectiveC = 0.f;
		s_impulseMult = 0.f;
#endif
	}

	void UpdateCameraInfo(float weaponForwardDepth, float weaponVerticalOffset, const RE::NiPoint3& worldDownInScreen)
	{
		if (!kEnabled) return;

		s_pivotForwardDepth  = weaponForwardDepth;
		s_pivotVertOffset    = weaponVerticalOffset;
		s_worldDownInScreen  = worldDownInScreen;
	}

	void GetNodeContribution(RE::NiPoint3& outTrans, RE::NiMatrix3& outRot)
	{
		if (!kEnabled) {
			outTrans = { 0.f, 0.f, 0.f };
			outRot.MakeIdentity();
			return;
		}

		// pitchScale: 1 looking level, 0 looking straight down (no barrel-dip makes sense there).
		const float pitchScale = -s_worldDownInScreen.z;
		const float pitch      = -s_rotOffset * pitchScale;

		outTrans = {
			0.f,
			-s_transOffset * s_worldDownInScreen.y + s_pivotVertOffset    * pitch,
			-s_transOffset * s_worldDownInScreen.z - s_pivotForwardDepth  * pitch
		};
		outRot = MathUtils::GetCameraRotationMatrix(0.f, pitch, 0.f);
	}

#ifdef GUNSAREHEAVY_OVERLAY
	DebugData GetDebugData()
	{
		const float pitchScale = -s_worldDownInScreen.z;
		const float pitch      = -s_rotOffset * pitchScale;

		RE::NiPoint3 appliedTrans{
			0.f,
			-s_transOffset * s_worldDownInScreen.y + s_pivotVertOffset    * pitch,
			-s_transOffset * s_worldDownInScreen.z - s_pivotForwardDepth  * pitch
		};

		return DebugData{
			.transOffset = s_transOffset,
			.transVelocity = s_transVelocity,
			.rotOffset = s_rotOffset,
			.rotVelocity = s_rotVelocity,
			.prevJumping = s_prevJumping,
			.maxTransZ = kMaxTransZ,
			.maxRotRad = MathUtils::DegToRad(kMaxRotDeg.value),
			.pivotForwardDepth = s_pivotForwardDepth,
			.pivotVertOffset = s_pivotVertOffset,
			.worldDownInScreen = s_worldDownInScreen,
			.effectiveK = s_effectiveK,
			.effectiveC = s_effectiveC,
			.impulseMult = s_impulseMult,
			.pitchScale = pitchScale,
			.appliedPitch = pitch,
			.appliedTrans = appliedTrans,
			.baseK = kBaseK,
			.weightKMult = s_dbgWeightKMult,
			.strKMult = s_dbgStrKMult,
			.armCondKMult = s_dbgArmCondKMult,
			.moveKMult = s_dbgMoveKMult,
			.fatigueKMult = s_dbgFatigueKMult,
			.powerArmorKMult = s_dbgPowerArmorKMult,
			.combatPressureKMult = s_dbgCombatPressureKMult,
			.weightImpulseMult = s_dbgWeightImpulseMult,
			.moveImpulseMult = s_dbgMoveImpulseMult,
			.fatigueImpulseMult = s_dbgFatigueImpulseMult,
			.armCondImpulseMult = s_dbgArmCondImpulseMult,
			.strImpulseMult = s_dbgStrImpulseMult,
			.powerArmorImpulseMult = s_dbgPowerArmorImpulseMult,
			.combatPressureImpulseMult = s_dbgCombatPressureImpulseMult
		};
	}
#endif
}
