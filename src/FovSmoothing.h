#pragma once

#include "InertiaUpdate.h"  // SpringParams

namespace FovSmoothing
{
	// Master enable switch for this feature. When false, Tick() leaves vanilla's own FOV ramp
	// (fovAdjustCurrent/fovAdjustTarget) completely untouched instead of chasing it with our
	// spring. Maps 1:1 to a future MCM toggle.
	inline bool kEnabled = true;

	// Own spring, independent of TransitionTuning::ADS::kSpring's deliberately underdamped 0.6 —
	// FOV is a numeric zoom level and should never oscillate/overshoot, so this stays overdamped.
	// Stiffness matches ADS::kSpring so FOV still settles on the same timeline as the ADS
	// position/rotation follower (see Tick()'s use of InertiaUpdate::GetADSKScale()).
	//
	// fovAdjustTarget is an absolute FOV in degrees (not a delta), so a single hipfire<->scoped-ADS
	// transition can legitimately swing ~85 degrees (e.g. 90 down to a 5-degree sniper scope).
	// maxOffset/maxSpeed are runaway guards well above that, same convention as every other
	// SpringParams block in the codebase (e.g. TransitionTuning::ADS::kSpringRot.maxSpeed = 40 rad/s
	// is likewise far past anything normal operation needs) — they should never clip a real
	// transition, only a corrupted/blown-up state (NaN target, extreme kScale, etc).
	inline constexpr InertiaUpdate::SpringParams kSpring{
		.stiffness = 400.0f, .dampingMult = 1.2f, .maxOffset = 100.0f, .maxSpeed = 600.0f };

	// Drives RE::PlayerCamera::fovAdjustCurrent toward fovAdjustTarget via a critically-damped
	// spring scaled by InertiaUpdate::GetADSKScale(), so FOV zoom settles on the same timeline as
	// the ADS position/rotation spring instead of vanilla's own fovAdjustPerSec ramp. Call once per
	// frame from CameraHooks::HookedMove1stPersonToOrigin, before the frustum is read.
	void Tick(float dt);

	// Snaps the spring to the camera's current FOV target — call on weapon swap/sheathe alongside
	// InertiaUpdate::ResetSpring()/ResetWeaponSprings() so a stale target doesn't bleed across
	// weapons.
	void Reset();

	// True once a genuinely-hipfire FOV sample has been captured this session (see
	// s_hipfireFovTarget/s_hipfireFovValid in Tick()) — the same value CQB Aiming's own FOV
	// override trusts. Release-safe (unlike DebugData below) so other modules — CameraHooks'
	// screen-lock base resync — can gate on it without an GUNSAREHEAVY_OVERLAY build.
	[[nodiscard]] bool IsHipfireFovValid();

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		float currentFov      = 0.f; // our spring's live output (== fovAdjustCurrent after Tick)
		float trueTarget      = 0.f; // the real target we're chasing (edge-detected, see Tick)
		float velocity        = 0.f;
		float rawEngineTarget = 0.f; // cam->fovAdjustTarget as read this frame (== our last parked value most frames)
		float rawEngineCurrent = 0.f; // cam->fovAdjustCurrent as read this frame
		float kScale           = 1.f; // InertiaUpdate::GetADSKScale()
		float effectiveK        = 0.f;
		float effectiveC        = 0.f;
		float stiffness         = 0.f; // kSpring.stiffness (base, pre-kScale)
		float dampingMult       = 0.f; // kSpring.dampingMult (base zeta)
		float maxOffset         = 0.f; // kSpring.maxOffset (live clamp, read back — no duplicate constant in overlay)
		float maxSpeed          = 0.f; // kSpring.maxSpeed
		float zoomMagnification = 1.f; // CameraHooks::GetCurrentZoomMagnification(), for cross-reference
		bool  initialized       = false;

		float hipfireFovTarget = 0.f; // last known unzoomed FOV — see s_hipfireFovTarget in FovSmoothing.cpp
		bool  hipfireFovValid  = false;
	};

	DebugData GetDebugData();
#endif
}
