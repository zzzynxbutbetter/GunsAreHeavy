#pragma once
#include "TunableRegistry.h"

namespace RaiseSuppression
{
    // Forward-declared (defined in RaiseSuppression.cpp) so the entries below can name them.
    void TriggerFastRaise();
    void SimulateCrouchRaise();
    bool IsFireSuppressionVisible();
    bool IsCrouchRaiseVisible();

    // Tuning: see ARCHITECTURE.md#RaiseSuppression. No master switch; this is a shared gate read by several
    // lowering systems.

    // Simulate buttons start a suppression timer without the real trigger, and are grayed out unless a system that
    // reads it is simulated on another page. Movement reversal has no button; test it by counterstrafing.
    inline TunableRegistry::GAHActionButton kSimFireSuppression{{
        .section = "Raise Suppression", .group = "Core", .key = "SimFireSuppression",
        .label = "Simulate Fire Suppression",
        .description = "Suppresses lowering as if a shot was just fired, without firing the weapon.",
        .invoke = [] { TriggerFastRaise(); },
        .isEnabled = [] { return IsFireSuppressionVisible(); },
        .descriptionWhenDisabled = "Requires a lowering simulation to be on in another tab: Simulate "
            "Wall/NPC Proximity (Proximity-based Lowering), Simulate Speed Lowering (Speed-based "
            "Lowering), Simulate Button-Toggled Lowering, or Simulate Max Upward/Downward Leveling "
            "(Pitch Leveling), since a shot only visibly raises the weapon while one is active.",
    }};
    inline TunableRegistry::GAHActionButton kSimCrouchRaise{{
        .section = "Raise Suppression", .group = "Core", .key = "SimCrouchRaise",
        .label = "Simulate Crouch Raise",
        .description = "Suppresses lowering as if you just began crouching.",
        .invoke = [] { SimulateCrouchRaise(); },
        .isEnabled = [] { return IsCrouchRaiseVisible(); },
        .inlineWithPrevious = true,
        .descriptionWhenDisabled = "Requires Simulate Speed Lowering (Speed-based Lowering) or Simulate "
            "Max Upward/Downward Leveling (Pitch Leveling) to be on in another tab, since beginning "
            "to crouch only visibly interrupts those (the other lowering simulations ignore it).",
    }};

    inline TunableRegistry::GAHTunable<float> kFireSuppressDuration{{
        .section = "Raise Suppression", .group = "Core", .key = "FireSuppressDuration",
        .label = "Fire Suppression Duration",
        .description = "Seconds that lowering stays suppressed after firing or a gun-bash melee swing",
        .defaultValue = 1.5f, .min = 0.01f, .max = 10.0f,
    }};
    // Also reused for the raise-suppression window after starting to crouch.
    inline TunableRegistry::GAHTunable<float> kReversalSuppressDuration{{
        .section = "Raise Suppression", .group = "Core", .key = "ReversalSuppressDuration",
        .label = "Reversal Suppression Duration",
        .description = "Seconds that lowering stays suppressed after a quick movement reversal "
            "(tapping opposite direction keys), and after starting to crouch",
        .defaultValue = 0.6f, .min = 0.01f, .max = 10.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kReversalWindow{{
        .section = "Raise Suppression", .group = "Core", .key = "ReversalWindow",
        .label = "Reversal Window",
        .description = "Maximum seconds between opposite movement keys for the second press to "
            "count as a reversal",
        .defaultValue = 0.3f, .min = 0.01f, .max = 2.0f,
    }};

    void Install();
    void Tick(float dt);

    void SetADS(bool isADS);
    void OnFire();
    void OnMelee();

    bool IsSuppressed();
    bool IsFastRaiseTriggered();

    void Reset();

    bool IsHardLowered(); // true when the weapon cannot be raised at all (e.g. proximity/manual lower)
    void SetHardLowered(bool a_lowered);

    bool IsFireSuppressActive();
    bool IsADSActive();
    bool IsSprinting();

    // Movement-only subset of IsFastRaiseTriggered() (excludes fire suppression) — for
    // movement-gated features like PitchLeveling that shouldn't react to a plain gunshot.
    bool IsMovementSuppressed();
}
