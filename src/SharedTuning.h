#pragma once

// ============================================================
//  SharedTuning — single-mechanism values owned by NO single feature
// ============================================================
// These are the scaling providers' own intrinsics (speed/weight normalization ranges, cache
// cadence, stat-curve math, safety clamps) and the handful of response fracs that feed a provider
// multiplier consumed by MANY features at once (so there is genuinely ONE knob, not a per-feature
// one). Everything here would map to a future "Scaling / Advanced" MCM section.
//
// IMPORTANT: this header is ONLY for constants that are not meaningfully per-feature. Per-feature
// knobs (damping ratios, fade rates, fast-raise K, fidget thresholds, tracking guards, response
// curve exponents) are intentionally NOT collapsed here even when their default values coincide —
// each lives in its owning feature's header so it stays independently configurable in MCM.
//
// All values below are the current in-game defaults, preserved byte-for-byte from their original
// locations (see the source-of-truth comments).

namespace SharedTuning
{
    // ---- MovementScaling intrinsics (speed normalization / crouch-blend rate) ----
    inline constexpr float kRefSpeed        = 375.0f; // reference run speed; denominator of speed/strafe factors
    inline constexpr float kMovingThreshold = 10.0f;  // stationary dead-zone (units/s)
    inline constexpr float kCrouchBlendSpeed = 6.0f;  // lerp rate of the crouch-blend smoother
    inline constexpr float kSmoothedSpeedRate = 3.0f; // lerp rate (1/s) for MovementScaling's opt-in smoothed-speed output

    // ---- WeightScaling intrinsics (cache cadence / safety clamp / normalization ranges) ----
    inline constexpr int   kWeightCacheFrames = 60;   // frames between periodic weight-cache refresh
    inline constexpr float kMinScale = 0.1f;          // lower safety clamp on all weight output scales
    inline constexpr float kMaxScale = 4.0f;          // upper safety clamp on all weight output scales
    inline constexpr float kWeaponWeightMin = 3.0f;
    inline constexpr float kWeaponWeightMax = 60.0f;
    inline constexpr float kArmArmorWeightMin = 1.0f;
    inline constexpr float kArmArmorWeightMax = 30.0f;
    inline constexpr float kTotalArmorWeightMin = 5.0f;
    inline constexpr float kTotalArmorWeightMax = 100.0f;

    // ---- Zoom-magnification normalization (shared by CameraHooks, ClipSpeed, ViewmodelDoF, ReloadADSHold) ----
    // The zoom magnification treated as "fully zoomed" for normalizing zoom-scaled ramps
    // project-wide (ViewmodelDoF, ClipSpeed's reload penalty, ReloadADSHold's sway floor). A raw
    // magnification above this (a very high-power scope mod) simply saturates the ramp at 1.0
    // rather than exceeding it — this is a normalization reference, not a hard clamp on
    // CameraHooks::GetCurrentZoomMagnification() itself.
    inline constexpr float kMaxZoomMagnification = 12.0f;

    // ---- SpecialScaling intrinsics (stat-curve shape / clamp / cache cadence / min-mult floor) ----
    inline constexpr float kGlobalStatCurveExp = 0.75f; // <1 diminishing, >1 accelerating returns
    inline constexpr float kMaxStatLevel = 10.0f;       // stat clamp ceiling / curve top
    inline constexpr int   kStatCacheFrames = 60;       // frames between SPECIAL stat-cache refresh
    inline constexpr float kStatMinMultFloor = 0.10f;   // floor applied to every cached SPECIAL mult

    // ---- Multi-feature provider mults (ONE shared knob feeding a provider multiplier used by >=2 features) ----
    // Feed WeightScaling::GetImpulseScale (consumed by AdrenalineJitter, FatigueOscillator,
    // InertiaUpdate, ProcRecoil): result = base * (1.0f + frac * weightLerp).
    inline constexpr float kImpulseWeaponPenaltyFrac_Heavy = 0.20f; // +20% visual kick at max weapon weight
    inline constexpr float kImpulseArmorPenaltyFrac_Heavy  = 0.15f; // +15% visual kick at max arm-armor weight
    // Folds into the same shared GetImpulseScale via SpecialScaling::GetInertiaImpulseMult:
    // result = max(kStatMinMultFloor, 1.0f - frac * strLerp).
    inline constexpr float kStrImpulseBonusFrac_Max = 0.5f;         // -50% impulse at STR 10
    // Feeds SpecialScaling::GetLoweringMagnitudeMult (consumed by CrouchLower, SpeedLower,
    // StrafeRoll): result = max(kStatMinMultFloor, 1.0f - frac * agiLerp).
    inline constexpr float kAgiLoweringBonusFrac_Max = 0.30f;       // -30% unwanted lowering at AGI 10
    // Feeds SpecialScaling::GetFatigueCurveModifier (dual-consumer: FatigueSystem + FatigueOscillator):
    // result = max(kStatMinMultFloor, 1.0f - frac * endLerp). Higher END delays fatigue-sway onset.
    inline constexpr float kEndCurveBonusFrac_Max = 0.35f;
}
