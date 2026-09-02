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

    // Latches for UpdateLowerRaiseFidget below; owned by the calling feature.
    struct FidgetState
    {
        bool lowerFired = false;
        bool raiseFired = false;
    };

    // Fires PlayLowerSound()/PlayRaiseSound() + TriggerFidget() once per crossing of
    // a_lowerThreshold/a_raiseThreshold.
    void UpdateLowerRaiseFidget(FidgetState& a_state, bool a_isLowering, float a_factor,
        float a_lowerThreshold, float a_raiseThreshold);
}
