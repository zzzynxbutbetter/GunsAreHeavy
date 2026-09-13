#pragma once
#include <RE/Fallout.h>

namespace WeaponDrift
{
	// Master enable switch. When false, Tick() short-circuits and writes zero/identity to its out-params.
	inline bool kEnabled = true;

	// ---- Tuning constants ----
	inline constexpr float kMaxTransX = 0.8f; // lateral (game units)
	inline constexpr float kMaxTransY = 2.0f; // depth
	inline constexpr float kMaxTransZ = 0.7f; // vertical
	inline constexpr float kMaxRollDeg  = 1.7f;
	inline constexpr float kMaxPitchDeg = 0.86f;
	inline constexpr float kMaxYawDeg   = 0.86f;

	inline constexpr float kMinCycleTime = 20.0f;
	inline constexpr float kMaxCycleTime = 40.0f;

	inline constexpr float kFreqLerpRate    = 0.04f;
	inline constexpr float kDriftTimerMin   = 3.0f;  // seconds before a new target frequency is chosen
	inline constexpr float kDriftTimerMax   = 20.0f;
	inline constexpr float kBlendInSpeed    = 2.0f;
	// Continuous spring (not a fixed-duration timer) toward 0 (ADS) / 1 (hip-fire) — see ARCHITECTURE.md#WeaponDrift.
	inline constexpr float kAdsFadeSpringK      = 20.0f;
	inline constexpr float kAdsFadeDampingRatio = 1.0f; // 1 = critically damped, >1 over-damped, <1 bouncy

	// Fraction of the full cycle used for each ramp (rise/fall); remainder split between plateaus.
	inline constexpr float kRampFraction = 0.05f;

	// Per-axis raw-wave (pre-amplitude) units/sec; kFidgetCooldown shared across all 6 axes. See
	// ARCHITECTURE.md#FidgetSound.
	inline constexpr float kFidgetSettleSpeedThreshold = 0.10f;
	inline constexpr float kFidgetCooldown = 2.5f;

	void Install();
	void Tick(float a_dt, RE::NiPoint3& a_outTranslate, RE::NiMatrix3& a_outRotate);
	void Reset();

#ifdef GUNSAREHEAVY_OVERLAY
	struct AxisData
	{
		float cycle = 0.f;
		float freq = 0.f;
		float targetFreq = 0.f;
		float timer = 0.f;
		float maxVal = 0.f;
		float currentVal = 0.f;
	};

	struct DebugData
	{
		AxisData x;
		AxisData y;
		AxisData z;
		AxisData roll;
		AxisData pitch;
		AxisData yaw;

		float blendFactor = 0.f;
		float adsFade = 1.f;
		float adsProgress = 0.f;
		float rampFraction = 0.05f;
		float fidgetCooldownTimer = 0.f;
	};

	DebugData GetDebugData();
#endif
}
