#pragma once

namespace FidgetSound
{
    enum class LowerType
    {
        kCrouch,
        kSpeed,
        kRelaxed
    };

    void Install();

    // Plays WPNCoverRifleOut (000A0F24) — call when the weapon settles into the lowered position.
    void PlayLowerSound();

    // Plays WPNCoverRifleIn (000A0F23) — call when the weapon settles back to the raised position.
    void PlayRaiseSound();

    // Sends the "fidgetStart" animation event to the player.
    void TriggerFidget();

    // Latches for UpdateLowerRaiseFidget below, owned by the calling feature (reset alongside its
    // own state — see Reset() in SpeedLower/CrouchLower/RelaxedLower).
    struct FidgetState
    {
        bool lowerFired = false;
        bool raiseFired = false;
    };

    // Fires PlayLowerSound()/PlayRaiseSound() + TriggerFidget() exactly once per crossing of
    // a_lowerThreshold/a_raiseThreshold — the shared lower/raise settle-sound shape SpeedLower,
    // CrouchLower, and RelaxedLower each drive their own lower/raise spring factor through.
    void UpdateLowerRaiseFidget(FidgetState& a_state, bool a_isLowering, float a_factor,
        float a_lowerThreshold, float a_raiseThreshold);
}
