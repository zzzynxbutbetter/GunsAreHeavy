#pragma once

#include "MathUtils.h"  // DegToRad (for degree-authored default literals below)

namespace LookInertia
{
	// Master enable switch. When false, Tick() short-circuits and GetNodeContribution()/
	// GetStanceLagContribution() return zero/identity.
	inline bool kEnabled = true;

	// Settle-fidget threshold, rad/s — the one genuinely mode-independent constant here; read
	// regardless of mode. See ARCHITECTURE.md#FidgetSound.
	inline constexpr float kFidgetSettleSpeedThreshold = 0.10f;

	// ---- CONVENTIONAL TUNING — Bodycam's equivalent values are in the block below. ----
	// See ARCHITECTURE.md#LookInertia for the mode split.

	inline constexpr float kConventionalRotGainDeg  = 2.9f; // deg of rotational lag per rad/s of look speed
	inline constexpr float kConventionalMaxAngleDeg = 16.0f; // deg, output clamp

	inline constexpr float kConventionalSpringK     = 250.0f; // spring stiffness (yaw axis)
	inline constexpr float kConventionalDampingMult = 1.2f;   // zeta; >1 overdamped (smooth), <1 bouncy (yaw axis)

	inline constexpr float kConventionalPitchSpringK     = 170.0f;
	inline constexpr float kConventionalPitchDampingMult = 1.2f;

	inline constexpr float kConventionalMaxAngularVelocity   = 50.0f;  // rad/s clamp on sampled look speed (anti-spike)
	inline constexpr float kConventionalVelocitySmoothingTau = 0.001f; // seconds; one-pole filter to kill mouse-poll jitter. unclear if its needed or not.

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

	// ---- BODYCAM TUNING — Bodycam's values for the shared fields above, then Bodycam-only fields. ----
	// Bodycam-only Params fields have no kConventionalX counterpart; they default to 0.f instead.

	inline constexpr float kBodycamRotGainDeg  = 11.5f;
	inline constexpr float kBodycamMaxAngleDeg = 25.0f;

	inline constexpr float kBodycamSpringK     = 800.0f; // yaw axis
	inline constexpr float kBodycamDampingMult = 1.0f;	 // yaw axis

	inline constexpr float kBodycamPitchSpringK     = 800.0f;
	inline constexpr float kBodycamPitchDampingMult = 1.6f;

	inline constexpr float kBodycamMaxAngularVelocity   = 50.0f;
	inline constexpr float kBodycamVelocitySmoothingTau = 0.001f;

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
	// Combat pressure flips shape between modes — see ARCHITECTURE.md#LookInertia.
	inline constexpr float kBodycamMagCombatPressureFrac   = 0.50f; // bonus in Bodycam: less swing under fire
	inline constexpr float kBodycamStiffCombatPressureFrac = 0.75f; // bonus in Bodycam: stiffer spring under fire
	inline constexpr float kBodycamMagPowerArmorBonusFrac   = 0.50f;
	inline constexpr float kBodycamStiffPowerArmorBonusFrac = 0.80f;
	inline constexpr float kBodycamAdsMult = 1.0f;

	// ---- Bodycam-only below: no kConventionalX counterpart exists for any of these. ----

	// Roll spring ("bank into the turn") — Conventional has no roll spring at all.
	inline constexpr float kBodycamRollSpringK     = 150.0f;
	inline constexpr float kBodycamRollDampingMult = 1.6f;

	// Seconds of simulated input latency.
	inline constexpr float kBodycamInputDelay = 0.040f;

	// Roll gain/clamp, driven directly by yaw angular velocity.
	inline constexpr float kBodycamRollGainDeg     = 1.6f; // deg of roll per rad/s of yaw look speed
	inline constexpr float kBodycamMaxRollAngleDeg = 12.0f; // deg, output clamp

	// Smoothing-filter stiffness for the viewmodel/orbit-bound copy of the undershoot-lag offset.
	// Lower = smoother/more lag; higher = snappier/more jitter. See ARCHITECTURE.md#LookInertia.
	inline constexpr float kBodycamViewmodelSmoothingK = 1500.f;

	// Velocity-driven stiffness driver, yaw/pitch only. See ARCHITECTURE.md#LookInertia for the
	// curve formula, why roll is excluded, and why the feeding signal needs its own filter.
	inline constexpr float kBodycamStiffVelocityCurveExp  = 2.0f; // >1: eases in — stays low through slow/mid speed, ramps up approaching refSpeed
	inline constexpr float kBodycamVelocityStiffnessRefSpeed = 10.0f; // rad/s of combined yaw/pitch look speed at/above which stiffness is un-penalized (baseline)
	inline constexpr float kBodycamVelocityStiffnessFloor    = 0.04f; // much lower than MathUtils' shared 0.10f default — a near-stationary look input should feel very sluggish
	inline constexpr float kBodycamVelocityStiffnessAttackTau  = 0.001f; // seconds; fast — let genuine fast turns climb to full stiffness quickly. not sure that its needed, but it doesn't hurt.
	inline constexpr float kBodycamVelocityStiffnessReleaseTau = 0.10f; // seconds; slow — prevents noise/deceleration from crashing K mid-integration

	// Runtime-tunable constants, editable live via the debug overlay. Defaults ARE kConventionalDefaults{}.
	struct Params
	{
		float rotGain	  = MathUtils::DegToRad(kConventionalRotGainDeg);  // rad; see kConventionalRotGainDeg

		float maxAngle    = MathUtils::DegToRad(kConventionalMaxAngleDeg);  // rad; see kConventionalMaxAngleDeg

		float springK     = kConventionalSpringK;
		float dampingMult = kConventionalDampingMult;

		float pitchSpringK     = kConventionalPitchSpringK;
		float pitchDampingMult = kConventionalPitchDampingMult;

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

		// ---- Bodycam-only below: no kConventionalX constant — inert literal defaults instead. ----

		float rollSpringK     = 0.f; // Bodycam-only; never read in Conventional mode (no roll spring there) — see kBodycamRollSpringK
		float rollDampingMult = 0.f; // Bodycam-only; never read in Conventional mode — see kBodycamRollDampingMult

		float inputDelay = 0.f; // Bodycam-only; never read in Conventional mode — see kBodycamInputDelay

		float rollGain     = 0.f;  // rad; Bodycam-only; never read in Conventional mode — see kBodycamRollGainDeg
		float maxRollAngle = 0.f;  // rad; Bodycam-only; never read in Conventional mode — see kBodycamMaxRollAngleDeg

		float viewmodelSmoothingK = 0.f; // Bodycam-only; never read in Conventional mode — see kBodycamViewmodelSmoothingK

		float stiffVelocityCurveExp        = 0.f; // Bodycam-only; never read in Conventional mode — see kBodycamStiffVelocityCurveExp
		float velocityStiffnessRefSpeed    = 0.f; // Bodycam-only; never read in Conventional mode — see kBodycamVelocityStiffnessRefSpeed
		float velocityStiffnessFloor       = 0.f; // Bodycam-only; never read in Conventional mode — see kBodycamVelocityStiffnessFloor
		float velocityStiffnessAttackTau   = 0.f; // Bodycam-only; never read in Conventional mode — see kBodycamVelocityStiffnessAttackTau
		float velocityStiffnessReleaseTau  = 0.f; // Bodycam-only; never read in Conventional mode — see kBodycamVelocityStiffnessReleaseTau
	};

	// Conventional: lags the viewmodel only (orbits it around the Weapon node). Bodycam: lags the
	// world camera, with the exact inverse composed onto the viewmodel to cancel it. See ARCHITECTURE.md#LookInertia.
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
		.rollSpringK      = kBodycamRollSpringK,
		.rollDampingMult  = kBodycamRollDampingMult,
		.inputDelay              = kBodycamInputDelay,
		.rollGain     = MathUtils::DegToRad(kBodycamRollGainDeg),
		.maxRollAngle = MathUtils::DegToRad(kBodycamMaxRollAngleDeg),
		.viewmodelSmoothingK = kBodycamViewmodelSmoothingK,
		.stiffVelocityCurveExp     = kBodycamStiffVelocityCurveExp,
		.velocityStiffnessRefSpeed = kBodycamVelocityStiffnessRefSpeed,
		.velocityStiffnessFloor    = kBodycamVelocityStiffnessFloor,
		.velocityStiffnessAttackTau  = kBodycamVelocityStiffnessAttackTau,
		.velocityStiffnessReleaseTau = kBodycamVelocityStiffnessReleaseTau,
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
	// Bodycam-style inertia while ADS (no-op if base mode is already kBodycam). See ARCHITECTURE.md#LookInertia.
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
		float rollStiffnessK = 0.f;   // Bodycam only; NOT scaled by stiffnessVelocityMult (see below)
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
		float stiffnessVelocityMult = 1.f;   // Bodycam-only; stays 1 in Conventional
		float velocityLerp = 0.f;            // 0..1 fraction feeding stiffnessVelocityMult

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
