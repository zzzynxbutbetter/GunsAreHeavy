#pragma once

#include "MathUtils.h"  // DegToRad (for degree-authored default literals below)

namespace InstabilityLayer
{
	inline bool kEnabled = true;

	// Two-sine Lissajous, faster than FatigueOscillator's sway (0.52/0.31 Hz) — see ARCHITECTURE.md#InstabilityLayer.
	inline constexpr float kMaxOscRollDeg  = 3.0f;
	inline constexpr float kMaxOscPitchDeg = 2.5f;
	inline constexpr float kMaxOscYawDeg   = 3.0f;
	inline constexpr float kOscFreqPrimary = 1.18f; // faster than FatigueOscillator::kFreqPrimary
	inline constexpr float kOscFreqSecond  = 0.87f; // faster than FatigueOscillator::kFreqSecond
	inline constexpr float kPhaseOffset = 1.5708f;  // pi/2 — same figure-8 convention as FatigueOscillator

	// External speed at which oscillation amplitude reaches 1.0 (via SmoothStep01) — see ARCHITECTURE.md#InstabilityLayer.
	inline constexpr float kExternalRefSpeedTrans  = 30.0f; // units/sec
	inline constexpr float kExternalRefSpeedRotDeg = 80.0f; // deg/sec

	inline constexpr float kAmpSmoothingTau = 0.20f; // eases amplitude toward target instead of snapping

	// Per-system weight applied before combining into the direct-read signal (1.0 = unchanged, 0 =
	// excluded from this layer only) — see ARCHITECTURE.md#InstabilityLayer.
	inline constexpr float kWeightCQBAiming      = 0.5f;
	inline constexpr float kWeightWeaponDrift    = 2.5f;
	inline constexpr float kWeightFlinch         = 2.5f;
	inline constexpr float kWeightFlinchExplosion = 1.5f; // grenade/explosion detonation flinch (kExplosion_Rot/Trans) — separate spring channel from Flinch above (kFlinch_Rot/Trans)
	inline constexpr float kWeightSpeedLower     = 2.0f;
	inline constexpr float kWeightCrouchLower    = 2.5f; // Tick() compensates crouchBonus separately at runtime — don't bake it in here
	inline constexpr float kWeightLeanPositioning = 2.0f;
	inline constexpr float kWeightLookInertia    = 1.25f;
	inline constexpr float kWeightPitchLeveling  = 0.6f;
	inline constexpr float kWeightProximityLower = 3.0f;
	inline constexpr float kWeightJumpImpulse    = 3.5f;
	inline constexpr float kWeightStrafeRoll     = 1.0f;
	inline constexpr float kWeightWaterRaise     = 1.0f;

	// Gate weights for source 1 (world-camera swing) — largest applicable weight wins when gates
	// overlap. See ARCHITECTURE.md#InstabilityLayer for why ClipSpeed gets three separate weights.
	inline constexpr float kWeightClipSpeedDraw    = 2.0f; // covers IsDrawActive() AND IsSheatheActive()
	inline constexpr float kWeightClipSpeedChamber = 1.0f;
	inline constexpr float kWeightClipSpeedReload  = 1.0f;
	inline constexpr float kWeightRelaxedLower     = 1.0f;
	inline constexpr float kWeightReloadADSHold    = 1.0f;
	inline constexpr float kWeightSprintTransition = 1.0f;
	inline constexpr float kWeightADSFollower      = 0.6f;

	// Player-state scaling of oscillator magnitude & amp-smoothing tau — mirrors
	// ClipSpeed::TuningParams' contributor set, provider-multiplier pattern (SharedTuning.h).
	struct ScalingTuning
	{
		float weaponWeightPenalty;
		float armWeightPenalty;
		float moveSpeedPenalty;
		float fatiguePenalty;
		float armConditionPenalty;
		float strengthBonus;
		float crouchBonus;
		float combatPressurePenalty;
		float powerArmorBonus;
	};

	inline constexpr ScalingTuning kMagnitudeTuning = {
		.weaponWeightPenalty   = 0.30f,
		.armWeightPenalty      = 0.12f,
		.moveSpeedPenalty      = 0.10f,
		.fatiguePenalty        = 0.30f,
		.armConditionPenalty   = 0.40f,
		.strengthBonus         = 0.25f,
		.crouchBonus           = 0.25f,
		.combatPressurePenalty = 0.40f,
		.powerArmorBonus       = 0.35f };

	inline constexpr ScalingTuning kTauTuning = {
		.weaponWeightPenalty   = 0.20f,
		.armWeightPenalty      = 0.10f,
		.moveSpeedPenalty      = 0.15f,
		.fatiguePenalty        = 0.25f,
		.armConditionPenalty   = 0.30f,
		.strengthBonus         = 0.15f,
		.crouchBonus           = 0.15f,
		.combatPressurePenalty = 0.30f,
		.powerArmorBonus       = 0.25f };

	// Editable live via the debug overlay (mirrors InertiaUpdate::SpringParams / LookInertia::Params).
	struct Params
	{
		float maxOscRollDeg  = kMaxOscRollDeg;
		float maxOscPitchDeg = kMaxOscPitchDeg;
		float maxOscYawDeg   = kMaxOscYawDeg;
		float oscFreqPrimary = kOscFreqPrimary;
		float oscFreqSecond  = kOscFreqSecond;

		float externalRefSpeedTrans = kExternalRefSpeedTrans;
		float externalRefSpeedRot   = MathUtils::DegToRad(kExternalRefSpeedRotDeg); // radians at runtime; authored in degrees above
		float ampSmoothingTau = kAmpSmoothingTau;

		float weightCQBAiming       = kWeightCQBAiming;
		float weightWeaponDrift     = kWeightWeaponDrift;
		float weightFlinch          = kWeightFlinch;
		float weightFlinchExplosion = kWeightFlinchExplosion;
		float weightSpeedLower      = kWeightSpeedLower;
		float weightCrouchLower     = kWeightCrouchLower;
		float weightLeanPositioning = kWeightLeanPositioning;
		float weightLookInertia     = kWeightLookInertia;
		float weightPitchLeveling   = kWeightPitchLeveling;
		float weightProximityLower  = kWeightProximityLower;
		float weightJumpImpulse     = kWeightJumpImpulse;
		float weightStrafeRoll      = kWeightStrafeRoll;
		float weightWaterRaise      = kWeightWaterRaise;

		float weightClipSpeedDraw    = kWeightClipSpeedDraw;
		float weightClipSpeedChamber = kWeightClipSpeedChamber;
		float weightClipSpeedReload  = kWeightClipSpeedReload;
		float weightRelaxedLower     = kWeightRelaxedLower;
		float weightReloadADSHold    = kWeightReloadADSHold;
		float weightSprintTransition = kWeightSprintTransition;
		float weightADSFollower      = kWeightADSFollower;

		ScalingTuning magnitudeTuning = kMagnitudeTuning;
		ScalingTuning tauTuning       = kTauTuning;
	};
	inline constexpr Params kDefaults{};

	void Install();
	void Tick(float a_dt);
	void Reset();

	void SetParams(const Params& params);
	Params GetParams();

	void GetOscillationTransform(RE::NiPoint3& outTrans, RE::NiMatrix3& outRot);

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		bool enabled = false;

		// External speed this frame (see Tick's externalDeltaTrans/Rot) — genuine game-units/sec
		// and rad/sec, NOT a pre-normalized [0,1] fraction, so these are unbounded.
		float externalSpeedTrans = 0.f;
		float externalSpeedRot = 0.f;
		bool stanceTransitionGated = false; // true while CameraHooks::IsStanceTransitionActive() froze tracking this frame
		bool fireGated = false; // true while RaiseSuppression::IsFireSuppressActive() froze tracking this frame
		bool animGateOpen = false; // true while ClipSpeed/RelaxedLower/ReloadADSHold/SprintTransition/ADS-follower allow world-camera accumulation

		float oscPhase1 = 0.f;
		float oscPhase2 = 0.f;
		float ampMultRaw = 0.f;
		float ampMult = 0.f; // smoothed — see kAmpSmoothingTau
		float currentRoll = 0.f;
		float currentPitch = 0.f;
		float currentYaw = 0.f;

		// Player-state contributor scaling (see ScalingTuning above)
		float magnitudeMult = 1.f;
		float tauMult = 1.f;
		float weaponWeightLerp = 0.f;
		float armArmorWeightLerp = 0.f;
		float strengthBonus = 0.f;
		float apRatio = 1.f;
		float armCondition = 1.f;
		float speedFactor = 0.f;
		bool  crouchActive = false;
		float combatPressure = 0.f;
		bool  inPowerArmor = false;
	};

	DebugData GetDebugData();
#endif
}
