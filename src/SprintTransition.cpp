#include "pch.h"
#include "SprintTransition.h"
#include "InertiaUpdate.h"
#include "MathUtils.h"
#include "WeightScaling.h"
#include "SpecialScaling.h"
#include "FatigueSystem.h"
#include "MovementScaling.h"
#include "Flinch.h"

namespace
{
	using namespace SprintTransition;  // tuning constants now live in SprintTransition.h

	// ---- Per-frame tracking ----
	static RE::NiPoint3  s_sprintStartRelPos{ FLT_MAX, FLT_MAX, FLT_MAX };
	static RE::NiPoint3  s_oldSprintRelRot{ FLT_MAX, FLT_MAX, FLT_MAX };
	static RE::NiMatrix3 s_oldSprintRelRotMatrix;
	static RE::NiPoint3  s_oldSprintTransDev{ 0.f, 0.f, 0.f };
	static bool          s_sprintTracking   = false;
	static float         s_sprintCurveTimer = 0.f;

	static bool          s_wasSprintingInternal = false;
	static bool          s_wasAirborne          = false;

	// ---- Debug-overlay-only readback (not used for any logic) ----
	static RE::NiPoint3  s_lastTransDev{ 0.f, 0.f, 0.f }; // most recent entry-path deviation being negated

	// ---- Exit transition ----
	static bool          s_sprintExiting    = false;
	static float         s_sprintExitCurveTimer = 0.f;
	static RE::NiPoint3  s_sprintExitCapturedEntryOffset{ 0.f, 0.f, 0.f };
	static RE::NiPoint3  s_sprintExitCapturedEntryRotOffset{ 0.f, 0.f, 0.f };
	static RE::NiPoint3  s_sprintExitStartRelPos{ FLT_MAX, FLT_MAX, FLT_MAX };
	static RE::NiMatrix3 s_sprintExitStartRelRotMatrix;
	static RE::NiPoint3  s_oldSprintExitRelRot{ FLT_MAX, FLT_MAX, FLT_MAX };
	static RE::NiPoint3  s_oldSprintExitTransDev{ 0.f, 0.f, 0.f };
	static bool          s_sprintExitFastSettle = false;

	// Returns [kSprint_MinBlend, 1.0] based on elapsed sprint time via the Hill equation.
	// K window is computed from weight/SPECIAL/movement — same scaling logic as ClipSpeed draw curve.
	inline float ComputeSprintSigmoidBlend(float t)
	{
		const float weaponLerp  = WeightScaling::GetWeaponWeightLerp();
		const float armLerp     = WeightScaling::GetArmArmorWeightLerp();
		const float strBonus    = SpecialScaling::GetStrengthLerp();
		const float apRatio     = FatigueSystem::GetAPRatio();
		const float armCond     = FatigueSystem::GetArmConditionFactor();
		const float speedFactor = std::clamp(MovementScaling::GetSpeedFactor(), 0.0f, 1.0f);
		const float crouchBlend    = MovementScaling::GetCrouchBlend();
		const float combatPressure = Flinch::GetCombatPressure();
		const bool  inPowerArmor   = SpecialScaling::IsInPowerArmor();

		float K = kSprint_BaseWindow
		        + (weaponLerp  * kSprint_WeightPenalty_Seconds)
		        + (armLerp     * kSprint_ArmPenalty_Seconds)
		        - (speedFactor * kSprint_MoveBonus_Seconds)
		        + ((1.0f - apRatio) * kSprint_FatiguePenalty_Seconds)
		        + ((1.0f - armCond) * kSprint_ArmConditionPenalty_Seconds)
		        - (strBonus    * kSprint_StrBonus_Seconds)
		        + (crouchBlend * kSprint_CrouchPenalty_Seconds)
		        + (combatPressure * kSprint_CombatPressurePenalty_Seconds)
		        - (inPowerArmor ? kSprint_PowerArmorBonus_Seconds : 0.f);
		K = (std::max)(0.1f, K);

		if (t <= 0.0f) return kSprint_MinBlend;
		// Exponent 5: flat hold then steep release — weapon lingers at start pose, then drops quickly.
		const float t5 = t * t * t * t * t;
		const float k5 = K * K * K * K * K;
		const float s  = t5 / (k5 + t5);
		return (std::clamp)(kSprint_MinBlend + (1.0f - kSprint_MinBlend) * s, kSprint_MinBlend, 1.0f);
	}

	inline float ComputeSprintExitSigmoidBlend(float t)
	{
		const float weaponLerp  = WeightScaling::GetWeaponWeightLerp();
		const float armLerp     = WeightScaling::GetArmArmorWeightLerp();
		const float strBonus    = SpecialScaling::GetStrengthLerp();
		const float apRatio     = FatigueSystem::GetAPRatio();
		const float armCond     = FatigueSystem::GetArmConditionFactor();
		const float speedFactor = std::clamp(MovementScaling::GetSpeedFactor(), 0.0f, 1.0f);
		const float crouchBlend    = MovementScaling::GetCrouchBlend();
		const float combatPressure = Flinch::GetCombatPressure();
		const bool  inPowerArmor   = SpecialScaling::IsInPowerArmor();

		float K = kSprintExit_BaseWindow
		        + (weaponLerp  * kSprintExit_WeightPenalty_Seconds)
		        + (armLerp     * kSprintExit_ArmPenalty_Seconds)
		        - (speedFactor * kSprintExit_MoveBonus_Seconds)
		        + ((1.0f - apRatio) * kSprintExit_FatiguePenalty_Seconds)
		        + ((1.0f - armCond) * kSprintExit_ArmConditionPenalty_Seconds)
		        - (strBonus    * kSprintExit_StrBonus_Seconds)
		        + (crouchBlend * kSprintExit_CrouchPenalty_Seconds)
		        - (combatPressure * kSprintExit_CombatPressureBonus_Seconds)
		        - (inPowerArmor ? kSprintExit_PowerArmorBonus_Seconds : 0.f);
		K = (std::max)(0.1f, K);

		// No MinBlend floor here (unlike the entry curve) — exit must start at exitNeg=1.0 exactly
		// to match whatever offset the entry curve left behind; a floor would instantly discard a
		// fraction of it, producing a one-frame pop.
		if (t <= 0.0f) return 0.0f;
		const float t5 = t * t * t * t * t;
		const float k5 = K * K * K * K * K;
		const float s  = t5 / (k5 + t5);
		return (std::clamp)(s, 0.0f, 1.0f);
	}
}

namespace SprintTransition
{
	void Reset()
	{
		s_sprintTracking   = false;
		s_sprintCurveTimer = 0.f;
		s_sprintStartRelPos   = { FLT_MAX, FLT_MAX, FLT_MAX };
		s_oldSprintRelRot     = { FLT_MAX, FLT_MAX, FLT_MAX };
		s_oldSprintRelRotMatrix.MakeIdentity();
		s_oldSprintTransDev   = { 0.f, 0.f, 0.f };

		s_wasSprintingInternal = false;
		s_wasAirborne          = false;
		s_lastTransDev         = { 0.f, 0.f, 0.f };

		s_sprintExiting        = false;
		s_sprintExitCurveTimer = 0.f;
		s_sprintExitFastSettle = false;
		s_sprintExitCapturedEntryOffset    = { 0.f, 0.f, 0.f };
		s_sprintExitCapturedEntryRotOffset = { 0.f, 0.f, 0.f };
		s_sprintExitStartRelPos            = { FLT_MAX, FLT_MAX, FLT_MAX };
		s_oldSprintExitRelRot              = { FLT_MAX, FLT_MAX, FLT_MAX };
		s_sprintExitStartRelRotMatrix.MakeIdentity();
		s_oldSprintExitTransDev            = { 0.f, 0.f, 0.f };

		InertiaUpdate::ResetSprintFollower();
	}

	void Update(const RE::NiPoint3& relPosScreen, const RE::NiMatrix3& relRotMatrix,
	            bool sprinting, bool isAirborne, float dt)
	{
		if (!kEnabled) {
			if (s_sprintTracking || s_sprintExiting) {
				Reset();
			}
			return;
		}

		s_sprintTracking = sprinting;

		// Internal edge detection for exit capture / jump handling.
		const bool sprintJustEnded  = !sprinting && s_wasSprintingInternal;
		const bool jumpJustStarted  = isAirborne && !s_wasAirborne && sprinting;
		s_wasSprintingInternal = sprinting;
		s_wasAirborne          = isAirborne;

		// ---- Sprint exit capture — runs before the sprint/no-sprint branch so the residual
		//      is available to both paths on the same frame. ----
		// Also fires on jumpJustStarted: treats jump (weapon raising) as a sprint-exit transition,
		// seeding the exit residual at sprint pose to resist the weapon's rise during the jump.
		if (sprintJustEnded || jumpJustStarted) {
			{
				RE::NiPoint3 transVel, rotVel;
				InertiaUpdate::GetSprintFollowerState(
					s_sprintExitCapturedEntryOffset, s_sprintExitCapturedEntryRotOffset,
					transVel, rotVel);
			}

			s_sprintExiting        = true;
			s_sprintExitCurveTimer = 0.f;
			s_sprintExitFastSettle = MovementScaling::IsCrouching();

			s_sprintExitStartRelPos       = relPosScreen;
			s_sprintExitStartRelRotMatrix = relRotMatrix;
			s_oldSprintExitRelRot         = { FLT_MAX, FLT_MAX, FLT_MAX };
			s_oldSprintExitTransDev       = { 0.f, 0.f, 0.f };

			// Clear entry tracking state
			s_sprintCurveTimer    = 0.f;
			s_sprintStartRelPos   = { FLT_MAX, FLT_MAX, FLT_MAX };
			s_oldSprintRelRot     = { FLT_MAX, FLT_MAX, FLT_MAX };
			s_oldSprintRelRotMatrix.MakeIdentity();
			s_oldSprintTransDev   = { 0.f, 0.f, 0.f };
		}

		// ---- Exit residual — computed every frame so both entry and non-sprint paths can use it.
		//      Timer advances AFTER sampling so frame 0 gives exitNeg=1.0 (exact match to last entry value).
		//      When re-sprinting during exit the residual simply continues fading alongside the new entry. ----
		RE::NiPoint3 exitResidualTrans{ 0.f, 0.f, 0.f };
		RE::NiPoint3 exitResidualRot{ 0.f, 0.f, 0.f };
		if (s_sprintExiting) {
			RE::NiMatrix3 relRot = MathUtils::MatMul(MathUtils::MatTranspose(s_sprintExitStartRelRotMatrix), relRotMatrix);
			RE::NiPoint3  relRotEuler;
			MathUtils::GetEulerAngles(relRot, relRotEuler.x, relRotEuler.y, relRotEuler.z);

			RE::NiPoint3 initialRelPosGame = { s_sprintExitStartRelPos.y, s_sprintExitStartRelPos.z, s_sprintExitStartRelPos.x };
			RE::NiPoint3 relPosScreenGame2 = { relPosScreen.y, relPosScreen.z, relPosScreen.x };
			RE::NiPoint3 transDevGame = relPosScreenGame2 - MathUtils::VecMatMul(initialRelPosGame, relRot);
			RE::NiPoint3 transDev = { transDevGame.z, transDevGame.x, transDevGame.y };

			// s_sprintExitCapturedEntryOffset is a lever-arm vector rooted at the exit-start pose, not
			// a world-fixed delta — it must be re-rotated by relRot (rotation accumulated since
			// s_sprintExitStartRelRotMatrix) or it falls out of sync with transDev as the raw pose keeps
			// rotating through the post-sprint recovery motion (same rotAnchor lever-arm coupling issue
			// as ReloadADSHold's exit path / RelaxedLower's translation fix).
			RE::NiPoint3 capturedOffsetGame    = { s_sprintExitCapturedEntryOffset.y, s_sprintExitCapturedEntryOffset.z, s_sprintExitCapturedEntryOffset.x };
			RE::NiPoint3 rotatedCapturedGame   = MathUtils::VecMatMul(capturedOffsetGame, relRot);
			RE::NiPoint3 rotatedCapturedOffset = { rotatedCapturedGame.z, rotatedCapturedGame.x, rotatedCapturedGame.y };

			bool transOk = true;
			bool rotOk   = true;
			if (s_oldSprintExitRelRot.x != FLT_MAX) {
				const RE::NiPoint3 sprintTransDelta = {
					transDev.x - s_oldSprintExitTransDev.x,
					transDev.y - s_oldSprintExitTransDev.y,
					transDev.z - s_oldSprintExitTransDev.z
				};
				const RE::NiPoint3 sprintRotDelta = MathUtils::GetAngleDelta(relRotEuler, s_oldSprintExitRelRot);

				transOk = MathUtils::LenSq(sprintTransDelta) < kTeleportDistSqThreshold;
				rotOk   = std::abs(sprintRotDelta.x) < 0.5f &&
				          std::abs(sprintRotDelta.y) < 0.5f &&
				          std::abs(sprintRotDelta.z) < 0.5f;
			}

			if (transOk && rotOk) {
				const float exitBlend = ComputeSprintExitSigmoidBlend(s_sprintExitCurveTimer);
				const float exitNeg   = 1.0f - exitBlend;

				exitResidualTrans = {
					(rotatedCapturedOffset.x - transDev.x) * exitNeg,
					(rotatedCapturedOffset.y - transDev.y) * exitNeg,
					(rotatedCapturedOffset.z - transDev.z) * exitNeg
				};
				exitResidualRot = {
					(s_sprintExitCapturedEntryRotOffset.x + relRotEuler.x) * exitNeg,
					(s_sprintExitCapturedEntryRotOffset.y + relRotEuler.y) * exitNeg,
					(s_sprintExitCapturedEntryRotOffset.z + relRotEuler.z) * exitNeg
				};

				if (!s_sprintExitFastSettle && MovementScaling::IsCrouching()) {
					s_sprintExitFastSettle = true;
				}
				const float exitDt = dt * (s_sprintExitFastSettle ? kSprintExit_FastSettleRate : 1.0f);
				s_sprintExitCurveTimer += exitDt;
				s_oldSprintExitRelRot   = relRotEuler;
				s_oldSprintExitTransDev = transDev;

				if (exitNeg < 0.001f) {
					s_sprintExiting        = false;
					s_sprintExitCurveTimer = 0.f;
					s_sprintExitFastSettle = false;
					s_sprintExitStartRelPos = { FLT_MAX, FLT_MAX, FLT_MAX };
					s_oldSprintExitRelRot   = { FLT_MAX, FLT_MAX, FLT_MAX };
					s_sprintExitStartRelRotMatrix.MakeIdentity();
					s_oldSprintExitTransDev = { 0.f, 0.f, 0.f };
					InertiaUpdate::ResetSprintFollower();
				}
			} else {
				// Reset tracking on telemetry spike.
				s_sprintExiting        = false;
				s_sprintExitCurveTimer = 0.f;
				s_sprintExitFastSettle = false;
				s_sprintExitStartRelPos = { FLT_MAX, FLT_MAX, FLT_MAX };
				s_oldSprintExitRelRot   = { FLT_MAX, FLT_MAX, FLT_MAX };
				s_sprintExitStartRelRotMatrix.MakeIdentity();
				s_oldSprintExitTransDev = { 0.f, 0.f, 0.f };
				InertiaUpdate::ResetSprintFollower();
			}
		}

		// ---- Sprint-transition follower (supersedes the ADS follower while active) ----
		// Gated on !isAirborne: during the jump, the exit residual (else branch) provides
		// rise drag, and the entry init must not fire until the player lands.
		if (s_sprintTracking && !isAirborne) {

			if (s_sprintStartRelPos.x == FLT_MAX) {
				// Entry init. Do NOT clear exit state — the exit residual fades independently
				// and is added to the entry offset below, avoiding any snap on re-sprint.
				s_sprintStartRelPos     = relPosScreen;
				s_oldSprintRelRotMatrix = relRotMatrix;
				s_oldSprintTransDev     = { 0.f, 0.f, 0.f };
				s_sprintCurveTimer      = 0.f;
			}

			RE::NiMatrix3 relRot = MathUtils::MatMul(MathUtils::MatTranspose(s_oldSprintRelRotMatrix), relRotMatrix);
			RE::NiPoint3  relRotEuler;
			MathUtils::GetEulerAngles(relRot, relRotEuler.x, relRotEuler.y, relRotEuler.z);

			RE::NiPoint3 initialRelPosGame = { s_sprintStartRelPos.y, s_sprintStartRelPos.z, s_sprintStartRelPos.x };
			RE::NiPoint3 relPosScreenGame2 = { relPosScreen.y, relPosScreen.z, relPosScreen.x };
			RE::NiPoint3 transDevGame = relPosScreenGame2 - MathUtils::VecMatMul(initialRelPosGame, relRot);
			RE::NiPoint3 transDev = { transDevGame.z, transDevGame.x, transDevGame.y };

			bool transOk = true;
			bool rotOk   = true;
			if (s_oldSprintRelRot.x != FLT_MAX) {
				const RE::NiPoint3 sprintTransDelta = {
					transDev.x - s_oldSprintTransDev.x,
					transDev.y - s_oldSprintTransDev.y,
					transDev.z - s_oldSprintTransDev.z
				};
				const RE::NiPoint3 sprintRotDelta = MathUtils::GetAngleDelta(relRotEuler, s_oldSprintRelRot);

				transOk = MathUtils::LenSq(sprintTransDelta) < kTeleportDistSqThreshold;
				rotOk   = std::abs(sprintRotDelta.x) < 0.5f &&
				          std::abs(sprintRotDelta.y) < 0.5f &&
				          std::abs(sprintRotDelta.z) < 0.5f;
			}

			if (transOk && rotOk) {
				// Entry sigmoid: negation fades from ~1 toward 0 over the scaled window.
				s_sprintCurveTimer += dt;
				const float sigmoidBlend = ComputeSprintSigmoidBlend(s_sprintCurveTimer);
				const float neg = 1.0f - sigmoidBlend;

				s_lastTransDev = transDev;

				// Entry offset plus any exit residual still fading — ensures continuity when
				// re-sprinting before the previous exit correction has fully decayed.
				const RE::NiPoint3 appliedTrans = {
					-transDev.x * neg + exitResidualTrans.x,
					-transDev.y * neg + exitResidualTrans.y,
					-transDev.z * neg + exitResidualTrans.z };
				const RE::NiPoint3 appliedRot = {
					relRotEuler.x * neg + exitResidualRot.x,
					relRotEuler.y * neg + exitResidualRot.y,
					relRotEuler.z * neg + exitResidualRot.z };
				InertiaUpdate::SetSprintOffset(appliedTrans, appliedRot);

			} else {
				// Reset tracking on telemetry spike.
				s_sprintCurveTimer  = 0.f;
				s_sprintStartRelPos = { FLT_MAX, FLT_MAX, FLT_MAX };
				s_oldSprintRelRot   = { FLT_MAX, FLT_MAX, FLT_MAX };
				s_oldSprintRelRotMatrix.MakeIdentity();
				s_oldSprintTransDev = { 0.f, 0.f, 0.f };
				InertiaUpdate::ResetSprintFollower();
			}
			s_oldSprintRelRot   = relRotEuler;
			s_oldSprintTransDev = transDev;

		} else {
			// ---- Not sprinting (or airborne): output pure exit residual if active ----
			if (s_sprintExiting) {
				InertiaUpdate::SetSprintOffset(exitResidualTrans, exitResidualRot);
			}
		}
	}

	bool  IsTracking()    { return s_sprintTracking; }
	bool  IsExiting()     { return s_sprintExiting; }
	float GetCurveTimer() { return s_sprintCurveTimer; }

#ifdef GUNSAREHEAVY_OVERLAY
	DebugData GetDebugData()
	{
		const float weaponLerp  = WeightScaling::GetWeaponWeightLerp();
		const float armLerp     = WeightScaling::GetArmArmorWeightLerp();
		const float strBonus    = SpecialScaling::GetStrengthLerp();
		const float apRatio     = FatigueSystem::GetAPRatio();
		const float armCond     = FatigueSystem::GetArmConditionFactor();
		const float speedFactor = std::clamp(MovementScaling::GetSpeedFactor(), 0.0f, 1.0f);
		const float crouchBlend    = MovementScaling::GetCrouchBlend();
		const float combatPressure = Flinch::GetCombatPressure();
		const bool  inPowerArmor   = SpecialScaling::IsInPowerArmor();

		// Recompute entry K
		float entryK = kSprint_BaseWindow
		        + (weaponLerp  * kSprint_WeightPenalty_Seconds)
		        + (armLerp     * kSprint_ArmPenalty_Seconds)
		        - (speedFactor * kSprint_MoveBonus_Seconds)
		        + ((1.0f - apRatio) * kSprint_FatiguePenalty_Seconds)
		        + ((1.0f - armCond) * kSprint_ArmConditionPenalty_Seconds)
		        - (strBonus    * kSprint_StrBonus_Seconds)
		        + (crouchBlend * kSprint_CrouchPenalty_Seconds)
		        + (combatPressure * kSprint_CombatPressurePenalty_Seconds)
		        - (inPowerArmor ? kSprint_PowerArmorBonus_Seconds : 0.f);
		entryK = (std::max)(0.1f, entryK);

		// Recompute exit K
		float exitK = kSprintExit_BaseWindow
		        + (weaponLerp  * kSprintExit_WeightPenalty_Seconds)
		        + (armLerp     * kSprintExit_ArmPenalty_Seconds)
		        - (speedFactor * kSprintExit_MoveBonus_Seconds)
		        + ((1.0f - apRatio) * kSprintExit_FatiguePenalty_Seconds)
		        + ((1.0f - armCond) * kSprintExit_ArmConditionPenalty_Seconds)
		        - (strBonus    * kSprintExit_StrBonus_Seconds)
		        + (crouchBlend * kSprintExit_CrouchPenalty_Seconds)
		        - (combatPressure * kSprintExit_CombatPressureBonus_Seconds)
		        - (inPowerArmor ? kSprintExit_PowerArmorBonus_Seconds : 0.f);
		exitK = (std::max)(0.1f, exitK);

		// Recompute live blend values
		float sigmoidBlend = ComputeSprintSigmoidBlend(s_sprintCurveTimer);
		float exitBlend = ComputeSprintExitSigmoidBlend(s_sprintExitCurveTimer);

		return DebugData{
			.sprintTracking = s_sprintTracking,
			.sprintCurveTimer = s_sprintCurveTimer,
			.sprintExiting = s_sprintExiting,
			.sprintExitCurveTimer = s_sprintExitCurveTimer,
			.sprintExitFastSettle = s_sprintExitFastSettle,
			.isAirborne = s_wasAirborne,

			.sigmoidBlend = sigmoidBlend,
			.exitBlend = exitBlend,

			// Entry Window components
			.entryBaseWindow = kSprint_BaseWindow,
			.entryWeightPenalty = weaponLerp * kSprint_WeightPenalty_Seconds,
			.entryArmPenalty = armLerp * kSprint_ArmPenalty_Seconds,
			.entrySpeedBonus = speedFactor * kSprint_MoveBonus_Seconds,
			.entryFatiguePenalty = (1.0f - apRatio) * kSprint_FatiguePenalty_Seconds,
			.entryArmConditionPenalty = (1.0f - armCond) * kSprint_ArmConditionPenalty_Seconds,
			.entryStrBonus = strBonus * kSprint_StrBonus_Seconds,
			.entryCrouchPenalty = crouchBlend * kSprint_CrouchPenalty_Seconds,
			.entryCombatPressurePenalty = combatPressure * kSprint_CombatPressurePenalty_Seconds,
			.entryPowerArmorBonus = inPowerArmor ? kSprint_PowerArmorBonus_Seconds : 0.f,
			.entryTotalK = entryK,

			// Exit Window components
			.exitBaseWindow = kSprintExit_BaseWindow,
			.exitWeightPenalty = weaponLerp * kSprintExit_WeightPenalty_Seconds,
			.exitArmPenalty = armLerp * kSprintExit_ArmPenalty_Seconds,
			.exitSpeedBonus = speedFactor * kSprintExit_MoveBonus_Seconds,
			.exitFatiguePenalty = (1.0f - apRatio) * kSprintExit_FatiguePenalty_Seconds,
			.exitArmConditionPenalty = (1.0f - armCond) * kSprintExit_ArmConditionPenalty_Seconds,
			.exitStrBonus = strBonus * kSprintExit_StrBonus_Seconds,
			.exitCrouchPenalty = crouchBlend * kSprintExit_CrouchPenalty_Seconds,
			.exitCombatPressureBonus = combatPressure * kSprintExit_CombatPressureBonus_Seconds,
			.exitPowerArmorBonus = inPowerArmor ? kSprintExit_PowerArmorBonus_Seconds : 0.f,
			.exitTotalK = exitK,

			// Captured offsets
			.exitCapturedOffset = s_sprintExitCapturedEntryOffset,
			.exitCapturedRotOffset = s_sprintExitCapturedEntryRotOffset,

			.lastTransDev = s_lastTransDev
		};
	}
#endif
}
