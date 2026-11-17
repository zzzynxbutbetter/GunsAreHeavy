#include "pch.h"
#include "ReloadADSHold.h"
#include "InertiaUpdate.h"
#include "MathUtils.h"
#include "InputBlockHooks.h"
#include "CameraHooks.h"
#include "AmmoUtils.h"
#include "WeaponUtils.h"
#include "AnimEventHook.h"
#include "TransitionTuning.h"
#include "FovSmoothing.h"
#include "MotionLimits.h"
#include "RaiseSuppression.h"

namespace
{
	using namespace ReloadADSHold;

	// ---- Active-hold tracking ----
	static bool          s_active     = false;
	static bool          s_pendingBegin  = false;
	static bool          s_pendingEnd    = false;
	static bool          s_pendingCancel = false;
	static bool          s_suppressedThisReload = false;
	static RE::NiPoint3  s_refRelPos{ FLT_MAX, FLT_MAX, FLT_MAX };
	static RE::NiMatrix3 s_refRelRotMatrix;
	static RE::NiPoint3  s_oldRelRot{ FLT_MAX, FLT_MAX, FLT_MAX };
	static RE::NiPoint3  s_oldTransDev{ 0.f, 0.f, 0.f };
	static float         s_easeTimer = 0.f;
	static bool          s_wasADSButtonHeld = false;

	// ---- Exit residual tracking (shared by End() and CancelForPlayerRelease()) ----
	static bool          s_exiting   = false;
	static float         s_exitTimer = 0.f;
	static float         s_exitLingerSec   = 0.f; // hold at full negation this long, then hand off to the ADS-follower spring
	static RE::NiPoint3  s_exitCapturedOffset{ 0.f, 0.f, 0.f };
	static RE::NiPoint3  s_exitCapturedRotOffset{ 0.f, 0.f, 0.f };
	static RE::NiPoint3  s_exitStartRelPos{ FLT_MAX, FLT_MAX, FLT_MAX };
	static RE::NiMatrix3 s_exitStartRelRotMatrix;
	static RE::NiPoint3  s_oldExitRelRot{ FLT_MAX, FLT_MAX, FLT_MAX };
	static RE::NiPoint3  s_oldExitTransDev{ 0.f, 0.f, 0.f };

	// ---- Debug-overlay-only readback (not used for any logic) ----
	static float s_lastNeg     = 0.f; // most recent active-hold negation fraction
	static float s_lastExitNeg = 0.f; // most recent exit-residual negation fraction
	static RE::NiPoint3 s_lastCamComp{ 0.f, 0.f, 0.f };   // most recent camComp (active or exit)
	static RE::NiPoint3 s_lastTransDev{ 0.f, 0.f, 0.f };  // most recent post-camComp transDev

	// One-shot pose capture from CaptureExitPose — Begin() uses this instead of the live pose.
	static bool          s_pendingCaptureExitPose = false;
	static bool          s_hasExitPose = false;
	static RE::NiPoint3  s_exitFiredRelPos{ FLT_MAX, FLT_MAX, FLT_MAX };
	static RE::NiMatrix3 s_exitFiredRelRotMatrix;

	// Camera-anchor-swap compensation (viewmodel-slide fix) — see ARCHITECTURE.md#ReloadADSHold.
	static RE::NiPoint3  s_refCamPos{ 0.f, 0.f, 0.f };       // world; anchor for the active hold
	static RE::NiPoint3  s_exitFiredCamPos{ 0.f, 0.f, 0.f }; // world; staged at CaptureExitPose
	static RE::NiPoint3  s_exitStartCamPos{ 0.f, 0.f, 0.f }; // world; anchor for the exit residual

	// Frozen at the same instant as s_refCamPos/s_exitStartCamPos so camComp's screen-space
	// projection stays constant under look rotation — see ARCHITECTURE.md#ReloadADSHold.
	static RE::NiMatrix3 s_refCamRenderRot;
	static RE::NiMatrix3 s_exitCamRenderRot;

	// camComp freeze (pitched-crouch jitter fix) — see ARCHITECTURE.md#ReloadADSHold.
	static RE::NiPoint3  s_frozenCamComp{ 0.f, 0.f, 0.f };
	static bool          s_camCompFrozen = false;

	// World-space twin, exposed via GetCamCompWorldOffset() for CameraHooks::OrbitAroundPivot.
	static RE::NiPoint3  s_frozenCamCompWorldVec{ 0.f, 0.f, 0.f };

	// Movement-speed clamp (ratio-based) — see ARCHITECTURE.md#ReloadADSHold.
	static constexpr float kAimSpeedStableRateThreshold = 40.0f;
	static float s_lastKnownAimSpeedRatio       = 160.f; // default until first capture (observed ~156-284)
	static float s_lastFrameStableNaturalMovementSpeed = 0.f; // stability-gated one-frame-back cache
	static float s_prevRawNaturalMovementSpeed  = 0.f;
	static float s_lastFrameBaseFrac            = 0.f;

	static constexpr float kMinValidAimSpeedCeiling = 28.0f; // floor below which a ceiling is rejected
	static float s_lastValidAimSpeedCeiling = 0.f; // 0 = never had a valid ceiling yet

	// PlayerCharacter multiply-inherits IMovementPlayerControlsFilter at offset 0x4C0; slot 1 is
	// FilterControllerOutput, the real ADS movement-speed lever (not ActorValue::speedMult).
	using FilterControllerOutputFn = void(*)(
		const RE::IMovementPlayerControlsFilter*,
		const RE::MovementData&,
		RE::MovementData&,
		float);

	static FilterControllerOutputFn s_origFilterControllerOutput{ nullptr };
	static bool                     s_movementHooked{ false };

	// Live speedMult, normalized to 1.0 = 100% — the "base" speed lever third-party mods
	// (MAIM Speed, SprintSpeedModulation) actually modify. Returns 0.f if unavailable.
	float GetLiveBaseSpeedFrac()
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* avs    = RE::ActorValue::GetSingleton();
		if (!player || !avs || !avs->speedMult) {
			return 0.f;
		}
		return player->GetActorValue(*avs->speedMult) / 100.f;
	}

	// Local X = camera-forward. Strips it so the camera dollies forward on its own rather than a
	// synthetic push — see ARCHITECTURE.md#ReloadADSHold.
	RE::NiPoint3 RemoveDepthComponent(const RE::NiPoint3& a_worldDisp, const RE::NiMatrix3& a_camRenderRot)
	{
		const RE::NiPoint3 local = MathUtils::VecMatMul(a_worldDisp, MathUtils::MatTranspose(a_camRenderRot));
		const RE::NiPoint3 localNoDepth = { 0.f, local.y, local.z };
		return MathUtils::VecMatMul(localNoDepth, a_camRenderRot);
	}

	RE::NiPoint3 ProjectCamDispToScreen(
		const RE::NiPoint3& a_camNowWorld,
		const RE::NiPoint3& a_camRefWorld,
		const RE::NiMatrix3& a_camRenderRot)
	{
		RE::NiPoint3 worldDisp = {
			a_camNowWorld.x - a_camRefWorld.x,
			a_camNowWorld.y - a_camRefWorld.y,
			a_camNowWorld.z - a_camRefWorld.z
		};
		worldDisp = RemoveDepthComponent(worldDisp, a_camRenderRot);
		const RE::NiPoint3 game = MathUtils::VecMatMul(worldDisp, MathUtils::MatTranspose(a_camRenderRot));
		return { game.z, game.x, game.y }; // game -> screen, matches relPosScreen's permutation
	}

	void HookedFilterControllerOutput(
		const RE::IMovementPlayerControlsFilter* a_this,
		const RE::MovementData& a_prev,
		RE::MovementData& a_inOut,
		float a_dt)
	{
		s_origFilterControllerOutput(a_this, a_prev, a_inOut, a_dt);

		const float natural = a_inOut.movementSpeed;
		const float baseFrac = GetLiveBaseSpeedFrac();

		if (s_active && s_lastKnownAimSpeedRatio > 0.001f && baseFrac > 0.f) {
			const float ceiling = baseFrac * s_lastKnownAimSpeedRatio;
			if (ceiling >= kMinValidAimSpeedCeiling) {
				s_lastValidAimSpeedCeiling = ceiling;
				a_inOut.movementSpeed = (std::min)(a_inOut.movementSpeed, ceiling);
			} else if (s_lastValidAimSpeedCeiling > 0.f) {
				a_inOut.movementSpeed = (std::min)(a_inOut.movementSpeed, s_lastValidAimSpeedCeiling);
			}
		}

		const float rate = a_dt > 0.f ? std::abs(natural - s_prevRawNaturalMovementSpeed) / a_dt : 0.f;
		if (rate < kAimSpeedStableRateThreshold) {
			s_lastFrameStableNaturalMovementSpeed = natural;
		}
		s_prevRawNaturalMovementSpeed = natural;
		s_lastFrameBaseFrac           = baseFrac;
	}

	// "Simulate Reload While Aiming" state machine (see ARCHITECTURE.md#ReloadADSHold). The button only sets
	// s_simRequested on the menu thread; game-state changes happen in TickSimulation().
	enum class SimStage { kIdle, kEnteringADS, kAwaitingReload };

	static std::atomic<bool> s_simRequested{ false };
	static SimStage       s_simStage = SimStage::kIdle;
	static float          s_simStageTimer = 0.f;
	static float          s_simTotalTimer = 0.f;
	static float          s_simAdsSettledTimer = 0.f; // time the ADS transition has been fully settled
	static float          s_simIdleTimer = 0.f;      // time spent with no reload/hold activity after the press
	static bool           s_simReloadSeen = false;
	static float          s_simNoticeTimer = -1.f;
	static std::uint32_t  s_simOrigMag = 0;          // magazine count before any adjustment
	static std::uint32_t  s_simOrigReserve = 0;
	static std::uint32_t  s_simPrepMag = 0;          // magazine count right after the pre-reload adjustment
	static RE::BGSEquipIndex s_simEquipIndex{};

	static constexpr float kSimNoticeSec          = 5.0f;
	static constexpr float kSimEnterADSTimeoutSec = 3.0f;
	static constexpr float kSimADSSettleSec       = 0.1f; // dwell after the ADS transition reads settled
	static constexpr float kSimStartTimeoutSec    = 2.5f;
	static constexpr float kSimTotalTimeoutSec    = 20.0f;
	static constexpr float kSimIdleLoadedSec      = 0.4f; // reload + hold over, rounds confirmed loaded
	static constexpr float kSimIdleUnloadedSec    = 1.0f; // reload seen but nothing loaded (interrupted)

	void SimNotice(TunableRegistry::Severity a_severity, const char* a_text)
	{
		kSimReloadWhileAiming.SetNotice(a_severity, a_text);
		s_simNoticeTimer = kSimNoticeSec;
	}

	// The synthetic hold flag is shared with ADS Transitions' and FOV Smoothing's Hold Aim toggles —
	// only release it if neither of them still wants it.
	void ReleaseSimulatedAim()
	{
		if (!TransitionTuning::ADS::kSimHoldAim.value && !FovSmoothing::kSimHoldAim.value) {
			InputBlockHooks::RequestSyntheticADSHoldRelease();
		}
	}

	// Restores total ammo to what it was before the simulation, apart from what a real reload moved into the magazine.
	// See ARCHITECTURE.md#ReloadADSHold.
	void RestoreSimulatedAmmo()
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* process = player ? player->currentProcess : nullptr;
		if (!process) return;
		auto* ammo = process->GetCurrentAmmo(s_simEquipIndex);
		if (!ammo) return;

		const std::uint32_t target = s_simOrigMag + s_simOrigReserve;
		std::uint32_t mag = AmmoUtils::GetCurrentAmmoCount(process, s_simEquipIndex);
		const bool reloaded = mag > s_simPrepMag;
		std::uint32_t total = mag + AmmoUtils::GetReserveCount(player, ammo);

		if (total < target) {
			AmmoUtils::GiveAmmo(player, ammo, static_cast<std::int32_t>(target - total));
		} else if (total > target) {
			std::uint32_t surplus = total - target;
			const std::uint32_t fromMag = (std::min)(surplus, mag);
			if (fromMag > 0) {
				mag -= fromMag;
				AmmoUtils::SetCurrentAmmoCount(process, s_simEquipIndex, mag);
				surplus -= fromMag;
			}
			if (surplus > 0) {
				AmmoUtils::SetCurrentAmmoCount(process, s_simEquipIndex, mag + surplus);
				AmmoUtils::SetCurrentAmmoCount(process, s_simEquipIndex, mag);
			}
		}

		if (!reloaded) {
			mag = AmmoUtils::GetCurrentAmmoCount(process, s_simEquipIndex);
			if (mag < s_simOrigMag) {
				AmmoUtils::SetCurrentAmmoCount(process, s_simEquipIndex, s_simOrigMag);
			}
		}
	}

	void FinishSimulation()
	{
		ReleaseSimulatedAim();
		RestoreSimulatedAmmo();
		s_simStage = SimStage::kIdle;
	}

	void FailSimulation(const char* a_reason)
	{
		SimNotice(TunableRegistry::Severity::kError, a_reason);
		FinishSimulation();
	}

	void StartSimulation()
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player || !player->currentProcess) return;

		if (!AnimEventHook::IsWeaponDrawn()) {
			SimNotice(TunableRegistry::Severity::kError, "No weapon is drawn.");
			return;
		}
		if (AnimEventHook::IsMeleeEquipped()) {
			SimNotice(TunableRegistry::Severity::kError, "A melee weapon is equipped.");
			return;
		}
		RE::BGSObjectInstance item;
		RE::BGSEquipIndex equipIndex{};
		if (!AmmoUtils::FindEquippedWeapon(player, item, equipIndex)) {
			SimNotice(TunableRegistry::Severity::kError, "No weapon is equipped.");
			return;
		}
		auto* process = player->currentProcess;
		auto* ammo = process->GetCurrentAmmo(equipIndex);
		if (!ammo) {
			SimNotice(TunableRegistry::Severity::kError, "The equipped weapon doesn't use ammo.");
			return;
		}

		s_simEquipIndex = equipIndex;
		s_simOrigMag = AmmoUtils::GetCurrentAmmoCount(process, equipIndex);
		s_simOrigReserve = AmmoUtils::GetReserveCount(player, ammo);

		// A reload can't start on a full magazine, or with nothing in reserve to reload with.
		const std::uint32_t capacity = AmmoUtils::GetMagazineCapacity(item);
		if (capacity > 0 && s_simOrigMag >= capacity) {
			AmmoUtils::SetCurrentAmmoCount(process, equipIndex, s_simOrigMag - 1);
		}
		if (AmmoUtils::GetReserveCount(player, ammo) == 0) {
			AmmoUtils::GiveAmmo(player, ammo, 1);
		}
		s_simPrepMag = AmmoUtils::GetCurrentAmmoCount(process, equipIndex);

		kSimReloadWhileAiming.ClearNotice();
		s_simNoticeTimer = -1.f;
		s_simStageTimer = 0.f;
		s_simTotalTimer = 0.f;
		s_simIdleTimer = 0.f;
		s_simAdsSettledTimer = 0.f;
		s_simReloadSeen = false;
		s_simStage = SimStage::kEnteringADS;
		InputBlockHooks::RequestSyntheticADSHoldPress();
	}

	void AbortSimulation()
	{
		s_simRequested.store(false);
		if (s_simStage != SimStage::kIdle) {
			FinishSimulation();
		}
	}
}

namespace ReloadADSHold
{
	void Reset()
	{
		AbortSimulation();

		s_active        = false;
		s_pendingBegin  = false;
		s_pendingEnd    = false;
		s_pendingCancel = false;
		s_suppressedThisReload = false;
		s_refRelPos     = { FLT_MAX, FLT_MAX, FLT_MAX };
		s_refRelRotMatrix.MakeIdentity();
		s_oldRelRot     = { FLT_MAX, FLT_MAX, FLT_MAX };
		s_oldTransDev   = { 0.f, 0.f, 0.f };
		s_easeTimer     = 0.f;
		s_wasADSButtonHeld = false;

		s_exiting       = false;
		s_exitTimer     = 0.f;
		s_exitLingerSec   = 0.f;
		s_exitCapturedOffset    = { 0.f, 0.f, 0.f };
		s_exitCapturedRotOffset = { 0.f, 0.f, 0.f };
		s_exitStartRelPos       = { FLT_MAX, FLT_MAX, FLT_MAX };
		s_exitStartRelRotMatrix.MakeIdentity();
		s_oldExitRelRot   = { FLT_MAX, FLT_MAX, FLT_MAX };
		s_oldExitTransDev = { 0.f, 0.f, 0.f };

		s_pendingCaptureExitPose = false;
		s_hasExitPose            = false;
		s_exitFiredRelPos        = { FLT_MAX, FLT_MAX, FLT_MAX };
		s_exitFiredRelRotMatrix.MakeIdentity();

		s_refCamPos       = { 0.f, 0.f, 0.f };
		s_exitFiredCamPos = { 0.f, 0.f, 0.f };
		s_exitStartCamPos = { 0.f, 0.f, 0.f };
		s_refCamRenderRot.MakeIdentity();
		s_exitCamRenderRot.MakeIdentity();
		s_frozenCamComp = { 0.f, 0.f, 0.f };
		s_camCompFrozen = false;
		s_frozenCamCompWorldVec = { 0.f, 0.f, 0.f };
		s_lastCamComp   = { 0.f, 0.f, 0.f };
		s_lastTransDev  = { 0.f, 0.f, 0.f };

		// s_lastKnownAimSpeedRatio deliberately not reset — persists across resets, see ARCHITECTURE.md#ReloadADSHold.

		InertiaUpdate::ResetReloadHoldFollower();
	}

	void RequestSimulatedReload()
	{
		s_simRequested.store(true);
	}

	bool IsSimulationRunning()
	{
		return s_simRequested.load() || s_simStage != SimStage::kIdle;
	}

	bool IsBypassingADSFollower()
	{
		return s_simStage == SimStage::kEnteringADS;
	}

	void TickSimulation(float dt)
	{
		if (s_simNoticeTimer >= 0.f) {
			s_simNoticeTimer -= dt;
			if (s_simNoticeTimer < 0.f) {
				kSimReloadWhileAiming.ClearNotice();
			}
		}

		if (s_simStage == SimStage::kIdle) {
			if (s_simRequested.exchange(false) && kEnabled) {
				StartSimulation();
			}
			return;
		}

		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!kEnabled || !player || !player->currentProcess) {
			AbortSimulation();
			return;
		}

		s_simStageTimer += dt;
		s_simTotalTimer += dt;
		if (s_simTotalTimer >= kSimTotalTimeoutSec) {
			FailSimulation("The simulated reload timed out.");
			return;
		}

		if (s_simStage == SimStage::kEnteringADS) {
			// Wait for the ADS transition to finish, not just gunState reading "aiming" (it flips at the start,
			// so reloading then would cut the transition short).
			const bool aiming = WeaponUtils::IsEngineAiming(player);
			const bool adsSettled = aiming && RaiseSuppression::IsADSActive() && !CameraHooks::IsADSTracking();
			s_simAdsSettledTimer = adsSettled ? s_simAdsSettledTimer + dt : 0.f;
			if (s_simAdsSettledTimer >= kSimADSSettleSec) {
				InputBlockHooks::RequestSyntheticReadyWeaponPress();  // a short ReadyWeapon press reloads a drawn weapon
				s_simStage = SimStage::kAwaitingReload;
				s_simStageTimer = 0.f;
			} else if (s_simStageTimer >= kSimEnterADSTimeoutSec) {
				FailSimulation("Could not enter ADS to reload from.");
			}
			return;
		}

		// kAwaitingReload: confirm via the magazine count, never by assuming the press landed.
		const bool loaded = AmmoUtils::GetCurrentAmmoCount(player->currentProcess, s_simEquipIndex) > s_simPrepMag;
		const bool busy = AnimEventHook::IsReloading() || s_active || s_exiting;
		if (busy || loaded) {
			s_simReloadSeen = true;
		}
		if (!s_simReloadSeen) {
			if (s_simStageTimer >= kSimStartTimeoutSec) {
				FailSimulation("The weapon did not reload.");
			}
			return;
		}

		s_simIdleTimer = busy ? 0.f : s_simIdleTimer + dt;
		if (s_simIdleTimer >= (loaded ? kSimIdleLoadedSec : kSimIdleUnloadedSec)) {
			if (loaded) {
				FinishSimulation();
			} else {
				FailSimulation("The reload was interrupted.");
			}
		}
	}

	void Begin()  { s_pendingBegin  = true; }
	void End()    { s_pendingEnd    = true; }
	void CancelForPlayerRelease() { s_pendingCancel = true; }
	void CaptureExitPose()
	{
		s_pendingCaptureExitPose = true;

		if (s_lastFrameStableNaturalMovementSpeed > 1.0f && s_lastFrameBaseFrac > 0.01f) {
			s_lastKnownAimSpeedRatio = s_lastFrameStableNaturalMovementSpeed / s_lastFrameBaseFrac;
		}
	}

	void GetCamCompWorldOffset(RE::NiPoint3& a_out)
	{
		a_out = (s_active || s_exiting) ? s_frozenCamCompWorldVec : RE::NiPoint3{ 0.f, 0.f, 0.f };
	}

	bool IsActive()               { return s_active; }
	bool IsExiting()               { return s_exiting; }
	bool IsInBeginTransition()     { return s_active && s_easeTimer < kReloadHold_BeginTransitionSec; }
	bool IsLingering()             { return s_exiting && s_exitTimer < s_exitLingerSec; }
	bool IsSuppressedThisReload()  { return s_suppressedThisReload; }

	void ClearSuppressionForNewReload() { s_suppressedThisReload = false; }

	bool Update(const RE::NiPoint3& relPosScreen, const RE::NiMatrix3& relRotMatrix,
		const RE::NiPoint3& a_lastFrameRelPos, const RE::NiMatrix3& a_lastFrameRelRotMatrix,
		const RE::NiPoint3& a_camPosWorld, const RE::NiPoint3& a_lastFrameCamPosWorld,
		const RE::NiMatrix3& a_camRenderRot, float dt, const RE::NiPoint3& a_stanceDeltaScreen)
	{
		const float rotLimit = MotionLimits::RotSpikeRad();

		if (!kEnabled) {
			if (s_active || s_exiting) {
				Reset();
			}
			return false;
		}

		bool releaseDetected = false;

		// Uses the PREVIOUS frame's pose — see ARCHITECTURE.md#ReloadADSHold.
		if (s_pendingCaptureExitPose) {
			s_pendingCaptureExitPose = false;
			s_hasExitPose            = true;
			const bool usedLastFrame = a_lastFrameRelPos.x != FLT_MAX;
			if (usedLastFrame) {
				s_exitFiredRelPos       = a_lastFrameRelPos;
				s_exitFiredRelRotMatrix = a_lastFrameRelRotMatrix;
				s_exitFiredCamPos       = a_lastFrameCamPosWorld;
			} else {
				s_exitFiredRelPos       = relPosScreen;
				s_exitFiredRelRotMatrix = relRotMatrix;
				s_exitFiredCamPos       = a_camPosWorld;
			}
		}

		const bool adsHeldNow = InputBlockHooks::IsADSButtonHeld();
		if (s_active && s_wasADSButtonHeld && !adsHeldNow) {
			s_pendingCancel = true;
			releaseDetected = true;
		}
		s_wasADSButtonHeld = adsHeldNow;

		if (s_pendingBegin) {
			s_pendingBegin = false;
			if (!s_suppressedThisReload) {
				if (s_hasExitPose) {
					s_refRelPos       = s_exitFiredRelPos;
					s_refRelRotMatrix = s_exitFiredRelRotMatrix;
					s_refCamPos       = s_exitFiredCamPos;
				} else {
					s_refRelPos       = relPosScreen;
					s_refRelRotMatrix = relRotMatrix;
					s_refCamPos       = a_camPosWorld;
				}
				s_refCamRenderRot = a_camRenderRot;
				s_hasExitPose     = false; // consumed — next hold requires a fresh CaptureExitPose
				s_oldRelRot       = { FLT_MAX, FLT_MAX, FLT_MAX };
				s_oldTransDev     = { 0.f, 0.f, 0.f };
				s_easeTimer       = 0.f;
				s_camCompFrozen   = false; // re-track camComp through this hold's anchor-swap blend
				s_frozenCamComp   = { 0.f, 0.f, 0.f };
				s_active          = true;
			}
		}

		if (s_pendingEnd) {
			s_pendingEnd = false;
			RE::NiPoint3 transVel, rotVel;
			InertiaUpdate::GetReloadHoldFollowerState(
				s_exitCapturedOffset, s_exitCapturedRotOffset, transVel, rotVel);

			// Previous frame's pose — reload-end carries its own pose discontinuity, see ARCHITECTURE.md#ReloadADSHold.
			const bool usedLastFrame = a_lastFrameRelPos.x != FLT_MAX;
			if (usedLastFrame) {
				s_exitStartRelPos       = a_lastFrameRelPos;
				s_exitStartRelRotMatrix = a_lastFrameRelRotMatrix;
				s_exitStartCamPos       = a_lastFrameCamPosWorld;
			} else {
				s_exitStartRelPos       = relPosScreen;
				s_exitStartRelRotMatrix = relRotMatrix;
				s_exitStartCamPos       = a_camPosWorld;
			}
			s_exitCamRenderRot      = a_camRenderRot;
			s_oldExitRelRot         = { FLT_MAX, FLT_MAX, FLT_MAX };
			s_oldExitTransDev       = { 0.f, 0.f, 0.f };
			s_exitTimer             = 0.f;
			s_exitLingerSec         = kReloadHoldExit_LingerSec;
			s_exiting               = true;
			s_active                = false;
		}

		if (s_pendingCancel) {
			s_pendingCancel = false;
			RE::NiPoint3 transVel, rotVel;
			InertiaUpdate::GetReloadHoldFollowerState(
				s_exitCapturedOffset, s_exitCapturedRotOffset, transVel, rotVel);
			s_exitStartRelPos       = relPosScreen;
			s_exitStartRelRotMatrix = relRotMatrix;
			s_exitStartCamPos       = a_camPosWorld;
			s_exitCamRenderRot      = a_camRenderRot;
			s_oldExitRelRot         = { FLT_MAX, FLT_MAX, FLT_MAX };
			s_oldExitTransDev       = { 0.f, 0.f, 0.f };
			s_exitTimer             = 0.f;
			s_exitLingerSec         = 0.f; // no linger — hands off to the ADS-follower spring immediately
			s_exiting               = true;
			s_active                = false;
			s_suppressedThisReload  = true;
		}

		RE::NiPoint3 exitResidualTrans{ 0.f, 0.f, 0.f };
		RE::NiPoint3 exitResidualRot{ 0.f, 0.f, 0.f };
		if (s_exiting) {
			const auto reproj = MathUtils::ReprojectRelativePose(s_exitStartRelPos, s_exitStartRelRotMatrix, relPosScreen, relRotMatrix);
			const RE::NiMatrix3& relRot = reproj.relRot;
			const RE::NiPoint3&  relRotEuler = reproj.relRotEuler;
			RE::NiPoint3 transDev = reproj.transDev;

			const RE::NiPoint3 exitCamComp = ProjectCamDispToScreen(a_camPosWorld, s_exitStartCamPos, s_exitCamRenderRot);
			transDev.x += exitCamComp.x;
			transDev.y += exitCamComp.y;
			transDev.z += exitCamComp.z;

			s_lastCamComp  = exitCamComp;
			s_lastTransDev = transDev;

			s_frozenCamCompWorldVec = RemoveDepthComponent({
				a_camPosWorld.x - s_exitStartCamPos.x,
				a_camPosWorld.y - s_exitStartCamPos.y,
				a_camPosWorld.z - s_exitStartCamPos.z
			}, s_exitCamRenderRot);

			// s_exitCapturedOffset is a lever-arm vector rooted at the exit-start pose — re-rotate it
			// by the accumulated rotation or it drifts out of sync with transDev through the linger.
			RE::NiPoint3 capturedOffsetGame = { s_exitCapturedOffset.y, s_exitCapturedOffset.z, s_exitCapturedOffset.x };
			RE::NiPoint3 rotatedCapturedGame = MathUtils::VecMatMul(capturedOffsetGame, relRot);
			RE::NiPoint3 rotatedCapturedOffset = { rotatedCapturedGame.z, rotatedCapturedGame.x, rotatedCapturedGame.y };

			bool transOk = true;
			bool rotOk   = true;
			if (s_oldExitRelRot.x != FLT_MAX) {
				const RE::NiPoint3 transDelta = {
					transDev.x - s_oldExitTransDev.x,
					transDev.y - s_oldExitTransDev.y,
					transDev.z - s_oldExitTransDev.z
				};
				const RE::NiPoint3 rotDelta = MathUtils::GetAngleDelta(relRotEuler, s_oldExitRelRot);
				transOk = MathUtils::LenSq(RE::NiPoint3{ transDelta.x + a_stanceDeltaScreen.x, transDelta.y + a_stanceDeltaScreen.y, transDelta.z + a_stanceDeltaScreen.z }) < MotionLimits::kTeleportDistSq;
				rotOk   = std::abs(rotDelta.x) < rotLimit &&
				          std::abs(rotDelta.y) < rotLimit &&
				          std::abs(rotDelta.z) < rotLimit;
			}

			if (transOk && rotOk) {
				constexpr float exitNeg = 1.0f; // full negation for the whole linger, see ARCHITECTURE.md#ReloadADSHold
				s_lastExitNeg = exitNeg;

				exitResidualTrans = {
					rotatedCapturedOffset.x - transDev.x,
					rotatedCapturedOffset.y - transDev.y,
					rotatedCapturedOffset.z - transDev.z
				};
				exitResidualRot = {
					s_exitCapturedRotOffset.x + relRotEuler.x,
					s_exitCapturedRotOffset.y + relRotEuler.y,
					s_exitCapturedRotOffset.z + relRotEuler.z
				};

				if (s_exitTimer >= s_exitLingerSec) {
					InertiaUpdate::SeedADSFollower(exitResidualTrans, exitResidualRot);
					s_exiting   = false;
					s_exitTimer = 0.f;
					s_exitStartRelPos = { FLT_MAX, FLT_MAX, FLT_MAX };
					s_exitStartRelRotMatrix.MakeIdentity();
					s_oldExitRelRot   = { FLT_MAX, FLT_MAX, FLT_MAX };
					s_oldExitTransDev = { 0.f, 0.f, 0.f };
					InertiaUpdate::ResetReloadHoldFollower();
				} else {
					s_exitTimer += dt;
					s_oldExitRelRot   = relRotEuler;
					s_oldExitTransDev = transDev;
				}
			} else {
				s_exiting   = false;
				s_exitTimer = 0.f;
				s_exitStartRelPos = { FLT_MAX, FLT_MAX, FLT_MAX };
				s_exitStartRelRotMatrix.MakeIdentity();
				s_oldExitRelRot   = { FLT_MAX, FLT_MAX, FLT_MAX };
				s_oldExitTransDev = { 0.f, 0.f, 0.f };
				InertiaUpdate::ResetReloadHoldFollower();
			}
		}

		// ---- Active hold ----
		if (s_active) {
			const auto reproj = MathUtils::ReprojectRelativePose(s_refRelPos, s_refRelRotMatrix, relPosScreen, relRotMatrix);
			const RE::NiPoint3& relRotEuler = reproj.relRotEuler;
			RE::NiPoint3 transDev = reproj.transDev;

			// Camera-anchor-swap compensation — see ARCHITECTURE.md#ReloadADSHold. Tracks live until
			// the anchor swap settles, then holds constant (s_frozenCamComp).
			RE::NiPoint3 camComp;
			if (s_camCompFrozen) {
				camComp = s_frozenCamComp;
			} else {
				camComp = ProjectCamDispToScreen(a_camPosWorld, s_refCamPos, s_refCamRenderRot);
				s_frozenCamCompWorldVec = RemoveDepthComponent({
					a_camPosWorld.x - s_refCamPos.x,
					a_camPosWorld.y - s_refCamPos.y,
					a_camPosWorld.z - s_refCamPos.z
				}, s_refCamRenderRot);
				if (s_easeTimer >= kReloadHold_BeginTransitionSec) {
					s_frozenCamComp = camComp;
					s_camCompFrozen = true;
				}
			}
			transDev.x += camComp.x;
			transDev.y += camComp.y;
			transDev.z += camComp.z;

			s_lastCamComp   = camComp;
			s_lastTransDev  = transDev;

			bool transOk = true;
			bool rotOk   = true;
			RE::NiPoint3 transDelta{ 0.f, 0.f, 0.f };
			RE::NiPoint3 rotDelta{ 0.f, 0.f, 0.f };
			if (s_oldRelRot.x != FLT_MAX) {
				transDelta = {
					transDev.x - s_oldTransDev.x,
					transDev.y - s_oldTransDev.y,
					transDev.z - s_oldTransDev.z
				};
				rotDelta = MathUtils::GetAngleDelta(relRotEuler, s_oldRelRot);
				transOk = MathUtils::LenSq(RE::NiPoint3{ transDelta.x + a_stanceDeltaScreen.x, transDelta.y + a_stanceDeltaScreen.y, transDelta.z + a_stanceDeltaScreen.z }) < MotionLimits::kTeleportDistSq;
				rotOk   = std::abs(rotDelta.x) < rotLimit &&
				          std::abs(rotDelta.y) < rotLimit &&
				          std::abs(rotDelta.z) < rotLimit;
			}

			if (transOk && rotOk) {
				// Translation negated in full for the whole hold; only rotation uses the
				// plateau-then-decay curve — see ARCHITECTURE.md#ReloadADSHold.
				s_easeTimer += dt;
				const float t = s_easeTimer;
				const float decayElapsed = (std::max)(0.f, t - kReloadHold_BeginTransitionSec);
				const float decayLinear = kReloadHold_BlendWindowSec > 0.f ?
					(std::clamp)(decayElapsed / kReloadHold_BlendWindowSec, 0.f, 1.f) : 1.f;
				const float decayBlend = MathUtils::SmootherStep01(decayLinear);

				const float negRot = 1.0f - decayBlend * (1.0f - kReloadHold_SustainFrac);
				constexpr float negTrans = 1.0f;
				s_lastNeg = negRot;

				const RE::NiPoint3 appliedTrans = {
					-transDev.x * negTrans + exitResidualTrans.x,
					-transDev.y * negTrans + exitResidualTrans.y,
					-transDev.z * negTrans + exitResidualTrans.z };
				const RE::NiPoint3 appliedRot = {
					relRotEuler.x * negRot + exitResidualRot.x,
					relRotEuler.y * negRot + exitResidualRot.y,
					relRotEuler.z * negRot + exitResidualRot.z };

				InertiaUpdate::SetReloadHoldOffset(appliedTrans, appliedRot);

				s_oldRelRot   = relRotEuler;
				s_oldTransDev = transDev;
			}
			else {
				// Telemetry spike — hold the last good offset rather than hard-resetting.
			}
		} else if (s_exiting) {
			InertiaUpdate::SetReloadHoldOffset(exitResidualTrans, exitResidualRot);
		}

		return releaseDetected;
	}

	void Install()
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) {
			F4SE::log::error("ReloadADSHold::Install - PlayerCharacter is null, aborting");
			return;
		}
		if (s_movementHooked) {
			return;
		}

		constexpr std::uintptr_t kFilterOffset = 0x4C0;
		const auto filterAddr = reinterpret_cast<std::uintptr_t>(player) + kFilterOffset;
		void** const vtbl = *reinterpret_cast<void***>(filterAddr);

		s_origFilterControllerOutput = reinterpret_cast<FilterControllerOutputFn>(vtbl[1]);

		const auto hookAddr = F4SE::stl::unrestricted_cast<std::uintptr_t>(&HookedFilterControllerOutput);
		REL::safe_write(reinterpret_cast<std::uintptr_t>(&vtbl[1]), hookAddr);

		s_movementHooked = true;

		F4SE::log::info("ReloadADSHold::Install - ready");
	}

#ifdef GUNSAREHEAVY_OVERLAY
	DebugData GetDebugData()
	{
		RE::NiPoint3 heldOffset, heldRotOffset, transVel, rotVel;
		InertiaUpdate::GetReloadHoldFollowerState(heldOffset, heldRotOffset, transVel, rotVel);

		const float baseFrac = GetLiveBaseSpeedFrac();
		const float ceiling = (s_active && s_lastKnownAimSpeedRatio > 0.001f) ?
			baseFrac * s_lastKnownAimSpeedRatio : 0.f;

		return DebugData{
			.active = s_active,
			.exiting = s_exiting,
			.suppressedThisReload = s_suppressedThisReload,
			.easeTimer = s_easeTimer,
			.neg = s_lastNeg,
			.exitTimer = s_exitTimer,
			.exitDurationSec = s_exitLingerSec,
			.exitNeg = s_lastExitNeg,
			.exitCapturedOffset = s_exitCapturedOffset,
			.exitCapturedRotOffset = s_exitCapturedRotOffset,
			.heldOffset = heldOffset,
			.heldRotOffset = heldRotOffset,
			.lastKnownAimSpeedRatio = s_lastKnownAimSpeedRatio,
			.liveBaseSpeedFrac = baseFrac,
			.appliedCeiling = ceiling,
			.camCompFrozen = s_camCompFrozen,
			.camComp = s_lastCamComp,
			.camCompWorldVec = s_frozenCamCompWorldVec,
			.lastTransDev = s_lastTransDev
		};
	}
#endif
}
