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

	// Debounce threshold for treating a zero reading as a genuine release rather than a
	// possible single-frame input-suppression glitch (e.g. during a reload animation, if
	// vanilla or another system momentarily zeroes the control independent of the physical
	// button state). A real release persists far longer than this; a glitch shouldn't.
	static constexpr int kAdsReleaseDebounceFrames = 4;

	// Set once a synthetic SecondaryAttack release has been injected for the current water-raise
	// block, cleared as soon as waterBlockActive drops — ensures we send it exactly once per
	// threshold-crossing rather than every frame the player stays submerged.
	static bool s_waterCancelSent = false;

	// One-shot request flag for RequestSyntheticADSPress() — consumed (cleared) the next time
	// HookedPerformInputProcessing runs, regardless of whether an injection actually happened.
	static bool s_pendingSyntheticPress = false;

	// Set right after the synthetic press above is sent — see that block's comment for why a
	// follow-up synthetic release is needed to keep a third-party toggle-aim mod's own internal
	// toggle state consistent. Cleared once the follow-up release fires (or on timeout/real-input
	// abandonment, see below).
	static bool s_awaitingHoldRestoreRelease = false;
	static int  s_holdRestoreTimeoutFrames = 0;
	// ~3s at 60fps — if gunState never reports "aiming" in this window (e.g. the resume press
	// didn't actually take for some reason), give up rather than holding this open forever.
	static constexpr int kHoldRestoreTimeoutMaxFrames = 180;

	// Fills an ALREADY-CONSTRUCTED RE::ButtonEvent in place via reference — never returns one by
	// value. ButtonEvent is __declspec(novtable): the compiler-generated default ctor runs (so
	// strUserEvent etc. construct normally) but deliberately omits vtable-pointer-init code,
	// which is why the vtable is patched manually below. That patch is a raw write into THIS
	// EXACT object's memory — it is NOT a declared data member, so it is NOT propagated by any
	// copy/move constructor or assignment operator. An earlier version of this function built a
	// local temporary, patched it, and RETURNED it BY VALUE for the caller to assign into a
	// separate object — that return/assign silently dropped the patched vtable pointer (leaving
	// whatever garbage was already in the destination object's vtable slot) and caused a
	// reproducible CTD the instant the game called a virtual function on it. Every caller of this
	// function MUST declare its own RE::ButtonEvent locally and pass it in by reference, then use
	// that SAME object directly (e.g. take its address) — never copy or reassign it afterward.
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

	// Shared by both the water-raise release injection and the reload-resume press injection —
	// neither should fire if the real queue already has a live SecondaryAttack event this frame
	// (vanilla/hold-ADS already has that case covered through the normal per-frame stream).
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
		// Raw ADS-input tracking (ReloadADSHold) — unconditional, every frame the queue is
		// processed, independent of the proxActive/waterBlockActive blocking logic below and of
		// any JustPressed() edge filtering, since this needs to reflect the CURRENT held state
		// (including the release, where value drops to 0) every frame.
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

		// Debounce the raw reading before publishing s_adsButtonHeld: a genuine release persists
		// for many frames, so requiring kAdsReleaseDebounceFrames consecutive zero readings before
		// flipping to "not held" filters out a possible single-frame zeroing glitch (suspected
		// during reload animations) without adding perceptible latency to a real release. Re-engage
		// (raw goes held again) is applied immediately, no debounce needed in that direction.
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
		// ADS and Sprint share the same raise-factor threshold gate — now that raiseFactor is
		// derived directly from raiseZ (not a separately-measured submersion signal), comparing
		// against kInputBlockThreshold is equivalent to gating on Z itself, just via one shared
		// tunable instead of a hardcoded Z epsilon.
		const bool waterBlockActive = WaterRaise::GetRaiseFactor() >= WaterRaise::GetInputBlockThreshold();

		if (!waterBlockActive) {
			s_waterCancelSent = false;
		}

		// The existing neutralize-in-place logic below (inside the a_queueHead loop) only works for
		// vanilla hold-to-aim, which streams a fresh nonzero SecondaryAttack ButtonEvent every
		// frame the button is physically down — there's always a real one queued to zero out. A
		// toggle-aim input mod (e.g. fo4ta03-style "press once to hold aim") sends exactly one
		// discrete press or release event and then goes silent, so there's nothing in a_queueHead
		// most frames to intercept — hence the two synthetic injections below. See
		// FillSyntheticSecondaryAttackEvent's doc comment for the construction rules that make
		// this safe (build in place, patch in place, use immediately, never copy).
		const bool sawRealSecondaryAttack = QueueHasSecondaryAttackEvent(a_queueHead);

		// ---- Synthetic release (shared slot: WaterRaise cancel OR hold-restore follow-up) ----
		// Only one release can be injected per frame, so the two triggers below are mutually
		// exclusive in practice (WaterRaise needs waterBlockActive+aiming; hold-restore only
		// follows a just-sent resume press) — WaterRaise checked first, hold-restore as a fallback.
		bool haveSyntheticRelease = false;
		RE::ButtonEvent syntheticRelease{};

		// WaterRaise cancel: fires when the player is actually aiming (gunState == 6 or 8 —
		// confirmed live "aiming" values from DIAG logging) and no real SecondaryAttack event
		// exists to piggyback on. Sent at most once per threshold-crossing (s_waterCancelSent) —
		// once toggle-aim's own state resyncs off this single release, there's nothing left to
		// cancel on subsequent frames.
		if (waterBlockActive && !s_waterCancelSent && !sawRealSecondaryAttack) {
			if (auto* player = RE::PlayerCharacter::GetSingleton();
				player && (player->gunState == 6 || player->gunState == 8)) {
				FillSyntheticSecondaryAttackEvent(syntheticRelease, false, a_queueHead);
				haveSyntheticRelease = true;
				s_waterCancelSent = true;
				F4SE::log::info("InputBlockHooks: injecting synthetic SecondaryAttack release "
					"(WaterRaise cancel, toggle-aim compatibility path)");
			}
		}

		// Hold-restore follow-up release: see s_awaitingHoldRestoreRelease's declaration comment
		// and the resume-press block below for why this second event is needed. A real
		// SecondaryAttack event arriving in the meantime means the player has already taken a real
		// action (e.g. genuinely released ADS themselves) — abandon the repair rather than fight
		// it, since the real event will drive toggle-aim's own state machine correctly on its own.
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
					F4SE::log::info("InputBlockHooks: injecting synthetic SecondaryAttack release "
						"(hold-restore follow-up, toggle-aim compatibility path)");
				} else if (s_holdRestoreTimeoutFrames >= kHoldRestoreTimeoutMaxFrames) {
					s_awaitingHoldRestoreRelease = false;
					F4SE::log::warn("InputBlockHooks: hold-restore follow-up release timed out "
						"waiting for gunState to confirm aiming — giving up");
				}
			}
		}

		// ---- ReloadADSHold resume: synthetic press ----
		// Requested (one-shot) by ReloadADSHold right as a reload-simulated hold ends, when the
		// physical ADS button was never actually held (toggle-aim). Nudges vanilla's own
		// post-reload aim-resume check into seeing an active SecondaryAttack input, the same signal
		// a real hold-ADS player's continuously-held button provides for free.
		//
		// This press ALONE is not sufficient for a toggle-aim mod: at the instant it's sent,
		// gunState reads "not aiming" (that's WHY the press is needed — vanilla hasn't resumed
		// ADS yet) — but that same "not aiming while a toggle session should still be active"
		// reading is indistinguishable, from the toggle-aim mod's own side, from "aim got
		// cancelled by something else," which such mods are commonly built to detect and recover
		// from by resetting their own internal toggle state back to "off" (confirmed by reading
		// fo4ta03's disassembly — it has exactly this guard). So this synthetic press has a side
		// effect: it silently resets the third-party mod's own "currently toggled on" memory, even
		// though the player never asked to toggle off. Left alone, that manifests as needing TWO
		// real clicks to exit ADS after a reload instead of one (confirmed in-game) — the first
		// real click gets misread as a fresh "start toggling on" gesture (since the mod's own
		// memory now says no toggle session is active), and only the second click actually cancels.
		//
		// Fix: once vanilla genuinely resumes aiming (gunState confirms it, checked above, once the
		// press has had a frame or more to take effect), send a FOLLOW-UP synthetic release. That
		// second event reproduces the exact original "press, then release-while-still-aiming"
		// gesture a real toggle-on click produces, letting the toggle-aim mod's own logic convert
		// it back into its "converted to hold" state the normal way — fully restoring it to the
		// same internal state it would have been in if the reload had never interrupted anything.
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
				F4SE::log::info("InputBlockHooks: injecting synthetic SecondaryAttack press "
					"(ReloadADSHold resume, toggle-aim compatibility path)");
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
									// Neutralize the event
									auto* modifiableEvent = const_cast<RE::ButtonEvent*>(static_cast<const RE::ButtonEvent*>(idEvent));
									modifiableEvent->value = 0.0f;
									modifiableEvent->heldDownSecs = 0.0f;
									modifiableEvent->disabled = true;
								} else {
									// Not blocked, but weapon is slightly lowered. Trigger fast raise.
									RaiseSuppression::TriggerFastRaise();
								}
							}

							// WaterRaise dominance: block ADS/Sprint once the raise factor crosses its
							// own threshold, so the player can't fight the raise by aiming/sprinting the
							// weapon back down toward the water. ADS (right mouse / RB) is bound to
							// "SecondaryAttack" in FO4's control map, NOT "LeftAttack" (which doesn't
							// exist as an event at all — confirmed against F4SE's CustomControlMap.txt;
							// PrimaryAttack=left mouse, SecondaryAttack=right mouse/ADS, Sprint=shift/
							// gamepad 0x0040).
							//
							// Deliberately do NOT set disabled=true here (unlike the Fire/Melee/Throw
							// block above) — ADS/Sprint are HELD states tracked by a HeldStateHandler
							// (AttackBlockHandler derives from it — see PlayerControls.h) that updates
							// heldStateActive from the event's value each time it's processed. Disabling
							// the event makes the handler skip it entirely, so an already-active hold
							// never actually receives the "release" it needs and stays stuck; zeroing
							// value/heldDownSecs WITHOUT disabling lets the event still reach the handler
							// as a legitimate "not held" signal, clearing the state through the game's
							// own normal code path instead of us poking internal flags directly.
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
		// PlayerControls vtable[0] is BSInputEventReceiver
		// PerformInputProcessing is index 0 of BSInputEventReceiver
		auto vtable = REL::Relocation<uintptr_t*>{ RE::VTABLE::PlayerControls[0] };
		uintptr_t origAddr = vtable.get()[0];

		if (MH_CreateHook(reinterpret_cast<LPVOID>(origAddr),
						  reinterpret_cast<LPVOID>(HookedPerformInputProcessing),
						  reinterpret_cast<LPVOID*>(&s_origPerformInputProcessing)) != MH_OK) {
			F4SE::log::error("InputBlockHooks: Failed to create hook for PerformInputProcessing");
			return;
		}

		if (MH_EnableHook(reinterpret_cast<LPVOID>(origAddr)) != MH_OK) {
			F4SE::log::error("InputBlockHooks: Failed to enable hook for PerformInputProcessing");
			return;
		}

		F4SE::log::info("InputBlockHooks::Install - Successfully hooked PerformInputProcessing");
	}

	bool IsADSButtonHeld() { return s_adsButtonHeld; }

	void RequestSyntheticADSPress() { s_pendingSyntheticPress = true; }
}
