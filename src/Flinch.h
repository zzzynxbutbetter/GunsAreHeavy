#pragma once

#include "MathUtils.h"  // DegToRad (for kFlinchRotRadiansPerUnit / kExplosionRotRadiansPerUnit)

namespace Flinch
{
	// Master enable switch for this feature. When false, TriggerFlinch()/ProcessExplosion() never
	// accumulate impulses/vignette/combat-pressure, Tick() holds the vignette at 0, and
	// GetCombatPressure()/GetVignetteLevel() read 0 while GetFlinchImpulseScale()/
	// GetFlinchImpulseMult()/GetFlinchVignetteMult() read 1.0 (neutral multiplier, since other
	// modules multiply by these rather than add). Maps 1:1 to a future MCM toggle.
	inline bool kEnabled = true;

	// Accumulator budget cap, NOT a 0-1 fraction — vignette level is an accumulator incremented
	// per flinch event and clamped here, allowing sustained fire to escalate past a single
	// event's contribution before decaying. VignetteOverlay divides by this to normalize to [0,1].
	inline constexpr float kFlinchVignetteMaxLevel = 1.4f;

	// ============================================================
	//  Flinch/Explosion spring tuning consumed by the InertiaUpdate spring engine.
	//  (Public because InertiaUpdate's per-frame K-scale + rotation composition read them directly.)
	// ============================================================

	// ---- Per-frame K-scale: heavier weapons/worse arm condition settle more slowly ----
	// weightMult = 1 - <feature>_WeightPenaltyFrac * weaponCurve
	// armCondMult= 1 - <feature>_ArmConditionPenaltyFrac * (1 - armCond)
	inline constexpr float kFlinch_WeightPenaltyFrac       = 0.60f; // At max weight: K at 40% → ~2.5x slower settling
	inline constexpr float kFlinch_ArmConditionPenaltyFrac = 0.80f; // Max penalty at 0% arm health
	inline constexpr float kFlinch_MovePenaltyFrac         = 0.25f; // fraction of K lost at reference speed
	inline constexpr float kFlinch_FatiguePenaltyFrac      = 0.40f; // max penalty at 0 AP
	inline constexpr float kFlinch_CrouchBonusFrac         = 0.30f; // stiffness bonus while crouching
	inline constexpr float kFlinch_PowerArmorBonusFrac     = 0.50f; // stiffness bonus in power armor
	inline constexpr float kExplosion_WeightPenaltyFrac       = 0.60f; // At max weight: K at 35% → ~3x slower settling
	inline constexpr float kExplosion_ArmConditionPenaltyFrac = 0.80f; // Max penalty at 0% arm health
	inline constexpr float kExplosion_MovePenaltyFrac         = 0.25f; // fraction of K lost at reference speed
	inline constexpr float kExplosion_FatiguePenaltyFrac      = 0.40f; // max penalty at 0 AP
	inline constexpr float kExplosion_CrouchBonusFrac         = 0.30f; // stiffness bonus while crouching
	inline constexpr float kExplosion_PowerArmorBonusFrac     = 0.50f; // stiffness bonus in power armor
	// Convex weapon-weight response curve feeding the flinch/explosion K-scale above (pow(weaponLerp, exp)).
	inline constexpr float kWeaponWeightCurveExp = 1.5f;

	// ---- Spring-units -> degrees conversion for the rotation channels ----
	// Applied in InertiaUpdate::ComputeOrbitedRotationNoJitter.
	inline constexpr float kFlinchRotDegreesPerUnit    = 0.86f; // bullet near-miss: small, tight response
	inline constexpr float kExplosionRotDegreesPerUnit = 5.73f; // blast: ~6.7x larger, dramatic camera displacement
	inline constexpr float kFlinchRotRadiansPerUnit    = MathUtils::DegToRad(kFlinchRotDegreesPerUnit);
	inline constexpr float kExplosionRotRadiansPerUnit = MathUtils::DegToRad(kExplosionRotDegreesPerUnit);

	// ---- Flinch scale factors owned by Flinch (formerly WeightScaling/SpecialScaling provider mults;
	//      Flinch is the only consumer). The getters below expose the computed values (used internally
	//      and by the debug overlay) so the computation lives in exactly one place. ----
	inline constexpr float kFlinchWeaponBonusFrac_Heavy = 0.25f; // -25% flinch at max weapon weight
	inline constexpr float kFlinchArmorBonusFrac_Heavy  = 0.10f; // -10% flinch at max arm-armor weight
	inline constexpr float kPerFlinchBonusFrac_Max      = 0.80f; // -80% flinch impulse at PER 10
	inline constexpr float kPerVignetteBonusFrac_Max    = 0.60f; // -60% flinch vignette at PER 10
	inline constexpr float kPowerArmorFlinchBonusFrac   = 0.75f; // extra flat flinch reduction in power armor (impulse+vignette)

	float GetFlinchImpulseScale();  // weight-based: heavier weapon/armor damps flinch
	float GetFlinchImpulseMult();   // PER-based (+power armor): higher PER reduces flinch impulse
	float GetFlinchVignetteMult();  // PER-based (+power armor): higher PER reduces flinch vignette

	// ---- Bullet/beam near-miss flinch ----
	inline constexpr float kFlinchMaxDistance         = 400.0f;
	inline constexpr float kFlinchMaxDistance_Grenade = 1200.0f; // wider — diegetic grenade indicator
	inline constexpr float kFlinchMaxRot   = 30.0f; // spring units (distance-attenuated)
	inline constexpr float kFlinchMaxTrans = 15.0f; // spring units
	inline constexpr float kBeamFlinchPenaltyFrac = 2.0f; // beam single-application boost vs missiles
	inline constexpr float kFlinchStiffness = 40.0f;
	inline constexpr float kFlinchDamping   = 1.2f;
	inline constexpr float kFlinchVignetteStrength = 1.0f; // peak IMOD strength (engine clamps [0,1])
	inline constexpr float kFlinchVignetteDuration = 4.0f; // IMAD length; also controls level decay rate
	inline constexpr float kGrenadeWhooshBonusFrac = 1.20f; // how much extra impulse is applied for grenades compared to missiles/beams
	inline constexpr float kGrenadeWhooshRefSpeed = 1400.0f;  // units/s — whoosh full intensity speed, NPCs and the player seem to throw grenades at this speed
	inline constexpr float kMissileSpeedRef = 52500.0f;       // units/s — escalation ramp reference

	// ---- Grenade whoosh ADS attenuation ----
	// Unattenuated grenade whoosh is disruptive to aim while ADS'd. result = 1.0f - frac * s_grenadeADSBlend
	// (frac=1.0 would fully silence it while fully ADS).
	inline constexpr float kGrenadeWhooshADSBonusFrac = 0.80f; // reduction applied to grenade whoosh flinch during ADS
	// Critically-damped 0..1 blend spring stiffness driving s_grenadeADSBlend toward
	// RaiseSuppression::IsADSActive(). Grenades fire continuous per-tick impulses while in flight
	// (see ProcessProjectile), so gating the attenuation on a hard bool would make in-flight whoosh
	// impulses jump discontinuously in magnitude the instant ADS toggles — this eases it instead.
	// Same idiom/value as StrafeRoll's kAdsBlendSpringK.
	inline constexpr float kGrenadeWhooshADSBlendSpringK = 180.0f;
	inline constexpr float kFlinchCrouchBonusFrac = 0.5f; // impulse reduction while crouched
	inline constexpr bool  kFlinchOnDirectHit = true;     // flinch even on a direct hit

	// ---- Sprint interrupt ----
	inline constexpr float kSprintInterruptThreshold   = 0.65f; // accounts for perception scaling
	inline constexpr float kSprintInterruptMinDuration = 0.25f; // block seconds at threshold
	inline constexpr float kSprintInterruptMaxDuration = 1.25f; // block seconds at intensity 1.0
	inline constexpr float kSprintSpeedThreshold = 380.0f;      // units/s — almost-certainly-sprinting

	// ---- Explosion flinch ----
	inline constexpr float kExplosionStiffness        = 30.0f;
	inline constexpr float kExplosionDamping          = 1.2f;
	inline constexpr float kExplosionMaxRot           = 2000.0f; // impulse multiplier (saturates the spring)
	inline constexpr float kExplosionMaxRotOffset     = 6.0f;    // spring cap (radians via conversion)
	inline constexpr float kExplosionMaxTrans         = 1000.0f; // translation impulse multiplier
	inline constexpr float kExplosionMaxTransOffset   = 15.0f;   // spring cap (game units)
	inline constexpr float kExplosionFlinchRadiusMult = 3.0f;    // how far beyond the blast radius impulse can still be detected, provided the resultant radius is above kExplosionFlinchMinRadius
	inline constexpr float kExplosionFlinchMinRadius  = 1600.0f; // blasts within this always trigger flinch
	inline constexpr float kExplosionForceReference   = 2000.0f; // Frag Grenade force baseline for 1.0 intensity, obtained from Creation Kit

	// ---- Flinch accumulation (bullet/beam near-miss escalation) ----
	inline constexpr float kFlinchAccumRisePerEvent = 0.25f;
	inline constexpr float kFlinchAccumDecayRate    = 0.20f; // matches vignette decay
	inline constexpr float kFlinchAccumMinScale     = 0.10f; // min impulse mult at start of sustained fire
	inline constexpr float kFlinchAccumCurve        = 2.f;   // >1 = slow start/fast finish

	// Accum-rise scaling — applies ONLY to s_flinchAccumulation's rise (suppression build-up from
	// sustained bullet/beam near-misses), never to s_combatPressure's rise even though both currently
	// read kFlinchAccumRisePerEvent — Flinch itself drives combat pressure, so it is deliberately NOT
	// rescaled by these player-state factors.
	inline constexpr float kFlinchAccum_FatiguePenaltyFrac      = 0.30f; // max rise-rate increase at 0 AP
	inline constexpr float kFlinchAccum_PerceptionBonusFrac_Max = 0.25f; // max rise-rate reduction at PER 10
	inline constexpr float kFlinchAccum_CrouchBonusFrac         = 0.20f; // rise-rate reduction while crouched
	inline constexpr float kFlinchAccum_PowerArmorBonusFrac     = 0.20f; // rise-rate reduction in power armor

	// ---- Combat pressure (all flinch sources) ----
	inline constexpr float kCombatPressureLargeRise = 3.0f;  // explosions: one-shot cap in one hit
	inline constexpr float kGrenadeCombatPressureRisePerEvent = 0.15f; // per-tick (grenades fire frame-by-frame)
	inline constexpr float kCombatPressureRisePerEvent = 0.20f; // bullets/missiles/beams, per-tick
	inline constexpr float kCombatPressureDecayRate = 0.12f;

	// ---- Explosion occlusion (two-ray geometry attenuation) ----
	inline constexpr float kOcclusionThicknessScale  = 15.0f; // game units; larger = less attenuation
	inline constexpr float kOcclusionMinTransmission = 0.10f; // [0,1] floor through any cover

	void  Install();
	void  Tick(float a_dt);
	float GetCombatPressure();  // [0, 1]; all flinch sources; decays at 0.25/s
	float GetVignetteLevel();   // [0, kFlinchVignetteMaxLevel]; > 0 while radial blur IMOD is active

#ifdef GUNSAREHEAVY_OVERLAY
	struct ActiveProjectile {
		std::uint32_t formID = 0;
		RE::NiPoint3 pos;
		float distanceToPlayer = 0.f;
		bool inRange = false;
		bool isBeam = false;
		bool isMissile = false;
		bool isGrenade = false;
		float speed = 0.f;  // grenades only; units/s — for tuning kGrenadeWhooshRefSpeed
	};

	struct ActiveExplosion {
		std::uint32_t formID = 0;
		RE::NiPoint3 pos;
		float radius = 0.f;
		float maxDist = 0.f;
		float force = 0.f;
		float distanceToPlayer = 0.f;
		float occlusion = 1.0f;
		float coveredDist = 0.f;
		float groundZ = 0.f;
	};

	struct DebugData {
		float combatPressure = 0.f;
		float vignetteLevel = 0.f;
		float flinchAccumulation = 0.f;
		float sprintBlockTimer = 0.f;
		float accumRiseMult = 1.f; // last bullet/beam near-miss event's accum-rise multiplier
		float grenadeADSBlend = 0.f; // 0 = full grenade whoosh, 1 = fully ADS-attenuated

		// Last flinch parameters
		bool hasLastFlinch = false;
		RE::NiPoint3 lastFlinchVector; // direction relative to camera
		float lastFlinchIntensity = 0.f;
		float lastFlinchDist = 0.f;
		bool lastFlinchIsGrenade = false;

		// Projectiles and explosions
		std::vector<ActiveProjectile> projectiles;
		std::vector<ActiveExplosion> explosions;

		// Settings config
		float maxDistBullet = 400.f;
		float maxDistGrenade = 1200.f;
		bool flinchOnDirectHit = true;
	};

	DebugData GetDebugData();
#endif
}
