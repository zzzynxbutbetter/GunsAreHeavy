#pragma once

#include "MathUtils.h"  // DegToRad (for kRotRadiansPerUnit)

namespace ProcRecoil
{
	inline bool kEnabled = true;

	// ---- Per-frame recoil-spring K-scale (InertiaUpdate::GetEffectiveKScale) ----
	inline constexpr float kRecoil_WeightPenaltyFrac      = 0.40f; // stiffness lost at max weapon weight
	inline constexpr float kRecoil_FatiguePenaltyFrac     = 0.60f; // stiffness lost at 0 AP
	inline constexpr float kRecoil_ArmConditionPenaltyFrac = 0.80f; // max penalty at 0% arm health
	inline constexpr float kRecoil_StrBonusFrac           = 0.50f; // max stiffness bonus at STR 10
	inline constexpr float kRecoil_MovePenaltyFrac           = 0.25f; // fraction of K lost at reference speed
	inline constexpr float kRecoil_CrouchBonusFrac           = 0.50f; // stiffness bonus while crouching
	inline constexpr float kRecoil_CombatPressurePenaltyFrac = 0.60f; // fraction of K lost at 100% combat pressure
	inline constexpr float kRecoil_PowerArmorBonusFrac       = 0.50f; // stiffness bonus in power armor
	inline constexpr float kWeaponWeightCurveExp          = 1.5f; // convex weight-response curve exponent

	// ---- Spring-units -> degrees for the recoil rotation channel (InertiaUpdate::ComputeOrbitedRotationNoJitter) ----
	inline constexpr float kRotDegreesPerUnit = -0.86f; // negative: recoil pitches muzzle up
	inline constexpr float kRotRadiansPerUnit = MathUtils::DegToRad(kRotDegreesPerUnit);

	// ---- Impulse magnitude scaling (feeds Fire()'s controlScale; weight/arm/STR come pre-composed from WeightScaling) ----
	inline constexpr float kRecoilSpeedPenaltyFrac = 0.80f;  // max kick increase at reference speed
	inline constexpr float kCrouchRecoilBonusFrac  = 0.50f; // max kick reduction while crouched
	inline constexpr float kFatigueRecoilPenaltyFrac      = 0.75f; // +kick at 0 AP / low stability
	inline constexpr float kArmConditionRecoilPenaltyFrac = 0.80f; // +kick at 0% arm condition
	inline constexpr float kCombatPressureRecoilPenaltyFrac = 0.60f; // +kick at 100% combat pressure
	inline constexpr float kPowerArmorRecoilBonusFrac = 0.50f; // -kick in power armor

	// ---- Recoil spring physics (pushed into kRecoil_Rot / kRecoil_Trans) ----
	inline constexpr float kRecoilStiffness = 100.0f;
	inline constexpr float kRecoilDamping   = 1.2f;   // zeta: >1.0 ensures zero bounce
	inline constexpr float kRecoilMaxOffset = 10.0f;
	inline constexpr float kRecoilMaxSpeed  = 1000.0f;

	// ---- Per-shot impulse strength (spring units) ----
	inline constexpr float kMaxKickYaw   = 80.0f;  // horizontal kick
	inline constexpr float kMaxKickPitch = 125.0f; // vertical kick (muzzle rise)
	inline constexpr float kMaxKickTransX = 12.0f; // automatic-only screen-space kick, horizontal
	inline constexpr float kMaxKickTransZ = 21.0f; // automatic-only screen-space kick, vertical

	// ---- Recoil accumulation (automatic weapons only) ----
	inline constexpr float kRecoilAccumRisePerShot      = 0.35f;
	inline constexpr float kRecoilAccumDecayRate        = 0.50f; // per second
	inline constexpr float kRecoilAccumMinScale         = 0.10f; // first-shot fraction of the impulse
	inline constexpr float kRecoilAccumCurveExp         = 3.0f;  // >1 = slow start/fast finish

	// Narrower factor set than controlScale (no weight/movement/brace/attachment). Same shape as
	// Flinch::kFlinchAccum_*, not identical — see ARCHITECTURE.md#ProcRecoil.
	inline constexpr float kRecoilAccum_FatiguePenaltyFrac  = 0.40f; // max rise-rate increase at 0 AP
	inline constexpr float kRecoilAccum_StrBonusFrac        = 0.25f; // max rise-rate reduction at STR 10
	inline constexpr float kRecoilAccum_CrouchBonusFrac     = 0.20f; // rise-rate reduction while crouched
	inline constexpr float kRecoilAccum_PowerArmorBonusFrac = 0.30f; // rise-rate reduction in power armor

	// ---- Sway/RNG mix (must sum to <= 1.0 per axis) ----
	inline constexpr float kSwayInfluence  = 0.55f;
	inline constexpr float kRecoilVariance = 0.45f;

	// Flat scale for semi-auto shots — not blended against a driver, so it skips the _Frac convention.
	inline constexpr float kSemiAutoRecoilScale = 1.30f;

	void Install();
	void Fire(); // called exactly when the projectile is spawned
	void Tick(float a_dt);

#ifdef GUNSAREHEAVY_OVERLAY
	struct ShotImpulse
	{
		float yaw = 0.f;
		float pitch = 0.f;
	};

	struct DebugData
	{
		// Real-time parameters
		float recoilAccumulation = 0.f;
		bool  isAutomatic = false;

		// Configured constants (for curve drawing)
		float accumRise = 0.f;
		float accumDecay = 0.f;
		float accumMinScale = 0.f;
		float accumCurve = 0.f;
		float semiAutoRecoilScale = 0.f;

		float accumFatigueMult = 1.f;
		float accumStrMult = 1.f;
		float accumCrouchMult = 1.f;
		float accumPowerArmorMult = 1.f;
		float accumRiseMult = 1.f;

		float lastAccumScale = 1.f; // multiplier actually applied to accumRise (1.0 when not automatic)

		float lastYawImpulse = 0.f;
		float lastPitchImpulse = 0.f;
		float lastTransX = 0.f; // automatic fire only; 0 on semi-auto shots
		float lastTransZ = 0.f;
		float lastRecoilScale = 0.f;

		float weightRecoilScale = 1.f;
		float speedRecoilPenalty = 1.f;
		float stanceMult = 1.f;
		float stabilityMult = 1.f; // fatigue only — arm condition tracked separately below
		float armCondMult = 1.f; // kArmConditionRecoilPenaltyFrac
		float combatPressureMult = 1.f; // kCombatPressureRecoilPenaltyFrac
		float powerArmorMult = 1.f; // kPowerArmorRecoilBonusFrac
		float fireModeMult = 1.f;
		float braceMult = 1.f;
		float controlScale = 1.f; // product of everything above; does not scale accumRiseMult
		float attachmentImpulseScale = 1.f; // already folded into controlScale
		float attachmentAccumScale = 1.f;   // applies separately to accumulation rise (auto only)

		float lastSwayYaw = 0.f;
		float lastRngYaw = 0.f;
		float lastSwayPitch = 0.f;
		float lastRngPitch = 0.f;

		// Configured constants, exposed for the overlay to show applied values in context.
		float maxKickYaw = 0.f;      // kMaxKickYaw
		float maxKickPitch = 0.f;    // kMaxKickPitch
		float maxKickTransX = 0.f;   // kMaxKickTransX
		float maxKickTransZ = 0.f;   // kMaxKickTransZ
		float swayInfluence = 0.f;   // kSwayInfluence
		float recoilVariance = 0.f;  // kRecoilVariance
		float fatiguePenaltyFrac = 0.f;      // kFatigueRecoilPenaltyFrac
		float armConditionPenaltyFrac = 0.f; // kArmConditionRecoilPenaltyFrac

		ShotImpulse shotHistory[10]{}; // last 10 shots, index 0 most recent
	};

	DebugData GetDebugData();
#endif
}
