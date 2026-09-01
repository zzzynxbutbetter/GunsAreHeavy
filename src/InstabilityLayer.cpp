#include "pch.h"
#include "InstabilityLayer.h"
#include "InertiaUpdate.h"
#include "CameraHooks.h"
#include "CQBAiming.h"
#include "RaiseSuppression.h"
#include "ClipSpeed.h"
#include "RelaxedLower.h"
#include "ReloadADSHold.h"
#include "SprintTransition.h"
#include "SpeedLower.h"
#include "CrouchLower.h"
#include "LeanPositioning.h"
#include "LookInertia.h"
#include "PitchLeveling.h"
#include "ProximityLower.h"
#include "JumpImpulse.h"
#include "StrafeRoll.h"
#include "WaterRaise.h"
#include "MathUtils.h"
#include "WeightScaling.h"
#include "SpecialScaling.h"
#include "FatigueSystem.h"
#include "MovementScaling.h"
#include "Flinch.h"

namespace
{
	using namespace InstabilityLayer;

	constexpr float kTwoPi = 6.28318530718f;

	InstabilityLayer::Params s_params{};

	RE::NiPoint3  s_prevRawPos{ FLT_MAX, FLT_MAX, FLT_MAX }; // FLT_MAX = not yet resolved
	RE::NiMatrix3 s_prevRawRotMat;
	float s_prevLeanRoll{ 0.f };

	// See ARCHITECTURE.md#InstabilityLayer for the two-source (world-camera vs. direct-read) architecture.
	RE::NiPoint3  s_prevDirectReadTrans{ 0.f, 0.f, 0.f };
	RE::NiMatrix3 s_prevDirectReadRotMat;

	float s_phase1{ 0.f };
	float s_phase2{ 0.f };
	float s_ampMultSmoothed{ 0.f };

	RE::NiPoint3  s_oscTrans{ 0.f, 0.f, 0.f };
	RE::NiMatrix3 s_oscRot;

#ifdef GUNSAREHEAVY_OVERLAY
	float s_dbgExternalSpeedTrans{ 0.f };
	float s_dbgExternalSpeedRot{ 0.f };
	bool  s_dbgStanceGated{ false };
	bool  s_dbgFireGated{ false };
	bool  s_dbgAnimGateOpen{ false };
	float s_dbgAmpMultRaw{ 0.f };
	float s_dbgRoll{ 0.f };
	float s_dbgPitch{ 0.f };
	float s_dbgYaw{ 0.f };
	float s_dbgMagnitudeMult{ 1.f };
	float s_dbgTauMult{ 1.f };
	float s_dbgWeaponWeightLerp{ 0.f };
	float s_dbgArmArmorWeightLerp{ 0.f };
	float s_dbgStrengthBonus{ 0.f };
	float s_dbgApRatio{ 1.f };
	float s_dbgArmCondition{ 1.f };
	float s_dbgSpeedFactor{ 0.f };
	bool  s_dbgCrouchActive{ false };
	float s_dbgCombatPressure{ 0.f };
	bool  s_dbgInPowerArmor{ false };
#endif

	float ComputeContributorMult(const InstabilityLayer::ScalingTuning& t)
	{
		const float weaponLerp     = std::clamp(WeightScaling::GetWeaponWeightLerp(), 0.f, 1.f);
		const float armLerp        = std::clamp(WeightScaling::GetArmArmorWeightLerp(), 0.f, 1.f);
		const float strBonus       = SpecialScaling::GetStrengthLerp();
		const float apRatio        = FatigueSystem::GetAPRatio();
		const float armCond        = FatigueSystem::GetArmConditionFactor();
		const float speedFactor    = std::clamp(MovementScaling::GetSpeedFactor(), 0.f, 1.f);
		const bool  crouching      = MovementScaling::IsCrouching();
		const bool  inPowerArmor   = SpecialScaling::IsInPowerArmor();
		const float combatPressure = Flinch::GetCombatPressure();

		return 1.0f
		    + weaponLerp * t.weaponWeightPenalty
		    + armLerp * t.armWeightPenalty
		    + speedFactor * t.moveSpeedPenalty
		    + (1.0f - apRatio) * t.fatiguePenalty
		    + (1.0f - armCond) * t.armConditionPenalty
		    + combatPressure * t.combatPressurePenalty
		    - strBonus * t.strengthBonus
		    - (crouching ? t.crouchBonus : 0.f)
		    - (inPowerArmor ? t.powerArmorBonus : 0.f);
	}
}

namespace InstabilityLayer
{
	void Install()
	{
		s_params = Params{};

		s_prevRawPos = { FLT_MAX, FLT_MAX, FLT_MAX };
		s_prevRawRotMat.MakeIdentity();
		s_prevLeanRoll = 0.f;
		s_prevDirectReadTrans = { 0.f, 0.f, 0.f };
		s_prevDirectReadRotMat.MakeIdentity();
		s_phase1 = 0.f;
		s_phase2 = kPhaseOffset;
		s_ampMultSmoothed = 0.f;
		s_oscTrans = { 0.f, 0.f, 0.f };
		s_oscRot.MakeIdentity();
	}

	void Tick(float a_dt)
	{
		// See ARCHITECTURE.md#InstabilityLayer for the two-source architecture and gate list.
		const bool stanceTransitionActive = CameraHooks::IsStanceTransitionActive();
		const bool clipChamberGate = ClipSpeed::IsChamberActive();
		const bool fireGated = RaiseSuppression::IsFireSuppressActive() && !clipChamberGate;

		const bool clipDrawGate = ClipSpeed::IsDrawActive() || ClipSpeed::IsSheatheActive();
		const bool clipReloadGate = ClipSpeed::IsReloadActive();
		const bool relaxedLowerGate = RelaxedLower::IsTransitioning();
		const bool reloadHoldGate = ReloadADSHold::IsActive() && !ReloadADSHold::IsInBeginTransition(); // excludes its masking-only windows
		const bool sprintGate = SprintTransition::IsTracking();
		const bool adsFollowerGate = CameraHooks::IsADSTracking();
		const bool animGateOpen = clipDrawGate || clipChamberGate || clipReloadGate ||
			relaxedLowerGate || reloadHoldGate || sprintGate || adsFollowerGate;
		const bool worldCameraGateOpen = animGateOpen && !stanceTransitionActive && !fireGated;

		float animWeight = 1.0f;
		if (worldCameraGateOpen) {
			animWeight = 0.f;
			if (clipDrawGate)     animWeight = (std::max)(animWeight, s_params.weightClipSpeedDraw);
			if (clipChamberGate)  animWeight = (std::max)(animWeight, s_params.weightClipSpeedChamber);
			if (clipReloadGate)   animWeight = (std::max)(animWeight, s_params.weightClipSpeedReload);
			if (relaxedLowerGate) animWeight = (std::max)(animWeight, s_params.weightRelaxedLower);
			if (reloadHoldGate)   animWeight = (std::max)(animWeight, s_params.weightReloadADSHold);
			if (sprintGate)       animWeight = (std::max)(animWeight, s_params.weightSprintTransition);
			if (adsFollowerGate)  animWeight = (std::max)(animWeight, s_params.weightADSFollower);
		}

		const RE::NiPoint3 curRawPos = CameraHooks::GetWeaponNodeCamRelRenderPos();
		float curRoll{ 0.f }, curPitch{ 0.f }, curYaw{ 0.f };
		CameraHooks::GetBarrelPoseDeviation(curRoll, curPitch, curYaw);
		const RE::NiMatrix3 curRawRotMat = MathUtils::GetCameraRotationMatrix(curRoll, curPitch, curYaw);

		const float curLeanRoll = CameraHooks::GetSmoothedLeanRollRad();

		// Skips the decompose/recompose round-trip at weight==1 (the common case).
		auto WeightRot = [](const RE::NiMatrix3& m, float w) -> RE::NiMatrix3 {
			if (w == 1.0f) return m;
			float r{ 0.f }, p{ 0.f }, y{ 0.f };
			MathUtils::GetEulerAngles(m, r, p, y);
			return MathUtils::GetCameraRotationMatrix(r * w, p * w, y * w);
		};

		// ---- Source 2: direct-read systems ----
		RE::NiPoint3 cqbTrans;
		RE::NiMatrix3 cqbRot;
		CQBAiming::GetNodeContribution(cqbTrans, cqbRot);
		cqbTrans = cqbTrans * s_params.weightCQBAiming;
		cqbRot = WeightRot(cqbRot, s_params.weightCQBAiming);

		RE::NiPoint3 driftTrans;
		RE::NiMatrix3 driftRot;
		InertiaUpdate::GetWeaponDriftContribution(driftTrans, driftRot);
		driftTrans = driftTrans * s_params.weightWeaponDrift;
		driftRot = WeightRot(driftRot, s_params.weightWeaponDrift);

		RE::NiPoint3 flinchTrans;
		RE::NiPoint3 flinchRotEuler;
		InertiaUpdate::GetFlinchContribution(flinchTrans, flinchRotEuler);
		flinchTrans = flinchTrans * s_params.weightFlinch;
		const RE::NiMatrix3 flinchRot = MathUtils::GetCameraRotationMatrix(
			flinchRotEuler.x * s_params.weightFlinch, flinchRotEuler.y * s_params.weightFlinch, flinchRotEuler.z * s_params.weightFlinch);

		RE::NiPoint3 flinchExplosionTrans;
		RE::NiPoint3 flinchExplosionRotEuler;
		InertiaUpdate::GetFlinchExplosionContribution(flinchExplosionTrans, flinchExplosionRotEuler);
		flinchExplosionTrans = flinchExplosionTrans * s_params.weightFlinchExplosion;
		const RE::NiMatrix3 flinchExplosionRot = MathUtils::GetCameraRotationMatrix(
			flinchExplosionRotEuler.x * s_params.weightFlinchExplosion, flinchExplosionRotEuler.y * s_params.weightFlinchExplosion, flinchExplosionRotEuler.z * s_params.weightFlinchExplosion);

		RE::NiPoint3 speedTrans;
		RE::NiMatrix3 speedRot;
		SpeedLower::GetNodeContribution(speedTrans, speedRot);
		speedTrans = speedTrans * s_params.weightSpeedLower;
		speedRot = WeightRot(speedRot, s_params.weightSpeedLower);

		RE::NiPoint3 crouchTrans;
		RE::NiMatrix3 crouchRot;
		CrouchLower::GetNodeContribution(crouchTrans, crouchRot);
		// Compensates crouchBonus's whole-oscillator suppression — see ARCHITECTURE.md#InstabilityLayer.
		const float crouchWeightCompensation = MovementScaling::IsCrouching()
			? 1.0f / (std::max)(1.0f - s_params.magnitudeTuning.crouchBonus, 0.01f)
			: 1.0f;
		const float effectiveCrouchWeight = s_params.weightCrouchLower * crouchWeightCompensation;
		crouchTrans = crouchTrans * effectiveCrouchWeight;
		crouchRot = WeightRot(crouchRot, effectiveCrouchWeight);

		RE::NiPoint3 leanTrans;
		RE::NiMatrix3 leanRot;
		LeanPositioning::GetNodeContribution(leanTrans, leanRot);
		leanTrans = leanTrans * s_params.weightLeanPositioning;
		leanRot = WeightRot(leanRot, s_params.weightLeanPositioning);

		RE::NiPoint3 lookInertiaTrans;
		RE::NiMatrix3 lookInertiaRot;
		LookInertia::GetNodeContribution(lookInertiaTrans, lookInertiaRot);
		lookInertiaTrans = lookInertiaTrans * s_params.weightLookInertia;
		lookInertiaRot = WeightRot(lookInertiaRot, s_params.weightLookInertia);

		RE::NiPoint3 pitchTrans;
		RE::NiMatrix3 pitchRot;
		PitchLeveling::GetNodeContribution(pitchTrans, pitchRot);
		pitchTrans = pitchTrans * s_params.weightPitchLeveling;
		pitchRot = WeightRot(pitchRot, s_params.weightPitchLeveling);

		RE::NiPoint3 proximityTrans;
		RE::NiMatrix3 proximityRot;
		ProximityLower::GetNodeContribution(proximityTrans, proximityRot);
		proximityTrans = proximityTrans * s_params.weightProximityLower;
		proximityRot = WeightRot(proximityRot, s_params.weightProximityLower);

		RE::NiPoint3 jumpTrans;
		RE::NiMatrix3 jumpRot;
		JumpImpulse::GetNodeContribution(jumpTrans, jumpRot);
		jumpTrans = jumpTrans * s_params.weightJumpImpulse;
		jumpRot = WeightRot(jumpRot, s_params.weightJumpImpulse);

		RE::NiPoint3 strafeTrans;
		RE::NiMatrix3 strafeOrbitRot, strafeLegacyRot;
		StrafeRoll::GetNodeContribution(strafeTrans, strafeOrbitRot, strafeLegacyRot);
		strafeTrans = strafeTrans * s_params.weightStrafeRoll;
		const RE::NiMatrix3 strafeRot = WeightRot(MathUtils::MatMul(strafeOrbitRot, strafeLegacyRot), s_params.weightStrafeRoll);

		RE::NiPoint3 waterTrans;
		RE::NiMatrix3 waterRot;
		WaterRaise::GetNodeContribution(waterTrans, waterRot);
		waterTrans = waterTrans * s_params.weightWaterRaise;
		waterRot = WeightRot(waterRot, s_params.weightWaterRaise);

		const RE::NiPoint3 curDirectReadTrans = cqbTrans + driftTrans + flinchTrans + flinchExplosionTrans + speedTrans + crouchTrans
			+ leanTrans + lookInertiaTrans + pitchTrans + proximityTrans + jumpTrans + strafeTrans + waterTrans;
		const RE::NiMatrix3 curDirectReadRotMat = MathUtils::MatMul(cqbRot,
			MathUtils::MatMul(driftRot,
			MathUtils::MatMul(flinchRot,
			MathUtils::MatMul(flinchExplosionRot,
			MathUtils::MatMul(speedRot,
			MathUtils::MatMul(crouchRot,
			MathUtils::MatMul(leanRot,
			MathUtils::MatMul(lookInertiaRot,
			MathUtils::MatMul(pitchRot,
			MathUtils::MatMul(proximityRot,
			MathUtils::MatMul(jumpRot,
			MathUtils::MatMul(strafeRot, waterRot))))))))))));

		RE::NiPoint3 externalDeltaTrans{ 0.f, 0.f, 0.f };
		RE::NiPoint3 externalDeltaRot{ 0.f, 0.f, 0.f };

		// ---- Source 1: world-camera swing, gated ----
		if (curRawPos.x != FLT_MAX) {
			if (s_prevRawPos.x == FLT_MAX || !worldCameraGateOpen) {
				s_prevRawPos = curRawPos;
				s_prevRawRotMat = curRawRotMat;
				s_prevLeanRoll = curLeanRoll;
			} else {
				const RE::NiPoint3 worldDeltaTrans = curRawPos - s_prevRawPos;

				// Transpose-multiply, not Euler subtraction — see ARCHITECTURE.md#InstabilityLayer.
				const RE::NiMatrix3 worldDeltaRotMat = MathUtils::MatMul(MathUtils::MatTranspose(s_prevRawRotMat), curRawRotMat);
				float dRoll{ 0.f }, dPitch{ 0.f }, dYaw{ 0.f };
				MathUtils::GetEulerAngles(worldDeltaRotMat, dRoll, dPitch, dYaw);
				RE::NiPoint3 worldDeltaRot{ dRoll, dPitch, dYaw };

				worldDeltaRot.x -= (curLeanRoll - s_prevLeanRoll);

				externalDeltaTrans = externalDeltaTrans + worldDeltaTrans * animWeight;
				externalDeltaRot = externalDeltaRot + worldDeltaRot * animWeight;

				s_prevRawPos = curRawPos;
				s_prevRawRotMat = curRawRotMat;
				s_prevLeanRoll = curLeanRoll;
			}
		} else {
			s_prevRawPos = curRawPos;
		}

		// ---- Source 2: direct-read systems, ungated ----
		{
			const RE::NiPoint3 directDeltaTrans = curDirectReadTrans - s_prevDirectReadTrans;
			const RE::NiMatrix3 directDeltaRotMat = MathUtils::MatMul(MathUtils::MatTranspose(s_prevDirectReadRotMat), curDirectReadRotMat);
			float cdRoll{ 0.f }, cdPitch{ 0.f }, cdYaw{ 0.f };
			MathUtils::GetEulerAngles(directDeltaRotMat, cdRoll, cdPitch, cdYaw);

			externalDeltaTrans = externalDeltaTrans + directDeltaTrans;
			externalDeltaRot = externalDeltaRot + RE::NiPoint3{ cdRoll, cdPitch, cdYaw };

			s_prevDirectReadTrans = curDirectReadTrans;
			s_prevDirectReadRotMat = curDirectReadRotMat;
		}

		const float dtSafe = (std::max)(a_dt, 1e-4f);
		const float externalSpeedTrans = std::sqrt(MathUtils::LenSq(externalDeltaTrans)) / dtSafe;
		const float externalSpeedRot   = std::sqrt(MathUtils::LenSq(externalDeltaRot)) / dtSafe;

		// ---- Oscillation ----
		const float ampMultRawTrans = MathUtils::SmoothStep01(externalSpeedTrans / s_params.externalRefSpeedTrans);
		const float ampMultRawRot   = MathUtils::SmoothStep01(externalSpeedRot / s_params.externalRefSpeedRot);
		const float ampMultRaw = (std::max)(ampMultRawTrans, ampMultRawRot);

		const float magnitudeMult = ComputeContributorMult(s_params.magnitudeTuning);
		const float tauMult = ComputeContributorMult(s_params.tauTuning);

		const float smoothAlpha = std::clamp(dtSafe / (std::max)(s_params.ampSmoothingTau * tauMult, 1e-3f), 0.f, 1.f);
		s_ampMultSmoothed += (ampMultRaw - s_ampMultSmoothed) * smoothAlpha;

		if (kEnabled) {
			s_phase1 = std::fmod(s_phase1 + s_params.oscFreqPrimary * kTwoPi * a_dt, kTwoPi);
			s_phase2 = std::fmod(s_phase2 + s_params.oscFreqSecond * kTwoPi * a_dt, kTwoPi);

			const float roll  = s_ampMultSmoothed * MathUtils::DegToRad(s_params.maxOscRollDeg  * magnitudeMult) * std::sin(s_phase1);
			const float pitch = s_ampMultSmoothed * MathUtils::DegToRad(s_params.maxOscPitchDeg * magnitudeMult) * std::sin(s_phase2);
			const float yaw   = s_ampMultSmoothed * MathUtils::DegToRad(s_params.maxOscYawDeg   * magnitudeMult) * std::cos(s_phase1);

			s_oscRot = MathUtils::GetCameraRotationMatrix(roll, pitch, yaw);

			// Pivot-compensation translation (same convention as FatigueOscillator::Tick).
			const RE::NiPoint3 pivot(0.f, 25.f, -8.f);
			const RE::NiPoint3 rotatedPivot = MathUtils::MatVecMul(s_oscRot, pivot);
			s_oscTrans = {
				pivot.x - rotatedPivot.x,
				pivot.y - rotatedPivot.y,
				pivot.z - rotatedPivot.z
			};

#ifdef GUNSAREHEAVY_OVERLAY
			s_dbgRoll = roll;
			s_dbgPitch = pitch;
			s_dbgYaw = yaw;
#endif
		} else {
			s_oscTrans = { 0.f, 0.f, 0.f };
			s_oscRot.MakeIdentity();
#ifdef GUNSAREHEAVY_OVERLAY
			s_dbgRoll = 0.f;
			s_dbgPitch = 0.f;
			s_dbgYaw = 0.f;
#endif
		}

#ifdef GUNSAREHEAVY_OVERLAY
		s_dbgExternalSpeedTrans = externalSpeedTrans;
		s_dbgExternalSpeedRot = externalSpeedRot;
		s_dbgStanceGated = stanceTransitionActive;
		s_dbgFireGated = fireGated;
		s_dbgAnimGateOpen = animGateOpen;
		s_dbgAmpMultRaw = ampMultRaw;
		s_dbgMagnitudeMult = magnitudeMult;
		s_dbgTauMult = tauMult;
		s_dbgWeaponWeightLerp = std::clamp(WeightScaling::GetWeaponWeightLerp(), 0.f, 1.f);
		s_dbgArmArmorWeightLerp = std::clamp(WeightScaling::GetArmArmorWeightLerp(), 0.f, 1.f);
		s_dbgStrengthBonus = SpecialScaling::GetStrengthLerp();
		s_dbgApRatio = FatigueSystem::GetAPRatio();
		s_dbgArmCondition = FatigueSystem::GetArmConditionFactor();
		s_dbgSpeedFactor = std::clamp(MovementScaling::GetSpeedFactor(), 0.f, 1.f);
		s_dbgCrouchActive = MovementScaling::IsCrouching();
		s_dbgCombatPressure = Flinch::GetCombatPressure();
		s_dbgInPowerArmor = SpecialScaling::IsInPowerArmor();
#endif
	}

	void Reset()
	{
		s_prevRawPos = { FLT_MAX, FLT_MAX, FLT_MAX };
		s_prevRawRotMat.MakeIdentity();
		s_prevLeanRoll = 0.f;
		s_prevDirectReadTrans = { 0.f, 0.f, 0.f };
		s_prevDirectReadRotMat.MakeIdentity();
		s_phase1 = 0.f;
		s_phase2 = kPhaseOffset;
		s_ampMultSmoothed = 0.f;
		s_oscTrans = { 0.f, 0.f, 0.f };
		s_oscRot.MakeIdentity();
	}

	void SetParams(const Params& params)
	{
		s_params = params;
	}

	Params GetParams()
	{
		return s_params;
	}

	void GetOscillationTransform(RE::NiPoint3& outTrans, RE::NiMatrix3& outRot)
	{
		outTrans = s_oscTrans;
		outRot = s_oscRot;
	}

#ifdef GUNSAREHEAVY_OVERLAY
	DebugData GetDebugData()
	{
		return DebugData{
			.enabled = kEnabled,
			.externalSpeedTrans = s_dbgExternalSpeedTrans,
			.externalSpeedRot = s_dbgExternalSpeedRot,
			.stanceTransitionGated = s_dbgStanceGated,
			.fireGated = s_dbgFireGated,
			.animGateOpen = s_dbgAnimGateOpen,
			.oscPhase1 = s_phase1,
			.oscPhase2 = s_phase2,
			.ampMultRaw = s_dbgAmpMultRaw,
			.ampMult = s_ampMultSmoothed,
			.currentRoll = s_dbgRoll,
			.currentPitch = s_dbgPitch,
			.currentYaw = s_dbgYaw,
			.magnitudeMult = s_dbgMagnitudeMult,
			.tauMult = s_dbgTauMult,
			.weaponWeightLerp = s_dbgWeaponWeightLerp,
			.armArmorWeightLerp = s_dbgArmArmorWeightLerp,
			.strengthBonus = s_dbgStrengthBonus,
			.apRatio = s_dbgApRatio,
			.armCondition = s_dbgArmCondition,
			.speedFactor = s_dbgSpeedFactor,
			.crouchActive = s_dbgCrouchActive,
			.combatPressure = s_dbgCombatPressure,
			.inPowerArmor = s_dbgInPowerArmor,
		};
	}
#endif
}
