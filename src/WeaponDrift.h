#pragma once
#include <RE/Fallout.h>
#include "TunableRegistry.h"

namespace WeaponDrift
{
	// Forward-declared so the Simulate toggles' and min/max sliders' onChanged callbacks can call them.
	void SyncSimMaxDrift(bool a_value, bool a_positive);
	void ClampCycleTimes(bool a_minChanged);
	void ClampDriftTimers(bool a_minChanged);

	// Tuning: see ARCHITECTURE.md#WeaponDrift.

	// Master switch. When false, Tick() short-circuits and writes zero/identity to its out-params.
	// Also grays out every other entry on this page.
	inline TunableRegistry::GAHTunable<bool> kEnabled{{
		.section = "Weapon Drift", .group = "Core", .key = "Enabled", .label = "Enabled",
		.description = "Master switch. While off, no weapon drift is applied, and every other "
			"setting on this page (including the Simulate toggles) is grayed out.",
		.defaultValue = true,
	}};

	// Hold every axis at its full positive/negative extreme. Mutually exclusive — see SyncSimMaxDrift.
	inline TunableRegistry::GAHTunable<bool> kSimMaxDriftPositive{{
		.section = "Weapon Drift", .group = "Core", .key = "SimMaxDriftPositive",
		.label = "Simulate Maximum Drift (Positive)",
		.description = "Holds every axis at its full positive extreme so the maximum offsets "
			"configured below can be seen in real time. Still faded out while aiming down sights. "
			"Turning this on turns the negative one off.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) { SyncSimMaxDrift(self.value, true); },
	}};
	inline TunableRegistry::GAHTunable<bool> kSimMaxDriftNegative{{
		.section = "Weapon Drift", .group = "Core", .key = "SimMaxDriftNegative",
		.label = "Simulate Maximum Drift (Negative)",
		.description = "Holds every axis at its full negative extreme so the maximum offsets "
			"configured below can be seen in real time. Still faded out while aiming down sights. "
			"Turning this on turns the positive one off.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) { SyncSimMaxDrift(self.value, false); },
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<float> kMaxTransX{{
		.section = "Weapon Drift", .group = "Core", .key = "MaxTransX",
		.label = "Maximum X Translation",
		.description = "Maximum units of lateral drift",
		.defaultValue = 1.25f, .min = 0.0f, .max = 10.0f,
		.hardMin = 0.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kMaxTransY{{
		.section = "Weapon Drift", .group = "Core", .key = "MaxTransY",
		.label = "Maximum Y Translation",
		.description = "Maximum units of depth (forward/back) drift",
		.defaultValue = 0.75f, .min = 0.0f, .max = 10.0f,
		.hardMin = 0.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kMaxTransZ{{
		.section = "Weapon Drift", .group = "Core", .key = "MaxTransZ",
		.label = "Maximum Z Translation",
		.description = "Maximum units of vertical drift",
		.defaultValue = 0.75f, .min = 0.0f, .max = 10.0f,
		.hardMin = 0.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kMaxRollDeg{{
		.section = "Weapon Drift", .group = "Core", .key = "MaxRollDeg",
		.label = "Maximum Roll",
		.description = "Maximum degrees of roll drift",
		.defaultValue = 2.5f, .min = 0.0f, .max = 45.0f,
		.hardMin = 0.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kMaxPitchDeg{{
		.section = "Weapon Drift", .group = "Core", .key = "MaxPitchDeg",
		.label = "Maximum Pitch",
		.description = "Maximum degrees of pitch drift",
		.defaultValue = 0.50f, .min = 0.0f, .max = 45.0f,
		.hardMin = 0.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kMaxYawDeg{{
		.section = "Weapon Drift", .group = "Core", .key = "MaxYawDeg",
		.label = "Maximum Yaw",
		.description = "Maximum degrees of yaw drift",
		.defaultValue = 0.50f, .min = 0.0f, .max = 45.0f,
		.hardMin = 0.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kBlendInSpeed{{
		.section = "Weapon Drift", .group = "Core", .key = "BlendInSpeed",
		.label = "Blend-In Speed",
		.description = "How quickly the drift fades in after loading in or resetting, as a fraction of full amplitude gained per second",
		.defaultValue = 2.0f, .min = 0.1f, .max = 10.0f,
		.hardMin = 0.01f, // zero would never fade in
	}};

	// ---- Timing ----

	inline TunableRegistry::GAHTunable<float> kMinCycleTime{{
		.section = "Weapon Drift", .group = "Timing", .key = "MinCycleTime",
		.label = "Minimum Cycle Time",
		.description = "Shortest time in seconds a single axis can take to complete one full drift cycle. Can't exceed Maximum Cycle Time",
		.defaultValue = 30.0f, .min = 1.0f, .max = 300.0f,
		.hardMin = 0.1f, // 1 / cycle time — zero divides by zero
		.onChanged = [](TunableRegistry::GAHTunable<float>&) { ClampCycleTimes(true); },
	}};
	inline TunableRegistry::GAHTunable<float> kMaxCycleTime{{
		.section = "Weapon Drift", .group = "Timing", .key = "MaxCycleTime",
		.label = "Maximum Cycle Time",
		.description = "Longest time in seconds a single axis can take to complete one full drift cycle. Can't go below Minimum Cycle Time",
		.defaultValue = 50.0f, .min = 1.0f, .max = 300.0f,
		.hardMin = 0.1f,
		.onChanged = [](TunableRegistry::GAHTunable<float>&) { ClampCycleTimes(false); },
	}};
	inline TunableRegistry::GAHTunable<float> kDriftTimerMin{{
		.section = "Weapon Drift", .group = "Timing", .key = "DriftTimerMin",
		.label = "Cycle Change Minimum Interval",
		.description = "Shortest time in seconds before an axis picks a new random cycle time to drift toward. Can't exceed the maximum interval",
		.defaultValue = 8.0f, .min = 0.1f, .max = 120.0f,
		.hardMin = 0.01f,
		.onChanged = [](TunableRegistry::GAHTunable<float>&) { ClampDriftTimers(true); },
	}};
	inline TunableRegistry::GAHTunable<float> kDriftTimerMax{{
		.section = "Weapon Drift", .group = "Timing", .key = "DriftTimerMax",
		.label = "Cycle Change Maximum Interval",
		.description = "Longest time in seconds before an axis picks a new random cycle time to drift toward. Can't go below the minimum interval",
		.defaultValue = 30.0f, .min = 0.1f, .max = 120.0f,
		.hardMin = 0.01f,
		.onChanged = [](TunableRegistry::GAHTunable<float>&) { ClampDriftTimers(false); },
	}};
	inline TunableRegistry::GAHTunable<float> kFreqLerpRate{{
		.section = "Weapon Drift", .group = "Timing", .key = "FreqLerpRate",
		.label = "Cycle Change Rate",
		.description = "How quickly an axis eases toward its newly picked cycle time. Low values make the speed change gradually",
		.defaultValue = 0.25f, .min = 0.001f, .max = 1.0f,
		.hardMin = 0.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kRampFraction{{
		.section = "Weapon Drift", .group = "Timing", .key = "RampFraction",
		.label = "Ramp Fraction",
		.description = "Share of each drift cycle spent moving between the two extremes. The rest is spent holding at them. At 0.5 there is no hold, only constant movement",
		.defaultValue = 0.50f, .min = 0.0f, .max = 0.5f,
		.hardMin = 0.0f, .hardMax = 0.5f, // ramps past half a cycle overlap in TrapezoidWave
	}};

	// ---- ADS Fade ----
	// Continuous spring (not a fixed-duration timer) toward 0 (ADS) / 1 (hip-fire) — see ARCHITECTURE.md#WeaponDrift.

	inline TunableRegistry::GAHTunable<float> kAdsFadeSpringK{{
		.section = "Weapon Drift", .group = "ADS Fade", .key = "AdsFadeSpringK",
		.label = "ADS Fade Spring Stiffness",
		.description = "Spring stiffness for fading the drift out while aiming down sights, and back in after",
		.defaultValue = 20.0f, .min = 1.0f, .max = 100.0f,
		.hardMin = 0.0f, // negative K feeds sqrt() in the damping-C formula — see ARCHITECTURE.md#TunableRegistry
	}};
	inline TunableRegistry::GAHTunable<float> kAdsFadeDampingRatio{{
		.section = "Weapon Drift", .group = "ADS Fade", .key = "AdsFadeDampingRatio",
		.label = "ADS Fade Spring Damping Zeta",
		.description = "Damping ratio zeta of the ADS fade spring. 1 is critically damped, above 1 is slower to settle, below 1 overshoots",
		.defaultValue = 1.0f, .min = 0.01f, .max = 2.0f,
		.hardMin = 0.0f, // negative zeta injects energy every step instead of removing it
	}};

	// ---- Fidget (per-axis raw-wave units/sec; cooldown shared across all 6 axes — ARCHITECTURE.md#FidgetSound) ----

	inline TunableRegistry::GAHTunable<float> kFidgetSettleSpeedThreshold{{
		.section = "Weapon Drift", .group = "Fidget", .key = "FidgetSettleSpeedThreshold",
		.label = "Fidget Threshold",
		.description = "Speed at which a fidget animation is triggered as an axis settles into one of its holds",
		.defaultValue = 0.10f, .min = 0.01f, .max = 1.00f,
		.hardMin = 0.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kFidgetCooldown{{
		.section = "Weapon Drift", .group = "Fidget", .key = "FidgetCooldown",
		.label = "Fidget Cooldown",
		.description = "Seconds after a fidget before another can trigger from any of the six axes",
		.defaultValue = 2.5f, .min = 0.0f, .max = 30.0f,
		.hardMin = 0.0f,
	}};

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
