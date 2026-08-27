#include "pch.h"
#include "JumpImpulse.h"
#include "WeightScaling.h"
#include "SpecialScaling.h"
#include "FatigueSystem.h"
#include "MathUtils.h"
#include "MovementScaling.h"
#include "Flinch.h"

// ============================================================
//  Tuning
// ============================================================
namespace
{
	using namespace JumpImpulse;  // tuning constants now live in JumpImpulse.h

	static constexpr float kMaxRotRad = MathUtils::DegToRad(kMaxRotDeg);

	// ---- Spring state ----
	static float s_transOffset   = 0.f;
	static float s_transVelocity = 0.f;
	static float s_rotOffset     = 0.f;
	static float s_rotVelocity   = 0.f;
	static bool  s_prevJumping   = false;

	// Camera info updated each frame from CameraHooks.
	// s_pivotForwardDepth / s_pivotVertOffset: weapon position in screen space for pivot compensation.
	// s_worldDownInScreen: world-down unit vector expressed in screen space (X=right, Y=forward, Z=up).
	//   Looking straight ahead: {0, 0, -1}  (down = screen-Z negative)
	//   Looking straight down:  {0, +1, 0}  (down = screen-Y positive = away from player)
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
}

// ============================================================
//  Public API
// ============================================================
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

		// Query jump state via character controller (same pattern as FatigueSystem).
		auto* player = RE::PlayerCharacter::GetSingleton();
		bool isJumping = false;
		if (player && player->currentProcess && player->currentProcess->middleHigh) {
			if (auto* ctrl = player->currentProcess->middleHigh->charController.get()) {
				using StateType = RE::hknpCharacterState::hknpCharacterStateType;
				isJumping = (ctrl->context.currentState == StateType::kJumping ||
				             ctrl->context.currentState == StateType::kInAir);
			}
		}

		const float apRatio = FatigueSystem::GetAPRatio();

		// Shared inputs for both spring K and impulse magnitude scaling below.
		const float weaponLerp     = WeightScaling::GetWeaponWeightLerp();
		const float armLerp        = WeightScaling::GetArmArmorWeightLerp();
		const float strLerp        = SpecialScaling::GetStrengthLerp();
		const float fKSpring       = FatigueSystem::GetSpringControlFactor();
		const float armCond        = FatigueSystem::GetArmConditionFactor();
		const float speedFactor    = MovementScaling::GetSpeedFactor();
		const float combatPressure = Flinch::GetCombatPressure();
		const bool  inPowerArmor   = SpecialScaling::IsInPowerArmor();

		// Impulse magnitude: penalty weight/movement/fatigue/arm-condition/combat-pressure,
		// bonus Strength/power-armor. Crouch deliberately excluded.
		const float weightImpulseMult  = (1.0f + kWeightImpulsePenaltyFrac * weaponLerp) * (1.0f + kArmArmorWeightImpulsePenaltyFrac * armLerp);
		const float moveImpulseMult    = 1.0f + kMoveImpulsePenaltyFrac * speedFactor;
		const float fatigueImpulseMult = 1.0f + kFatigueImpulsePenaltyFrac * (1.0f - apRatio);
		const float armCondImpulseMult = 1.0f + kArmConditionImpulsePenaltyFrac * (1.0f - armCond);
		const float strImpulseMult     = 1.0f - kStrImpulseBonusFrac * strLerp;
		const float powerArmorImpulseMult = inPowerArmor ? (1.0f - kPowerArmorImpulseBonusFrac) : 1.0f;
		const float combatPressureImpulseMult = 1.0f + kCombatPressureImpulsePenaltyFrac * combatPressure;
		const float impulseMult = weightImpulseMult * moveImpulseMult * fatigueImpulseMult * armCondImpulseMult
		                         * strImpulseMult * powerArmorImpulseMult * combatPressureImpulseMult;

		// Rising edge: apply impulse scaled by the composed multiplier (low AP/heavy weapon/etc = bigger kick).
		const bool jumpEdge = isJumping && !s_prevJumping;
		if (jumpEdge) {
			s_transVelocity += kBaseImpulse    * impulseMult;
			s_rotVelocity   += kBaseRotImpulse * impulseMult;
		}
		s_prevJumping = isJumping;

		// Spring K: penalty weight/movement/fatigue/arm-condition/combat-pressure, bonus
		// Strength/power-armor. Crouch deliberately excluded.
		const float weightKMult        = (1.0f - kWeightPenaltyFrac * weaponLerp) * (1.0f - kArmArmorWeightPenaltyFrac * armLerp);
		const float strKMult           = 1.0f + kStrKBonusFrac * strLerp;
		const float fatigueKMult       = 1.0f - kFatigueKPenaltyFrac * (1.0f - fKSpring);
		const float armCondKMult       = 1.0f - kArmConditionPenaltyFrac * (1.0f - armCond);
		const float moveKMult          = MathUtils::LinearPenaltyKMult(speedFactor, kMoveKPenaltyFrac);
		const float powerArmorKMult    = inPowerArmor ? (1.0f + kPowerArmorKBonusFrac) : 1.0f;
		const float combatPressureKMult = MathUtils::LinearPenaltyKMult(combatPressure, kCombatPressureKPenaltyFrac);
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

		const float dtClamped = std::clamp(dt, 0.001f, 0.1f);
		MathUtils::ExecuteSubsteps(dtClamped, [&](float stepDt) {
			// Translation spring (target = 0)
			const float accelTrans = effectiveK * (0.f - s_transOffset) - effectiveC * s_transVelocity;
			s_transVelocity = std::clamp(s_transVelocity + accelTrans * stepDt, -kMaxSpeed, kMaxSpeed);
			s_transOffset   = std::clamp(s_transOffset + s_transVelocity * stepDt, -kMaxTransZ, 0.f);

			// Rotation spring (target = 0)
			const float accelRot = effectiveK * (0.f - s_rotOffset) - effectiveC * s_rotVelocity;
			s_rotVelocity = std::clamp(s_rotVelocity + accelRot * stepDt, -kMaxRotSpeed, kMaxRotSpeed);
			s_rotOffset   = std::clamp(s_rotOffset + s_rotVelocity * stepDt, 0.f, kMaxRotRad);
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

	// Called from CameraHooks each frame when weaponNode is valid.
	// worldDownInScreen is world-down expressed in screen space (X=right, Y=forward, Z=up),
	// used to project both translation and rotation onto the player's current look direction.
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

		// pitchScale: fraction of the rotation that is a screen-pitch (barrel up/down).
		// = 1 when looking straight ahead (world-down = screen-down),
		// = 0 when looking straight down (world-down = screen-forward, no barrel-dip makes sense).
		const float pitchScale = -s_worldDownInScreen.z;
		const float pitch      = -s_rotOffset * pitchScale;

		// Translation follows world-down projected into screen space, so the weapon moves
		// "downward in the world" regardless of look direction, plus pivot compensation for the rotation.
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
			.maxRotRad = kMaxRotRad,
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
