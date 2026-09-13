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

    // WPNCoverRifleOut (000A0F24).
    void PlayLowerSound();

    // WPNCoverRifleIn (000A0F23).
    void PlayRaiseSound();

    // Sends the "fidgetStart" animation event.
    void TriggerFidget();

    // Arm/fire latch shared by the settle triggers below. See ARCHITECTURE.md#FidgetSound.
    struct SettleFidgetState
    {
        bool wasMoving = false;
    };

    // Fires TriggerFidget() once a_speed settles at/below a_threshold; rolls
    // SharedTuning::kFidgetChance. See ARCHITECTURE.md#FidgetSound.
    bool TryTriggerSettleFidget(SettleFidgetState& a_state, float a_speed, float a_threshold);

    // Direction-aware settle latch — see ARCHITECTURE.md#FidgetSound.
    struct FidgetState
    {
        SettleFidgetState settle{};
        bool lowerFired = false;
        bool raiseFired = false;
    };

    // Plays PlayLowerSound()/PlayRaiseSound() + TriggerFidget() once per settle. See
    // ARCHITECTURE.md#FidgetSound.
    void UpdateLowerRaiseFidget(FidgetState& a_state, bool a_isLowering, float a_speed, float a_threshold);
}
