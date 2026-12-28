#pragma once

#include "TunableRegistry.h"

namespace CameraHooks
{
	// Orbit pivot: the Weapon node at its P-Scope depth. See ARCHITECTURE.md#CameraHooks ("Sight-depth pivot").
	inline TunableRegistry::GAHTunable<bool> kSightDepthPivot{{
		.section = "Miscellaneous", .group = "Weapon Pivot", .key = "SightDepthPivot",
		.label = "Pivot At Sight Depth",
		.description = "Sway and recoil rotate the weapon around the depth of its sight mount instead of the "
			"weapon's own origin. Left/right and height are unchanged.",
		.defaultValue = true,
	}};

	inline TunableRegistry::GAHTunable<float> kSightPivotMaxDepth{{
		.section = "Miscellaneous", .group = "Weapon Pivot", .key = "SightPivotMaxDepth",
		.label = "Max Sight Depth",
		.description = "A sight mount further than this from the weapon's origin is ignored, for weapons "
			"whose mount is nowhere near where you would aim from.",
		.defaultValue = 15.0f, .min = 0.0f, .max = 80.0f,
	}};

	void Install();

	bool IsADSTracking();

	// Camera-local rotation other mods (e.g. Gun Mover) added to the viewmodel camera this frame.
	const RE::NiMatrix3& GetExternalCameraRotation();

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

	// Drops every cached pose baseline (neutral barrel pose, ADS/frame trackers, stance rest) so they re-learn. Game thread only.
	void ResetTrackingState();

	void LogPoseSnapshot(); // PoseGuard snapshot; game thread only

	std::uint64_t GetFrameCounter();

	// 1.0 at natural FOV, increasing with scope zoom — see SharedTuning::kMaxZoomMagnification.
	float GetCurrentZoomMagnification();

	// Live vertical FOV, read from the NiCamera frustum — reflects live ADS/scope zoom, unlike
	// the ini-only fFOV1stPerson setting. 0 before the camera/frustum resolves.
	float GetCurrentVerticalFovRad();

	// Viewmodel camera's own near/far clip (game units). False, outputs untouched, before resolved.
	bool GetViewmodelCameraFrustum(float& outNear, float& outFar);

	// True for kCrouchTransitionSec after player->stance flips — see ARCHITECTURE.md#CameraHooks.
	bool IsStanceTransitionActive();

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

		// Sight-depth pivot
		bool  pivotHasWeapon = false;  // something is attached under the Weapon node
		bool  pivotHasScope = false;
		bool  pivotAtSight = false;
		float pivotDepth = 0.f;        // P-Scope forward offset in Weapon node space

		float externalCamRotDeg = 0.f; // see GetExternalCameraRotation
	};

	DebugData GetDebugData();
#endif
}
