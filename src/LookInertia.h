#pragma once

#include "MathUtils.h"  // DegToRad (for degree-authored default literals below)

namespace LookInertia
{
	// Master enable switch for this feature. When false, Tick() short-circuits and
	// GetNodeContribution()/GetStanceLagContribution() return zero/identity — the latter is read
	// unconditionally every frame by CameraHooks' stance-follower composition, so it must never
	// return anything but identity when disabled. Maps 1:1 to a future MCM toggle.
	inline bool kEnabled = true;

	// ---- Named per-mode defaults for every Params field below ----
	// Every tuning value has exactly ONE canonical symbol per mode (kConventionalX / kBodycamX),
	// read by both the Params struct's own default-member initializer (which IS what
	// kConventionalDefaults{} uses — see below) and kBodycamDefaults' explicit override. This
	// means there is never a second, easy-to-miss copy of a value to edit — retuning a mode's
	// default is always exactly one edit, here, regardless of which mode reads it.
	inline constexpr float kConventionalRotGainDeg  = 2.9f; // deg of rotational lag per rad/s of look speed
	inline constexpr float kConventionalMaxAngleDeg = 16.0f; // deg, output clamp
	inline constexpr float kBodycamRotGainDeg  = 11.5f;
	inline constexpr float kBodycamMaxAngleDeg = 30.0f;

	inline constexpr float kConventionalSpringK     = 250.0f; // spring stiffness (yaw axis)
	inline constexpr float kConventionalDampingMult = 1.2f;   // zeta; >1 overdamped (smooth), <1 bouncy (yaw axis)
	inline constexpr float kBodycamSpringK     = 400.0f;
	inline constexpr float kBodycamDampingMult = 1.0f;

	// Independent spring stiffness/damping for the pitch and (Bodycam-only) roll axes — the
	// yaw axis feels distinctly different in Bodycam (its target is a delayed-camera hold gap
	// released by the spring, vs. pitch's identical mechanism and roll's plain rate-driven
	// spring), so each axis needs its own K/zeta to be tunable independently instead of all
	// three sharing springK/dampingMult above.
	inline constexpr float kConventionalPitchSpringK     = 170.0f;
	inline constexpr float kConventionalPitchDampingMult = 1.2f;
	inline constexpr float kConventionalRollSpringK      = 170.0f; // Bodycam only; unused by Conventional (no roll spring there)
	inline constexpr float kConventionalRollDampingMult  = 1.4f;
	inline constexpr float kBodycamPitchSpringK     = 400.0f;
	inline constexpr float kBodycamPitchDampingMult = 2.0f;
	inline constexpr float kBodycamRollSpringK      = 150.0f;
	inline constexpr float kBodycamRollDampingMult  = 2.0f;

	inline constexpr float kConventionalMaxAngularVelocity   = 50.0f;  // rad/s clamp on sampled look speed (anti-spike)
	inline constexpr float kConventionalVelocitySmoothingTau = 0.001f; // seconds; one-pole filter to kill mouse-poll jitter
	inline constexpr float kBodycamMaxAngularVelocity   = 50.0f;
	inline constexpr float kBodycamVelocitySmoothingTau = 0.001f;

	// Weight/Fatigue/SPECIAL/Movement/Crouch/CombatPressure/PowerArmor scaling — each driver
	// affects TWO independent effects that stack, but with INDEPENDENTLY TUNABLE fracs (a
	// mag* and a stiff* constant per driver, not one shared frac feeding both formula shapes):
	//  1. TARGET MAGNITUDE (same mechanism as adsMult below) — heavier weapons, worse arm
	//     condition, more fatigue, faster movement, and higher combat pressure make the lag
	//     swing FURTHER; the stat, crouching, and power armor pull it back down.
	//  2. SPRING STIFFNESS — the same drivers make the spring SOFTER (slower to settle,
	//     mushier); the stat, crouching, and power armor stiffen it back up. Independent of
	//     magnitude: a tired, heavy-weapon, low-stat character gets a bigger swing that also
	//     takes longer to settle, not just a bigger one.
	// "The stat" is Strength in Conventional mode, Agility in Bodycam mode — see GetStatLerp() in
	// LookInertia.cpp. Same curve shape, different SPECIAL driver per mode.
	inline constexpr float kConventionalMagWeightPenaltyFrac       = 1.25f; // magnitude: 1 + frac*weaponCurve
	inline constexpr float kConventionalStiffWeightPenaltyFrac     = 0.40f; // stiffness: max(0.1, 1 - frac*weaponCurve)
	inline constexpr float kConventionalMagFatiguePenaltyFrac      = 1.20f; // magnitude: 1 + frac*(1-fKSpring)
	inline constexpr float kConventionalStiffFatiguePenaltyFrac    = 0.60f; // stiffness: max(0.1, 1 - frac*(1-fKSpring))
	inline constexpr float kConventionalMagArmConditionPenaltyFrac   = 1.20f; // magnitude: 1 + frac*(1-armCond)
	inline constexpr float kConventionalStiffArmConditionPenaltyFrac = 0.80f; // stiffness: max(0.1, 1 - frac*(1-armCond))
	inline constexpr float kConventionalMagStatBonusFrac           = 0.80f; // magnitude: max(0.1, 1 - frac*statLerp)
	inline constexpr float kConventionalStiffStatBonusFrac         = 0.50f; // stiffness: 1 + frac*statLerp (Strength in Conventional)
	inline constexpr float kConventionalMagMovePenaltyFrac         = 0.40f; // magnitude: 1 + frac*speedFactor
	inline constexpr float kConventionalStiffMovePenaltyFrac       = 0.30f; // stiffness: max(0.1, 1 - frac*speedFactor)
	inline constexpr float kConventionalMagCrouchBonusFrac         = 0.20f; // magnitude: max(0.1, 1 - frac*crouchBlend)
	inline constexpr float kConventionalStiffCrouchBonusFrac       = 0.50f; // stiffness: 1 + frac*crouchBlend
	// Combat pressure is a PENALTY in Conventional mode (more swing/softer spring under fire, illusion-only
	// viewmodel lag) but a BONUS in Bodycam mode (character reads as more focused/agile under fire,
	// less swing/stiffer spring on the real world camera) — see GetMagnitudeScale/GetStiffnessScale's
	// isBodycamBranch branch for the flipped formula shape.
	inline constexpr float kConventionalMagCombatPressureFrac   = 0.60f; // magnitude: 1 + frac*cp
	inline constexpr float kConventionalStiffCombatPressureFrac = 0.70f; // stiffness: max(0.1, 1 - frac*cp)
	inline constexpr float kConventionalMagPowerArmorBonusFrac   = 0.40f; // magnitude: powerArmor ? (1-frac) : 1
	inline constexpr float kConventionalStiffPowerArmorBonusFrac = 0.50f; // stiffness: powerArmor ? (1+frac) : 1
	inline constexpr float kConventionalAdsMult = 0.75f; // target-gain multiplier while ADS

	inline constexpr float kBodycamMagWeightPenaltyFrac       = 0.75f;
	inline constexpr float kBodycamStiffWeightPenaltyFrac     = 0.40f;
	inline constexpr float kBodycamMagFatiguePenaltyFrac      = 1.00f;
	inline constexpr float kBodycamStiffFatiguePenaltyFrac    = 0.60f;
	inline constexpr float kBodycamMagArmConditionPenaltyFrac   = 0.00f; // world camera is lagged in Bodycam, so the viewmodel is "counter-lagged" — arm condition is irrelevant
	inline constexpr float kBodycamStiffArmConditionPenaltyFrac = 0.00f; // world camera is lagged in Bodycam, so the viewmodel is "counter-lagged" — arm condition is irrelevant
	inline constexpr float kBodycamMagStatBonusFrac           = 0.50f; // Agility in Bodycam mode
	inline constexpr float kBodycamStiffStatBonusFrac         = 0.50f; // Agility in Bodycam mode
	inline constexpr float kBodycamMagMovePenaltyFrac         = 0.25f;
	inline constexpr float kBodycamStiffMovePenaltyFrac       = 0.25f;
	inline constexpr float kBodycamMagCrouchBonusFrac         = 0.30f;
	inline constexpr float kBodycamStiffCrouchBonusFrac       = 0.40f;
	inline constexpr float kBodycamMagCombatPressureFrac   = 0.50f; // bonus in Bodycam: less swing under fire
	inline constexpr float kBodycamStiffCombatPressureFrac = 0.75f; // bonus in Bodycam: stiffer spring under fire
	inline constexpr float kBodycamMagPowerArmorBonusFrac   = 0.50f;
	inline constexpr float kBodycamStiffPowerArmorBonusFrac = 0.80f;
	inline constexpr float kBodycamAdsMult = 1.0f;

	// Bodycam-only: seconds of simulated input latency applied to the turn/pitch spring TARGETS
	// before the spring integrates them (real Bodycam runs a genuine time-delay on the world
	// camera on top of its spring, not just a softer spring). Read ONLY via bodycamParams in
	// Tick()'s Bodycam branch — s_params.inputDelay is never read in the Conventional branch, so
	// there is no meaningful "Conventional" value; Params::inputDelay default-initializes to a
	// plain literal below instead of a named constant.
	inline constexpr float kBodycamInputDelay = 0.025f;

	// Bodycam-only: roll ("bank into the turn") is driven directly by yaw angular velocity
	// through its own gain/clamp, completely independent of the yaw undershoot-lag spring above.
	// Read ONLY via bodycamParams in Tick()'s Bodycam branch — s_params.rollGain/maxRollAngle are
	// never read in the Conventional branch (GetStanceLagContribution is identity there), so
	// Params::rollGain/maxRollAngle default-initialize to plain literals below.
	inline constexpr float kBodycamRollGainDeg     = 3.4f; // deg of roll per rad/s of yaw look speed
	inline constexpr float kBodycamMaxRollAngleDeg = 12.0f; // deg, output clamp

	// Bodycam-only: stiffness of the DEDICATED critically-damped filter applied only to the
	// viewmodel/orbit-bound copy of the yaw/pitch undershoot-lag offset (see
	// LookInertia.cpp's s_bodycamViewYaw/Pitch comment) — the world-camera copy
	// (GetStanceLagContribution) is unaffected and stays on the raw offset. Lower values filter
	// more aggressively (smoother, but more lag before the viewmodel "catches up" to the true
	// hold gap); higher values track closer to raw (snappier, but more of the raw signal's
	// jitter gets through the orbit's weapon-pivot lever-arm amplification). Read ONLY via
	// bodycamParams in Tick()'s Bodycam branch — never read in the Conventional branch, so
	// Params::viewmodelSmoothingK default-initializes to a plain literal below.
	inline constexpr float kBodycamViewmodelSmoothingK = 1500.f;

	// Runtime-tunable constants (defaults match the tuned-in-game values, sourced from the named
	// kConventionalX constants above — this struct's own defaults ARE kConventionalDefaults{}, see
	// below). Mirrors InertiaUpdate::SpringParams — editable live via the debug overlay so no
	// rebuild is needed to retune feel.
	struct Params
	{
		float rotGain	  = MathUtils::DegToRad(kConventionalRotGainDeg);  // rad; see kConventionalRotGainDeg

		float maxAngle    = MathUtils::DegToRad(kConventionalMaxAngleDeg);  // rad; see kConventionalMaxAngleDeg

		float springK     = kConventionalSpringK;
		float dampingMult = kConventionalDampingMult;

		float pitchSpringK     = kConventionalPitchSpringK;
		float pitchDampingMult = kConventionalPitchDampingMult;
		float rollSpringK      = kConventionalRollSpringK;  // Bodycam only; unused by Conventional (no roll spring there)
		float rollDampingMult  = kConventionalRollDampingMult;

		float maxAngularVelocity   = kConventionalMaxAngularVelocity;
		float velocitySmoothingTau = kConventionalVelocitySmoothingTau;

		float magWeightPenaltyFrac       = kConventionalMagWeightPenaltyFrac;
		float stiffWeightPenaltyFrac     = kConventionalStiffWeightPenaltyFrac;
		float magFatiguePenaltyFrac      = kConventionalMagFatiguePenaltyFrac;
		float stiffFatiguePenaltyFrac    = kConventionalStiffFatiguePenaltyFrac;
		float magArmConditionPenaltyFrac   = kConventionalMagArmConditionPenaltyFrac;
		float stiffArmConditionPenaltyFrac = kConventionalStiffArmConditionPenaltyFrac;
		float magStatBonusFrac           = kConventionalMagStatBonusFrac;
		float stiffStatBonusFrac         = kConventionalStiffStatBonusFrac; // applies to Strength in Conventional, Agility in Bodycam
		float magMovePenaltyFrac         = kConventionalMagMovePenaltyFrac;
		float stiffMovePenaltyFrac       = kConventionalStiffMovePenaltyFrac;
		float magCrouchBonusFrac         = kConventionalMagCrouchBonusFrac;
		float stiffCrouchBonusFrac       = kConventionalStiffCrouchBonusFrac;
		float magCombatPressureFrac   = kConventionalMagCombatPressureFrac;
		float stiffCombatPressureFrac = kConventionalStiffCombatPressureFrac;
		float magPowerArmorBonusFrac     = kConventionalMagPowerArmorBonusFrac;
		float stiffPowerArmorBonusFrac   = kConventionalStiffPowerArmorBonusFrac;
		float adsMult                 = kConventionalAdsMult;

		float inputDelay = 0.f; // Bodycam-only; never read in Conventional mode — see kBodycamInputDelay

		float rollGain     = 0.f;  // rad; Bodycam-only; never read in Conventional mode — see kBodycamRollGainDeg
		float maxRollAngle = 0.f;  // rad; Bodycam-only; never read in Conventional mode — see kBodycamMaxRollAngleDeg

		float viewmodelSmoothingK = 0.f; // Bodycam-only; never read in Conventional mode — see kBodycamViewmodelSmoothingK
	};

	// Conventional: lag applied to the viewmodel only (current/default behavior — the spring rotation
	// orbits the camera around the real Weapon node, see MathUtils::OrbitAroundPivot, so the
	// weapon appears to lag the view). Turning (yaw angular velocity) drives a YAW rotation
	// spring here. Rotation alone gives a decent sense of inertia now that the orbit correction
	// produces genuine pivot displacement, so this mode is rotation-only — no translation.
	//
	// Bodycam: lag applied to the world camera instead (via CameraHooks' stance-proxy
	// composition, since that proxy is what actually reaches the world camera), with the
	// exact inverse composed onto the viewmodel pipeline to cancel it there — the viewmodel
	// stays locked to raw mouse input while the world lags/settles behind the turn. Turning
	// (yaw angular velocity) drives a ROLL rotation spring here instead of yaw — pitch lag
	// (looking up/down) still drives a pitch spring in both modes. Translation is unused.
	enum class Mode
	{
		kConventional,
		kBodycam
	};

	// Compiled-in default tuning per mode. Bodycam moves the real world camera (not an
	// illusion trick), so its defaults start more conservative than Conventional's — expect these
	// to be re-tuned live via the debug overlay rather than treated as final values.
	inline constexpr Params kConventionalDefaults{};
	inline constexpr Params kBodycamDefaults{
		.rotGain   = MathUtils::DegToRad(kBodycamRotGainDeg),
		.maxAngle       = MathUtils::DegToRad(kBodycamMaxAngleDeg),
		.springK     = kBodycamSpringK,
		.dampingMult = kBodycamDampingMult,
		.pitchSpringK     = kBodycamPitchSpringK,
		.pitchDampingMult = kBodycamPitchDampingMult,
		.rollSpringK      = kBodycamRollSpringK,
		.rollDampingMult  = kBodycamRollDampingMult,
		.maxAngularVelocity   = kBodycamMaxAngularVelocity,
		.velocitySmoothingTau = kBodycamVelocitySmoothingTau,
		.magWeightPenaltyFrac       = kBodycamMagWeightPenaltyFrac,
		.stiffWeightPenaltyFrac     = kBodycamStiffWeightPenaltyFrac,
		.magFatiguePenaltyFrac      = kBodycamMagFatiguePenaltyFrac,
		.stiffFatiguePenaltyFrac    = kBodycamStiffFatiguePenaltyFrac,
		.magArmConditionPenaltyFrac   = kBodycamMagArmConditionPenaltyFrac,
		.stiffArmConditionPenaltyFrac = kBodycamStiffArmConditionPenaltyFrac,
		.magStatBonusFrac           = kBodycamMagStatBonusFrac, // Agility in Bodycam mode
		.stiffStatBonusFrac         = kBodycamStiffStatBonusFrac, // Agility in Bodycam mode
		.magMovePenaltyFrac         = kBodycamMagMovePenaltyFrac,
		.stiffMovePenaltyFrac       = kBodycamStiffMovePenaltyFrac,
		.magCrouchBonusFrac         = kBodycamMagCrouchBonusFrac,
		.stiffCrouchBonusFrac       = kBodycamStiffCrouchBonusFrac,
		.magCombatPressureFrac   = kBodycamMagCombatPressureFrac, // bonus in Bodycam: less swing under fire
		.stiffCombatPressureFrac = kBodycamStiffCombatPressureFrac, // bonus in Bodycam: stiffer spring under fire
		.magPowerArmorBonusFrac     = kBodycamMagPowerArmorBonusFrac,
		.stiffPowerArmorBonusFrac   = kBodycamStiffPowerArmorBonusFrac,
		.adsMult                 = kBodycamAdsMult,
		.inputDelay              = kBodycamInputDelay,
		.rollGain     = MathUtils::DegToRad(kBodycamRollGainDeg),
		.maxRollAngle = MathUtils::DegToRad(kBodycamMaxRollAngleDeg),
		.viewmodelSmoothingK = kBodycamViewmodelSmoothingK,
	};

	void Install();
	void Tick(float dt);
	void Reset();

	void SetParams(const Params& params);
	Params GetParams();

	// Switches modes, applies that mode's default Params, and resets spring state (avoids a
	// visible pop if switched mid-turn).
	void SetMode(Mode mode);
	Mode GetMode();

	// Independent of SetMode/GetMode. When enabled AND the base mode (GetMode()) is kConventional,
	// LookInertia smoothly blends to Bodycam-style inertia (using the fixed kBodycamDefaults
	// Params, not the live-tunable Params from SetParams) while the player is ADS, and blends
	// back to base Conventional behavior when ADS ends — see s_bodycamBlendWeight in LookInertia.cpp.
	// No-op when base mode is kBodycam (LookInertia is already Bodycam everywhere). Does not
	// call Reset() or touch Params; the blend spring is what keeps toggling pop-free.
	void SetBodycamInADS(bool enabled);
	bool GetBodycamInADS();

	// Pendulum-lag contribution (rotation only — see Mode::kConventional comment above) for the
	// viewmodel camera pass. Same two-arg signature/convention as the other GetNodeContribution-
	// style systems InertiaUpdate::GetProceduralTransform composes (StrafeRoll is the one
	// exception, with a third out-param split for its ADS-blended orbit/legacy roll — see
	// StrafeRoll.h); outTranslate is always zero in both modes here (kept for signature
	// compatibility).
	//
	// kConventional: rotate is the yaw/pitch lag spring (roll unused in pure Conventional).
	// kBodycam: rotate is the exact inverse (transpose) of GetStanceLagContribution's output,
	// cancelling the lag that reaches the world camera via the stance proxy so the viewmodel
	// stays locked to raw mouse input.
	void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate);

	// World-camera-facing contribution, consumed by CameraHooks' stance-follower block (the
	// stance proxy is what actually reaches the true world camera). Identity in kConventional mode.
	void GetStanceLagContribution(RE::NiMatrix3& outRotate);

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		Mode mode = Mode::kConventional;
		float yawVelRaw = 0.f;
		float yawVelSmoothed = 0.f;
		float pitchVelRaw = 0.f;
		float pitchVelSmoothed = 0.f;

		float yawRotOffset = 0.f;
		float yawRotVelocity = 0.f;
		float pitchRotOffset = 0.f;
		float pitchRotVelocity = 0.f;
		float rollRotOffset = 0.f;   // Bodycam only; identity/unused in Conventional
		float rollRotVelocity = 0.f;

		float stiffnessK = 0.f;   // yaw axis
		float dampingC = 0.f;     // yaw axis
		float pitchStiffnessK = 0.f;
		float pitchDampingC = 0.f;
		float rollStiffnessK = 0.f;   // Bodycam only
		float rollDampingC = 0.f;
		float maxAngle = 0.f;

		float magnitudeMult = 1.f;
		float weightMult = 1.f;
		float statMult = 1.f;
		float fatigueMult = 1.f;
		float condMult = 1.f;
		float moveMult = 1.f;
		float crouchMult = 1.f;
		float combatPressureMult = 1.f;
		float powerArmorMult = 1.f;
		float adsMult = 1.f;

		// Spring-stiffness scaling breakdown — same drivers as above, penalty-shaped (see Params).
		float stiffnessScale = 1.f;
		float stiffnessWeightMult = 1.f;
		float stiffnessStatMult = 1.f;
		float stiffnessFatigueMult = 1.f;
		float stiffnessCondMult = 1.f;
		float stiffnessMoveMult = 1.f;
		float stiffnessCrouchMult = 1.f;
		float stiffnessCombatPressureMult = 1.f;
		float stiffnessPowerArmorMult = 1.f;

		// ADS Bodycam-blend telemetry (see SetBodycamInADS). bodycamBlendWeight is 0 when the
		// toggle is off or base mode is already kBodycam. The blended*/adsBodycam* fields mirror
		// exactly what GetNodeContribution/GetStanceLagContribution compute this frame.
		bool  bodycamInADSEnabled = false;
		float bodycamBlendWeight  = 0.f;

		float blendedNodeRoll  = 0.f;
		float blendedNodePitch = 0.f;
		float blendedNodeYaw   = 0.f;
		float blendedStanceRoll  = 0.f;
		float blendedStancePitch = 0.f;
		float blendedStanceYaw   = 0.f;

		float adsBodycamYawOffset   = 0.f;
		float adsBodycamPitchOffset = 0.f;
		float adsBodycamRollOffset  = 0.f;
	};

	DebugData GetDebugData();
#endif
}
