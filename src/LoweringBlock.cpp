#include "pch.h"
#include "LoweringBlock.h"
#include "RaiseSuppression.h"
#include "RelaxedLower.h"
#include "ProximityLower.h"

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

                    if (ProximityLower::kEnabled) {
                        // Block vanilla lowering intents. 
                        if (a_eventName == "GunDown" || a_eventName == "WeapLower" || 
                            a_eventName == "WPNRelaxed" || a_eventName == "WPNLower" || 
                            a_eventName == "LowerWeap" || a_eventName == "LowerWeapon") {
                            return false; 
                        }

                        // Block vanilla raise intents if relaxed lower is active or hard lowered
                        if (RelaxedLower::IsActive() || RaiseSuppression::IsHardLowered()) {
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
        if (!ProximityLower::kEnabled) return;

        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !player->currentProcess || !player->currentProcess->middleHigh) return;

        // 1. Neutralize all settings that drive auto-lowering and proximity lowering.
        auto* settings = RE::GameSettingCollection::GetSingleton();
        if (settings) {
            // Timers: set to massive values
            static const char* s_timerSettings[] = { "fGunLoweredSeconds", "fGunLoweredCombatSeconds", "fGunLoweredRelaxedSeconds" };
            for (const char* name : s_timerSettings) {
                auto it = settings->settings.find(name);
                if (it != settings->settings.end()) {
                    auto* setting = (*it).second;
                    if (setting && setting->GetFloat() < 999999.0f) {
                        setting->SetFloat(999999.0f);
                    }
                }
            }

            // Proximity: set distance to 0 and increase the angle/min-dist to effectively disable the check
            static const char* s_distSettings[] = { "fGunLoweredDistance", "fGunLoweredMinDistance" };
            for (const char* name : s_distSettings) {
                auto it = settings->settings.find(name);
                if (it != settings->settings.end()) {
                    auto* setting = (*it).second;
                    if (setting) {
                        setting->SetFloat(0.0f);
                    }
                }
            }
        }

        // 2. Reactive correction via GetGraphVariable is currently disabled due to stability issues.
        // We will rely on AnimEventHook to catch the outgoing gunDownState instead.
    }

    bool IsBlockingVanillaLowering() { return ProximityLower::kEnabled; }
    void SetInternalRequest(bool a_val) { s_internalRequest = a_val; }
}

