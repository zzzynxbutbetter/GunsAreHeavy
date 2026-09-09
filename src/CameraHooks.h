#pragma once

namespace CameraHooks
{
	void Install();

	bool IsADSTracking();

	// {FLT_MAX,...} until the first muzzle flash has fired.
	RE::NiPoint3 GetMuzzleCamRelRenderPos();

	// Not a true world position — combine with RE::PlayerCamera's cameraRoot.
	RE::NiPoint3 GetWeaponNodeCamRelRenderPos();

	// Reflects every rotation baked into the live skeleton bone (lean, stance/bodycam lag),
	// unlike player->data.angle (yaw/pitch only). Zero until the Camera bone resolves. This is the
	// "Camera" bone, not s_ptr_1stPersonCamera — see ARCHITECTURE.md#CameraHooks ("Camera identity").
	void GetRenderCameraTransform(RE::NiPoint3& outPos, RE::NiPoint3& outFwd, RE::NiPoint3& outRight, RE::NiPoint3& outUp);

	// Roll/pitch/yaw radians vs. the captured neutral "ready" pose (GetCameraRotationMatrix
	// convention). 0 until a neutral reference has been captured.
	void GetBarrelPoseDeviation(float& outRoll, float& outPitch, float& outYaw);

	std::uint64_t GetFrameCounter();

	// 1.0 at natural FOV, increasing with scope zoom — see SharedTuning::kMaxZoomMagnification.
	float GetCurrentZoomMagnification();

	// Live vertical FOV, read from the NiCamera frustum — reflects live ADS/scope zoom, unlike
	// the ini-only fFOV1stPerson setting. 0 before the camera/frustum resolves.
	float GetCurrentVerticalFovRad();

	// Viewmodel camera's own near/far clip (game units). False, outputs untouched, before resolved.
	bool GetViewmodelCameraFrustum(float& outNear, float& outFar);

	bool IsSprintTracking();
	bool IsSprintExiting();
	float GetSprintCurveTimer();

	// True for kCrouchTransitionSec after player->stance flips — see ARCHITECTURE.md#CameraHooks.
	bool IsStanceTransitionActive();

	// Gates ADS_FRAME/ADS_ENTRY diagnostic logs to real ADS transitions.
	void OpenADSDiagWindow(float seconds = 3.0f);

	// Radians from COMInserted1st (Uneducated Shooter). Positive = right lean. 0 if US absent.
	float GetCurrentLeanRollRad();
	float GetSmoothedLeanRollRad();

#ifdef GUNSAREHEAVY_OVERLAY
	inline bool kDiagLoggingEnabled = false; // [ADSFOLLOW...] logging toggle

	// ADS-follower gate-chain snapshot, refreshed every frame regardless of kDiagLoggingEnabled.
	struct DebugData
	{
		// Sub-gates: true blocks tracking, except gateWeaponDrawn (blocks when false).
		bool gatePipboyActive       = false;
		bool gateRelaxedLowerGating = false;
		bool gateWeaponDrawn        = false;
		bool gateMeleeEquipped      = false;
		bool gateADSActive          = false;
		float adsEnterTimer         = 0.f;
		float adsExitTimer          = 0.f;
		bool isADSTrackingResult    = false;

		bool gateSprintTracking     = false;
		bool gateReloadHoldActive   = false;
		bool gateReloadHoldLingering = false;
		bool gateIncapacitated      = false;

		bool followerEngaged = false; // true iff AccumulateAnimationDelta actually ran this frame
		bool baselineValid   = false;
		RE::NiPoint3 lastAdsDelta{ 0.f, 0.f, 0.f };
		RE::NiPoint3 lastAdsRotDelta{ 0.f, 0.f, 0.f };

		// See ARCHITECTURE.md#CameraHooks (the quiet "spike" failure mode).
		enum class RejectReason { kNone, kTeleport, kRotSpike, kGateClosed, kBaselineRecapture };
		RejectReason lastRejectReason = RejectReason::kNone;

		// Downstream of the gate chain — see ARCHITECTURE.md#CameraHooks (pipboyFader kill-switch).
		RE::NiPoint3 springOffsetTrans{ 0.f, 0.f, 0.f };
		RE::NiPoint3 springOffsetRot{ 0.f, 0.f, 0.f };
		float kScale = 0.f;
		float pipboyFader = 1.f;
		bool  outputSuppressed = false;
	};

	DebugData GetDebugData();
#endif
}
