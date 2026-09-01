#pragma once

namespace ReloadADSHold
{
	inline bool kEnabled = true;

	// Active-hold negation curve (rotation only — translation is always 100%). See
	// ARCHITECTURE.md#ReloadADSHold for the plateau-then-decay design.
	inline constexpr float kReloadHold_SustainFrac        = 0.65f;
	inline constexpr float kReloadHold_BeginTransitionSec = 0.25f; // full-negation plateau masking the engine's ADS->hipfire blend
	inline constexpr float kReloadHold_BlendWindowSec     = 0.40f; // ramp from full negation down to the sustain floor

	inline constexpr float kReloadHoldExit_LingerSec = 0.25f; // full negation before handing off to the ADS-follower spring

	inline constexpr float kTeleportDistSqThreshold = 100.0f; // same guard/units as SprintTransition

	// Reset all state — call on skeleton rebuild, weapon swap, or any weapon-spring reset.
	void Reset();

	// a_lastFrameRelPos.x == FLT_MAX means no valid last-frame pose yet. Returns true the one
	// frame a player release is detected while active.
	bool Update(const RE::NiPoint3& relPosScreen, const RE::NiMatrix3& relRotMatrix,
		const RE::NiPoint3& a_lastFrameRelPos, const RE::NiMatrix3& a_lastFrameRelRotMatrix,
		const RE::NiPoint3& a_camPosWorld, const RE::NiPoint3& a_lastFrameCamPosWorld,
		const RE::NiMatrix3& a_camRenderRot, float dt);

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
