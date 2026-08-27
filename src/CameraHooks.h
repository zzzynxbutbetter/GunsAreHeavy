#pragma once

namespace CameraHooks
{
	// Called once during kGameLoaded to set up the hooks.
	void Install();

	bool IsADSTracking();

	// Muzzle position relative to camera in render space (updated every frame).
	// {FLT_MAX,...} until the first muzzle flash has fired.
	RE::NiPoint3 GetMuzzleCamRelRenderPos();

	// The real, live "Weapon" skeleton bone's position relative to the render-space "Camera"
	// bone (same node InertiaUpdate::GetOrbitedRotation's OrbitAroundPivot call uses as its
	// pivot). Like GetMuzzleCamRelRenderPos(), this is NOT a true world position — combine it
	// with the true-world camera position (RE::PlayerCamera's cameraRoot) the same way callers
	// already do for the muzzle offset. {FLT_MAX,...} until resolved (e.g. before the first
	// frame / weapon sheathed).
	RE::NiPoint3 GetWeaponNodeCamRelRenderPos();

	// The actual first-person "Camera" bone transform, in the SAME world-space basis
	// GetMuzzleCamRelRenderPos() was built against (see CameraHooks.cpp's fireCamRender).
	// Unlike player->data.angle (yaw/pitch only), outFwd/outRight/outUp reflect every
	// rotation baked into the live skeleton bone — lean roll, stance/bodycam lag, etc. —
	// so projecting with this basis stays aligned with the muzzle marker under camera
	// rotation. Zero vectors (outFwd = {0,0,0}) until the first frame with a resolved
	// Camera bone.
	void GetRenderCameraTransform(RE::NiPoint3& outPos, RE::NiPoint3& outFwd, RE::NiPoint3& outRight, RE::NiPoint3& outUp);

	// Barrel pose deviation: the live weapon-node orientation relative to the
	// captured neutral "ready" pose, as screen-frame euler radians (roll = lean,
	// pitch = barrel up/down, yaw = barrel left/right — same convention as
	// MathUtils::GetCameraRotationMatrix). This is a direct pose measurement of the
	// game animation (sprint pose, GunDown/relaxed-lower pose), so it persists for
	// as long as the weapon holds that pose and is ~0 at the neutral ready pose.
	// All outputs 0 until a neutral reference has been captured.
	void GetBarrelPoseDeviation(float& outRoll, float& outPitch, float& outYaw);

	// Monotonic counter incremented once per HookedRunActorUpdates call.
	// Used in FireDeviationHook to detect the first pellet of a multi-pellet burst.
	std::uint64_t GetFrameCounter();

	// Live FOV magnification derived from camera frustum: 1.0 at natural FOV, increasing with
	// scope zoom — see SharedTuning::kMaxZoomMagnification for the normalization reference used
	// by zoom-scaled ramps project-wide. Updated every frame in ApplyScreenLock; safe to call
	// from Tick().
	float GetCurrentZoomMagnification();

	// Live vertical FOV in radians, read directly from the first-person NiCamera's frustum
	// (2*atan(fTop/fNear)) — reflects the player's actual current FOV setting AND any live
	// ADS/scope zoom, unlike the ini-only fFOV1stPerson game setting. Returns 0.f if the
	// camera or its frustum isn't resolved yet (e.g. before the first frame).
	float GetCurrentVerticalFovRad();

	bool IsSprintTracking();
	bool IsSprintExiting();
	float GetSprintCurveTimer();

	// True for the fixed TransitionTuning::Stance::kCrouchTransitionSec window after player->stance
	// flips — see the STANCE COMPONENT ISOLATION comment block for why this is time-boxed rather
	// than settle-detected. Used by camComp-style freezes (CQBAiming) to avoid baking in a
	// still-transitioning crouch negation as a permanent offset.
	bool IsStanceTransitionActive();

	// Opens a diagnostic logging window for the given duration. Call on sightedStateEnter/Exit to
	// gate ADS_FRAME and ADS_ENTRY logs so they only fire during actual ADS transitions.
	void OpenADSDiagWindow(float seconds = 3.0f);

	// Absolute lean yaw in radians from COMInserted1st (written by Uneducated Shooter each frame).
	// Positive = right lean, negative = left lean. 0 when US not installed.
	float GetCurrentLeanRollRad();

	// Absolute lean yaw in radians after smoothing by the stance follower.
	// Positive = right lean, negative = left lean. 0 when US not installed.
	float GetSmoothedLeanRollRad();

#ifdef GUNSAREHEAVY_OVERLAY
	// Runtime toggle for edge-triggered [ADSFOLLOW...] diagnostic logging (see CameraHooks.cpp's
	// ADS-follower gate block, ~line 1374, and AnimEventHook.cpp's matching [ADSFOLLOW/EVENT]
	// logging around sightedStateEnter/Exit). Off by default — wired to a DebugOverlay checkbox,
	// same convention as every feature's kEnabled. Logs only on ADS-follower gate transitions,
	// never per-frame. Scoped specifically to the ADS-follower gate chain — not to be used as a
	// generic "diagnostics on" switch for unrelated systems.
	inline bool kDiagLoggingEnabled = false;

	// Snapshot of the ADS-follower gate chain (CameraHooks.cpp:1374-1449, IsADSTracking() at
	// ~1640), refreshed every frame regardless of kDiagLoggingEnabled — used by both the
	// DebugOverlay panel and the edge-triggered logger. Diagnostic-only; does not affect the real
	// gating logic, which stays untouched.
	struct DebugData
	{
		// ---- IsADSTracking() sub-gates ----
		bool gatePipboyActive       = false; // blocks (true = follower dormant) when true
		bool gateRelaxedLowerGating = false; // blocks when true
		bool gateWeaponDrawn        = false; // blocks when FALSE (must be true to pass)
		bool gateMeleeEquipped      = false; // blocks when true
		bool gateADSActive          = false; // RaiseSuppression::IsADSActive()
		float adsEnterTimer         = 0.f;   // seconds remaining in the enter-tracking window
		float adsExitTimer          = 0.f;   // seconds remaining in the exit-tracking window
		bool isADSTrackingResult    = false; // composite result of IsADSTracking()

		// ---- Call-site gates (CameraHooks.cpp:1388-1389) ----
		bool gateSprintTracking     = false; // blocks when true (SprintTransition::IsTracking)
		bool gateReloadHoldActive   = false; // blocks when true
		bool gateReloadHoldLingering = false; // blocks when true
		bool gateIncapacitated      = false; // blocks when true (AnimEventHook::IsIncapacitated)

		// ---- Composite / baseline state ----
		bool followerEngaged = false; // true this frame iff AccumulateAnimationDelta actually ran
		bool baselineValid   = false; // s_oldADSRelPos != FLT_MAX sentinel
		RE::NiPoint3 lastAdsDelta{ 0.f, 0.f, 0.f };    // most recent per-frame translation delta fed in
		RE::NiPoint3 lastAdsRotDelta{ 0.f, 0.f, 0.f }; // most recent per-frame rotation delta fed in

		// Why the baseline was last reset/recaptured, for the quiet "spike" failure mode that
		// passes all 9 gates above but still silently drops tracking (CameraHooks.cpp:1421-1436).
		enum class RejectReason { kNone, kTeleport, kRotSpike, kGateClosed, kBaselineRecapture };
		RejectReason lastRejectReason = RejectReason::kNone;

		// ---- Application-side state (downstream of the gate chain above) ----
		// A frame can pass every gate above and still produce zero visible camera correction if
		// the accumulated spring offset never grows, or if InertiaUpdate's binary output
		// kill-switch (s_pipboyFader — see InertiaUpdate::GetPipboyFader) zeroes it before it
		// reaches the camera. That fader is driven by Pipboy AND a third-party "Explosion
		// Reactions" mod integration AND AnimEventHook::IsIncapacitated() — none of which show up
		// in the gate chain above, since it's evaluated entirely downstream in InertiaUpdate.
		RE::NiPoint3 springOffsetTrans{ 0.f, 0.f, 0.f }; // live InertiaUpdate::GetADSSpringOffset() trans
		RE::NiPoint3 springOffsetRot{ 0.f, 0.f, 0.f };   // live InertiaUpdate::GetADSSpringOffset() rot
		float kScale = 0.f;             // InertiaUpdate::GetADSKScale() — spring decay rate this frame
		float pipboyFader = 1.f;        // InertiaUpdate::GetPipboyFader() — 0 = output fully zeroed
		bool  outputSuppressed = false; // pipboyFader < 0.999f
	};

	DebugData GetDebugData();
#endif
}