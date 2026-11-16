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
#include "ViewmodelDoFShader.h"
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
	void ConfigureSprings()
	{
		InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kADS, TransitionTuning::ADS::BuildSpringParams());
		InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kADS_Rot, TransitionTuning::ADS::BuildSpringRotParams());
		InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kStance, TransitionTuning::Stance::BuildSpringParams());
		InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kStance_Rot, TransitionTuning::Stance::BuildSpringRotParams());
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
	static bool           s_enterSinceLastExit{ false };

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

	// Magazine reload only — chamber tracking self-starts via ClipSpeed::Tick().
	bool IsReloadStartEvent(std::string_view a_payload)
	{
		return a_payload == "reloadStateEnter";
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

		// Filter out non-player events. BSTEventSink interface slice is at player offset 0x038.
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
		else if (IsReloadStartEvent(payload)) {
			if (!ClipSpeed::IsReloadActive()) {
				ClipSpeed::OnBeginReload();
			}
			s_isReloading = true; // set unconditionally — see ARCHITECTURE.md#AnimEventHook
		}
		else if (payload == "ReloadEnd" || payload == "reloadStateExit") {
			s_isReloading = false;
			ClipSpeed::OnChamberInterrupt();
			ClipSpeed::OnReloadInterrupt();
			s_expectingChamber = false;

			// Deferred one task-frame — see ARCHITECTURE.md#AnimEventHook.
			F4SE::GetTaskInterface()->AddTask([]() {
				if (!AnimEventHook::IsReloading()) {
					ReloadADSHold::ClearSuppressionForNewReload();
					if (ReloadADSHold::IsActive()) {
						if (!InputBlockHooks::IsADSButtonHeld()) {
							InputBlockHooks::RequestSyntheticADSPress();
						}
						ReloadADSHold::End();
					}
				}
			});
		}

		// drinkStart -> weaponDraw with no BeginWeaponDraw in between — see ARCHITECTURE.md#AnimEventHook.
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
			ViewmodelDoFShader::OnADSExit();
			InertiaUpdate::ResetWeaponSprings(); // preserves stance follower — PUGI quick-swap makes a stance snap visible otherwise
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
			if (CameraHooks::kDiagLoggingEnabled) {
				F4SE::log::info(
					"[ADSFOLLOW/EVENT] sightedStateEnter fired | melee={} reloadHoldActive={} reloadHoldExiting={} gunState={}",
					s_isMeleeEquipped, ReloadADSHold::IsActive(), ReloadADSHold::IsExiting(),
					player ? player->gunState : -1);
			}
#endif
			s_isReloading = false;
			s_enterSinceLastExit = true;
			if (!s_isMeleeEquipped) {
				FatigueSystem::SetADS(true);
				RaiseSuppression::SetADS(true);
				ProximityBrace::SetADS(true);
				CQBAiming::OnADSEnter(); // fires even on hold continuations — see ARCHITECTURE.md#AnimEventHook
				// Skip during a hold continuation — real ADS never visually left, so re-entering
				// would fire a spurious focus-pulse/ramp-restart.
				if (!ReloadADSHold::IsActive() && !ReloadADSHold::IsExiting()) {
					ViewmodelDoFShader::OnADSEnter();
				}
			}
		}
		else if (payload == kEventADSExit) {
#ifdef GUNSAREHEAVY_OVERLAY
			if (CameraHooks::kDiagLoggingEnabled) {
				F4SE::log::info(
					"[ADSFOLLOW/EVENT] sightedStateExit fired | melee={} reloadHoldActive={} gunState={}",
					s_isMeleeEquipped, ReloadADSHold::IsActive(), player ? player->gunState : -1);
			}
#endif
			// gunState only reliably reads {6,8} ("aiming") at this exact instant — captured
			// synchronously rather than re-polled later. See ARCHITECTURE.md#AnimEventHook.
			s_wasAimingAtLastExit = (player->gunState == 6 || player->gunState == 8);
			s_enterSinceLastExit = false;
			// Vanilla also fires this on crouch/stand transitions during an already-active hold — ignored as a duplicate.
			if (!s_isMeleeEquipped && !ReloadADSHold::IsActive()) {
				ReloadADSHold::CaptureExitPose();

				FatigueSystem::SetADS(false);
				RaiseSuppression::SetADS(false);
				ProximityBrace::SetADS(false);

				F4SE::GetTaskInterface()->AddTask([]() {
					const bool isReloading = AnimEventHook::IsReloading();
					const bool adsHeld = InputBlockHooks::IsADSButtonHeld();
					const bool wasAiming = s_wasAimingAtLastExit;
					// See ARCHITECTURE.md#AnimEventHook (Stance-transition continuation).
					// Only a stance exit the engine re-entered is spurious; a real exit has no Enter after it.
					const bool stanceTransition = CameraHooks::IsStanceTransitionActive() && s_enterSinceLastExit;
					if (isReloading && (adsHeld || wasAiming) && !ReloadADSHold::IsSuppressedThisReload()) {
						FatigueSystem::SetADS(true);
						RaiseSuppression::SetADS(true);
						ProximityBrace::SetADS(true);
						ReloadADSHold::Begin();
#ifdef GUNSAREHEAVY_OVERLAY
						if (CameraHooks::kDiagLoggingEnabled) {
							F4SE::log::info("[ADSFOLLOW/EVENT] deferred sightedStateExit task: reload-continuation "
								"re-armed ADS (adsHeld={} wasAiming={})", adsHeld, wasAiming);
						}
#endif
					} else if (!isReloading && stanceTransition && (adsHeld || wasAiming)) {
						FatigueSystem::SetADS(true);
						RaiseSuppression::SetADS(true);
						ProximityBrace::SetADS(true);
#ifdef GUNSAREHEAVY_OVERLAY
						if (CameraHooks::kDiagLoggingEnabled) {
							F4SE::log::info("[ADSFOLLOW/EVENT] deferred sightedStateExit task: stance-transition "
								"continuation re-armed ADS (adsHeld={} wasAiming={})", adsHeld, wasAiming);
						}
#endif
					} else {
						ViewmodelDoFShader::OnADSExit();
#ifdef GUNSAREHEAVY_OVERLAY
						if (CameraHooks::kDiagLoggingEnabled) {
							F4SE::log::info("[ADSFOLLOW/EVENT] deferred sightedStateExit task: genuine exit confirmed "
								"(isReloading={} adsHeld={} wasAiming={} stanceTransition={} suppressedThisReload={})",
								isReloading, adsHeld, wasAiming, stanceTransition, ReloadADSHold::IsSuppressedThisReload());
						}
#endif
					}
				});
			}
		}
		else if (payload == kEventWeaponSwing) {
			s_isReloading = false;
			if (!s_isMeleeEquipped) { // gun-bash swing only; RaiseSuppression::Tick() is skipped while melee-equipped
				RaiseSuppression::OnMelee();
			}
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
		// Power-armor climb-in fires CameraOverrideStart with no matching Stop.
		else if (payload == "PowerFirstPersonInitialized" || payload == "FirstPersonInitialized") {
			s_cameraOverrideActive = false;
		}

		if (payload == "gunDownState") {
			if (player && LoweringBlock::IsBlockingVanillaLowering() && !RaiseSuppression::IsHardLowered()) {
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

	F4SE::log::info("AnimEventHook::Install - ready");
}

bool AnimEventHook::IsWeaponDrawn() { return s_weaponDrawn; }
void AnimEventHook::SetWeaponDrawn(bool a_drawn) { s_weaponDrawn = a_drawn; }
bool AnimEventHook::IsMeleeEquipped() { return s_isMeleeEquipped; }
bool AnimEventHook::IsReloading() { return s_isReloading; }
void AnimEventHook::SetReloading(bool a_reloading) { s_isReloading = a_reloading; }
bool AnimEventHook::IsIncapacitated() { return s_cameraOverrideActive || s_isDrinking; }

void AnimEventHook::TickStuckADSWatchdog(float a_dt)
{
	// Clears an ADS flag the engine no longer backs. See ARCHITECTURE.md#AnimEventHook (Stuck-flag watchdog).
	static constexpr float kStuckSec = 0.5f;
	static float s_stuckSec = 0.0f;

	auto* player = RE::PlayerCharacter::GetSingleton();
	const bool engineAiming = player && (player->gunState == 6 || player->gunState == 8);
	const bool exempt = !player || player->weaponState != RE::WEAPON_STATE::kDrawn || s_isMeleeEquipped ||
		s_isReloading || IsIncapacitated() || InertiaUpdate::IsPipboyActive() ||
		ReloadADSHold::IsActive() || ReloadADSHold::IsExiting() || ReloadADSHold::IsLingering() ||
		CameraHooks::IsStanceTransitionActive();
	if (!RaiseSuppression::IsADSActive() || engineAiming || exempt) {
		s_stuckSec = 0.0f;
		return;
	}
	s_stuckSec += a_dt;
	if (s_stuckSec < kStuckSec) {
		return;
	}
	s_stuckSec = 0.0f;
	F4SE::log::warn("AnimEventHook: ADS flag stuck on with engine not aiming (gunState={}), clearing",
		static_cast<int>(player->gunState));
	FatigueSystem::SetADS(false);
	RaiseSuppression::SetADS(false);
	ProximityBrace::SetADS(false);
	ViewmodelDoFShader::OnADSExit();
}

void AnimEventHook::OnReloadHoldPlayerReleased()
{
	// Mirrors the sightedStateExit unwind; triggered by raw-input release instead of an animation event.
	if (s_isMeleeEquipped) {
		return;
	}
	FatigueSystem::SetADS(false);
	RaiseSuppression::SetADS(false);
	ProximityBrace::SetADS(false);
	ViewmodelDoFShader::OnADSExit();
}
