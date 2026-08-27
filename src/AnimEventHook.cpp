#include "pch.h"
#include "AnimEventHook.h"
#include "CameraHooks.h"
#include "InertiaUpdate.h"
#include "FatigueSystem.h"
#include "SpeedLower.h"
#include "MathUtils.h"
#include "RaiseSuppression.h"
#include "LoweringBlock.h"
#include "ProximityBrace.h"
#include "ClipSpeed.h"
#include "ViewmodelDoF.h"
#include "CQBAiming.h"
#include "WeightScaling.h"
#include "AttachmentScaling.h"
#include "TransitionTuning.h"
#include "SprintTransition.h"
#include "ReloadADSHold.h"
#include "InputBlockHooks.h"

// ============================================================
//  Complete the forward-declared BSAnimationGraphEvent struct.
// ============================================================
namespace RE
{
	struct BSAnimationGraphEvent
	{
		BSFixedString tag;      // always '@' in FO4
		BSFixedString payload;  // actual event identifier
	};
}

// ============================================================
//  Spring channel configuration (routing only — values are feature-owned)
// ============================================================
namespace
{
	// AnimEventHook only routes the spring configs into the engine at install time; the values live
	// with their owning section/feature: ADS + Stance -> TransitionTuning.h. Sprint and ReloadHold
	// compute their own easing curves and write offsets directly (SetSprintOffset/
	// SetReloadHoldOffset) — they have no SpringParams/K-damping config to route here.
	void ConfigureSprings()
	{
		InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kADS, TransitionTuning::ADS::kSpring);
		InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kADS_Rot, TransitionTuning::ADS::kSpringRot);
		InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kStance, TransitionTuning::Stance::kSpring);
		InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kStance_Rot, TransitionTuning::Stance::kSpringRot);
	}
}

// ============================================================
//  Hook state
// ============================================================
namespace
{
	using ProcessEventFn = RE::BSEventNotifyControl(*)(
		RE::BSTEventSink<RE::BSAnimationGraphEvent>*,
		const RE::BSAnimationGraphEvent&,
		RE::BSTEventSource<RE::BSAnimationGraphEvent>*);

	static ProcessEventFn s_origProcessEvent{ nullptr };
	static bool           s_hooked{ false };
	static bool           s_weaponDrawn{ false };
	static bool           s_isMeleeEquipped{ false };
	static bool           s_isReloading{ false };
	static bool           s_cameraOverrideActive{ false };
	static bool           s_isDrinking{ false };

	static bool           s_expectingChamber{ false };
	static bool           s_wasAimingAtLastExit{ false };

	static constexpr std::string_view kEventBeginDraw    = "BeginWeaponDraw";
	static constexpr std::string_view kEventDraw         = "weaponDraw";
	static constexpr std::string_view kEventBeginSheathe = "BeginWeaponSheathe";
	static constexpr std::string_view kEventSheatheEnd   = "weaponSheathe";
	static constexpr std::string_view kEventADSEnter     = "sightedStateEnter";
	static constexpr std::string_view kEventADSExit      = "sightedStateExit";
	static constexpr std::string_view kEventWeaponSwing  = "weaponSwing";
	static constexpr std::string_view kEventPipboyLightOn = "pipboyLightOn";
	static constexpr std::string_view kEventPipboyLightOff = "pipboyLightOff";
	static constexpr std::string_view kEventFastEquipSound = "playFastEquipSound";
	static constexpr std::string_view kEventDrinkStart    = "drinkStart";

	RE::TESForm* GetPlayerEquippedWeapon(RE::PlayerCharacter* a_player)
	{
		if (!a_player || !a_player->currentProcess || !a_player->currentProcess->middleHigh) {
			return nullptr;
		}
		auto& eq = a_player->currentProcess->middleHigh->equippedItems;
		return (eq.size() > 0) ? eq[0].item.object : nullptr;
	}

	// Melee iff no weapon equipped, or equipped weapon has no ranged fire data.
	bool ComputeIsMelee(RE::PlayerCharacter* a_player)
	{
		auto* form = GetPlayerEquippedWeapon(a_player);
		if (!form) return true;
		auto* weap = form->As<RE::TESObjectWEAP>();
		if (!weap) return false;
		return weap->weaponData.rangedData == nullptr;
	}

	// Bolt-action per-shot cycling ONLY — unrelated to the magazine reload below.
	bool IsBoltCycleEvent(std::string_view a_payload)
	{
		return a_payload.contains("Bolt") || a_payload.contains("bolt");
	}

	// Magazine reload start — unrelated to bolt-cycling above.
	bool IsReloadStartEvent(std::string_view a_payload)
	{
		return a_payload == "reloadStateEnter";
	}

	// Either kind of reload-ish event — used only for ReloadADSHold's own "is a reload
	// animation in progress" bookkeeping (s_isReloading), which doesn't care which of the two
	// distinct ClipSpeed systems (chamber vs. reload) is actually driving it.
	bool IsChamberStartEvent(std::string_view a_payload)
	{
		return IsReloadStartEvent(a_payload) || IsBoltCycleEvent(a_payload);
	}

	// -------------------------------------------------------
	//  HookedProcessEvent
	// -------------------------------------------------------
	RE::BSEventNotifyControl HookedProcessEvent(
		RE::BSTEventSink<RE::BSAnimationGraphEvent>* a_this,
		const RE::BSAnimationGraphEvent& a_event,
		RE::BSTEventSource<RE::BSAnimationGraphEvent>* a_source)
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) {
			return s_origProcessEvent(a_this, a_event, a_source);
		}

		// Filter out non-player animation events (triggered by nearby NPCs/Raiders).
		// The BSTEventSink interface slice resides at player offset 0x038.
		const auto playerSink = reinterpret_cast<RE::BSTEventSink<RE::BSAnimationGraphEvent>*>(
			reinterpret_cast<std::uintptr_t>(player) + 0x038);
		if (a_this != playerSink) {
			return s_origProcessEvent(a_this, a_event, a_source);
		}

		const std::string_view payload{ a_event.payload.c_str() };

		if (payload == "WeaponFire") {
			s_expectingChamber = true;
			s_isReloading = false;
		}
		else if (IsChamberStartEvent(payload)) {
			// Chamber (bolt-cycle) and reload (magazine reload) are deliberately independent
			// ClipSpeed systems, each keyed off its own active-clip name match ("Bolt" vs.
			// "Reload") rather than the triggering event — confirmed in-game that a hip-fire
			// bolt-action cycle emits ONLY reloadStateEnter/ReloadEnd (no initiateBoltStart at
			// all; that event is ADS-only), driving a clip named like "WPNBoltCharge.hkt" that
			// contains no "Reload" substring. So on a reload-start event we must start BOTH
			// trackers — reload's own FindReloadClip/IsReloadClip ("Reload" substring) will find
			// nothing and time out harmlessly for a disguised bolt-cycle, while chamber's
			// FindChamberClip/IsChamberClip ("Bolt", excludes "Reload") picks it up and applies
			// the correct ramp. For a genuine magazine reload the reverse holds: chamber finds no
			// "Bolt" clip and times out harmlessly. Only IsBoltCycleEvent (ADS's initiateBoltStart)
			// starts chamber without also starting reload, since that event never represents an
			// actual magazine reload.
			if (IsBoltCycleEvent(payload) || IsReloadStartEvent(payload)) {
				if (!ClipSpeed::IsChamberActive()) {
					ClipSpeed::OnBeginChamber();
				}
			}
			if (IsReloadStartEvent(payload)) {
				if (!ClipSpeed::IsReloadActive()) {
					ClipSpeed::OnBeginReload();
				}
			}
			// Leave s_expectingChamber's own bookkeeping untouched — multiple chamber events
			// fire per shot cycle (initiateBoltStart then reloadStateEnter). Cleared by ReloadEnd.
			// isReloading marks "a reload/chamber animation is in progress" for
			// ReloadADSHold's purposes — set unconditionally (not gated on !s_expectingChamber)
			// since a stale s_expectingChamber left over from an earlier WeaponFire with no
			// intervening ReloadEnd was incorrectly suppressing this for a genuine later full
			// reload (confirmed in-game: identical event sequences, differing only in a stale
			// expectingChamber=true carried over from a prior shot). IsReloading() has no other
			// consumers in this codebase, so widening when it goes true here is safe.
			s_isReloading = true;
		}
		else if (payload == "ReloadEnd" || payload == "reloadStateExit") {
			s_isReloading = false;
			ClipSpeed::OnChamberInterrupt();
			ClipSpeed::OnReloadInterrupt();
			s_expectingChamber = false;

			// Crouching/standing mid-reload can force the animation graph to restart the reload
			// entirely — confirmed in-game: a lone "reloadStateExit" (no accompanying "ReloadEnd",
			// unlike a genuine completion) immediately followed, same tick, by
			// sneakStateEnter/weaponDraw/initiateEnd/initiateEndCharge/reloadStateEnter — with NO
			// fresh sightedStateExit anywhere in that sequence. Since Begin() is only ever
			// scheduled from a fresh sightedStateExit, tearing the hold down synchronously here
			// left it with no way to re-engage for the restarted cycle: it just stayed off for the
			// rest of the reload (visible as the hold "exiting" on crouch). Defer the actual
			// teardown one task-frame — the same technique kEventADSExit already uses for its own
			// re-arm decision — and only tear down if the reload didn't immediately restart
			// (reloadStateEnter, handled above, sets s_isReloading back to true synchronously
			// before this deferred task runs).
			F4SE::GetTaskInterface()->AddTask([]() {
				if (!AnimEventHook::IsReloading()) {
					// Unconditionally clear the "player released mid-reload" suppression flag here
					// — it must only block re-engagement for the REST of the reload cycle that was
					// interrupted, not every reload from then on.
					ReloadADSHold::ClearSuppressionForNewReload();
					// Reload-ADS-hold handoff: if the hold was active (i.e. this reload interrupted
					// ADS and the player didn't already release mid-reload), start its graceful
					// exit-residual fade. If the player already released, ReloadADSHold::IsActive()
					// is already false (cancelled via OnReloadHoldPlayerReleased), so this correctly
					// does nothing.
					if (ReloadADSHold::IsActive()) {
						// For a real hold-ADS player, the physical button is still down right now,
						// so vanilla's own animation graph naturally fires a fresh sightedStateEnter
						// as it settles back into real ADS (see the kEventADSEnter comment above) —
						// confirmed in-game this does NOT happen for toggle-aim mods, since the
						// physical button was never actually held and vanilla's post-reload
						// aim-resume check has nothing to see. Nudge it with a synthetic press only
						// in that case; a real hold-ADS player doesn't need it (and already gets a
						// real press/held signal every frame regardless). See InputBlockHooks.h's
						// RequestSyntheticADSPress doc comment for the construction rules this MUST
						// follow — a prior refactor that violated them (return-by-value instead of
						// build-in-place) caused a reproducible CTD.
						if (!InputBlockHooks::IsADSButtonHeld()) {
							InputBlockHooks::RequestSyntheticADSPress();
						}
						ReloadADSHold::End();
					}
				}
			});
		}

		// ---- Water-drinking gate ----------------------------------
		// Confirmed via [ANIMEVENT] log capture: drinking fires "drinkStart" then, ~4s later,
		// goes straight to "weaponDraw" with NO "BeginWeaponDraw" in between (unlike every other
		// draw path) — so this window can't be caught by kEventBeginDraw/kEventBeginSheathe or
		// CameraOverrideStart/Stop (those never fire either). Treated the same as
		// pipboy/power-armor: gated into IsIncapacitated() below. Cleared at kEventDraw (the
		// confirmed end of the window) and defensively at kEventBeginSheathe/CameraOverrideStart
		// in case the drink is interrupted before reaching weaponDraw.
		if (payload == kEventDrinkStart) {
			s_isDrinking = true;
		}

		// ---- kDraw -----------------------------------------------
		if (payload == kEventBeginDraw) {
			s_isReloading = false;
			s_expectingChamber = false;
			s_isMeleeEquipped = ComputeIsMelee(player);
			ClipSpeed::OnBeginDraw();
		}
		else if (payload == kEventDraw) {
			s_isReloading = false;
			s_isMeleeEquipped = ComputeIsMelee(player);
			s_weaponDrawn = true;
			s_isDrinking = false;
		}
		else if (payload == kEventBeginSheathe) {
			s_isReloading = false;
			s_expectingChamber = false;
			s_isMeleeEquipped = ComputeIsMelee(player);
			s_isDrinking = false;
			ClipSpeed::OnBeginSheathe();
		}
		else if (payload == kEventSheatheEnd) {
			s_isReloading = false;
			ClipSpeed::OnSheatheInterrupt();
			FatigueSystem::SetADS(false);
			RaiseSuppression::SetADS(false);
			ViewmodelDoF::OnADSExit();
			// Preserve stance follower across sheathe — PUGI quick-swap shows
			// the new weapon immediately and a stance snap is visible.
			InertiaUpdate::ResetWeaponSprings();
			ReloadADSHold::Reset();
			CQBAiming::Reset();
			s_weaponDrawn = false;
			s_isMeleeEquipped = false;
			WeightScaling::ForceRefresh();
			AttachmentScaling::ForceRefresh();
		}
		else if (payload == kEventPipboyLightOff) {
			InertiaUpdate::SetPipboyActive(true);
			s_isReloading = false;
			ClipSpeed::OnDrawInterrupt();
			ClipSpeed::OnSheatheInterrupt();
			ClipSpeed::OnChamberInterrupt();
			ClipSpeed::OnReloadInterrupt();
			InertiaUpdate::ResetWeaponSprings();
			ReloadADSHold::Reset();
		}
		else if (payload == kEventPipboyLightOn) {
			InertiaUpdate::SetPipboyActive(false);
		}
		else if (payload == kEventFastEquipSound) {
			// Fires after the sheathe is visually complete, before the new
			// weapon's equip animation.
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (player && !s_weaponDrawn &&
				(player->weaponState == RE::WEAPON_STATE::kDrawing ||
				 player->weaponState == RE::WEAPON_STATE::kWantToDraw)) {
				InertiaUpdate::ResetWeaponSprings();
			}
		}
		// ---- kADS spring (Dynamic 3D Transition Smoothing) -------
		else if (payload == kEventADSEnter) {
#ifdef GUNSAREHEAVY_OVERLAY
			// The ADS-follower gate chain (CameraHooks.cpp) is entirely downstream of
			// RaiseSuppression::SetADS(true), which only ever gets called from right here. If this
			// event silently doesn't fire (engine/weapon-mod quirk), every gate-chain diagnostic
			// stays quiet too — there's no gate flip to log because nothing upstream ever changed.
			// Logged unconditionally on every occurrence (not edge-triggered) since the raw event
			// itself is already discrete/rare, unlike the per-frame gate polling elsewhere.
			if (CameraHooks::kDiagLoggingEnabled) {
				F4SE::log::info(
					"[ADSFOLLOW/EVENT] sightedStateEnter fired | melee={} reloadHoldActive={} reloadHoldExiting={} gunState={}",
					s_isMeleeEquipped, ReloadADSHold::IsActive(), ReloadADSHold::IsExiting(),
					player ? player->gunState : -1);
			}
#endif
			s_isReloading = false;
			if (!s_isMeleeEquipped) {
				FatigueSystem::SetADS(true);
				RaiseSuppression::SetADS(true);
				ProximityBrace::SetADS(true);
				// Fires unconditionally on every sightedStateEnter, including a reload-ADS-hold
				// continuation — that's required for CQBAiming's Remember-mode contract ("reengage
				// at sightedStateEnter"), unlike ViewmodelDoF::OnADSEnter() below which is
				// deliberately skipped during a hold continuation for unrelated reasons.
				CQBAiming::OnADSEnter();
				// When a reload-ADS hold just ended, the engine still fires a genuine
				// sightedStateEnter as its animation graph settles back into real ADS — but the
				// player was never visually out of ADS (the hold simulated it throughout), so this
				// is a continuation, not a fresh entry. Skip ViewmodelDoF here too (mirrors the
				// kEventADSExit skip above) or it fires a spurious focus-pulse/ramp-restart right
				// as the reload finishes. IsActive() covers the (unexpected) case of this event
				// landing while the hold is still engaged; IsExiting() covers the normal case of it
				// landing during the hold's own post-reload exit-residual fade.
				if (!ReloadADSHold::IsActive() && !ReloadADSHold::IsExiting()) {
					ViewmodelDoF::OnADSEnter();
				}
			}
		}
		else if (payload == kEventADSExit) {
#ifdef GUNSAREHEAVY_OVERLAY
			// See the matching comment on kEventADSEnter above — this is the other half of the only
			// two places RaiseSuppression::SetADS() ever gets called from.
			if (CameraHooks::kDiagLoggingEnabled) {
				F4SE::log::info(
					"[ADSFOLLOW/EVENT] sightedStateExit fired | melee={} reloadHoldActive={} gunState={}",
					s_isMeleeEquipped, ReloadADSHold::IsActive(), player ? player->gunState : -1);
			}
#endif
			// gunState is a transitional sub-state code (confirmed via DIAG logging: churns through
			// 0/4/6/8/etc. across a single reload/transition sequence), NOT a stable "is aiming"
			// boolean — it only reliably reads {6,8} ("aiming") at the exact instant this event
			// fires (the player WAS aiming right up until this exit). By even one task-frame later
			// (where the deferred re-engage task below used to poll it live) it has already moved on
			// to an unrelated sub-state (observed: 4), which is why that approach never worked.
			// Capture it here, synchronously, and hand the deferred task the captured value instead
			// of re-polling — same "capture now, decide later" pattern CaptureExitPose() below
			// already uses for the pose reference, for the identical reason.
			s_wasAimingAtLastExit = (player->gunState == 6 || player->gunState == 8);
			// Vanilla also fires sightedStateExit on crouch/stand-up transitions even while a
			// reload-ADS hold is already active (confirmed in-game) — reprocessing it here would
			// restart the hold's pose reference and re-arm sequence, visible as the hold
			// "exiting"/resetting mid-reload. Once the hold is genuinely active, a real reload
			// end is only ever signaled by ReloadEnd/reloadStateExit (handled above) or the
			// player releasing ADS input (handled in ReloadADSHold::Update); any sightedStateExit
			// arriving while already active is a duplicate of the one that started the hold and
			// must be ignored, not reprocessed.
			if (!s_isMeleeEquipped && !ReloadADSHold::IsActive()) {
				// Capture the pose to potentially hold toward RIGHT NOW, synchronously — before we
				// even know whether a reload will follow (that decision is deferred below). Doing
				// this here instead of at Begin() (which fires from the deferred task, one frame
				// later) means the reference is the true pose at the moment of interruption, not
				// whatever it's drifted to a frame later.
				ReloadADSHold::CaptureExitPose();

				FatigueSystem::SetADS(false);
				RaiseSuppression::SetADS(false);
				ProximityBrace::SetADS(false);
				// ViewmodelDoF::OnADSExit() is deliberately NOT called here — see the deferred
				// task below. Unlike the plain booleans above, OnADSEnter() has real visible side
				// effects (one-shot focus IMOD pulse, persistent-ramp timer reset), so toggling
				// Exit-then-Enter across this one-frame gap would fire a spurious DoF blip and
				// restart the persistent ramp on every reload performed while ADS-held, even
				// though ADS is simulated continuously through the reload via ReloadADSHold and
				// never actually visually exits.

				// If reloadStateEnter lands in this same event batch (confirmed via in-game
				// testing this session — it always follows sightedStateExit within the same
				// frame), s_isReloading will be true by the time this deferred task runs.
				// Re-arm the ADS state we just tore down and start the hold instead — this only
				// touches the reload-triggered case; ordinary ADS releases are unaffected since
				// IsReloading() is false for them. Also require the ADS input to still be held at
				// this deferred point — if the player already released before this task ran,
				// don't engage the hold at all (avoids a one-frame flicker).
				//
				// InputBlockHooks::IsADSButtonHeld() alone only detects vanilla hold-to-aim: it
				// tracks the raw SecondaryAttack ButtonEvent's value, which stays nonzero only
				// while the button is physically down. A toggle-aim input mod sends a single
				// press/release pair and then keeps the player aiming through its own internal
				// state with no further held input — so IsADSButtonHeld() reads false here almost
				// immediately after the toggle-on press, even though the player is still very much
				// aiming, and the hold never engaged for those players.
				//
				// s_wasAimingAtLastExit (captured synchronously above, at the instant THIS
				// sightedStateExit fired) is the fallback — NOT a live re-poll of gunState here.
				// Confirmed via DIAG logging that gunState is a churning transitional sub-state
				// code, not a stable boolean: it correctly reads {6,8} ("aiming") exactly at
				// sightedStateExit, but has already moved on to an unrelated value by the time this
				// deferred task runs one frame later, so a live poll at this point is worthless.
				F4SE::GetTaskInterface()->AddTask([]() {
					const bool isReloading = AnimEventHook::IsReloading();
					const bool adsHeld = InputBlockHooks::IsADSButtonHeld();
					const bool wasAiming = s_wasAimingAtLastExit;
					// ReloadADSHold::Begin() silently refuses to actually engage if the player
					// already released ADS once earlier this same reload cycle (its own internal
					// s_suppressedThisReload guard, checked inside Update() — see ReloadADSHold.cpp).
					// This branch used to set RaiseSuppression/FatigueSystem/ProximityBrace's ADS
					// flags to true regardless, with no matching check — so in that scenario nothing
					// ever actually engages (not the real animation graph, which isn't sighted; not
					// ReloadADSHold, which refuses), but RaiseSuppression::IsADSActive() is left
					// stuck true anyway. Since it's set via SetADS(true)/false and never re-derived,
					// nothing else corrects it — not even sprinting, which vanilla forbids while
					// actually aiming but has no code path wired to clear this flag — so it stays
					// wrong until the mismatch happens to self-correct. Confirmed via [ADSFOLLOW]
					// diagnostics: this is what left the ADS follower permanently unable to
					// re-engage until a full app restart, since its own rising-edge detector
					// requires this flag to have gone false at some point first.
					if (isReloading && (adsHeld || wasAiming) && !ReloadADSHold::IsSuppressedThisReload()) {
						FatigueSystem::SetADS(true);
						RaiseSuppression::SetADS(true);
						ProximityBrace::SetADS(true);
						ReloadADSHold::Begin();
						// ViewmodelDoF is intentionally left untouched here — see the comment
						// above where OnADSExit() was skipped; its state simply carries over
						// unbroken from the original ADS entry.
#ifdef GUNSAREHEAVY_OVERLAY
						if (CameraHooks::kDiagLoggingEnabled) {
							F4SE::log::info("[ADSFOLLOW/EVENT] deferred sightedStateExit task: reload-continuation "
								"re-armed ADS (adsHeld={} wasAiming={})", adsHeld, wasAiming);
						}
#endif
					} else {
						// Genuine ADS release (or the anticipated reload never actually landed, or the
						// player already released once this reload cycle) — apply the real exit now
						// that we know it isn't reload-simulated ADS. Also ensures RaiseSuppression/
						// FatigueSystem/ProximityBrace's ADS flags are actually false in the
						// suppressed-reload case (they were already false from the synchronous
						// sightedStateExit handling above and are simply never re-armed here now).
						ViewmodelDoF::OnADSExit();
#ifdef GUNSAREHEAVY_OVERLAY
						if (CameraHooks::kDiagLoggingEnabled) {
							F4SE::log::info("[ADSFOLLOW/EVENT] deferred sightedStateExit task: genuine exit confirmed "
								"(isReloading={} adsHeld={} wasAiming={} suppressedThisReload={})",
								isReloading, adsHeld, wasAiming, ReloadADSHold::IsSuppressedThisReload());
						}
#endif
					}
				});
			}
		}
		else if (payload == kEventWeaponSwing) {
			s_isReloading = false;
			RaiseSuppression::OnMelee();
		}
		else if (payload == "CameraOverrideStart") {
			s_cameraOverrideActive = true;
			s_isDrinking = false;
			InertiaUpdate::ResetWeaponSprings();
			ReloadADSHold::Reset();
		}
		else if (payload == "CameraOverrideStop") {
			s_cameraOverrideActive = false;
			InertiaUpdate::ResetWeaponSprings();
			ReloadADSHold::Reset();
		}
		// The power-armor climb-in sequence fires CameraOverrideStart but never a matching
		// CameraOverrideStop, leaving s_cameraOverrideActive (and thus IsIncapacitated/the
		// pipboy fader) stuck true for as long as the player stays suited up. These two
		// events reliably mark the point where camera control has actually returned to the
		// player, so force-clear the flag here regardless of its current value.
		else if (payload == "PowerFirstPersonInitialized" || payload == "FirstPersonInitialized") {
			s_cameraOverrideActive = false;
		}

		// ====== REACTIVE RECOVERY ======
		// If the graph reports it has entered the lowered state, and we are blocking 
		// vanilla lowering, immediately force it back to Ready.
		if (payload == "gunDownState") {
			if (player && LoweringBlock::IsBlockingVanillaLowering() && !RaiseSuppression::IsHardLowered()) {
				// F4SE::log::info("AnimEventHook: Detected gunDownState, forcing WPNReady recovery...");

				// Defer to next task frame to ensure current transition completes first.
				F4SE::GetTaskInterface()->AddTask([player]() {
					auto* holder = static_cast<RE::IAnimationGraphManagerHolder*>(player);
					holder->NotifyAnimationGraphImpl("WPNReady");
					holder->NotifyAnimationGraphImpl("GunUp");
				});
			}
		}

		return s_origProcessEvent(a_this, a_event, a_source);

	}
}

// ============================================================
//  Public API
// ============================================================

void AnimEventHook::Install()
{
	auto* player = RE::PlayerCharacter::GetSingleton();
	if (!player) {
		F4SE::log::error("AnimEventHook::Install - PlayerCharacter is null, aborting");
		return;
	}

	if (s_hooked) {
		F4SE::log::info("AnimEventHook::Install - already installed, skipping");
		return;
	}

	ConfigureSprings();

	constexpr std::uintptr_t kSinkOffset = 0x038;

	const std::uintptr_t sinkAddr = reinterpret_cast<std::uintptr_t>(player) + kSinkOffset;
	void** const         vtbl = *reinterpret_cast<void***>(sinkAddr);

	s_origProcessEvent = reinterpret_cast<ProcessEventFn>(vtbl[1]);

	const auto hookAddr = F4SE::stl::unrestricted_cast<std::uintptr_t>(&HookedProcessEvent);
	REL::safe_write(reinterpret_cast<std::uintptr_t>(&vtbl[1]), hookAddr);

	s_hooked = true;

	F4SE::log::info(
		"AnimEventHook::Install - hooked ProcessEvent and configured springs "
		"(sink={:016X} orig={:016X} hook={:016X})",
		sinkAddr,
		reinterpret_cast<std::uintptr_t>(s_origProcessEvent),
		hookAddr);
}

bool AnimEventHook::IsWeaponDrawn() { return s_weaponDrawn; }
void AnimEventHook::SetWeaponDrawn(bool a_drawn) { s_weaponDrawn = a_drawn; }
bool AnimEventHook::IsMeleeEquipped() { return s_isMeleeEquipped; }
bool AnimEventHook::IsReloading() { return s_isReloading; }
void AnimEventHook::SetReloading(bool a_reloading) { s_isReloading = a_reloading; }
bool AnimEventHook::IsIncapacitated() { return s_cameraOverrideActive || s_isDrinking; }

void AnimEventHook::OnReloadHoldPlayerReleased()
{
	// The player deliberately released ADS input while ReloadADSHold was active — mirrors the
	// normal sightedStateExit unwind exactly, just triggered by the raw-input release (detected
	// in ReloadADSHold::Update, forwarded from CameraHooks.cpp) instead of an animation event,
	// since the animation graph's own aim-state signal is already spent for this reload.
	if (s_isMeleeEquipped) {
		return;
	}
	FatigueSystem::SetADS(false);
	RaiseSuppression::SetADS(false);
	ProximityBrace::SetADS(false);
	ViewmodelDoF::OnADSExit();
}
