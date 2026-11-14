#pragma once
#include "TunableRegistry.h"

namespace ReloadADSHold
{
	// Forward-declared (defined in ReloadADSHold.cpp) so the entries below can name them.
	void RequestSimulatedReload();
	bool IsSimulationRunning();
	// True while the simulated reload is entering ADS. CameraHooks skips the ADS follower spring for
	// that entry so no follower offset is left to snap when the hold takes over.
	bool IsBypassingADSFollower();

	// Tuning: see ARCHITECTURE.md#ReloadADSHold. No Scaling group; translation is always negated in full.

	// Master switch. While off, any active hold is dropped and a reload while aiming behaves as in
	// the base game. Also grays out every other entry on this page.
	inline TunableRegistry::GAHTunable<bool> kEnabled{{
		.section = "ADS Reloading", .group = "Core", .key = "Enabled", .label = "Enabled",
		.description = "Master switch. While off, any active hold is dropped and reloading while "
			"aiming behaves as it does in the base game. Every other setting on this page "
			"(including the Simulate button) is grayed out.",
		.defaultValue = true,
	}};

	// Needs no new input: a synthetic ReadyWeapon press is a reload when the weapon is drawn
	// (ReadyWeaponHandler::OnButtonEvent, Ghidra-confirmed). See ARCHITECTURE.md#ReloadADSHold.
	inline TunableRegistry::GAHActionButton kSimReloadWhileAiming{{
		.section = "ADS Reloading", .group = "Core", .key = "SimReloadWhileAiming",
		.label = "Simulate Reload While Aiming",
		.description = "Puts you into a sustained ADS and starts a real reload, so the hold can be "
			"tuned without aiming and reloading by hand. Ammo is adjusted as needed so the reload "
			"can happen (a round is taken out of a full magazine, and one is added if you have none "
			"in reserve), then put back once it finishes.",
		.invoke = [] { RequestSimulatedReload(); },
		.isEnabled = [] { return !IsSimulationRunning(); },
		.descriptionWhenDisabled = "A simulated reload is already in progress.",
	}};

	// Active-hold negation curve (rotation only — translation is always 100%). See
	// ARCHITECTURE.md#ReloadADSHold for the plateau-then-decay design.
	inline TunableRegistry::GAHTunable<float> kReloadHold_SustainFrac{{
		.section = "ADS Reloading", .group = "Core", .key = "ReloadHold_SustainFrac",
		.label = "Rotation Hold Strength",
		.description = "Percentage of the weapon's rotation during the reload that stays cancelled "
			"after the initial blend. 100% keeps the sight picture perfectly steady while lower "
			"values let the reload's own arm motion show through. Translation is always cancelled "
			"in full",
		.defaultValue = 0.65f, .min = 0.0f, .max = 1.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kReloadHold_BeginTransitionSec{{
		.section = "ADS Reloading", .group = "Core", .key = "ReloadHold_BeginTransitionSec",
		.label = "Initial Hold Duration",
		.description = "Seconds of full rotation cancellation at the start of the hold, masking the "
			"game's own ADS-to-hipfire blend; generally doesn't need to be changed",
		.defaultValue = 0.25f, .min = 0.0f, .max = 2.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kReloadHold_BlendWindowSec{{
		.section = "ADS Reloading", .group = "Core", .key = "ReloadHold_BlendWindowSec",
		.label = "Blend Duration",
		.description = "Seconds over which rotation cancellation eases from full down to the "
			"Rotation Hold Strength after the initial hold. 0 drops straight to it",
		.defaultValue = 0.40f, .min = 0.0f, .max = 2.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kReloadHoldExit_LingerSec{{
		.section = "ADS Reloading", .group = "Core", .key = "ReloadHoldExit_LingerSec",
		.label = "Exit Linger Duration",
		.description = "Seconds of full cancellation kept after the reload finishes, masking the "
			"game's post-reload settle before control hands back to the ADS spring; generally "
			"doesn't need to be changed",
		.defaultValue = 0.25f, .min = 0.0f, .max = 2.0f,
	}};


	// Reset all state — call on skeleton rebuild, weapon swap, or any weapon-spring reset.
	void Reset();

	// a_lastFrameRelPos.x == FLT_MAX means no valid last-frame pose yet. Returns true the one
	// frame a player release is detected while active.
	bool Update(const RE::NiPoint3& relPosScreen, const RE::NiMatrix3& relRotMatrix,
		const RE::NiPoint3& a_lastFrameRelPos, const RE::NiMatrix3& a_lastFrameRelRotMatrix,
		const RE::NiPoint3& a_camPosWorld, const RE::NiPoint3& a_lastFrameCamPosWorld,
		const RE::NiMatrix3& a_camRenderRot, float dt, const RE::NiPoint3& a_stanceDeltaScreen);

	// Drives "Simulate Reload While Aiming" — call once per game-thread frame.
	void TickSimulation(float dt);

	// Called synchronously the instant sightedStateExit fires, using the PREVIOUS frame's pose (the
	// current frame is already post-anchor-swap) — see ARCHITECTURE.md#ReloadADSHold.
	void CaptureExitPose();

	// A reload was detected to have forced ADS off — consumes the pose from the most recent
	// CaptureExitPose() call. No-op if a player release already suppressed this reload cycle.
	void Begin();

	// The reload finished normally while the hold was active — starts the exit-residual fade.
	void End();

	// Player released ADS mid-reload — no linger (unlike End()), and suppresses re-engagement for
	// the rest of this reload cycle.
	void CancelForPlayerRelease();

	// World-space twin of the camComp screen-space correction. Zero when neither active nor exiting.
	void GetCamCompWorldOffset(RE::NiPoint3& a_out);

	bool IsActive();
	bool IsExiting();

	bool IsInBeginTransition(); // still within the initial full-negation plateau
	bool IsLingering();         // still within End()'s full-negation linger (never true for CancelForPlayerRelease)

	bool IsSuppressedThisReload();
	void ClearSuppressionForNewReload(); // call on every ReloadEnd/reloadStateExit

	void Install();

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		bool  active = false;
		bool  exiting = false;
		bool  suppressedThisReload = false;
		float easeTimer = 0.f;
		float neg = 0.f;
		float exitTimer = 0.f;
		float exitDurationSec = 0.f; // linger length (kReloadHoldExit_LingerSec or 0)
		float exitNeg = 0.f;
		RE::NiPoint3 exitCapturedOffset{ 0.f, 0.f, 0.f };
		RE::NiPoint3 exitCapturedRotOffset{ 0.f, 0.f, 0.f };
		RE::NiPoint3 heldOffset{ 0.f, 0.f, 0.f };
		RE::NiPoint3 heldRotOffset{ 0.f, 0.f, 0.f };

		float lastKnownAimSpeedRatio = 160.f; // default ceiling until the first genuine capture
		float liveBaseSpeedFrac = 0.f;      // current live speedMult, normalized (1.0 = 100%)
		float appliedCeiling = 0.f;         // liveBaseSpeedFrac * lastKnownAimSpeedRatio (0 if inactive)

		bool camCompFrozen = false;             // true once the anchor-swap blend has settled
		RE::NiPoint3 camComp{ 0.f, 0.f, 0.f };   // screen-space compensation currently being applied
		RE::NiPoint3 camCompWorldVec{ 0.f, 0.f, 0.f }; // world-space twin (see GetCamCompWorldOffset)
		RE::NiPoint3 lastTransDev{ 0.f, 0.f, 0.f };    // post-camComp weapon deviation being negated
	};

	DebugData GetDebugData();
#endif
}
