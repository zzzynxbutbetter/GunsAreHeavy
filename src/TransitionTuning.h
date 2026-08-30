#pragma once

#include "InertiaUpdate.h"  // SpringParams
#include "MathUtils.h"      // PI

// ============================================================
//  TransitionTuning — ADS-aim and crouch/lean stance transition smoothing.
// ============================================================
// These two mechanics have no dedicated feature module today: their tuning was scattered across
// AnimEventHook (the spring configs pushed into the engine), InertiaUpdate (per-frame K-scale) and
// CameraHooks (the follower's fade/spike/rest guards). They are consolidated here so the layout maps
// to a future "ADS / Transitions" MCM section (two sub-tabs: ADS and Stance). Values are the current
// in-game defaults, preserved byte-for-byte from their original sites.
//
// Per-feature-knob rule (see SharedTuning.h): every spring config keeps its own dampingMult, and each
// section keeps its own weapon-weight curve exponent and tracking guards — nothing here is merged with
// another section even when a value coincides.

namespace TransitionTuning
{
    // ---- ADS: entering / exiting sights ----
    namespace ADS
    {
        // Spring physics pushed into kADS / kADS_Rot (translation / rotation) by AnimEventHook.
        inline constexpr InertiaUpdate::SpringParams kSpring{
            .stiffness = 400.0f, .dampingMult = 1.2f, .maxOffset = 30.0f, .maxSpeed = 40.0f };
        inline constexpr InertiaUpdate::SpringParams kSpringRot{
            .stiffness = 400.0f, .dampingMult = 1.2f, .maxOffset = MathUtils::PI / 8.f, .maxSpeed = 40.0f };

        // Per-frame K-scale (InertiaUpdate::GetEffectiveKScale, kADS / kADS_Rot case).
        // weightMult = (1 - kWeightPenaltyFrac * weaponCurve) * Lerp(1, 0.6, armLerp)
        // statMult   = 1 + kStrBonusFrac * strLerp
        // fatigueMult= 1 - kFatiguePenaltyFrac * (1 - fKSpring)
        // armCondMult= 1 - kArmConditionPenaltyFrac * (1 - armCond)
        inline constexpr float kWeightPenaltyFrac       = 0.70f;
        inline constexpr float kFatiguePenaltyFrac      = 0.70f;
        inline constexpr float kArmConditionPenaltyFrac = 0.80f; // Max penalty at 0% arm health
        inline constexpr float kStrBonusFrac            = 1.0f;  // Max bonus; 100% snappier at 10 STR
        inline constexpr float kWeaponWeightCurveExp    = 1.5f;

        // CameraHooks ADS-follower guards.
        inline constexpr float kOriginSpringK      = 180.0f; // ~0.35s critically-damped ADS-origin settle
        inline constexpr float kRotSpikeThreshold  = 1.2f;   // per-axis radians (deliberately looser than the trackers')
        inline constexpr float kExitTrackWindowSec  = 0.25f; // seconds the ADS-exit follower keeps tracking
        inline constexpr float kEnterTrackWindowSec = 0.25f; // seconds the ADS-enter follower tracks
        inline constexpr float kTrackTeleportDistSq = 100.0f; // reject teleport/anim-swap spikes (translation)
    }

    // ---- Stance: crouch / stand / lean transitions ----
    namespace Stance
    {
        // Spring physics pushed into kStance / kStance_Rot by AnimEventHook. maxOffset on the
        // translation spring is a runaway guard only (crouch ~40 + 60deg lean ~52 ≈ 66); the rot
        // spring's PI/2 clears a 60deg (1.05 rad) lean that the old PI/4 clipped.
        inline constexpr InertiaUpdate::SpringParams kSpring{
            .stiffness = 150.0f, .dampingMult = 1.2f, .maxOffset = 150.0f, .maxSpeed = 100.0f };
        inline constexpr InertiaUpdate::SpringParams kSpringRot{
            .stiffness = 150.0f, .dampingMult = 1.2f, .maxOffset = MathUtils::PI / 2.f, .maxSpeed = 100.0f };

        // Per-frame K-scale (InertiaUpdate::GetEffectiveKScale, kStance / kStance_Rot case).
        // No arm-condition term by design (stance is leg-driven); uses total-armor weight + Agility.
        inline constexpr float kWeightPenaltyFrac       = 0.60f;
        inline constexpr float kFatiguePenaltyFrac      = 0.60f;
        inline constexpr float kLegConditionPenaltyFrac = 0.95f; // Max K penalty at 0% leg health
        inline constexpr float kAgiBonusFrac            = 1.0f;
        inline constexpr float kMovePenaltyFrac         = 0.70f; // Fraction of K lost at reference move speed
        inline constexpr float kWeaponWeightCurveExp    = 1.5f;

        // CameraHooks stance-negation window + rest-recapture guards.
        // kCrouchTransitionSec is 0.25s of ANIMATION time (vanilla's flat crouch transition), not
        // wall-clock time — CameraHooks accumulates its window timer as dt * animationMult so a
        // slowed animation graph (e.g. RelaxedLower's GunDown pose) still gets the full transition
        // observed before the window closes. Do not compare it against a raw dt sum.
        inline constexpr float kCrouchTransitionSec = 0.25f; // vanilla flat crouch transition
        inline constexpr float kRestHealZ           = 1.0f;  // min rise meaning "was crouched, now standing"
        inline constexpr int   kRestStableFrames    = 5;     // stillness frames before rest recapture
    }
}
