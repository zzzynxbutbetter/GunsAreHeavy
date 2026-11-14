#include "pch.h"
#include "SprintTransition.h"
#include "InertiaUpdate.h"
#include "MathUtils.h"
#include "WeightScaling.h"
#include "SpecialScaling.h"
#include "FatigueSystem.h"
#include "MovementScaling.h"
#include "Flinch.h"
#include "MotionLimits.h"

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

	struct WindowInputs
	{
		float weaponLerp = 0.f, armLerp = 0.f, strBonus = 0.f, apRatio = 1.f, armCond = 1.f;
		float speedFactor = 0.f, crouchBlend = 0.f, combatPressure = 0.f;
		bool  inPowerArmor = false;
	};

	struct WindowTerms
	{
		float base = 0.f, weight = 0.f, arm = 0.f, speed = 0.f, fatigue = 0.f;
		float armCond = 0.f, str = 0.f, crouch = 0.f, combat = 0.f, powerArmor = 0.f, total = 0.f;
	};

	// While any simulate toggle in a pool is on, every other term reads neutral and the toggled term maxes.
	inline WindowInputs ReadInputs(bool a_simWeight, bool a_simArm, bool a_simFatigue, bool a_simStr,
	                               bool a_simMove, bool a_simCrouch, bool a_simPA, bool a_simArmCond, bool a_simCombat)
	{
		WindowInputs in;
		const bool anySim = a_simWeight || a_simArm || a_simFatigue || a_simStr || a_simMove ||
		                    a_simCrouch || a_simPA || a_simArmCond || a_simCombat;
		if (!anySim) {
			in.weaponLerp     = WeightScaling::GetWeaponWeightLerp();
			in.armLerp        = WeightScaling::GetArmArmorWeightLerp();
			in.strBonus       = SpecialScaling::GetStrengthLerp();
			in.apRatio        = FatigueSystem::GetAPRatio();
			in.armCond        = FatigueSystem::GetArmConditionFactor();
			in.speedFactor    = std::clamp(MovementScaling::GetSpeedFactor(), 0.0f, 1.0f);
			in.crouchBlend    = MovementScaling::GetCrouchBlend();
			in.combatPressure = Flinch::GetCombatPressure();
			in.inPowerArmor   = SpecialScaling::IsInPowerArmor();
			return in;
		}
		if (a_simWeight)  in.weaponLerp = 1.f;
		if (a_simArm)     in.armLerp = 1.f;
		if (a_simFatigue) in.apRatio = 0.f;
		if (a_simStr)     in.strBonus = 1.f;
		if (a_simMove)    in.speedFactor = 1.f;
		if (a_simCrouch)  in.crouchBlend = 1.f;
		if (a_simPA)      in.inPowerArmor = true;
		if (a_simArmCond) in.armCond = 0.f;
		if (a_simCombat)  in.combatPressure = 1.f;
		return in;
	}

	inline WindowInputs ReadEntryInputs()
	{
		return ReadInputs(kSimEntryWeightPenalty, kSimEntryArmPenalty, kSimEntryFatiguePenalty, kSimEntryStrBonus,
		                  kSimEntryMoveBonus, kSimEntryCrouchPenalty, kSimEntryPowerArmorBonus,
		                  kSimEntryArmConditionPenalty, kSimEntryCombatPressure);
	}

	inline WindowInputs ReadExitInputs()
	{
		return ReadInputs(kSimExitWeightPenalty, kSimExitArmPenalty, kSimExitFatiguePenalty, kSimExitStrBonus,
		                  kSimExitMoveBonus, kSimExitCrouchPenalty, kSimExitPowerArmorBonus,
		                  kSimExitArmConditionPenalty, kSimExitCombatPressure);
	}

	inline WindowTerms ComputeEntryTerms(const WindowInputs& in)
	{
		WindowTerms t;
		t.base       = kSprint_BaseWindow.value;
		t.weight     = in.weaponLerp * kSprint_WeightPenalty_Seconds.value;
		t.arm        = in.armLerp * kSprint_ArmPenalty_Seconds.value;
		t.speed      = in.speedFactor * kSprint_MoveBonus_Seconds.value;
		t.fatigue    = (1.0f - in.apRatio) * kSprint_FatiguePenalty_Seconds.value;
		t.armCond    = (1.0f - in.armCond) * kSprint_ArmConditionPenalty_Seconds.value;
		t.str        = in.strBonus * kSprint_StrBonus_Seconds.value;
		t.crouch     = in.crouchBlend * kSprint_CrouchPenalty_Seconds.value;
		t.combat     = in.combatPressure * kSprint_CombatPressurePenalty_Seconds.value;
		t.powerArmor = in.inPowerArmor ? kSprint_PowerArmorBonus_Seconds.value : 0.f;
		t.total      = (std::max)(kSprintEntry_MinWindow.value,
		                          t.base + t.weight + t.arm - t.speed + t.fatigue + t.armCond - t.str + t.crouch + t.combat - t.powerArmor);
		return t;
	}

	inline WindowTerms ComputeExitTerms(const WindowInputs& in)
	{
		WindowTerms t;
		t.base       = kSprintExit_BaseWindow.value;
		t.weight     = in.weaponLerp * kSprintExit_WeightPenalty_Seconds.value;
		t.arm        = in.armLerp * kSprintExit_ArmPenalty_Seconds.value;
		t.speed      = in.speedFactor * kSprintExit_MoveBonus_Seconds.value;
		t.fatigue    = (1.0f - in.apRatio) * kSprintExit_FatiguePenalty_Seconds.value;
		t.armCond    = (1.0f - in.armCond) * kSprintExit_ArmConditionPenalty_Seconds.value;
		t.str        = in.strBonus * kSprintExit_StrBonus_Seconds.value;
		t.crouch     = in.crouchBlend * kSprintExit_CrouchPenalty_Seconds.value;
		t.combat     = in.combatPressure * kSprintExit_CombatPressureBonus_Seconds.value;
		t.powerArmor = in.inPowerArmor ? kSprintExit_PowerArmorBonus_Seconds.value : 0.f;
		t.total      = (std::max)(kSprintExit_MinWindow.value,
		                          t.base + t.weight + t.arm - t.speed + t.fatigue + t.armCond - t.str + t.crouch - t.combat - t.powerArmor);
		return t;
	}

	// Hill curve t^n / (K^n + t^n) in ratio form so a large n cannot overflow.
	inline float HillBlend(float t, float K, float n)
	{
		if (t <= 0.0f) return 0.0f;
		return 1.0f / (1.0f + std::pow(K / t, n));
	}

	// Returns [kSprint_MinBlend, 1.0] based on elapsed sprint time via the Hill equation.
	inline float ComputeSprintSigmoidBlend(float t)
	{
		const float minBlend = kSprint_MinBlend.value;
		if (t <= 0.0f) return minBlend;
		const float K = ComputeEntryTerms(ReadEntryInputs()).total;
		const float s = HillBlend(t, K, kSprintEntry_Steepness.value);
		return (std::clamp)(minBlend + (1.0f - minBlend) * s, minBlend, 1.0f);
	}

	// No MinBlend floor here — exit must start at exitNeg=1.0 exactly, or a floor discards
	// part of the entry curve's handoff value in one frame.
	inline float ComputeSprintExitSigmoidBlend(float t)
	{
		if (t <= 0.0f) return 0.0f;
		const float K = ComputeExitTerms(ReadExitInputs()).total;
		return (std::clamp)(HillBlend(t, K, kSprintExit_Steepness.value), 0.0f, 1.0f);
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
	            bool sprinting, bool isAirborne, float dt, const RE::NiPoint3& a_stanceDeltaScreen)
	{
		const float rotLimit = MotionLimits::RotSpikeRad();
		if (!kEnabled.value) {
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

		// Runs before the sprint/no-sprint branch so the residual is available to both this frame.
		// Also fires on jumpJustStarted, treating a jump as a sprint-exit to resist the weapon's rise.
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

		// Computed every frame regardless of sprint state; timer advances after sampling so frame 0
		// gives exitNeg=1.0. Continues fading alongside a new entry if re-sprinting mid-exit.
		RE::NiPoint3 exitResidualTrans{ 0.f, 0.f, 0.f };
		RE::NiPoint3 exitResidualRot{ 0.f, 0.f, 0.f };
		if (s_sprintExiting) {
			RE::NiMatrix3 relRot = MathUtils::MatMul(MathUtils::MatTranspose(s_sprintExitStartRelRotMatrix), relRotMatrix);
			RE::NiPoint3  relRotEuler;
			MathUtils::GetEulerAngles(relRot, relRotEuler.x, relRotEuler.y, relRotEuler.z);

			// Screen frame (X=right,Y=up,Z=fwd) reordered to (Y,Z,X) for VecMatMul, reordered back after.
			RE::NiPoint3 initialRelPosGame = { s_sprintExitStartRelPos.y, s_sprintExitStartRelPos.z, s_sprintExitStartRelPos.x };
			RE::NiPoint3 relPosScreenGame2 = { relPosScreen.y, relPosScreen.z, relPosScreen.x };
			RE::NiPoint3 transDevGame = relPosScreenGame2 - MathUtils::VecMatMul(initialRelPosGame, relRot);
			RE::NiPoint3 transDev = { transDevGame.z, transDevGame.x, transDevGame.y };

			// A lever-arm vector rooted at the exit-start pose, not a world-fixed delta: re-rotate it by relRot or it desyncs
			// from transDev (same issue as ReloadADSHold's exit path).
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

				transOk = MathUtils::LenSq(RE::NiPoint3{ sprintTransDelta.x + a_stanceDeltaScreen.x, sprintTransDelta.y + a_stanceDeltaScreen.y, sprintTransDelta.z + a_stanceDeltaScreen.z }) < MotionLimits::kTeleportDistSq;
				rotOk   = std::abs(sprintRotDelta.x) < rotLimit &&
				          std::abs(sprintRotDelta.y) < rotLimit &&
				          std::abs(sprintRotDelta.z) < rotLimit;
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
				const float exitDt = dt * (s_sprintExitFastSettle ? kSprintExit_FastSettleRate.value : 1.0f);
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

		// Gated on !isAirborne — during a jump the exit residual (else branch) provides rise drag,
		// and entry init must wait until landing.
		if (s_sprintTracking && !isAirborne) {

			if (s_sprintStartRelPos.x == FLT_MAX) {
				// Do NOT clear exit state here — it fades independently and is added to the entry
				// offset below, avoiding a snap on re-sprint.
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

				transOk = MathUtils::LenSq(RE::NiPoint3{ sprintTransDelta.x + a_stanceDeltaScreen.x, sprintTransDelta.y + a_stanceDeltaScreen.y, sprintTransDelta.z + a_stanceDeltaScreen.z }) < MotionLimits::kTeleportDistSq;
				rotOk   = std::abs(sprintRotDelta.x) < rotLimit &&
				          std::abs(sprintRotDelta.y) < rotLimit &&
				          std::abs(sprintRotDelta.z) < rotLimit;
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
		const WindowTerms e = ComputeEntryTerms(ReadEntryInputs());
		const WindowTerms x = ComputeExitTerms(ReadExitInputs());

		return DebugData{
			.sprintTracking = s_sprintTracking,
			.sprintCurveTimer = s_sprintCurveTimer,
			.sprintExiting = s_sprintExiting,
			.sprintExitCurveTimer = s_sprintExitCurveTimer,
			.sprintExitFastSettle = s_sprintExitFastSettle,
			.isAirborne = s_wasAirborne,

			.sigmoidBlend = ComputeSprintSigmoidBlend(s_sprintCurveTimer),
			.exitBlend = ComputeSprintExitSigmoidBlend(s_sprintExitCurveTimer),

			// Entry Window components
			.entryBaseWindow = e.base,
			.entryWeightPenalty = e.weight,
			.entryArmPenalty = e.arm,
			.entrySpeedBonus = e.speed,
			.entryFatiguePenalty = e.fatigue,
			.entryArmConditionPenalty = e.armCond,
			.entryStrBonus = e.str,
			.entryCrouchPenalty = e.crouch,
			.entryCombatPressurePenalty = e.combat,
			.entryPowerArmorBonus = e.powerArmor,
			.entryTotalK = e.total,

			// Exit Window components
			.exitBaseWindow = x.base,
			.exitWeightPenalty = x.weight,
			.exitArmPenalty = x.arm,
			.exitSpeedBonus = x.speed,
			.exitFatiguePenalty = x.fatigue,
			.exitArmConditionPenalty = x.armCond,
			.exitStrBonus = x.str,
			.exitCrouchPenalty = x.crouch,
			.exitCombatPressureBonus = x.combat,
			.exitPowerArmorBonus = x.powerArmor,
			.exitTotalK = x.total,

			// Captured offsets
			.exitCapturedOffset = s_sprintExitCapturedEntryOffset,
			.exitCapturedRotOffset = s_sprintExitCapturedEntryRotOffset,

			.lastTransDev = s_lastTransDev
		};
	}
#endif
}
