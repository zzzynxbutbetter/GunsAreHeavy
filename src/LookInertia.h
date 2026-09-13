#pragma once

#include "MathUtils.h"  // DegToRad (for degree-authored default literals below)

namespace LookInertia
{
	// Master enable switch. When false, Tick() short-circuits and GetNodeContribution()/
	// GetStanceLagContribution() return zero/identity.
	inline bool kEnabled = true;

	// ---- Named per-mode defaults for every Params field below (kConventionalX / kBodycamX) ----
	inline constexpr float kConventionalRotGainDeg  = 2.9f; // deg of rotational lag per rad/s of look speed
	inline constexpr float kConventionalMaxAngleDeg = 16.0f; // deg, output clamp
	inline constexpr float kBodycamRotGainDeg  = 11.5f;
	inline constexpr float kBodycamMaxAngleDeg = 30.0f;

	inline constexpr float kConventionalSpringK     = 250.0f; // spring stiffness (yaw axis)
	inline constexpr float kConventionalDampingMult = 1.2f;   // zeta; >1 overdamped (smooth), <1 bouncy (yaw axis)
	inline constexpr float kBodycamSpringK     = 400.0f;
	inline constexpr float kBodycamDampingMult = 1.0f;

	// Independent spring stiffness/damping per axis.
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

	// Each driver has an independently-tunable mag* (target magnitude) and stiff* (spring
	// stiffness) frac. "The stat" is Strength (Conventional) / Agility (Bodycam) — see GetStatLerp().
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
	// Combat pressure flips shape between modes — see ARCHITECTURE.md#LookInertia.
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

	// Bodycam-only: seconds of simulated input latency. Never read in Conventional mode.
	inline constexpr float kBodycamInputDelay = 0.025f;

	// Bodycam-only: roll ("bank into the turn"), driven directly by yaw angular velocity.
	inline constexpr float kBodycamRollGainDeg     = 3.4f; // deg of roll per rad/s of yaw look speed
	inline constexpr float kBodycamMaxRollAngleDeg = 12.0f; // deg, output clamp

	// Bodycam-only: smoothing-filter stiffness for the viewmodel/orbit-bound copy of the undershoot-
	// lag offset. Lower = smoother/more lag; higher = snappier/more jitter. See ARCHITECTURE.md#LookInertia.
	inline constexpr float kBodycamViewmodelSmoothingK = 1500.f;

	// Settle-fidget threshold, rad/s. See ARCHITECTURE.md#FidgetSound.
	inline constexpr float kFidgetSettleSpeedThreshold = 0.10f;

	// Runtime-tunable constants, editable live via the debug overlay. Defaults ARE kConventionalDefaults{}.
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

	// Conventional: lag applied to the viewmodel only, orbiting the weapon around the real Weapon
	// node (rotation-only). Bodycam: lag applied to the world camera instead, with the exact
	// inverse composed onto the viewmodel to cancel it. See ARCHITECTURE.md#LookInertia.
	enum class Mode
	{
		kConventional,
		kBodycam
	};

	// Compiled-in default tuning per mode — expect retuning live via the debug overlay.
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

	// Independent of SetMode/GetMode. When enabled and base mode is kConventional, blends to
	// Bodycam-style inertia (fixed kBodycamDefaults, not the live SetParams) while ADS. No-op when
	// base mode is already kBodycam. See ARCHITECTURE.md#LookInertia.
	void SetBodycamInADS(bool enabled);
	bool GetBodycamInADS();

	// Pendulum-lag contribution for the viewmodel camera pass (rotation only, outTranslate always
	// zero). kConventional: yaw/pitch lag spring. kBodycam: inverse of GetStanceLagContribution's output.
	void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate);

	// World-camera-facing contribution via CameraHooks' stance proxy. Identity in kConventional mode.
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

		// ADS Bodycam-blend telemetry — see SetBodycamInADS.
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

		float fidgetSpeed = 0.f;
		bool  fidgetWasMoving = false;
	};

	DebugData GetDebugData();
#endif
}
