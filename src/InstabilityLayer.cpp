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

	// Raw world-camera-relative weapon pose baseline — mirrors CameraHooks' s_oldADSRelPos seeding
	// pattern: FLT_MAX means "not yet resolved," and the first valid frame seeds the baseline
	// instead of diffing against garbage. Only accumulates while the anim-gate below is open — see
	// Tick's comment.
	RE::NiPoint3  s_prevRawPos{ FLT_MAX, FLT_MAX, FLT_MAX };
	RE::NiMatrix3 s_prevRawRotMat; // identity until first resolved frame

	// Uneducated Shooter's lean roll, sampled each frame so its OWN frame-to-frame change can be
	// subtracted out too — see Tick's comment.
	float s_prevLeanRoll{ 0.f };

	// Combined contribution from every "direct-read" system (CQB Aiming, WeaponDrift, SpeedLower,
	// CrouchLower, Flinch, LeanPositioning, LookInertia, PitchLeveling, ProximityLower, JumpImpulse,
	// StrafeRoll, WaterRaise), as of the END of the LAST Tick call — read directly from their own
	// APIs (never from either camera) and tracked the same baseline/delta way as the world-camera
	// signal above, then ADDED into the external-motion signal. See Tick's comment.
	RE::NiPoint3  s_prevDirectReadTrans{ 0.f, 0.f, 0.f };
	RE::NiMatrix3 s_prevDirectReadRotMat; // identity until first tick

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

	// Multiplicative "provider multiplier" (SharedTuning.h's kImpulseWeaponPenaltyFrac_Heavy
	// pattern: result = base * (1 + frac * lerp)) driven by the same contributor set ClipSpeed's
	// UpdateRampWindow reads. No ForceRefresh() here — Tick() runs every frame already, so this
	// reads whatever WeightScaling/SpecialScaling already cache each frame.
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
		// ---- External-motion signal ----
		// Two independent, additively-combined sources — see CameraHooks.cpp's "CAMERA IDENTITY"
		// block (right above s_ptr_1stPersonCamera's declaration — READ THAT BLOCK before touching
		// either source below) for the two-camera architecture this whole design rests on.
		//
		// 1. WORLD-camera swing (CameraHooks::GetWeaponNodeCamRelRenderPos/GetBarrelPoseDeviation —
		//    weapon node vs. the viewmodel skeleton's "Camera" NiNode, confirmed to track the REAL,
		//    world-visible camera). Captures genuine animation-driven weapon swing at full strength
		//    because SprintTransition/the ADS follower/RelaxedLower/ReloadADSHold — which exist
		//    specifically to SMOOTH the SEPARATE viewmodel-only camera (s_ptr_1stPersonCamera) — never
		//    touch this signal at all.
		//
		//    GATED, not continuous: only accumulates while one of FIVE systems is actively mid-effect
		//    — the systems that interact with the game's OWN animations (draw/chamber/reload clip
		//    speed, a held lower/raise pose, a held reload pose, a sprint pose transition, an ADS
		//    raise/lower) rather than adding a brand-new procedural offset. Outside these windows the
		//    baseline is frozen and reseeded instead of accumulating, so ordinary locomotion/camera
		//    turning (which also moves this signal, since it's the real world camera) can NEVER
		//    contribute — this is the whole point of gating instead of leaving it persistently live.
		//      - ClipSpeed::IsDrawActive() / IsSheatheActive() / IsChamberActive() / IsReloadActive()
		//        (draw+sheathe, chamber, and reload get independently weighted below — three
		//        functionally distinct clips, not one)
		//      - RelaxedLower::IsTransitioning() (NOT IsActive() — that's the raw toggle state, held
		//        for the whole duration relaxed-lower is on, not just the brief spring transition)
		//      - ReloadADSHold::IsActive() (NOT the full IsExiting() — same pairing CameraHooks.cpp's
		//        own ADS-follower gate chain already uses and has confirmed correct), further reduced
		//        by !IsInBeginTransition() below — see the fire/stance-transition-style suppression
		//        note further down for why ReloadADSHold gets its own extra exclusion on top of this
		//      - SprintTransition::IsTracking() (NOT IsExiting() — same precedent)
		//      - CameraHooks::IsADSTracking() (the ADS follower's own "actively smoothing" signal)
		//    Stance-transition and fire gating (below) are layered on TOP of this as an extra guard —
		//    harmless if they never overlap the anim-gate window in practice, cheap to keep.
		//
		// 2. Direct-read systems' OWN contribution, read from their own APIs — NOT from either
		//    camera: CQBAiming, WeaponDrift, Flinch, Explosion, SpeedLower, CrouchLower,
		//    LeanPositioning, LookInertia, PitchLeveling, ProximityLower, JumpImpulse, StrafeRoll,
		//    WaterRaise. All are confirmed purely-viewmodel effects (CAMERA IDENTITY block) that
		//    structurally never reach source (1) at any threshold — reading their own APIs directly
		//    sidesteps the two-camera question entirely. UNGATED — runs continuously, which is safe
		//    precisely because it never touches either camera, so ordinary locomotion/looking around
		//    cannot contaminate it. Each system's translation/rotation is scaled by its own
		//    Params::weightXxx (default 1.0, live-tunable via the debug overlay) before being
		//    combined — naturally large motions (e.g. CQB Aiming's fixed pose) can otherwise dominate
		//    the shared amplitude threshold while naturally subtle ones (Flinch's near-miss impulse,
		//    LookInertia's lag) barely register even though both are genuinely contributing;
		//    confirmed in testing. Explosion (kExplosion_Trans/Rot) is a separate spring channel from
		//    Flinch (kFlinch_Trans/Rot) — they share only the same composited matrix inside
		//    InertiaUpdate's ComputeOrbitedRotationNoJitter — read via its own
		//    InertiaUpdate::GetFlinchExplosionContribution and given its own weight, same as Flinch.
		//
		// Explicitly, permanently excluded from BOTH sources: AdrenalineJitter, FatigueOscillator,
		// ProcRecoil, WetShiver — none are read directly, and ProcRecoil's own animation-driven
		// muzzle-climb only reaches source (1) during a gated window and is further suppressed by the
		// fire gate below. The ADS follower's steady-state offset is also excluded from source 2 (its
		// transition is gate #5 above, but its held offset is not separately added there) — not
		// requested, and analogous in spirit to how Sprint/RelaxedLower/ReloadADSHold's own held
		// offsets stay off source 2 too (only their transitions gate source 1).
		//
		// Both sources track their own baseline/delta the same way (seed-on-first-frame, matrix
		// transpose-multiply for rotation deltas — see below for why naive Euler-angle subtraction is
		// wrong), then their deltas are SUMMED before computing external speed, so either alone or
		// both together correctly drive the oscillator.
		//
		//   a) Crouch/stand stance transitions and continuous leaning — stanceProxy is a skeleton
		//      node injected UPSTREAM of the "Camera" bone specifically so its motion reaches the
		//      ENGINE's real camera computation (CAMERA IDENTITY block), so it shows up in source (1);
		//      CameraHooks::IsStanceTransitionActive() gates the crouch/stand transition window, and
		//      CameraHooks::GetSmoothedLeanRollRad() is diffed and subtracted from the rotation
		//      delta's roll component for continuous leaning.
		//   b) Firing — weapon-fire animation swing IS genuine motion source (1) would otherwise
		//      capture correctly, but reacting to it was disruptive for gameplay (every shot kicking
		//      the oscillator on top of the shot's own recoil/flinch feedback). Gated the same way (a)
		//      is, using RaiseSuppression::IsFireSuppressActive() — already correct for both automatic
		//      and semi-auto (FireDeviationHook.cpp calls RaiseSuppression::OnFire() on every shot
		//      regardless of fire mode; kFireSuppressDuration, 1.5s, re-arms on each shot so the gate
		//      stays closed for the whole length of an automatic burst, not just a single frame).
		//
		//      Prematurely released the instant ClipSpeed::IsChamberActive() detects a live chamber
		//      (bolt-cycle) clip — the same signal clipChamberGate below reads. Without this, weapons
		//      that rely on manual chamber-cycling (bolt-action/lever-action/single-action/etc) had
		//      their chamber clip's own genuine world-camera swing (source 1) suppressed for nearly the
		//      clip's entire duration, since the clip typically starts well within the 1.5s post-fire
		//      window. This doesn't touch RaiseSuppression::kFireSuppressDuration itself (shared by
		//      IsSuppressed()/IsFastRaiseTriggered() for raise/lower behavior elsewhere) — it only
		//      overrides fireGated locally once the chamber clip is confirmed active.
		const bool stanceTransitionActive = CameraHooks::IsStanceTransitionActive();
		const bool clipChamberGate = ClipSpeed::IsChamberActive();
		const bool fireGated = RaiseSuppression::IsFireSuppressActive() && !clipChamberGate;

		const bool clipDrawGate = ClipSpeed::IsDrawActive() || ClipSpeed::IsSheatheActive();
		const bool clipReloadGate = ClipSpeed::IsReloadActive();
		const bool relaxedLowerGate = RelaxedLower::IsTransitioning();
		// Both of ReloadADSHold's masking-only windows are excluded here — neither is genuine motion
		// worth reflecting in oscillation, and both directly fight the negation they exist to apply:
		//   - IsInBeginTransition() (kReloadHold_BeginTransitionSec, 0.25s): the full-negation plateau
		//     masking the engine's own ADS->hipfire pose blend right as the hold engages.
		//   - IsLingering() (kReloadHoldExit_LingerSec, 0.25s) is dropped from this gate entirely
		//     (previously "IsActive() || IsLingering()") — the exit linger is ALSO full negation,
		//     masking the post-reload settle motion.
		// The remaining portion of the active hold — the kReloadHold_BlendWindowSec ramp down to the
		// sustain floor, where the reload's own tactile arm motion is deliberately let through — still
		// gates this open normally.
		const bool reloadHoldGate = ReloadADSHold::IsActive() && !ReloadADSHold::IsInBeginTransition();
		const bool sprintGate = SprintTransition::IsTracking();
		const bool adsFollowerGate = CameraHooks::IsADSTracking();
		const bool animGateOpen = clipDrawGate || clipChamberGate || clipReloadGate ||
			relaxedLowerGate || reloadHoldGate || sprintGate || adsFollowerGate;
		const bool worldCameraGateOpen = animGateOpen && !stanceTransitionActive && !fireGated;

		// Per-frame weight for source 1's delta — the largest weight among whichever gate(s) are
		// open THIS frame (see the Params::weightClipSpeedDraw/etc. doc comment in InstabilityLayer.h
		// for why this can't be decomposed per-system the way source 2 is).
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
		// Round-tripped through GetCameraRotationMatrix (the exact inverse of the
		// MathUtils::GetEulerAngles convention CameraHooks used to produce these angles) to recover
		// a rotation MATRIX — needed so the frame-to-frame delta below can be computed properly
		// (see that comment for why naive Euler-angle subtraction is wrong).
		const RE::NiMatrix3 curRawRotMat = MathUtils::GetCameraRotationMatrix(curRoll, curPitch, curYaw);

		const float curLeanRoll = CameraHooks::GetSmoothedLeanRollRad();

		// Scales a system's own rotation matrix by its weight — extracts Euler angles, scales each
		// component, rebuilds the matrix. Skips the round-trip at weight==1 (the common case) to
		// avoid a needless decompose/recompose every frame for every unweighted system.
		auto WeightRot = [](const RE::NiMatrix3& m, float w) -> RE::NiMatrix3 {
			if (w == 1.0f) return m;
			float r{ 0.f }, p{ 0.f }, y{ 0.f };
			MathUtils::GetEulerAngles(m, r, p, y);
			return MathUtils::GetCameraRotationMatrix(r * w, p * w, y * w);
		};

		// ---- Direct-read systems (source 2) ----
		RE::NiPoint3 cqbTrans;
		RE::NiMatrix3 cqbRot;
		CQBAiming::GetNodeContribution(cqbTrans, cqbRot);
		cqbTrans = cqbTrans * s_params.weightCQBAiming;
		cqbRot = WeightRot(cqbRot, s_params.weightCQBAiming);

		RE::NiPoint3 driftTrans;
		RE::NiMatrix3 driftRot;
		InertiaUpdate::GetWeaponDriftContribution(driftTrans, driftRot); // cached from this frame's WeaponDrift::Tick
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
		// Runtime-only compensation on top of the user-configured weightCrouchLower (kept at its
		// desired value, e.g. 2.5, in InstabilityLayer.h) — reverses the effect of
		// s_params.magnitudeTuning.crouchBonus specifically on CrouchLower's own contribution,
		// since that bonus otherwise suppresses the WHOLE oscillator's magnitude (not
		// per-contributor) for the exact same MovementScaling::IsCrouching() span CrouchLower's
		// held crouched-state contribution occupies. Derived live so it tracks crouchBonus even
		// if retuned via the overlay, rather than a fixed compile-time bump.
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
				// First resolved frame, OR the anim gate is closed (including mid-stance-transition
				// or mid-fire) — (re)seed the baseline with no delta this frame rather than measuring
				// a stale gap or a transition/shot.
				s_prevRawPos = curRawPos;
				s_prevRawRotMat = curRawRotMat;
				s_prevLeanRoll = curLeanRoll;
			} else {
				const RE::NiPoint3 worldDeltaTrans = curRawPos - s_prevRawPos;

				// Rotation delta via matrix transpose-multiply, NOT Euler-angle subtraction
				// (curEuler - prevEuler). Euler-angle subtraction is only a valid small-rotation
				// approximation near identity orientation; if any large, held rotation is baked into
				// the common reference both frames share (e.g. a big lean angle, or — as confirmed
				// during development — CQB Aiming's -35 degree pose bleeding into an earlier, wrong
				// signal choice), the decomposition becomes nonlinear and can suppress or distort
				// genuinely small ongoing motion, up to making it read as near-zero.
				// MatMul(Transpose(prev), cur) cancels whatever large orientation is COMMON to both
				// frames and leaves only the genuine small delta — same pattern CameraHooks' own
				// ADS-follower baseline (s_oldADSRelRotMatrix) already uses.
				const RE::NiMatrix3 worldDeltaRotMat = MathUtils::MatMul(MathUtils::MatTranspose(s_prevRawRotMat), curRawRotMat);
				float dRoll{ 0.f }, dPitch{ 0.f }, dYaw{ 0.f };
				MathUtils::GetEulerAngles(worldDeltaRotMat, dRoll, dPitch, dYaw);
				RE::NiPoint3 worldDeltaRot{ dRoll, dPitch, dYaw };

				// Lean's own frame-to-frame roll change stays a plain scalar subtraction — always a
				// genuinely small per-frame quantity, so the linear approximation holds fine here.
				worldDeltaRot.x -= (curLeanRoll - s_prevLeanRoll);

				externalDeltaTrans = externalDeltaTrans + worldDeltaTrans * animWeight;
				externalDeltaRot = externalDeltaRot + worldDeltaRot * animWeight;

				s_prevRawPos = curRawPos;
				s_prevRawRotMat = curRawRotMat;
				s_prevLeanRoll = curLeanRoll;
			}
		} else {
			s_prevRawPos = curRawPos; // stays FLT_MAX until CameraHooks resolves the nodes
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

		// Player-state contributor scaling (see ScalingTuning's doc comment in
		// InstabilityLayer.h) — separate multipliers for oscillator magnitude and amp-smoothing
		// tau, each applied against its own configured value as the base, unclamped.
		const float magnitudeMult = ComputeContributorMult(s_params.magnitudeTuning);
		const float tauMult = ComputeContributorMult(s_params.tauTuning);

		// One-pole toward the raw target — deliberately decouples the oscillator's felt intensity
		// from being an instantaneous slave to the (frame-to-frame noisy) external speed signal.
		const float smoothAlpha = std::clamp(dtSafe / (std::max)(s_params.ampSmoothingTau * tauMult, 1e-3f), 0.f, 1.f);
		s_ampMultSmoothed += (ampMultRaw - s_ampMultSmoothed) * smoothAlpha;

		if (kEnabled) {
			s_phase1 = std::fmod(s_phase1 + s_params.oscFreqPrimary * kTwoPi * a_dt, kTwoPi);
			s_phase2 = std::fmod(s_phase2 + s_params.oscFreqSecond * kTwoPi * a_dt, kTwoPi);

			const float roll  = s_ampMultSmoothed * MathUtils::DegToRad(s_params.maxOscRollDeg  * magnitudeMult) * std::sin(s_phase1);
			const float pitch = s_ampMultSmoothed * MathUtils::DegToRad(s_params.maxOscPitchDeg * magnitudeMult) * std::sin(s_phase2);
			const float yaw   = s_ampMultSmoothed * MathUtils::DegToRad(s_params.maxOscYawDeg   * magnitudeMult) * std::cos(s_phase1);

			s_oscRot = MathUtils::GetCameraRotationMatrix(roll, pitch, yaw);

			// Pivot-compensation translation, same convention as FatigueOscillator::Tick — makes the
			// rotation read as pivoting around a fixed offset rather than the camera origin.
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
