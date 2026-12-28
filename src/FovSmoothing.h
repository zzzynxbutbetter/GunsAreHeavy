#pragma once

#include "InertiaUpdate.h"  // SpringParams
#include "TransitionTuning.h"  // TransitionTuning::ADS::EngageHoldAim, reused for Hold Aim (Test Zoom)
#include "TunableRegistry.h"

namespace FovSmoothing
{
	// Master switch. While off, Tick() leaves vanilla's FOV ramp untouched; also grays out the rest of the page,
	// including Hold Aim and the other Simulate toggles.
	inline TunableRegistry::GAHTunable<bool> kEnabled{{
		.section = "FOV Smoothing", .group = "Core", .key = "Enabled", .label = "Enabled",
		.description = "Master switch. When off, the FOV zoom spring below produces no effect, and "
			"every other setting on this page (including Hold Aim and every other Simulate toggle) "
			"is grayed out.",
		.defaultValue = true,
	}};

	// Holds a synthetic ADS input via InputBlockHooks (as ADS Transitions' Hold Aim does) to preview the zoom spring.
	// Releasing leaves the hold if ADS Transitions' toggle is also on. See ARCHITECTURE.md#FovSmoothing.
	inline TunableRegistry::GAHTunable<bool> kSimHoldAim{{
		.section = "FOV Smoothing", .group = "Core", .key = "SimHoldAim",
		.label = "Hold Aim (Test Zoom)",
		.description = "Forces a synthetic, sustained ADS input so the FOV zoom spring motion below "
			"can be previewed in-game.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			if (self.value || !TransitionTuning::ADS::kSimHoldAim.value) {
				TransitionTuning::ADS::EngageHoldAim(self.value);
			}
		},
	}};

	// Overdamped — FOV must never oscillate. See ARCHITECTURE.md#FovSmoothing.
	inline TunableRegistry::GAHTunable<float> kSpringStiffness{{
		.section = "FOV Smoothing", .group = "Core", .key = "SpringStiffness",
		.label = "Spring Stiffness",
		.description = "Stiffness K for the spring when FOV changes",
		.defaultValue = 400.0f, .min = 1.0f, .max = 1000.0f,
		.hardMin = 0.0f, // negative K feeds sqrt() in the damping-C formula — see ARCHITECTURE.md#TunableRegistry
	}};
	inline TunableRegistry::GAHTunable<float> kSpringDampingZeta{{
		.section = "FOV Smoothing", .group = "Core", .key = "SpringDampingZeta",
		.label = "Spring Damping Zeta",
		.description = "Damping ratio zeta for the spring when FOV changes",
		.defaultValue = 1.2f, .min = 0.01f, .max = 2.0f,
		.hardMin = 0.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kSpringMaxOffset{{
		.section = "FOV Smoothing", .group = "Core", .key = "SpringMaxOffset",
		.label = "Spring Maximum Offset",
		.description = "Maximum offset before the spring saturates",
		.defaultValue = 100.0f, .min = 1.0f, .max = 100.0f,
		.hardMin = 0.0f, // also this spring's own clamp lo/hi bound — negative would invert it (UB)
	}};
	inline TunableRegistry::GAHTunable<float> kSpringMaxSpeed{{
		.section = "FOV Smoothing", .group = "Core", .key = "SpringMaxSpeed",
		.label = "Spring Maximum Speed",
		.description = "Maximum speed that the spring may release at",
		.defaultValue = 600.0f, .min = 1.0f, .max = 1000.0f,
		.hardMin = 0.0f,
	}};

	// Call once per frame from CameraHooks::HookedMove1stPersonToOrigin, before the frustum is read.
	void Tick(float dt);

	void Reset();
	void Release();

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
