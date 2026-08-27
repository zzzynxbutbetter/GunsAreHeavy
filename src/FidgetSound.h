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
}
