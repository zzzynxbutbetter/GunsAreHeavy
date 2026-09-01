#pragma once

#include "InertiaUpdate.h"  // SpringParams

namespace FovSmoothing
{
	// Master enable switch. When false, Tick() leaves vanilla's own FOV ramp untouched.
	inline bool kEnabled = true;

	// Overdamped — FOV must never oscillate. See ARCHITECTURE.md#FovSmoothing.
	inline constexpr InertiaUpdate::SpringParams kSpring{
		.stiffness = 400.0f, .dampingMult = 1.2f, .maxOffset = 100.0f, .maxSpeed = 600.0f };

	// Call once per frame from CameraHooks::HookedMove1stPersonToOrigin, before the frustum is read.
	void Tick(float dt);

	void Reset();

	// See ARCHITECTURE.md#FovSmoothing.
	[[nodiscard]] bool IsHipfireFovValid();

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		float currentFov      = 0.f;
		float trueTarget      = 0.f;
		float velocity        = 0.f;
		float rawEngineTarget = 0.f;
		float rawEngineCurrent = 0.f;
		float kScale           = 1.f;
		float effectiveK        = 0.f;
		float effectiveC        = 0.f;
		float stiffness         = 0.f;
		float dampingMult       = 0.f;
		float maxOffset         = 0.f;
		float maxSpeed          = 0.f;
		float zoomMagnification = 1.f;
		bool  initialized       = false;

		float hipfireFovTarget = 0.f;
		bool  hipfireFovValid  = false;
	};

	DebugData GetDebugData();
#endif
}
