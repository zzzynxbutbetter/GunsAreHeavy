#pragma once

#include "InertiaUpdate.h"  // SpringParams
#include "MathUtils.h"      // PI

// TransitionTuning — ADS-aim and crouch/lean stance transition smoothing. Consolidated here
// (rather than living in AnimEventHook/InertiaUpdate/CameraHooks, which push/read these values)
// to map to a future "ADS / Transitions" MCM section. Values preserved byte-for-byte from their
// original per-feature sites; nothing here is merged across sections even when a value coincides.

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
        inline constexpr float kWeightPenaltyFrac       = 0.70f;
        inline constexpr float kFatiguePenaltyFrac      = 0.70f;
        inline constexpr float kArmConditionPenaltyFrac = 0.80f; // Max penalty at 0% arm health
        inline constexpr float kStrBonusFrac            = 1.0f;  // Max bonus; 100% snappier at 10 STR
        inline constexpr float kWeaponWeightCurveExp    = 1.5f;

        // CameraHooks ADS-follower guards — see ARCHITECTURE.md#CameraHooks.
        inline constexpr float kOriginSpringK      = 180.0f; // ~0.35s critically-damped ADS-origin settle
        inline constexpr float kRotSpikeThreshold  = 1.2f;   // per-axis radians
        inline constexpr float kExitTrackWindowSec  = 0.25f;
        inline constexpr float kEnterTrackWindowSec = 0.25f;
        inline constexpr float kTrackTeleportDistSq = 100.0f; // reject teleport/anim-swap spikes
    }

    // ---- Stance: crouch / stand / lean transitions ----
    namespace Stance
    {
        // maxOffset is a runaway guard only (crouch ~40 + 60deg lean ~52 ≈ 66); rot spring's PI/2
        // clears a 60deg (1.05 rad) lean that the old PI/4 clipped.
        inline constexpr InertiaUpdate::SpringParams kSpring{
            .stiffness = 150.0f, .dampingMult = 1.2f, .maxOffset = 150.0f, .maxSpeed = 100.0f };
        inline constexpr InertiaUpdate::SpringParams kSpringRot{
            .stiffness = 150.0f, .dampingMult = 1.2f, .maxOffset = MathUtils::PI / 2.f, .maxSpeed = 100.0f };

        // Per-frame K-scale (kStance / kStance_Rot). No arm-condition term (stance is leg-driven).
        inline constexpr float kWeightPenaltyFrac       = 0.60f;
        inline constexpr float kFatiguePenaltyFrac      = 0.60f;
        inline constexpr float kLegConditionPenaltyFrac = 0.95f; // Max K penalty at 0% leg health
        inline constexpr float kAgiBonusFrac            = 1.0f;
        inline constexpr float kMovePenaltyFrac         = 0.70f; // Fraction of K lost at reference move speed
        inline constexpr float kWeaponWeightCurveExp    = 1.5f;

        // ANIMATION-time seconds (dt * animationMult), not wall-clock — see ARCHITECTURE.md#CameraHooks.
        inline constexpr float kCrouchTransitionSec = 0.25f;
    }
}
