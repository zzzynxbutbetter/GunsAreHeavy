#include "pch.h"
#include "LoweringBlock.h"
#include "RaiseSuppression.h"
#include "RelaxedLower.h"
#include "ProximityLower.h"
#include "Misc.h"

namespace
{
    // LoweringBlock has no feature toggle of its own — its whole purpose is to suppress vanilla
    // lowering so ProximityLower's raycast-based system fully replaces it, so its blocking state
    // is derived directly from ProximityLower::kEnabled. When ProximityLower is disabled, vanilla
    // proximity lowering (and vanilla GunDown/GunUp blocking) is fully unblocked.
    static bool s_internalRequest = false;

    // Hook for IAnimationGraphManagerHolder::NotifyAnimationGraphImpl
    // Virtual index 0x1
    struct NotifyAnimationGraphImplHook
    {
        static bool thunk(RE::IAnimationGraphManagerHolder* a_holder, const RE::BSFixedString& a_eventName)
        {
            if (a_holder) {
                if (s_internalRequest) {
                    return func(a_holder, a_eventName);
                }

                auto* player = RE::PlayerCharacter::GetSingleton();
                if (a_holder == static_cast<RE::IAnimationGraphManagerHolder*>(player)) {

                    if (LoweringBlock::IsBlockingVanillaLowering()) {
                        // Block vanilla lowering intents. 
                        if (a_eventName == "GunDown" || a_eventName == "WeapLower" || 
                            a_eventName == "WPNRelaxed" || a_eventName == "WPNLower" || 
                            a_eventName == "LowerWeap" || a_eventName == "LowerWeapon") {
                            return false; 
                        }

                        // Block vanilla raise intents if relaxed lower is active or hard lowered
                        const bool gunDown = RelaxedLower::IsActive() && !RelaxedLower::IsPoseLowered();
                        if (gunDown || RaiseSuppression::IsHardLowered()) {
                            if (a_eventName == "GunUp" || a_eventName == "WPNReady" || 
                                a_eventName == "WeapRaise" || a_eventName == "RaiseWeap" || 
                                a_eventName == "RaiseWeapon") {
                                return false;
                            }
                        }
                    }
                }
            }
            return func(a_holder, a_eventName);
        }
        static inline REL::Relocation<decltype(thunk)> func;
    };

    // Game settings that drive vanilla auto-lowering: timers pushed out of reach, proximity distances zeroed.
    struct ForcedSetting
    {
        const char*  name;
        float        value;
        RE::Setting* setting = nullptr;
        float        original = 0.0f;
    };
    static ForcedSetting s_forcedSettings[] = {
        { "fGunLoweredSeconds", 999999.0f },
        { "fGunLoweredCombatSeconds", 999999.0f },
        { "fGunLoweredRelaxedSeconds", 999999.0f },
        { "fGunLoweredDistance", 0.0f },
        { "fGunLoweredMinDistance", 0.0f },
    };
    static bool s_settingsResolved = false;
}

namespace LoweringBlock
{
    void Install()
    {
        // Hook NotifyAnimationGraphImpl (Virtual index 0x1)
        REL::Relocation<std::uintptr_t> vtable{ RE::VTABLE::PlayerCharacter[5] };
        NotifyAnimationGraphImplHook::func = vtable.write_vfunc(0x1, NotifyAnimationGraphImplHook::thunk);

        F4SE::log::info("LoweringBlock::Install - ready");
    }

    void Tick(float)
    {
        if (!ProximityLower::kEnabled) {
            Restore();
            return;
        }

        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !player->currentProcess || !player->currentProcess->middleHigh) return;

        // Looked up once; re-applied every frame in case something else resets them.
        if (!s_settingsResolved) {
            auto* settings = RE::GameSettingCollection::GetSingleton();
            if (!settings) return;
            for (auto& forced : s_forcedSettings) {
                auto it = settings->settings.find(forced.name);
                if (it != settings->settings.end()) {
                    forced.setting = (*it).second;
                    forced.original = forced.setting->GetFloat();
                }
            }
            s_settingsResolved = true;
        }

        for (const auto& forced : s_forcedSettings) {
            if (forced.setting && forced.setting->GetFloat() != forced.value) {
                forced.setting->SetFloat(forced.value);
            }
        }
    }

    // Puts the game's own lowering timers and distances back.
    void Restore()
    {
        if (!s_settingsResolved) return;
        for (const auto& forced : s_forcedSettings) {
            if (forced.setting && forced.setting->GetFloat() == forced.value) {
                forced.setting->SetFloat(forced.original);
            }
        }
    }

    bool IsBlockingVanillaLowering() { return Misc::kModEnabled && ProximityLower::kEnabled; }
    void SetInternalRequest(bool a_val) { s_internalRequest = a_val; }
}

