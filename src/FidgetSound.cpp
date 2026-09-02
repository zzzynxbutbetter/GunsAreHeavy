#include "pch.h"
#include "FidgetSound.h"

namespace
{
    static constexpr std::string_view kFidgetEvent   = "fidgetStart";
    static constexpr std::uint32_t kLowerSoundID = 0x000A0F24; // WPNCoverRifleOut
    static constexpr std::uint32_t kRaiseSoundID = 0x000A0F23; // WPNCoverRifleIn

    // Matches the pattern confirmed in SimpleImpact-main/src/main.cpp (REL::ID 376497).
    // The Unk struct is a 12-byte sound handle passed by value: unk00=0xFFFFFFFF (new handle),
    // unk04=0, unk08=1 (flags). Signature: bool(Unk, BGSSoundDescriptorForm*, NiPoint3, NiAVObject*).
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

    void UpdateLowerRaiseFidget(FidgetState& a_state, bool a_isLowering, float a_factor,
        float a_lowerThreshold, float a_raiseThreshold)
    {
        if (a_isLowering) {
            a_state.raiseFired = false;
            if (!a_state.lowerFired && a_factor >= a_lowerThreshold) {
                PlayLowerSound();
                TriggerFidget();
                a_state.lowerFired = true;
            }
        } else {
            a_state.lowerFired = false;
            if (!a_state.raiseFired && a_factor <= a_raiseThreshold) {
                PlayRaiseSound();
                TriggerFidget();
                a_state.raiseFired = true;
            }
        }
    }
}
