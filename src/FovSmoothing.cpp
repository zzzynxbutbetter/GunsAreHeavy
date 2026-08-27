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
	static float s_trueTarget     = 0.0f; // the real target we're chasing, tracked separately (see below)
	static float s_lastParkedFov  = 0.0f; // what we wrote into fovAdjustTarget last frame
	static bool  s_initialized    = false;

	// Last known genuinely-hipfire (unzoomed) FOV target, in the same absolute-degrees units as
	// fovAdjustTarget — updated every frame we're NOT ADS, from the already-edge-detected
	// s_trueTarget (see rawTarget below), before CQB Aiming's override (if any) is applied. This is
	// what CQB Aiming's "1x zoom" override uses instead of a raw engine struct field:
	// RE::PlayerCamera::firstPersonFOV was tried first and produced garbage (FOV collapsing toward
	// 0 or blowing out to a huge fisheye value, confirmed in-game) — either a wrong offset/layout
	// for this build or a field that isn't meaningfully populated for this purpose. s_trueTarget is
	// already proven correct (it's the same value this spring safely chases every frame), so
	// capturing it while hipfire is the reliable source of truth for "what does unzoomed look like."
	static float s_hipfireFovTarget = 0.0f;
	static bool  s_hipfireFovValid  = false;

	// One-frame-back cache of RaiseSuppression::IsADSActive(), gating the hipfire capture below to
	// require it to have read false for at least 2 CONSECUTIVE frames before trusting it — see that
	// capture site's comment for why. Mirrors the "gap-frame" pattern ReloadADSHold.cpp documents
	// extensively for its own aim-speed-ratio capture (s_lastFrameStableNaturalMovementSpeed).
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

	// We park fovAdjustTarget at our own smoothed value every frame (see below), so most frames
	// this just reads back what we wrote last frame. Only treat it as a genuinely new target when
	// it differs from what we ourselves last parked — that's vanilla reacting to a real event
	// (ADS/VATS/Pip-Boy/etc.). Reading the raw field unconditionally as "the target" here (without
	// this edge-detection) makes the spring self-referential — target collapses to whatever we
	// last wrote, so the spring stalls a hair after starting and never reaches the real target.
	// This includes ReloadADSHold's own forced sightedStateExit during a reload — vanilla's hipfire
	// (1x) write flows straight through here exactly as it would with the mod disabled, so FOV
	// relaxes to natural during the hold the same way it would on a genuine ADS release.
	const float rawTarget = cam->fovAdjustTarget;
	if (std::abs(rawTarget - s_lastParkedFov) > 0.0001f) {
		s_trueTarget = rawTarget;
	}

	// Capture the hipfire baseline while genuinely not ADS — see s_hipfireFovTarget's declaration
	// comment for why this (not a raw engine struct field) is the source CQB Aiming's override below
	// uses. Requires RaiseSuppression::IsADSActive() to have read false for 2 CONSECUTIVE frames, not
	// just the current one: RaiseSuppression::IsADSActive() flips false SYNCHRONOUSLY the instant
	// sightedStateExit fires (AnimEventHook.cpp), but vanilla's own fovAdjustTarget write hasn't
	// caught up yet and still reads the just-exited (possibly scoped) value for that one frame —
	// confirmed via log capture that capturing on that single transient frame (e.g. during an
	// ADS-reload's forced sightedStateExit) clobbers this baseline to the wrong, still-scoped value,
	// which then persists for the rest of the session (CQB Aiming's "force 1x" override was then
	// confidently forcing the WRONG value — the "FOV doesn't return to 1x after an ADS reload" bug).
	// The reload-continuation path re-arms RaiseSuppression::SetADS(true) one deferred task-frame
	// later (a few ms), so requiring 2 consecutive false frames reliably rejects that entire blip (it
	// never gets a 2nd consecutive false frame) while adding only one frame of latency to a genuine
	// hipfire capture.
	const bool adsActiveNow = RaiseSuppression::IsADSActive();
	if (!adsActiveNow && !s_wasADSActiveForHipfireGate) {
		s_hipfireFovTarget = rawTarget;
		s_hipfireFovValid  = true;
	}
	s_wasADSActiveForHipfireGate = adsActiveNow;

	// CQB Aiming forces the real target to the last known hipfire (unzoomed) FOV while active —
	// fovAdjustTarget is an absolute FOV in degrees (not a multiplier/delta, see the header comment
	// on kSpring), so "1x zoom" means the base FOV, not a hardcoded literal. No capture/restore
	// bookkeeping needed beyond s_hipfireFovTarget: toggling CQB off just stops overriding here, and
	// rawTarget tracking above resumes chasing whatever the real (possibly scoped) ADS zoom
	// currently is. Guarded by s_hipfireFovValid so a CQB toggle that somehow lands before the first
	// hipfire frame is ever observed can't force the spring toward an unset 0.
	if (CQBAiming::IsActive() && s_hipfireFovValid) {
		s_trueTarget = s_hipfireFovTarget;
	}

	const float kScale = InertiaUpdate::GetADSKScale();

	// Timeline (kScale) and stiffness stay synced with the ADS position/rotation spring, but the
	// damping ratio is its own — kSpring above, overdamped so FOV zoom never oscillates.
	const float effectiveK = kSpring.stiffness * kScale;
	const float effectiveC = 2.0f * kSpring.dampingMult * std::sqrt(effectiveK);

	const float dtClamped = std::clamp(dt, 0.001f, 0.1f);
	MathUtils::ExecuteSubsteps(dtClamped, [&](float stepDt) {
		const float accel = -effectiveK * (s_currentFov - s_trueTarget) - effectiveC * s_velocity;
		s_velocity   += accel * stepDt;
		s_velocity    = std::clamp(s_velocity, -kSpring.maxSpeed, kSpring.maxSpeed);
		s_currentFov += s_velocity * stepDt;
		s_currentFov  = std::clamp(s_currentFov, s_trueTarget - kSpring.maxOffset, s_trueTarget + kSpring.maxOffset);
	});

	// Park BOTH current and target at our own value. Vanilla's own fovAdjustPerSec ramp keeps
	// running every frame regardless of what we do to fovAdjustCurrent alone; leaving its target
	// untouched meant it kept independently chasing the real target and periodically fighting/
	// re-snapping our value (observed as held-for-a-few-frames-then-jump stepping). With current
	// == target every frame, vanilla's own ramp has nothing left to do, leaving us as the sole
	// writer. adjustFOV is forced true so the engine keeps re-deriving the render frustum from
	// fovAdjustCurrent every frame instead of only on frames it thinks an adjustment is pending.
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
	dd.effectiveK       = kSpring.stiffness * dd.kScale;
	dd.effectiveC       = 2.0f * kSpring.dampingMult * std::sqrt(dd.effectiveK);
	dd.stiffness        = kSpring.stiffness;
	dd.dampingMult      = kSpring.dampingMult;
	dd.maxOffset        = kSpring.maxOffset;
	dd.maxSpeed         = kSpring.maxSpeed;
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
