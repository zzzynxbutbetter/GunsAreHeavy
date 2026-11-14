#include "pch.h"
#include "RaiseSuppression.h"
#include "MovementScaling.h"
#include "ProximityLower.h"
#include "PitchLeveling.h"
#include "SpeedLower.h"
#include "RelaxedLower.h"

namespace
{
    using namespace RaiseSuppression;  // tuning constants now live in RaiseSuppression.h

    static bool  s_adsActive           = false;
    static float s_fireSuppress        = 0.f;
    static float s_reversalSuppress    = 0.f;
    static float s_crouchRaiseSuppress = 0.f;
    static bool  s_wasCrouching        = false;
    static bool  s_hardLowered         = false;

    static RE::NiPoint2 s_lastSigInput  = { 0.f, 0.f };
    static float        s_timeSinceSigX = 100.f;
    static float        s_timeSinceSigY = 100.f;
}

namespace RaiseSuppression
{
    void Install()
    {
        Reset();
        kReversalSuppressDuration.SetNotice(TunableRegistry::Severity::kInfo,
            "Movement reversal can be tested by counterstrafing (tapping opposite direction keys).");
        F4SE::log::info("RaiseSuppression::Install - ready");
    }

    void Tick(float dt)
    {
        if (s_fireSuppress > 0.f) s_fireSuppress -= dt;
        if (s_reversalSuppress > 0.f) s_reversalSuppress -= dt;
        if (s_crouchRaiseSuppress > 0.f) s_crouchRaiseSuppress -= dt;

        auto* pc = RE::PlayerControls::GetSingleton();

        bool isReversing = false;
        if (pc) {
            // Thresholds below (0.5/0.2/-0.1) are empirically playtested, not formula-derived —
            // see ARCHITECTURE.md Known Gaps.
            RE::NiPoint2 currentInput = pc->data.moveInputVec;
            bool isPureY = std::abs(currentInput.y) > 0.5f && std::abs(currentInput.x) < 0.2f;
            bool isPureX = std::abs(currentInput.x) > 0.5f && std::abs(currentInput.y) < 0.2f;

            if (isPureY) {
                if (s_lastSigInput.y * currentInput.y < -0.1f && s_timeSinceSigY <= kReversalWindow) {
                    isReversing = true;
                    s_reversalSuppress = kReversalSuppressDuration;
                }
                s_lastSigInput.y = currentInput.y;
                s_timeSinceSigY = 0.f;
            } else {
                s_timeSinceSigY += dt;
            }

            if (isPureX) {
                if (s_lastSigInput.x * currentInput.x < -0.1f && s_timeSinceSigX <= kReversalWindow) {
                    isReversing = true;
                    s_reversalSuppress = kReversalSuppressDuration;
                }
                s_lastSigInput.x = currentInput.x;
                s_timeSinceSigX = 0.f;
            } else {
                s_timeSinceSigX += dt;
            }
        }

        const bool isCrouching = MovementScaling::IsCrouching();
        if (isCrouching && !s_wasCrouching) {
            s_crouchRaiseSuppress = kReversalSuppressDuration;
        }
        s_wasCrouching = isCrouching;
    }

    void SetADS(bool isADS)
    {
        s_adsActive = isADS;
    }

    void OnFire()
    {
        TriggerFastRaise();
    }

    void OnMelee()
    {
        TriggerFastRaise();
    }

    void TriggerFastRaise()
    {
        s_fireSuppress = kFireSuppressDuration;
    }

    // Menu simulation: starts the same timer the real crouch-start trigger does.
    void SimulateCrouchRaise()
    {
        s_crouchRaiseSuppress = kReversalSuppressDuration;
    }

    // Other-tab sims that make each Simulate button visible. See ARCHITECTURE.md#RaiseSuppression.
    bool IsFireSuppressionVisible()
    {
        return ProximityLower::kSimWall || ProximityLower::kSimNPC ||
               RelaxedLower::kSimToggleLowering || IsCrouchRaiseVisible();
    }

    bool IsCrouchRaiseVisible()
    {
        return SpeedLower::kSimSpeedLowering ||
               PitchLeveling::kSimMaxPitchUp || PitchLeveling::kSimMaxPitchDown;
    }

    bool IsSuppressed()
    {
        if (s_hardLowered) return false; // Force NOT suppressed (allow lowering)
        return s_adsActive || IsSprinting() || IsFastRaiseTriggered();
    }

    bool IsFastRaiseTriggered()
    {
        if (s_hardLowered) return false; // No fast raise allowed
        return (s_fireSuppress > 0.f) || (s_reversalSuppress > 0.f) || (s_crouchRaiseSuppress > 0.f);
    }

    void Reset()
    {
        s_adsActive           = false;
        s_fireSuppress        = 0.f;
        s_reversalSuppress    = 0.f;
        s_crouchRaiseSuppress = 0.f;
        s_wasCrouching        = false;
        s_hardLowered         = false;
        s_lastSigInput        = { 0.f, 0.f };
        s_timeSinceSigX       = 100.f;
        s_timeSinceSigY       = 100.f;
    }

    bool IsHardLowered() { return s_hardLowered; }
    void SetHardLowered(bool a_lowered) { s_hardLowered = a_lowered; }

    bool IsFireSuppressActive() { return s_fireSuppress > 0.0f; }
    bool IsADSActive() { return s_adsActive; }

    bool IsSprinting()
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        return player && player->sprintToggled; // Or player->IsSprinting() if available, but sprintToggled is common in pre-NG
    }

    bool IsMovementSuppressed()
    {
        return (s_reversalSuppress > 0.f) || (s_crouchRaiseSuppress > 0.f);
    }
}
