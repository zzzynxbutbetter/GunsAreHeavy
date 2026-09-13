#include "pch.h"
#include "FidgetSound.h"
#include "SharedTuning.h"
#include <random>

namespace
{
    static constexpr std::string_view kFidgetEvent   = "fidgetStart";
    static constexpr std::uint32_t kLowerSoundID = 0x000A0F24; // WPNCoverRifleOut
    static constexpr std::uint32_t kRaiseSoundID = 0x000A0F23; // WPNCoverRifleIn

    // 12-byte sound handle passed by value to REL::ID 376497 — see ARCHITECTURE.md#FidgetSound.
    struct SoundHandle
    {
        std::uint32_t id    = 0xFFFFFFFF;
        std::uint32_t unk04 = 0x0;
        std::uint32_t flags = 0x1;
    };

    using PlaySound_t = bool(SoundHandle, RE::BGSSoundDescriptorForm*, RE::NiPoint3, RE::NiAVObject*);

    void PlaySoundByFormID(std::uint32_t a_formID)
    {
        auto* form = RE::TESForm::GetFormByID<RE::BGSSoundDescriptorForm>(a_formID);
        if (!form) {
            return;
        }

        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) return;

        RE::NiAVObject* node = player->firstPerson3D.get();
        const RE::NiPoint3 pos = player->data.location;

        REL::Relocation<PlaySound_t> playFn{ REL::ID(376497) };
        playFn(SoundHandle{}, form, pos, node);
    }

    static std::mt19937 s_rng{ std::random_device{}() };

    bool RollFidgetChance()
    {
        return std::uniform_real_distribution<float>(0.0f, 1.0f)(s_rng) < SharedTuning::kFidgetChance;
    }

    // Shared arm/fire edge for both public functions below — see ARCHITECTURE.md#FidgetSound.
    bool CheckSettleEdge(FidgetSound::SettleFidgetState& a_state, float a_speed, float a_threshold)
    {
        if (a_speed > a_threshold) {
            a_state.wasMoving = true;
            return false;
        }

        if (a_state.wasMoving) {
            a_state.wasMoving = false;
            return true;
        }
        return false;
    }
}

namespace FidgetSound
{
    void Install() {}

    void PlayLowerSound()
    {
        PlaySoundByFormID(kLowerSoundID);
    }

    void PlayRaiseSound()
    {
        PlaySoundByFormID(kRaiseSoundID);
    }

    void TriggerFidget()
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (player) {
            player->NotifyAnimationGraphImpl(kFidgetEvent.data());
        }
    }

    void UpdateLowerRaiseFidget(FidgetState& a_state, bool a_isLowering, float a_speed, float a_threshold)
    {
        if (a_isLowering) {
            a_state.raiseFired = false;
        } else {
            a_state.lowerFired = false;
        }

        if (!CheckSettleEdge(a_state.settle, a_speed, a_threshold)) {
            return;
        }

        if (a_isLowering) {
            if (!a_state.lowerFired) {
                PlayLowerSound();
                TriggerFidget();
                a_state.lowerFired = true;
            }
        } else {
            if (!a_state.raiseFired) {
                PlayRaiseSound();
                TriggerFidget();
                a_state.raiseFired = true;
            }
        }
    }

    bool TryTriggerSettleFidget(SettleFidgetState& a_state, float a_speed, float a_threshold)
    {
        if (!CheckSettleEdge(a_state, a_speed, a_threshold)) {
            return false;
        }
        if (RollFidgetChance()) {
            TriggerFidget();
            return true;
        }
        return false;
    }
}
