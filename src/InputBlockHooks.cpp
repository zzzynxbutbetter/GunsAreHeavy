#include "pch.h"
#include "InputBlockHooks.h"
#include "ProximityLower.h"
#include "RaiseSuppression.h"
#include "WaterRaise.h"
#include <MinHook.h>

namespace InputBlockHooks
{
	using PerformInputProcessing_t = void(__thiscall*)(RE::PlayerControls*, const RE::InputEvent*);
	static PerformInputProcessing_t s_origPerformInputProcessing{ nullptr };

	static bool s_adsButtonHeld = false;
	static bool s_adsButtonHeldRaw = false;     // last raw per-event reading, no debounce
	static int  s_adsButtonZeroStreak = 0;      // consecutive frames seen with value<=0

	static constexpr int kAdsReleaseDebounceFrames = 4; // consecutive zero reads before treating as a real release

	static bool s_waterCancelSent = false;
	static bool s_pendingSyntheticPress = false;

	// True after the synthetic press fires, until the follow-up release fires or times out — see ARCHITECTURE.md#InputBlockHooks.
	static bool s_awaitingHoldRestoreRelease = false;
	static int  s_holdRestoreTimeoutFrames = 0;
	static constexpr int kHoldRestoreTimeoutMaxFrames = 180; // ~3s at 60fps

	// Fills an ALREADY-CONSTRUCTED RE::ButtonEvent in place — never return one by value or copy it
	// afterward (novtable; the manually-patched vtable pointer isn't a declared member, so a copy
	// silently drops it — reproducible CTD). See ARCHITECTURE.md#InputBlockHooks.
	void FillSyntheticSecondaryAttackEvent(RE::ButtonEvent& a_ev, bool a_pressed, const RE::InputEvent* a_next)
	{
		*reinterpret_cast<std::uintptr_t*>(&a_ev) =
			REL::Relocation<std::uintptr_t>{ RE::VTABLE::ButtonEvent[0] }.address();
		a_ev.device = RE::INPUT_DEVICE::kMouse;
		a_ev.deviceID = 0;
		a_ev.eventType = RE::INPUT_EVENT_TYPE::kButton;
		a_ev.next = const_cast<RE::InputEvent*>(a_next);
		a_ev.timeCode = a_next ? a_next->timeCode : 0u;
		a_ev.handled = RE::InputEvent::HANDLED_RESULT::kUnhandled;
		a_ev.strUserEvent = RE::BSFixedString("SecondaryAttack");
		a_ev.idCode = -1;
		a_ev.disabled = false;
		a_ev.value = a_pressed ? 1.0f : 0.0f;
		a_ev.heldDownSecs = 0.0f;
	}

	bool QueueHasSecondaryAttackEvent(const RE::InputEvent* a_queueHead)
	{
		for (auto event = a_queueHead; event; event = event->next) {
			if (event->eventType != RE::INPUT_EVENT_TYPE::kButton) {
				continue;
			}
			const auto idEvent = event->As<RE::IDEvent>();
			if (idEvent && !idEvent->strUserEvent.empty() &&
				std::strcmp(idEvent->strUserEvent.c_str(), "SecondaryAttack") == 0) {
				return true;
			}
		}
		return false;
	}

	static void HookedPerformInputProcessing(RE::PlayerControls* a_this, const RE::InputEvent* a_queueHead)
	{
		for (auto adsEvent = a_queueHead; adsEvent; adsEvent = adsEvent->next) {
			if (adsEvent->eventType != RE::INPUT_EVENT_TYPE::kButton) {
				continue;
			}
			const auto idEvent = adsEvent->As<RE::IDEvent>();
			if (!idEvent || idEvent->strUserEvent.empty() ||
				std::strcmp(idEvent->strUserEvent.c_str(), "SecondaryAttack") != 0) {
				continue;
			}
			if (const auto* btn = adsEvent->As<RE::ButtonEvent>()) {
				s_adsButtonHeldRaw = (btn->value > 0.0f);
			}
		}

		// Re-engage is immediate; release requires kAdsReleaseDebounceFrames consecutive zero reads.
		if (s_adsButtonHeldRaw) {
			s_adsButtonZeroStreak = 0;
			s_adsButtonHeld = true;
		} else {
			++s_adsButtonZeroStreak;
			if (s_adsButtonHeld && s_adsButtonZeroStreak >= kAdsReleaseDebounceFrames) {
				s_adsButtonHeld = false;
			}
		}

		const bool proxActive = ProximityLower::GetLowerFactor() > 0.01f;
		const bool waterBlockActive = WaterRaise::GetRaiseFactor() >= WaterRaise::GetInputBlockThreshold();

		if (!waterBlockActive) {
			s_waterCancelSent = false;
		}

		// Toggle-aim mods send one press/release and go silent — see ARCHITECTURE.md#InputBlockHooks.
		const bool sawRealSecondaryAttack = QueueHasSecondaryAttackEvent(a_queueHead);

		// Only one release can be injected per frame — WaterRaise checked first, hold-restore as fallback.
		bool haveSyntheticRelease = false;
		RE::ButtonEvent syntheticRelease{};

		// gunState 6/8 = aiming (confirmed via DIAG logging).
		if (waterBlockActive && !s_waterCancelSent && !sawRealSecondaryAttack) {
			if (auto* player = RE::PlayerCharacter::GetSingleton();
				player && (player->gunState == 6 || player->gunState == 8)) {
				FillSyntheticSecondaryAttackEvent(syntheticRelease, false, a_queueHead);
				haveSyntheticRelease = true;
				s_waterCancelSent = true;
			}
		}

		// A real SecondaryAttack arriving meanwhile means the player already acted — abandon the repair.
		if (!haveSyntheticRelease && s_awaitingHoldRestoreRelease) {
			if (sawRealSecondaryAttack) {
				s_awaitingHoldRestoreRelease = false;
			} else {
				++s_holdRestoreTimeoutFrames;
				auto* player = RE::PlayerCharacter::GetSingleton();
				if (player && (player->gunState == 6 || player->gunState == 8)) {
					FillSyntheticSecondaryAttackEvent(syntheticRelease, false, a_queueHead);
					haveSyntheticRelease = true;
					s_awaitingHoldRestoreRelease = false;
				} else if (s_holdRestoreTimeoutFrames >= kHoldRestoreTimeoutMaxFrames) {
					s_awaitingHoldRestoreRelease = false;
				}
			}
		}

		// ReloadADSHold resume: synthetic press + follow-up release — see ARCHITECTURE.md#InputBlockHooks.
		bool haveSyntheticPress = false;
		RE::ButtonEvent syntheticPress{};
		if (s_pendingSyntheticPress) {
			s_pendingSyntheticPress = false;
			if (!sawRealSecondaryAttack) {
				const RE::InputEvent* chainNext = haveSyntheticRelease ?
					static_cast<const RE::InputEvent*>(&syntheticRelease) : a_queueHead;
				FillSyntheticSecondaryAttackEvent(syntheticPress, true, chainNext);
				haveSyntheticPress = true;
				s_awaitingHoldRestoreRelease = true;
				s_holdRestoreTimeoutFrames = 0;
			}
		}

		if ((proxActive || waterBlockActive) && a_queueHead) {
			const bool shouldBlockProx = proxActive &&
				ProximityLower::GetLowerFactor() >= ProximityLower::GetInputBlockThreshold();

			for (auto event = a_queueHead; event; event = event->next) {
				if (event->eventType == RE::INPUT_EVENT_TYPE::kButton) {
					if (const auto idEvent = event->As<RE::IDEvent>()) {
						if (!idEvent->strUserEvent.empty()) {
							const char* evName = idEvent->strUserEvent.c_str();

							// Block Fire, Melee, Throw, and Reload.
							// SecondaryAttack (ADS) and ReadyWeapon (Draw/Sheath) are ignored and pass through.
							if (proxActive &&
								(std::strcmp(evName, "PrimaryAttack") == 0 ||
								 std::strcmp(evName, "Melee") == 0 ||
								 std::strcmp(evName, "Throw") == 0))
							{
								if (shouldBlockProx) {
									auto* modifiableEvent = const_cast<RE::ButtonEvent*>(static_cast<const RE::ButtonEvent*>(idEvent));
									modifiableEvent->value = 0.0f;
									modifiableEvent->heldDownSecs = 0.0f;
									modifiableEvent->disabled = true;
								} else {
									RaiseSuppression::TriggerFastRaise();
								}
							}

							// Deliberately not disabled=true here (unlike above) — ADS/Sprint are HELD
							// states re-read every frame; disabling skips the event and leaves the hold
							// stuck, so zeroing value/heldDownSecs lets it read as a real release instead.
							if (waterBlockActive &&
								(std::strcmp(evName, "SecondaryAttack") == 0 ||
								 std::strcmp(evName, "Sprint") == 0))
							{
								auto* modifiableEvent = const_cast<RE::ButtonEvent*>(static_cast<const RE::ButtonEvent*>(idEvent));
								modifiableEvent->value = 0.0f;
								modifiableEvent->heldDownSecs = 0.0f;
							}
						}
					}
				}
			}
		}

		const RE::InputEvent* newHead = a_queueHead;
		if (haveSyntheticRelease) {
			newHead = &syntheticRelease;
		}
		if (haveSyntheticPress) {
			newHead = &syntheticPress;
		}
		s_origPerformInputProcessing(a_this, newHead);
	}

	void Install()
	{
		// PlayerControls vtable[0] is BSInputEventReceiver; PerformInputProcessing is index 0.
		auto vtable = REL::Relocation<uintptr_t*>{ RE::VTABLE::PlayerControls[0] };
		uintptr_t origAddr = vtable.get()[0];

		if (MH_CreateHook(reinterpret_cast<LPVOID>(origAddr),
						  reinterpret_cast<LPVOID>(HookedPerformInputProcessing),
						  reinterpret_cast<LPVOID*>(&s_origPerformInputProcessing)) != MH_OK) {
			F4SE::log::error("InputBlockHooks::Install - MH_CreateHook failed for PerformInputProcessing");
			return;
		}

		if (MH_EnableHook(reinterpret_cast<LPVOID>(origAddr)) != MH_OK) {
			F4SE::log::error("InputBlockHooks::Install - MH_EnableHook failed for PerformInputProcessing");
			return;
		}

		F4SE::log::info("InputBlockHooks::Install - ready");
	}

	bool IsADSButtonHeld() { return s_adsButtonHeld; }

	void RequestSyntheticADSPress() { s_pendingSyntheticPress = true; }
}
