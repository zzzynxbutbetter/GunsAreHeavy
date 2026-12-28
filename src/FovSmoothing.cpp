#include "pch.h"
#include "FovSmoothing.h"
#include "InertiaUpdate.h"
#include "MathUtils.h"
#include "CameraHooks.h"
#include "CQBAiming.h"
#include "RaiseSuppression.h"
#include "PoseGuard.h"
#include "MotionLimits.h"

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

	// A bad value in the engine's camera outlives save loads and nothing else restores it, so it is zeroed here.
	void SanitizeCameraFov(RE::PlayerCamera* a_cam)
	{
		const float current = a_cam->fovAdjustCurrent;
		const float target  = a_cam->fovAdjustTarget;
		if (PoseGuard::IsSane(current, MotionLimits::kMaxFovAdjust) && PoseGuard::IsSane(target, MotionLimits::kMaxFovAdjust)) {
			return;
		}
		PoseGuard::Report(PoseGuard::Source::kFov, fmt::format(
			"camera current={} target={}; spring fov={} velocity={} target={}",
			current, target, s_currentFov, s_velocity, s_trueTarget));
		a_cam->fovAdjustCurrent = 0.0f;
		a_cam->fovAdjustTarget  = 0.0f;
		s_initialized = false;
		s_hipfireFovValid = false;
	}
}

void FovSmoothing::Tick(float dt)
{
	auto* cam = RE::PlayerCamera::GetSingleton();
	if (!cam) return;

	SanitizeCameraFov(cam); // before the kEnabled gate: turning the feature off must not strand a bad value

	if (!FovSmoothing::kEnabled) return;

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

	if (!PoseGuard::IsSane(s_currentFov, MotionLimits::kMaxFovAdjust)) {
		PoseGuard::Report(PoseGuard::Source::kFov, fmt::format(
			"spring fov={} velocity={} target={} kScale={} dt={}", s_currentFov, s_velocity, s_trueTarget, kScale, dt));
		s_initialized = false; // re-seeded from the camera next frame
		s_hipfireFovValid = false;
		return;
	}

	cam->fovAdjustCurrent = s_currentFov;
	cam->fovAdjustTarget  = s_currentFov;
	cam->adjustFOV        = true;
	s_lastParkedFov       = s_currentFov;
}

// Gives the camera back its real zoom target; a spring stopped mid-transition would otherwise strand it.
void FovSmoothing::Release()
{
	auto* cam = RE::PlayerCamera::GetSingleton();
	if (cam && FovSmoothing::kEnabled && s_initialized) {
		cam->fovAdjustTarget = s_trueTarget;
		cam->adjustFOV       = true;
	}
	s_initialized = false;
}

bool FovSmoothing::IsHipfireFovValid()
{
	return s_hipfireFovValid;
}

void FovSmoothing::Reset()
{
	auto* cam = RE::PlayerCamera::GetSingleton();
	if (cam) SanitizeCameraFov(cam);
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
