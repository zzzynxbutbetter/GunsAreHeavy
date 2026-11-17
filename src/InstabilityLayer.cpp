#include "pch.h"
#include "SimIsolation.h"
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

	RE::NiPoint3  s_prevRawPos{ FLT_MAX, FLT_MAX, FLT_MAX }; // FLT_MAX = not yet resolved
	RE::NiMatrix3 s_prevRawRotMat;
	float s_prevLeanRoll{ 0.f };

	// See ARCHITECTURE.md#InstabilityLayer for the two-source (world-camera vs. direct-read) architecture.
	RE::NiPoint3  s_prevDirectReadTrans{ 0.f, 0.f, 0.f };
	RE::NiMatrix3 s_prevDirectReadRotMat;
	bool s_directReadSeeded{ false }; // false = seed on the next Tick() instead of reading a delta

	// Three genuinely independent oscillators — see InstabilityLayer.h's kOscFreqRoll/Pitch/Yaw
	// comment and ARCHITECTURE.md#InstabilityLayer.
	float s_phaseRoll{ 0.f };
	float s_phasePitch{ 0.f };
	float s_phaseYaw{ 0.f };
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

	// Live inputs for each Scaling group's ComputeXxxMult, isolated per group (Magnitude and Tau).
	// See ARCHITECTURE.md#InstabilityLayer.
	struct ContributorInputs
	{
		float weaponLerp;
		float armLerp;
		float strBonus;
		float apRatio;
		float armCond;
		float speedFactor;
		float combatPressure;
		bool  crouching;
		bool  inPowerArmor;
	};

	ContributorInputs ComputeMagnitudeInputs()
	{
		const bool anySim = kSimMagWeaponWeightPenalty || kSimMagArmWeightPenalty ||
			kSimMagMoveSpeedPenalty || kSimMagFatiguePenalty || kSimMagArmConditionPenalty ||
			kSimMagCombatPressurePenalty || kSimMagStrengthBonus || kSimMagCrouchBonus ||
			kSimMagPowerArmorBonus;

		ContributorInputs in;
		in.weaponLerp = SimIsolation::Lerp(kSimMagWeaponWeightPenalty, anySim, std::clamp(WeightScaling::GetWeaponWeightLerp(), 0.f, 1.f));
		in.armLerp = SimIsolation::Lerp(kSimMagArmWeightPenalty, anySim, std::clamp(WeightScaling::GetArmArmorWeightLerp(), 0.f, 1.f));
		in.speedFactor = SimIsolation::Lerp(kSimMagMoveSpeedPenalty, anySim, std::clamp(MovementScaling::GetSpeedFactor(), 0.f, 1.f));
		in.apRatio = SimIsolation::Factor(kSimMagFatiguePenalty, anySim, FatigueSystem::GetAPRatio());
		in.armCond = SimIsolation::Factor(kSimMagArmConditionPenalty, anySim, FatigueSystem::GetArmConditionFactor());
		in.combatPressure = SimIsolation::Lerp(kSimMagCombatPressurePenalty, anySim, Flinch::GetCombatPressure());
		in.strBonus = SimIsolation::Lerp(kSimMagStrengthBonus, anySim, SpecialScaling::GetStrengthLerp());
		in.crouching = SimIsolation::Flag(kSimMagCrouchBonus, anySim, MovementScaling::IsCrouching());
		in.inPowerArmor = SimIsolation::Flag(kSimMagPowerArmorBonus, anySim, SpecialScaling::IsInPowerArmor());
		return in;
	}

	ContributorInputs ComputeTauInputs()
	{
		const bool anySim = kSimTauWeaponWeightPenalty || kSimTauArmWeightPenalty ||
			kSimTauMoveSpeedPenalty || kSimTauFatiguePenalty || kSimTauArmConditionPenalty ||
			kSimTauCombatPressurePenalty || kSimTauStrengthBonus || kSimTauCrouchBonus ||
			kSimTauPowerArmorBonus;

		ContributorInputs in;
		in.weaponLerp = SimIsolation::Lerp(kSimTauWeaponWeightPenalty, anySim, std::clamp(WeightScaling::GetWeaponWeightLerp(), 0.f, 1.f));
		in.armLerp = SimIsolation::Lerp(kSimTauArmWeightPenalty, anySim, std::clamp(WeightScaling::GetArmArmorWeightLerp(), 0.f, 1.f));
		in.speedFactor = SimIsolation::Lerp(kSimTauMoveSpeedPenalty, anySim, std::clamp(MovementScaling::GetSpeedFactor(), 0.f, 1.f));
		in.apRatio = SimIsolation::Factor(kSimTauFatiguePenalty, anySim, FatigueSystem::GetAPRatio());
		in.armCond = SimIsolation::Factor(kSimTauArmConditionPenalty, anySim, FatigueSystem::GetArmConditionFactor());
		in.combatPressure = SimIsolation::Lerp(kSimTauCombatPressurePenalty, anySim, Flinch::GetCombatPressure());
		in.strBonus = SimIsolation::Lerp(kSimTauStrengthBonus, anySim, SpecialScaling::GetStrengthLerp());
		in.crouching = SimIsolation::Flag(kSimTauCrouchBonus, anySim, MovementScaling::IsCrouching());
		in.inPowerArmor = SimIsolation::Flag(kSimTauPowerArmorBonus, anySim, SpecialScaling::IsInPowerArmor());
		return in;
	}

	float ComputeMagnitudeMult(const ContributorInputs& in)
	{
		return 1.0f
		    + in.weaponLerp * kMagWeaponWeightPenalty
		    + in.armLerp * kMagArmWeightPenalty
		    + in.speedFactor * kMagMoveSpeedPenalty
		    + (1.0f - in.apRatio) * kMagFatiguePenalty
		    + (1.0f - in.armCond) * kMagArmConditionPenalty
		    + in.combatPressure * kMagCombatPressurePenalty
		    - in.strBonus * kMagStrengthBonus
		    - (in.crouching ? kMagCrouchBonus.value : 0.f)
		    - (in.inPowerArmor ? kMagPowerArmorBonus.value : 0.f);
	}

	float ComputeTauMult(const ContributorInputs& in)
	{
		return 1.0f
		    + in.weaponLerp * kTauWeaponWeightPenalty
		    + in.armLerp * kTauArmWeightPenalty
		    + in.speedFactor * kTauMoveSpeedPenalty
		    + (1.0f - in.apRatio) * kTauFatiguePenalty
		    + (1.0f - in.armCond) * kTauArmConditionPenalty
		    + in.combatPressure * kTauCombatPressurePenalty
		    - in.strBonus * kTauStrengthBonus
		    - (in.crouching ? kTauCrouchBonus.value : 0.f)
		    - (in.inPowerArmor ? kTauPowerArmorBonus.value : 0.f);
	}
}

namespace InstabilityLayer
{
	void Install()
	{
		s_prevRawPos = { FLT_MAX, FLT_MAX, FLT_MAX };
		s_prevRawRotMat.MakeIdentity();
		s_prevLeanRoll = 0.f;
		s_prevDirectReadTrans = { 0.f, 0.f, 0.f };
		s_prevDirectReadRotMat.MakeIdentity();
		s_directReadSeeded = false;
		s_phaseRoll = 0.f;
		s_phasePitch = 0.f;
		s_phaseYaw = 0.f;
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
			if (clipDrawGate)     animWeight = (std::max)(animWeight, kWeightClipSpeedDraw.value);
			if (clipChamberGate)  animWeight = (std::max)(animWeight, kWeightClipSpeedChamber.value);
			if (clipReloadGate)   animWeight = (std::max)(animWeight, kWeightClipSpeedReload.value);
			if (relaxedLowerGate) animWeight = (std::max)(animWeight, kWeightRelaxedLower.value);
			if (reloadHoldGate)   animWeight = (std::max)(animWeight, kWeightReloadADSHold.value);
			if (sprintGate)       animWeight = (std::max)(animWeight, kWeightSprintTransition.value);
			if (adsFollowerGate)  animWeight = (std::max)(animWeight, kWeightADSFollower.value);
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
		cqbTrans = cqbTrans * kWeightCQBAiming.value;
		cqbRot = WeightRot(cqbRot, kWeightCQBAiming.value);

		RE::NiPoint3 driftTrans;
		RE::NiMatrix3 driftRot;
		InertiaUpdate::GetWeaponDriftContribution(driftTrans, driftRot);
		driftTrans = driftTrans * kWeightWeaponDrift.value;
		driftRot = WeightRot(driftRot, kWeightWeaponDrift.value);

		RE::NiPoint3 flinchTrans;
		RE::NiPoint3 flinchRotEuler;
		InertiaUpdate::GetFlinchContribution(flinchTrans, flinchRotEuler);
		flinchTrans = flinchTrans * kWeightFlinch.value;
		const RE::NiMatrix3 flinchRot = MathUtils::GetCameraRotationMatrix(
			flinchRotEuler.x * kWeightFlinch.value, flinchRotEuler.y * kWeightFlinch.value, flinchRotEuler.z * kWeightFlinch.value);

		RE::NiPoint3 flinchExplosionTrans;
		RE::NiPoint3 flinchExplosionRotEuler;
		InertiaUpdate::GetFlinchExplosionContribution(flinchExplosionTrans, flinchExplosionRotEuler);
		flinchExplosionTrans = flinchExplosionTrans * kWeightFlinchExplosion.value;
		const RE::NiMatrix3 flinchExplosionRot = MathUtils::GetCameraRotationMatrix(
			flinchExplosionRotEuler.x * kWeightFlinchExplosion.value, flinchExplosionRotEuler.y * kWeightFlinchExplosion.value, flinchExplosionRotEuler.z * kWeightFlinchExplosion.value);

		RE::NiPoint3 speedTrans;
		RE::NiMatrix3 speedRot;
		SpeedLower::GetNodeContribution(speedTrans, speedRot);
		speedTrans = speedTrans * kWeightSpeedLower.value;
		speedRot = WeightRot(speedRot, kWeightSpeedLower.value);

		RE::NiPoint3 crouchTrans;
		RE::NiMatrix3 crouchRot;
		CrouchLower::GetNodeContribution(crouchTrans, crouchRot);
		// Compensates crouchBonus's whole-oscillator suppression — see ARCHITECTURE.md#InstabilityLayer.
		const float crouchWeightCompensation = MovementScaling::IsCrouching()
			? 1.0f / (std::max)(1.0f - kMagCrouchBonus.value, 0.01f)
			: 1.0f;
		const float effectiveCrouchWeight = kWeightCrouchLower.value * crouchWeightCompensation;
		crouchTrans = crouchTrans * effectiveCrouchWeight;
		crouchRot = WeightRot(crouchRot, effectiveCrouchWeight);

		RE::NiPoint3 leanTrans;
		RE::NiMatrix3 leanRot;
		LeanPositioning::GetNodeContribution(leanTrans, leanRot);
		leanTrans = leanTrans * kWeightLeanPositioning.value;
		leanRot = WeightRot(leanRot, kWeightLeanPositioning.value);

		RE::NiPoint3 lookInertiaTrans;
		RE::NiMatrix3 lookInertiaRot;
		LookInertia::GetNodeContribution(lookInertiaTrans, lookInertiaRot);
		lookInertiaTrans = lookInertiaTrans * kWeightLookInertia.value;
		lookInertiaRot = WeightRot(lookInertiaRot, kWeightLookInertia.value);

		RE::NiPoint3 pitchTrans;
		RE::NiMatrix3 pitchRot;
		PitchLeveling::GetNodeContribution(pitchTrans, pitchRot);
		pitchTrans = pitchTrans * kWeightPitchLeveling.value;
		pitchRot = WeightRot(pitchRot, kWeightPitchLeveling.value);

		RE::NiPoint3 proximityTrans;
		RE::NiMatrix3 proximityRot;
		ProximityLower::GetNodeContribution(proximityTrans, proximityRot);
		proximityTrans = proximityTrans * kWeightProximityLower.value;
		proximityRot = WeightRot(proximityRot, kWeightProximityLower.value);

		RE::NiPoint3 jumpTrans;
		RE::NiMatrix3 jumpRot;
		JumpImpulse::GetNodeContribution(jumpTrans, jumpRot);
		jumpTrans = jumpTrans * kWeightJumpImpulse.value;
		jumpRot = WeightRot(jumpRot, kWeightJumpImpulse.value);

		RE::NiPoint3 strafeTrans;
		RE::NiMatrix3 strafeOrbitRot, strafeLegacyRot;
		StrafeRoll::GetNodeContribution(strafeTrans, strafeOrbitRot, strafeLegacyRot);
		strafeTrans = strafeTrans * kWeightStrafeRoll.value;
		const RE::NiMatrix3 strafeRot = WeightRot(MathUtils::MatMul(strafeOrbitRot, strafeLegacyRot), kWeightStrafeRoll.value);

		RE::NiPoint3 waterTrans;
		RE::NiMatrix3 waterRot;
		WaterRaise::GetNodeContribution(waterTrans, waterRot);
		waterTrans = waterTrans * kWeightWaterRaise.value;
		waterRot = WeightRot(waterRot, kWeightWaterRaise.value);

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
		if (!s_directReadSeeded) {
			s_prevDirectReadTrans = curDirectReadTrans;
			s_prevDirectReadRotMat = curDirectReadRotMat;
			s_directReadSeeded = true;
		} else {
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
		const float ampMultRawTrans = MathUtils::SmoothStep01(externalSpeedTrans / kExternalRefSpeedTrans);
		const float ampMultRawRot   = MathUtils::SmoothStep01(externalSpeedRot / MathUtils::DegToRad(kExternalRefSpeedRotDeg));
		const float ampMultRaw = (std::max)(ampMultRawTrans, ampMultRawRot);

		const float magnitudeMult = ComputeMagnitudeMult(ComputeMagnitudeInputs());
		const float tauMult = ComputeTauMult(ComputeTauInputs());

		const float smoothAlpha = std::clamp(dtSafe / (std::max)(kAmpSmoothingTau.value * tauMult, 1e-3f), 0.f, 1.f);
		s_ampMultSmoothed += (ampMultRaw - s_ampMultSmoothed) * smoothAlpha;

		// Bypasses the velocity-driven amplitude entirely, previewing the oscillator's own shape
		// at persistent full amplitude — see InstabilityLayer.h's kSimMaxOscillation comment.
		float weightingSimMult = 1.0f;
		if (kSimMaxOscillation) {
			s_ampMultSmoothed = 1.0f;

			// Weighting group's per-system Simulate toggles: preview that system's weight on the max-amplitude preview.
			// Active toggles combine via max(), like animWeight above. No effect unless Simulate Maximum Oscillation is on.
			const bool anyWeightSim = kSimWeightReloadADSHold || kSimWeightADSFollower ||
				kSimWeightClipSpeedDraw || kSimWeightClipSpeedChamber || kSimWeightClipSpeedReload ||
				kSimWeightRelaxedLower || kSimWeightCQBAiming || kSimWeightCrouchLower ||
				kSimWeightFlinch || kSimWeightFlinchExplosion || kSimWeightJumpImpulse ||
				kSimWeightLeanPositioning || kSimWeightLookInertia || kSimWeightPitchLeveling ||
				kSimWeightProximityLower || kSimWeightSpeedLower || kSimWeightSprintTransition ||
				kSimWeightStrafeRoll || kSimWeightWaterRaise || kSimWeightWeaponDrift;
			if (anyWeightSim) {
				weightingSimMult = 0.f;
				if (kSimWeightReloadADSHold)  weightingSimMult = (std::max)(weightingSimMult, kWeightReloadADSHold.value);
				if (kSimWeightADSFollower)    weightingSimMult = (std::max)(weightingSimMult, kWeightADSFollower.value);
				if (kSimWeightClipSpeedDraw)  weightingSimMult = (std::max)(weightingSimMult, kWeightClipSpeedDraw.value);
				if (kSimWeightClipSpeedChamber) weightingSimMult = (std::max)(weightingSimMult, kWeightClipSpeedChamber.value);
				if (kSimWeightClipSpeedReload)  weightingSimMult = (std::max)(weightingSimMult, kWeightClipSpeedReload.value);
				if (kSimWeightRelaxedLower)   weightingSimMult = (std::max)(weightingSimMult, kWeightRelaxedLower.value);
				if (kSimWeightCQBAiming)      weightingSimMult = (std::max)(weightingSimMult, kWeightCQBAiming.value);
				if (kSimWeightCrouchLower)    weightingSimMult = (std::max)(weightingSimMult, kWeightCrouchLower.value);
				if (kSimWeightFlinch)         weightingSimMult = (std::max)(weightingSimMult, kWeightFlinch.value);
				if (kSimWeightFlinchExplosion) weightingSimMult = (std::max)(weightingSimMult, kWeightFlinchExplosion.value);
				if (kSimWeightJumpImpulse)    weightingSimMult = (std::max)(weightingSimMult, kWeightJumpImpulse.value);
				if (kSimWeightLeanPositioning) weightingSimMult = (std::max)(weightingSimMult, kWeightLeanPositioning.value);
				if (kSimWeightLookInertia)    weightingSimMult = (std::max)(weightingSimMult, kWeightLookInertia.value);
				if (kSimWeightPitchLeveling)  weightingSimMult = (std::max)(weightingSimMult, kWeightPitchLeveling.value);
				if (kSimWeightProximityLower) weightingSimMult = (std::max)(weightingSimMult, kWeightProximityLower.value);
				if (kSimWeightSpeedLower)     weightingSimMult = (std::max)(weightingSimMult, kWeightSpeedLower.value);
				if (kSimWeightSprintTransition) weightingSimMult = (std::max)(weightingSimMult, kWeightSprintTransition.value);
				if (kSimWeightStrafeRoll)     weightingSimMult = (std::max)(weightingSimMult, kWeightStrafeRoll.value);
				if (kSimWeightWaterRaise)     weightingSimMult = (std::max)(weightingSimMult, kWeightWaterRaise.value);
				if (kSimWeightWeaponDrift)    weightingSimMult = (std::max)(weightingSimMult, kWeightWeaponDrift.value);
			}
		}

		if (kEnabled) {
			s_phaseRoll  = std::fmod(s_phaseRoll  + kOscFreqRoll  * kTwoPi * a_dt, kTwoPi);
			s_phasePitch = std::fmod(s_phasePitch + kOscFreqPitch * kTwoPi * a_dt, kTwoPi);
			s_phaseYaw   = std::fmod(s_phaseYaw   + kOscFreqYaw   * kTwoPi * a_dt, kTwoPi);

			const float roll  = s_ampMultSmoothed * MathUtils::DegToRad(kMaxOscRollDeg.value  * magnitudeMult * weightingSimMult) * std::sin(s_phaseRoll);
			const float pitch = s_ampMultSmoothed * MathUtils::DegToRad(kMaxOscPitchDeg.value * magnitudeMult * weightingSimMult) * std::sin(s_phasePitch);
			const float yaw   = s_ampMultSmoothed * MathUtils::DegToRad(kMaxOscYawDeg.value   * magnitudeMult * weightingSimMult) * std::sin(s_phaseYaw);

			s_oscRot = MathUtils::GetCameraRotationMatrix(roll, pitch, yaw);

			// Pure rotation: no self-derived pivot translate, since InertiaUpdate already orbits s_oscRot around the shared pivot.
			// See ARCHITECTURE.md#InstabilityLayer.
			s_oscTrans = { 0.f, 0.f, 0.f };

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
		s_directReadSeeded = false;
		s_phaseRoll = 0.f;
		s_phasePitch = 0.f;
		s_phaseYaw = 0.f;
		s_ampMultSmoothed = 0.f;
		s_oscTrans = { 0.f, 0.f, 0.f };
		s_oscRot.MakeIdentity();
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
			.oscPhaseRoll = s_phaseRoll,
			.oscPhasePitch = s_phasePitch,
			.oscPhaseYaw = s_phaseYaw,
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
