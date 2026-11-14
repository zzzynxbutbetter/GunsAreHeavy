#include "pch.h"
#include "FovSmoothing.h"
#include "InertiaUpdate.h"
#include "MathUtils.h"
#include "CameraHooks.h"
#include "CQBAiming.h"
#include "RaiseSuppression.h"

namespace
{
	static float s_currentFov     = 0.0f;
	static float s_velocity       = 0.0f;
	static float s_trueTarget     = 0.0f;
	static float s_lastParkedFov  = 0.0f;
	static bool  s_initialized    = false;

	// Last known unzoomed FOV — CQB Aiming's "1x zoom" target. See ARCHITECTURE.md#FovSmoothing.
	static float s_hipfireFovTarget = 0.0f;
	static bool  s_hipfireFovValid  = false;

	static bool s_wasADSActiveForHipfireGate = true;
}

void FovSmoothing::Tick(float dt)
{
	if (!FovSmoothing::kEnabled) return;

	auto* cam = RE::PlayerCamera::GetSingleton();
	if (!cam) return;

	if (!s_initialized) {
		s_currentFov    = cam->fovAdjustTarget;
		s_velocity      = 0.0f;
		s_trueTarget    = cam->fovAdjustTarget;
		s_lastParkedFov = cam->fovAdjustTarget;
		s_initialized   = true;
	}

	// See ARCHITECTURE.md#FovSmoothing for why this is edge-detected rather than read directly.
	const float rawTarget = cam->fovAdjustTarget;
	if (std::abs(rawTarget - s_lastParkedFov) > 0.0001f) {
		s_trueTarget = rawTarget;
	}

	const bool adsActiveNow = RaiseSuppression::IsADSActive();
	if (!adsActiveNow && !s_wasADSActiveForHipfireGate) {
		s_hipfireFovTarget = rawTarget;
		s_hipfireFovValid  = true;
	}
	s_wasADSActiveForHipfireGate = adsActiveNow;

	if (CQBAiming::IsActive() && s_hipfireFovValid) {
		s_trueTarget = s_hipfireFovTarget;
	}

	const float kScale = InertiaUpdate::GetADSKScale();

	const float effectiveK = kSpringStiffness * kScale;
	const float effectiveC = 2.0f * kSpringDampingZeta * std::sqrt(effectiveK);

	const float dtClamped = std::clamp(dt, 0.001f, 0.1f);
	MathUtils::ExecuteSubsteps(dtClamped, [&](float stepDt) {
		const float accel = -effectiveK * (s_currentFov - s_trueTarget) - effectiveC * s_velocity;
		s_velocity   += accel * stepDt;
		s_velocity    = std::clamp(s_velocity, -kSpringMaxSpeed.value, kSpringMaxSpeed.value);
		s_currentFov += s_velocity * stepDt;
		s_currentFov  = std::clamp(s_currentFov, s_trueTarget - kSpringMaxOffset.value, s_trueTarget + kSpringMaxOffset.value);
	});

	cam->fovAdjustCurrent = s_currentFov;
	cam->fovAdjustTarget  = s_currentFov;
	cam->adjustFOV        = true;
	s_lastParkedFov       = s_currentFov;
}

bool FovSmoothing::IsHipfireFovValid()
{
	return s_hipfireFovValid;
}

void FovSmoothing::Reset()
{
	auto* cam = RE::PlayerCamera::GetSingleton();
	const float fov = cam ? cam->fovAdjustTarget : 0.0f;
	s_currentFov    = fov;
	s_velocity      = 0.0f;
	s_trueTarget    = fov;
	s_lastParkedFov = fov;
	s_initialized   = cam != nullptr;
}

#ifdef GUNSAREHEAVY_OVERLAY
FovSmoothing::DebugData FovSmoothing::GetDebugData()
{
	DebugData dd;
	dd.currentFov      = s_currentFov;
	dd.trueTarget       = s_trueTarget;
	dd.velocity         = s_velocity;
	dd.kScale           = InertiaUpdate::GetADSKScale();
	dd.effectiveK       = kSpringStiffness * dd.kScale;
	dd.effectiveC       = 2.0f * kSpringDampingZeta * std::sqrt(dd.effectiveK);
	dd.stiffness        = kSpringStiffness;
	dd.dampingMult      = kSpringDampingZeta;
	dd.maxOffset        = kSpringMaxOffset;
	dd.maxSpeed         = kSpringMaxSpeed;
	dd.zoomMagnification = CameraHooks::GetCurrentZoomMagnification();
	dd.initialized      = s_initialized;
	dd.hipfireFovTarget  = s_hipfireFovTarget;
	dd.hipfireFovValid   = s_hipfireFovValid;

	if (auto* cam = RE::PlayerCamera::GetSingleton()) {
		dd.rawEngineTarget  = cam->fovAdjustTarget;
		dd.rawEngineCurrent = cam->fovAdjustCurrent;
	}

	return dd;
}
#endif
