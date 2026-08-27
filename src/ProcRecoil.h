#pragma once

#include "MathUtils.h"  // DegToRad (for kRotRadiansPerUnit)

namespace ProcRecoil
{
	// ============================================================
	//  Recoil tuning owned by ProcRecoil but consumed by the spring engine / overlay.
	//  (Public because InertiaUpdate's per-frame K-scale + rotation composition and the debug
	//  overlay read them directly — the recoil "section" of a future MCM menu.)
	// ============================================================

	// Master enable switch for this feature. When false, Fire() applies no impulse (no procedural
	// recoil kick per shot). Maps 1:1 to a future MCM toggle.
	inline bool kEnabled = true;

	// ---- Per-frame recoil-spring K-scale (consumed in InertiaUpdate::GetEffectiveKScale) ----
	// weightMult = (1 - kRecoil_WeightPenaltyFrac * weaponCurve) * Lerp(1, 0.6, armLerp)
	// statMult   = 1 + kRecoil_StrBonusFrac * strLerp
	// fatigueMult= 1 - kRecoil_FatiguePenaltyFrac * (1 - fK)
	// armCondMult= 1 - kRecoil_ArmConditionPenaltyFrac * (1 - armCond)
	inline constexpr float kRecoil_WeightPenaltyFrac      = 0.40f; // less than one would make recoil feel muddier at higher weights
	inline constexpr float kRecoil_FatiguePenaltyFrac     = 0.60f; // less than one would make recoil feel muddier at low AP
	inline constexpr float kRecoil_ArmConditionPenaltyFrac = 0.80f; // Max penalty at 0% arm health
	inline constexpr float kRecoil_StrBonusFrac           = 0.50f;  // Max bonus
	inline constexpr float kRecoil_MovePenaltyFrac           = 0.25f; // fraction of K lost at reference speed
	inline constexpr float kRecoil_CrouchBonusFrac           = 0.50f; // stiffness bonus while crouching
	inline constexpr float kRecoil_CombatPressurePenaltyFrac = 0.60f; // fraction of K lost at 100% combat pressure
	inline constexpr float kRecoil_PowerArmorBonusFrac       = 0.50f; // stiffness bonus in power armor
	// Convex weapon-weight response curve feeding the recoil K-scale above (pow(weaponLerp, exp)).
	inline constexpr float kWeaponWeightCurveExp          = 1.5f;

	// ---- Spring-units -> degrees conversion for the recoil rotation channel (kRecoil_Rot) ----
	// Applied in InertiaUpdate::ComputeOrbitedRotationNoJitter. Negative: recoil pitches muzzle up.
	inline constexpr float kRotDegreesPerUnit = -0.86f;
	inline constexpr float kRotRadiansPerUnit = MathUtils::DegToRad(kRotDegreesPerUnit);

	// ---- Impulse magnitude scaling (recoil-owned; feeds Fire()'s controlScale) ----
	// Weight+arm-armor weight and Strength are NOT here — controlScale reads those pre-composed
	// from WeightScaling::GetImpulseScale() (weaponMult * armorMult * SpecialScaling's Strength
	// bonus). Listed here in the same order Fire() applies them.
	// speedRecoilPenalty = 1 + (Speed / kRefSpeed) * kRecoilSpeedPenaltyFrac (more kick when moving)
	inline constexpr float kRecoilSpeedPenaltyFrac = 0.80f;  // Max recoil kick increase at reference speed
	// stanceMult = 1 - kCrouchRecoilBonusFrac * crouchBlend (less kick while crouched)
	inline constexpr float kCrouchRecoilBonusFrac  = 0.50f; // Max recoil kick reduction while crouched
	// stabilityMult = 1 + (1 - GetStabilityFactor()) * kFatigueRecoilPenaltyFrac (more kick at low AP/stability)
	inline constexpr float kFatigueRecoilPenaltyFrac      = 0.75f; // +kick at 0 AP / low stability
	// armCondMult = 1 + (1 - armCond) * kArmConditionRecoilPenaltyFrac (more kick at low arm condition)
	inline constexpr float kArmConditionRecoilPenaltyFrac = 0.80f; // +kick at 0% arm condition
	// combatPressureMult = 1 + combatPressure * kCombatPressureRecoilPenaltyFrac (more kick under fire)
	inline constexpr float kCombatPressureRecoilPenaltyFrac = 0.60f;
	// powerArmorMult = IsInPowerArmor() ? (1 - kPowerArmorRecoilBonusFrac) : 1 (less kick in power armor)
	inline constexpr float kPowerArmorRecoilBonusFrac = 0.50f;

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

	// Accum-rise scaling — deliberately a NARROWER set than controlScale (weight/movement/brace/
	// attachment do NOT apply here): penalty fatigue, bonus Strength/crouch/power-armor. Mirrors
	// Flinch::kFlinchAccum_* exactly.
	inline constexpr float kRecoilAccum_FatiguePenaltyFrac  = 0.40f; // max rise-rate increase at 0 AP
	inline constexpr float kRecoilAccum_StrBonusFrac        = 0.25f; // max rise-rate reduction at STR 10
	inline constexpr float kRecoilAccum_CrouchBonusFrac     = 0.20f; // rise-rate reduction while crouched
	inline constexpr float kRecoilAccum_PowerArmorBonusFrac = 0.30f; // rise-rate reduction in power armor

	// ---- Sway/RNG mix (must sum to <= 1.0 per axis) ----
	inline constexpr float kSwayInfluence  = 0.55f;
	inline constexpr float kRecoilVariance = 0.45f;

	// Flat scale applied to the recoil impulse when the weapon is NOT automatic (semi-auto). Not
	// blended against a driver, so it doesn't fit the _PenaltyFrac/_BonusFrac convention.
	inline constexpr float kSemiAutoRecoilScale = 1.30f;

	void Install();

	// Called exactly when the projectile is spawned
	void Fire();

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

		// Accum-rise breakdown (narrower than controlScale — see kRecoilAccum_* comments in
		// ProcRecoil.h). accumRiseMult = accumFatigueMult * accumStrMult * accumCrouchMult *
		// accumPowerArmorMult; lastAccumScale mirrors it (kept as the applied-total field name so
		// existing overlay math referencing lastAccumScale/accumRise still reads correctly).
		float accumFatigueMult = 1.f;
		float accumStrMult = 1.f;
		float accumCrouchMult = 1.f;
		float accumPowerArmorMult = 1.f;
		float accumRiseMult = 1.f;

		// Last shot: the accumRiseMult-derived multiplier actually applied to accumRise (1.0 when
		// not automatic). accumRise * lastAccumScale is the real per-shot rise, vs. accumRise alone.
		float lastAccumScale = 1.f;

		// Last shot parameters. Naming matches the shared rotation convention used by
		// kFlinch_Rot/kExplosion_Rot in Flinch.cpp: spring x=Pitch, y=Yaw, z=Roll (recoil
		// doesn't use Roll).
		float lastYawImpulse = 0.f;
		float lastPitchImpulse = 0.f;
		// Screen-space translation (kRecoil_Trans) — automatic fire only; 0 on semi-auto shots.
		float lastTransX = 0.f;
		float lastTransZ = 0.f;
		float lastRecoilScale = 0.f;

		float weightRecoilScale = 1.f;
		float speedRecoilPenalty = 1.f;
		float stanceMult = 1.f;
		// Fatigue-only stability multiplier (kFatigueRecoilPenaltyFrac). Arm condition is tracked
		// separately below — the two used to be folded together here, which mislabeled the combined
		// value as "fatigue" in the overlay.
		float stabilityMult = 1.f;
		float armCondMult = 1.f; // kArmConditionRecoilPenaltyFrac
		float combatPressureMult = 1.f; // kCombatPressureRecoilPenaltyFrac
		float powerArmorMult = 1.f; // kPowerArmorRecoilBonusFrac
		float fireModeMult = 1.f;
		float braceMult = 1.f;
		// controlScale = weightRecoilScale * speedRecoilPenalty * stanceMult * stabilityMult *
		// armCondMult * combatPressureMult * powerArmorMult * braceMult — everything above
		// multiplied together, before fireModeMult. NOT what scales the per-shot accumulation
		// rise — see accumRiseMult, a deliberately narrower factor set.
		float controlScale = 1.f;
		// Attachment-derived scales — see AttachmentScaling. attachmentImpulseScale is already
		// folded into controlScale above; attachmentAccumScale is applied separately to the
		// per-shot accumulation rise (automatic weapons only).
		float attachmentImpulseScale = 1.f;
		float attachmentAccumScale = 1.f;

		// Last shot sway vs rng variance components (pre-scale fractions)
		float lastSwayYaw = 0.f;
		float lastRngYaw = 0.f;
		float lastSwayPitch = 0.f;
		float lastRngPitch = 0.f;

		// Configured tuning constants, exposed so the overlay can show "applied" values in context
		// of their configured maximum instead of as bare numbers.
		float maxKickYaw = 0.f;      // kMaxKickYaw
		float maxKickPitch = 0.f;    // kMaxKickPitch
		float maxKickTransX = 0.f;   // kMaxKickTransX
		float maxKickTransZ = 0.f;   // kMaxKickTransZ
		float swayInfluence = 0.f;   // kSwayInfluence
		float recoilVariance = 0.f;  // kRecoilVariance
		float fatiguePenaltyFrac = 0.f;      // kFatigueRecoilPenaltyFrac
		float armConditionPenaltyFrac = 0.f; // kArmConditionRecoilPenaltyFrac

		// History of last 10 shots (index 0 is most recent)
		ShotImpulse shotHistory[10]{};
	};

	DebugData GetDebugData();
#endif
}
