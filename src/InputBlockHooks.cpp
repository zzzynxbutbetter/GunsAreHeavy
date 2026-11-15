#include "pch.h"
#include "InputBlockHooks.h"
#include "ProximityLower.h"
#include "RaiseSuppression.h"
#include "WaterRaise.h"
#include <MinHook.h>
#include <atomic>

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

	// Hold Aim test toggle, independent of the reload-resume machinery. Atomic: written on the menu thread, read on the game
	// thread. Level-triggered, since a real hold is a stream of events. See ARCHITECTURE.md#InputBlockHooks.
	static std::atomic<bool> s_holdAimEngaged{ false };
	static int s_holdAimReleaseFramesRemaining = 0; // game-thread only

	// Hold Crouch test toggle: one-shot, since SneakHandler reacts once per release with no held state.
	// Written from the menu thread. See ARCHITECTURE.md#StanceTransitions.
	static std::atomic<bool> s_pendingSneakToggle{ false };

	// FatigueSystem's "Trigger Jump" simulate button — one-shot, single press event, no release
	// needed. See RequestSyntheticJumpPress's own header comment.
	static std::atomic<bool> s_pendingJumpPress{ false };

	// True after the synthetic press fires, until the follow-up release fires or times out — see ARCHITECTURE.md#InputBlockHooks.
	static bool s_awaitingHoldRestoreRelease = false;
	static int  s_holdRestoreTimeoutFrames = 0;
	static constexpr int kHoldRestoreTimeoutMaxFrames = 180; // ~3s at 60fps

	// Fills an already-constructed ButtonEvent in place; never copy it (novtable, a copy drops the patched vtable and
	// crashes). See ARCHITECTURE.md#InputBlockHooks.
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

	// ClipSpeed's Chambering button: a one-shot press with an unconditional release next frame, since firing has no
	// state to confirm. PrimaryAttack is a HeldStateHandler like ADS. See ARCHITECTURE.md#ClipSpeed.
	static std::atomic<bool> s_pendingFirePress{ false };
	static bool s_awaitingFireRelease = false; // game-thread only

	// ClipSpeed's "Play Drawing Animation" button — same one-shot press-then-auto-release shape
	// as s_pendingFirePress above. See RequestSyntheticReadyWeaponPress's own header comment.
	static std::atomic<bool> s_pendingReadyWeaponPress{ false };
	static bool s_awaitingReadyWeaponRelease = false; // game-thread only

	// Fills a synthetic Sneak release (in place, like the event above): release is the only edge SneakHandler reacts to,
	// so there is no press variant.
	void FillSyntheticSneakReleaseEvent(RE::ButtonEvent& a_ev, const RE::InputEvent* a_next)
	{
		*reinterpret_cast<std::uintptr_t*>(&a_ev) =
			REL::Relocation<std::uintptr_t>{ RE::VTABLE::ButtonEvent[0] }.address();
		a_ev.device = RE::INPUT_DEVICE::kKeyboard;
		a_ev.deviceID = 0;
		a_ev.eventType = RE::INPUT_EVENT_TYPE::kButton;
		a_ev.next = const_cast<RE::InputEvent*>(a_next);
		a_ev.timeCode = a_next ? a_next->timeCode : 0u;
		a_ev.handled = RE::InputEvent::HANDLED_RESULT::kUnhandled;
		a_ev.strUserEvent = RE::BSFixedString("Sneak");
		a_ev.idCode = -1;
		a_ev.disabled = false;
		a_ev.value = 0.0f;
		a_ev.heldDownSecs = 0.0f;
	}

	// Fills a synthetic Jump press: JumpHandler only jumps on value != 0 and heldDownSecs == 0 (confirmed via Ghidra),
	// so no held state or release is needed.
	void FillSyntheticJumpEvent(RE::ButtonEvent& a_ev, const RE::InputEvent* a_next)
	{
		*reinterpret_cast<std::uintptr_t*>(&a_ev) =
			REL::Relocation<std::uintptr_t>{ RE::VTABLE::ButtonEvent[0] }.address();
		a_ev.device = RE::INPUT_DEVICE::kKeyboard;
		a_ev.deviceID = 0;
		a_ev.eventType = RE::INPUT_EVENT_TYPE::kButton;
		a_ev.next = const_cast<RE::InputEvent*>(a_next);
		a_ev.timeCode = a_next ? a_next->timeCode : 0u;
		a_ev.handled = RE::InputEvent::HANDLED_RESULT::kUnhandled;
		a_ev.strUserEvent = RE::BSFixedString("Jump");
		a_ev.idCode = -1;
		a_ev.disabled = false;
		a_ev.value = 1.0f;
		a_ev.heldDownSecs = 0.0f;
	}

	// Fills a synthetic "PrimaryAttack" event — mirrors FillSyntheticSecondaryAttackEvent's
	// in-place-fill convention exactly, just a different strUserEvent.
	void FillSyntheticPrimaryAttackEvent(RE::ButtonEvent& a_ev, bool a_pressed, const RE::InputEvent* a_next)
	{
		*reinterpret_cast<std::uintptr_t*>(&a_ev) =
			REL::Relocation<std::uintptr_t>{ RE::VTABLE::ButtonEvent[0] }.address();
		a_ev.device = RE::INPUT_DEVICE::kMouse;
		a_ev.deviceID = 0;
		a_ev.eventType = RE::INPUT_EVENT_TYPE::kButton;
		a_ev.next = const_cast<RE::InputEvent*>(a_next);
		a_ev.timeCode = a_next ? a_next->timeCode : 0u;
		a_ev.handled = RE::InputEvent::HANDLED_RESULT::kUnhandled;
		a_ev.strUserEvent = RE::BSFixedString("PrimaryAttack");
		a_ev.idCode = -1;
		a_ev.disabled = false;
		a_ev.value = a_pressed ? 1.0f : 0.0f;
		a_ev.heldDownSecs = 0.0f;
	}

	// Fills a synthetic ReadyWeapon event in place, like the attack event; the device is keyboard ("R"), not mouse.
	void FillSyntheticReadyWeaponEvent(RE::ButtonEvent& a_ev, bool a_pressed, const RE::InputEvent* a_next)
	{
		*reinterpret_cast<std::uintptr_t*>(&a_ev) =
			REL::Relocation<std::uintptr_t>{ RE::VTABLE::ButtonEvent[0] }.address();
		a_ev.device = RE::INPUT_DEVICE::kKeyboard;
		a_ev.deviceID = 0;
		a_ev.eventType = RE::INPUT_EVENT_TYPE::kButton;
		a_ev.next = const_cast<RE::InputEvent*>(a_next);
		a_ev.timeCode = a_next ? a_next->timeCode : 0u;
		a_ev.handled = RE::InputEvent::HANDLED_RESULT::kUnhandled;
		a_ev.strUserEvent = RE::BSFixedString("ReadyWeapon");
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

		// A synthetic sustained hold (Hold Aim / ADS Reloading's simulated reload) is a held ADS button
		// as far as every consumer of IsADSButtonHeld() is concerned. Not written into the raw reading, so it can't stick.
		const bool adsHeldThisFrame = s_adsButtonHeldRaw || s_holdAimEngaged.load();

		// Re-engage is immediate; release requires kAdsReleaseDebounceFrames consecutive zero reads.
		if (adsHeldThisFrame) {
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

							// Not disabled=true here: ADS/Sprint are held states re-read every frame, so disabling would leave the hold stuck;
							// zeroing value/heldDownSecs reads as a real release.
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

		// Hold Aim: re-asserted every frame while engaged, like a real hold's event stream. On release it sends release frames for
		// a short debounce window. See ARCHITECTURE.md#InputBlockHooks.
		RE::ButtonEvent holdAimEvent{};
		bool haveHoldAimEvent = false;
		const bool holdAimEngagedNow = s_holdAimEngaged.load();
		{
			// Diagnostic: logs only on engage/disengage transitions, so a missing entry here means this hook isn't seeing the flag.
			// See ARCHITECTURE.md#InputBlockHooks.
			static bool s_lastLoggedEngaged = false;
			if (holdAimEngagedNow != s_lastLoggedEngaged) {
				s_lastLoggedEngaged = holdAimEngagedNow;
				F4SE::log::info("InputBlockHooks: Hold Aim synthetic input now {}", holdAimEngagedNow ? "engaged" : "disengaged");
			}
		}
		if (holdAimEngagedNow) {
			FillSyntheticSecondaryAttackEvent(holdAimEvent, /*a_pressed=*/true, newHead);
			haveHoldAimEvent = true;
			s_holdAimReleaseFramesRemaining = kAdsReleaseDebounceFrames + 2;
		} else if (s_holdAimReleaseFramesRemaining > 0) {
			--s_holdAimReleaseFramesRemaining;
			FillSyntheticSecondaryAttackEvent(holdAimEvent, /*a_pressed=*/false, newHead);
			haveHoldAimEvent = true;
		}
		if (haveHoldAimEvent) {
			newHead = &holdAimEvent;
		}

		// Hold Crouch: a one-shot toggle tap (see s_pendingSneakToggle). Only one splice slot is used per frame, and a collision
		// with the others is very unlikely, so no extra priority logic.
		RE::ButtonEvent sneakToggleEvent{};
		if (s_pendingSneakToggle.exchange(false)) {
			FillSyntheticSneakReleaseEvent(sneakToggleEvent, newHead);
			newHead = &sneakToggleEvent;
		}

		// FatigueSystem "Trigger Jump" simulate button — one-shot press, no release needed. See
		// s_pendingJumpPress's own comment.
		RE::ButtonEvent jumpPressEvent{};
		if (s_pendingJumpPress.exchange(false)) {
			FillSyntheticJumpEvent(jumpPressEvent, newHead);
			newHead = &jumpPressEvent;
		}

		// ClipSpeed "Chambering" simulate — one-shot press this frame, unconditional release next
		// frame. See s_pendingFirePress's own comment.
		RE::ButtonEvent fireEvent{};
		bool haveFireEvent = false;
		if (s_pendingFirePress.exchange(false)) {
			FillSyntheticPrimaryAttackEvent(fireEvent, /*a_pressed=*/true, newHead);
			haveFireEvent = true;
			s_awaitingFireRelease = true;
		} else if (s_awaitingFireRelease) {
			FillSyntheticPrimaryAttackEvent(fireEvent, /*a_pressed=*/false, newHead);
			haveFireEvent = true;
			s_awaitingFireRelease = false;
		}
		if (haveFireEvent) {
			newHead = &fireEvent;
		}

		// ClipSpeed "Play Drawing Animation" — same one-shot press-then-release shape as fire above.
		RE::ButtonEvent readyWeaponEvent{};
		bool haveReadyWeaponEvent = false;
		if (s_pendingReadyWeaponPress.exchange(false)) {
			FillSyntheticReadyWeaponEvent(readyWeaponEvent, /*a_pressed=*/true, newHead);
			haveReadyWeaponEvent = true;
			s_awaitingReadyWeaponRelease = true;
		} else if (s_awaitingReadyWeaponRelease) {
			FillSyntheticReadyWeaponEvent(readyWeaponEvent, /*a_pressed=*/false, newHead);
			haveReadyWeaponEvent = true;
			s_awaitingReadyWeaponRelease = false;
		}
		if (haveReadyWeaponEvent) {
			newHead = &readyWeaponEvent;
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

	void RequestSyntheticADSHoldPress() { s_holdAimEngaged.store(true); }
	void RequestSyntheticADSHoldRelease() { s_holdAimEngaged.store(false); }

	void RequestSyntheticSneakToggle() { s_pendingSneakToggle.store(true); }

	void RequestSyntheticJumpPress() { s_pendingJumpPress.store(true); }

	void RequestSyntheticFirePress() { s_pendingFirePress.store(true); }

	void RequestSyntheticReadyWeaponPress() { s_pendingReadyWeaponPress.store(true); }
}
