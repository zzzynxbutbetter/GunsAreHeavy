#pragma once

#include "MathUtils.h"  // DegToRad (for degree-authored default literals below)

namespace InstabilityLayer
{
	// Master enable switch. When false, the Lissajous wobble stops advancing and
	// GetOscillationTransform() returns zero/identity.
	inline bool kEnabled = true;

	// ---- Oscillator tuning (see FatigueOscillator for the equivalent, slower-frequency constants:
	// kFreqPrimary = 0.52, kFreqSecond = 0.31). No breathing-plateau warp, no random drift here —
	// this is the plain two-sine Lissajous shape only. ----
	inline constexpr float kMaxOscRollDeg  = 3.0f;
	inline constexpr float kMaxOscPitchDeg = 2.5f;
	inline constexpr float kMaxOscYawDeg   = 3.0f;
	inline constexpr float kOscFreqPrimary = 1.18f; // faster than FatigueOscillator::kFreqPrimary
	inline constexpr float kOscFreqSecond  = 0.87f; // faster than FatigueOscillator::kFreqSecond
	inline constexpr float kPhaseOffset = 1.5708f;  // pi/2 — same figure-8 convention as FatigueOscillator

	// External-motion speed (game units/sec for translation, DEGREES/sec for rotation — authored in
	// degrees like every other configurable rotation limit in the mod, converted to radians once
	// below for Params' runtime field) at which the oscillation amplitude reaches 1.0 (full
	// amplitude), via MathUtils::SmoothStep01. Below this, amplitude scales down toward 0 as
	// external systems stop actively moving the weapon around — this is what makes the layer
	// reactive instead of free-running. Unlike a spring-velocity fraction (which is structurally
	// capped at 1.0 by its own maxSpeed clamp), this is a genuine unbounded speed, so raising the
	// ref genuinely raises the threshold.
	inline constexpr float kExternalRefSpeedTrans  = 30.0f; // in units/sec
	inline constexpr float kExternalRefSpeedRotDeg = 80.0f; // in degrees/sec

	// One-pole smoothing time constant (seconds) applied to the oscillation amplitude before it's
	// used — deliberately decouples the oscillator's felt intensity from being an instantaneous
	// slave to the (necessarily noisy, frame-to-frame) external-speed signal; the oscillator eases
	// toward its target amplitude instead of snapping to it every frame.
	inline constexpr float kAmpSmoothingTau = 0.20f;

	// ---- Per-system direct-read weight multipliers ----
	// Each of the twelve direct-read systems' translation/rotation is scaled by its own weight
	// BEFORE being combined into the direct-read signal (see Tick()) — a system with a naturally
	// large motion magnitude (e.g. CQB Aiming's fixed -35 degree pose) can otherwise dominate the
	// shared amplitude threshold while a naturally subtle one (e.g. Flinch's near-miss impulse,
	// LookInertia's lag) barely registers, even though both are genuinely contributing. 1.0 = no
	// change from the system's own raw motion; >1 exaggerates it, <1 damps it, 0 disables it
	// entirely for this layer's purposes only (the system's own real effect elsewhere is untouched
	// either way — this only scales how much it's allowed to drive InstabilityLayer's oscillation).
	inline constexpr float kWeightCQBAiming      = 0.5f;
	inline constexpr float kWeightWeaponDrift    = 2.5f;
	inline constexpr float kWeightFlinch         = 2.5f;
	inline constexpr float kWeightFlinchExplosion = 1.5f; // grenade/explosion detonation flinch (kExplosion_Rot/Trans) — separate spring channel from Flinch above (kFlinch_Rot/Trans)
	inline constexpr float kWeightSpeedLower     = 2.0f;
	inline constexpr float kWeightCrouchLower    = 2.5f;
	inline constexpr float kWeightLeanPositioning = 2.0f;
	inline constexpr float kWeightLookInertia    = 1.25f;
	inline constexpr float kWeightPitchLeveling  = 0.6f;
	inline constexpr float kWeightProximityLower = 3.0f;
	inline constexpr float kWeightJumpImpulse    = 3.5f;
	inline constexpr float kWeightStrafeRoll     = 1.0f;
	inline constexpr float kWeightWaterRaise     = 1.0f;

	// ---- Gate-system weight multipliers (source 1, world-camera swing) ----
	// Source 1 is a single UNDIFFERENTIATED weapon-vs-world-camera delta — unlike source 2 (which
	// reads each system's own GetNodeContribution separately, so weighting per-system is natural),
	// source 1 doesn't know WHICH of the anim-gate systems caused a given frame's motion, only THAT
	// one of them is currently open (see Tick's animGateOpen). These weights are applied per-frame
	// based on whichever gate(s) are open that specific frame — when more than one overlaps (e.g. a
	// sprint-to-ADS transition), the LARGEST applicable weight wins, same max()-of-overlapping-
	// sources convention already used for ampMultRaw below. 1.0 = no change.
	//
	// ClipSpeed gets three separate weights, not one — it modulates three functionally distinct
	// animation clips (weapon draw/sheathe, per-shot chambering/bolt-cycling, magazine reload), each
	// gated by its own ClipSpeed accessor (IsDrawActive()/IsSheatheActive(), IsChamberActive(),
	// IsReloadActive()), so there's no reason to force them to share one slider the way the other
	// four (genuinely single systems) do.
	inline constexpr float kWeightClipSpeedDraw    = 2.0f; // covers IsDrawActive() AND IsSheatheActive()
	inline constexpr float kWeightClipSpeedChamber = 1.0f;
	inline constexpr float kWeightClipSpeedReload  = 1.0f;
	inline constexpr float kWeightRelaxedLower     = 1.0f;
	inline constexpr float kWeightReloadADSHold    = 1.0f;
	inline constexpr float kWeightSprintTransition = 1.0f;
	inline constexpr float kWeightADSFollower      = 0.6f;

	// Runtime-tunable mirror of the constants above — editable live via the debug overlay so no
	// rebuild is needed to retune feel (mirrors InertiaUpdate::SpringParams / LookInertia::Params).
	// Scaling amplitude by external factors (STR, weapon weight, fatigue/AP — the way
	// FatigueOscillator/ProcRecoil do) is out of scope for this pass; that would plug in as an
	// additional multiplier alongside ampMult in Tick().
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
	};
	inline constexpr Params kDefaults{};

	void Install();
	void Tick(float a_dt);
	void Reset();

	void SetParams(const Params& params);
	Params GetParams();

	// Oscillator output only (translate + pivot-compensated rotate) — same two-out-param
	// convention as FatigueOscillator::Tick. Zero/identity when kEnabled is false.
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
	};

	DebugData GetDebugData();
#endif
}
